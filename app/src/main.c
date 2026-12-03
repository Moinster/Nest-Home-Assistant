/* nest-ha: Nest Gen 2 -> Home Assistant over MQTT, with its own screen UI.
 *
 * Usage: nest-ha [--backend sim|nest] [--input DEV[,DEV]] [--backplate /dev/ttyO2]
 *                [--display none|fb[:DEV]|sim] [--units F|C] [--screenshots DIR]
 *                [--host H] [--port P] [--user U] [--pass P]
 *                [--node-id ID] [--name NAME] [--interval SECONDS] [-v]
 * Environment variables NEST_HA_HOST / _PORT / _USER / _PASS are used as defaults.
 */
#define _GNU_SOURCE
#include "ha.h"
#include "log.h"
#include "mqtt.h"
#include "sensors.h"
#include "ui.h"
#include "ui_model.h"
#include "settings.h"
#include "net.h"
#include "websetup.h"
#include "version.h"
#include "bootwin.h"
#include "disp.h"
#include "update.h"
#include "json.h"
#include "lvgl/lvgl.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <math.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysinfo.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int g_verbose = 0;
static volatile sig_atomic_t g_stop = 0;

extern backend backend_sim;
extern backend backend_nest;
void backend_nest_config(const char *backplate_dev, int force);
void backend_nest_ring_counts(int counts);
void backend_nest_click(int style);
void backend_nest_ring_reverse(int reverse);

backend *backend_get(const char *name)
{
    if (strcmp(name, "sim") == 0) return &backend_sim;
    if (strcmp(name, "nest") == 0) return &backend_nest;
    return NULL;
}

static void on_signal(int sig) { (void)sig; g_stop = 1; }

static const char *env_or(const char *k, const char *def)
{
    const char *v = getenv(k);
    return v && *v ? v : def;
}

typedef struct {
    int rediscover;
    ui_model *model;
    const char *ui_prefix;   /* "<base>/ui/" */
    const char *sys_cmd;     /* "<base>/system/cmd": commands from HA (restart, update, ...) */
    const char *integ;       /* "<base>/system/integration": retained "1" while the integration is set up */
    mqtt_client *mc;
} msg_ctx;

static void on_sys_cmd(const char *payload, size_t len);
static void system_tick(void);

/* The Nest HA Hub integration announces itself (retained) on <base>/system/integration:
 *   "1"  it is set up and ready to take over the app's entities (sensors, occupancy, ring)
 *        on its own device: the app keeps its discovery for now and reports "handover",
 *        so the integration can move the MQTT entities (keeping their entity ids) first;
 *   "2"  it has taken them over: the app publishes no discovery and clears what it had;
 *   ""   no integration: the app's own discovery makes them, as before.
 * -1 = not heard yet. */
static int g_integration = -1;
static int g_integ_changed;

static void on_msg(const char *topic, const char *payload, size_t len, void *ctx)
{
    msg_ctx *mx = (msg_ctx *)ctx;
    size_t pl = strlen(mx->ui_prefix);
    LOGD("rx %s: %.*s", topic, (int)len, payload);
    if (!strcmp(topic, mx->integ)) {
        int v = len == 1 && payload[0] == '2' ? 2 : len > 0 && !(len == 1 && payload[0] == '0') ? 1 : 0;
        if (v != g_integration) { g_integration = v; g_integ_changed = 1; }
        return;
    }
    if (!strcmp(topic, mx->sys_cmd)) {
        /* Never act on a retained command: it would come back after every reconnect. */
        if (mx->mc && mx->mc->last_retain) LOGI("system: ignoring a retained command");
        else on_sys_cmd(payload, len);
        return;
    }
    /* HA announces "online" after a restart: re-send discovery + availability. */
    if (!strcmp(topic, "homeassistant/status") && len == 6 && !memcmp(payload, "online", 6))
        mx->rediscover = 1;
    if (strncmp(topic, mx->ui_prefix, pl)) return;
    topic += pl;
    if (!strcmp(topic, "entities")) {
        int n = ui_model_set_config(mx->model, payload, len);
        LOGI("ui: %d entities from HA", n);
    } else if (!strncmp(topic, "state/", 6)) {
        ui_model_set_state(mx->model, topic + 6, payload, len);
    } else if (!strcmp(topic, "weather")) {
        ui_model_set_weather(mx->model, payload, len);
    } else if (!strcmp(topic, "forecast")) {
        ui_model_set_forecast(mx->model, payload, len);
    } else if (!strcmp(topic, "pages")) {
        ui_model_set_pages(mx->model, payload, len);
    } else if (!strcmp(topic, "theme")) {
        if (ui_model_set_theme(mx->model, payload, len) < 0) LOGI("ui: theme ignored (malformed)");
        else LOGI("ui: theme %s", mx->model->theme.name);
    } else if (!strcmp(topic, "layout")) {
        int n = ui_model_set_layout(mx->model, payload, len);
        if (n < 0) LOGI("ui: layout ignored (malformed)");
        else if (!len) LOGI("ui: layout cleared, using the entity list");
        else LOGI("ui: layout with %d screens", n);
    }
}

static void usage(void)
{
    fprintf(stderr,
            "nest-ha %s\n"
            "  --backend sim|nest   sensor backend (default nest)\n"
            "  --input DEV[,DEV]    ring/click input devices (nest; default event1,event2)\n"
            "  --backplate DEV      talk to the backplate on DEV, e.g. /dev/ttyO2 (nest;\n"
            "                       refused while Nest's nlclient is running)\n"
            "  --backplate-force    open the backplate even if nlclient is running\n"
            "  --display D          screen: none (default), fb[:/dev/fb0] (Nest), sim (headless)\n"
            "  --units F|C          temperature units on screen (default F)\n"
            "  --ring-step N        raw ring counts per step (nest; default 52, higher = slower)\n"
            "  --ring-reverse 0|1   1 = use the sensor's own direction (default 0: clockwise = forward)\n"
            "  --click S            ring click: classic (default, like the stock Nest), soft, sharp, off\n"
            "  --config PATH        settings file (default /media/data/nest-ha.conf on the Nest,\n"
            "                       ./nest-ha.conf otherwise); --units/--ring-step/--click override it\n"
            "  --setup-port N       Wi-Fi setup page port (default 8081, 0 = off)\n"
            "  --screenshots DIR    render each screen with sample data to DIR/*.png and exit\n"
            "  --boot-window [DEV]  at boot (nest-ha-boot): show a hint for 5 s; exit 0 if the ring\n"
            "                       is clicked 3 times = stock app this boot (default event2)\n"
            "  --boot-check-click [DEV]  exit 0 if the ring is held down right now\n"
            "  --version            print \"nest-ha <version>\" and exit (used by updates)\n"
            "  --host H --port P    MQTT broker (env NEST_HA_HOST/PORT)\n"
            "  --user U --pass P    MQTT credentials (env NEST_HA_USER/PASS)\n"
            "  --node-id ID         HA node id (default nest_ha)\n"
            "  --name NAME          HA device name (default \"Nest\")\n"
            "  --interval S         sensor publish interval (default 30)\n"
            "  -v                   verbose\n", NEST_HA_VERSION);
}

/* ---- UI glue ---- */

static int g_ui;                 /* screen enabled */
static settings g_set;
/* "Nest app" in Settings writes this; nest-ha-boot then boots the stock app (docs/boot.md). */
#define STOCK_FLAG "/media/data/nest-ha/boot-stock"
static const char *g_set_path;
static int g_is_nest;

/* ---- system: info for HA, restart, switch to the stock app, updates (docs/updates.md) ---- */

static mqtt_client *g_mc;        /* while connected */
static char g_info_topic[200];
static int g_info_dirty;
static long g_start_ms;
static char g_upd_note[160];     /* "installed 0.4.0" or why the last update was rolled back */
static int g_upd_restarting;
enum { SYS_NONE, SYS_REBOOT, SYS_STOCK };
static int g_sys_action;         /* asked by HA, carried out in the main loop */

static int stock_next_boot(void)
{
    struct stat st;
    return stat(STOCK_FLAG, &st) == 0;
}

/* nest_ha/<node>/system/info (retained): what HA's update entity, buttons and diagnostic
 * sensors show. */
static int publish_info(void)
{
    char js[768], tgt[64], err[200], note[200];
    struct sysinfo si;
    update_state us = update_get_state();
    long up = sysinfo(&si) == 0 ? (long)si.uptime : 0;
    if (!g_mc) return 0;
    g_info_dirty = 0;
    json_put_str(tgt, sizeof tgt, update_target());
    json_put_str(err, sizeof err, us == UPD_FAILED ? update_error() : "");
    json_put_str(note, sizeof note, g_upd_note);
    snprintf(js, sizeof js,
             "{\"version\":\"%s\",\"next_boot\":\"%s\",\"entities\":\"%s\",\"uptime\":%ld,\"app_uptime\":%ld,"
             "\"update\":{\"state\":\"%s\",\"progress\":%d,\"target\":%s,\"error\":%s,\"result\":%s}}",
             NEST_HA_VERSION, stock_next_boot() ? "stock" : "nest-ha", g_integration == 2 ? "integration" : g_integration == 1 ? "handover" : "app", up,
             (mqtt_now_ms() - g_start_ms) / 1000, update_state_name(us), update_progress(), tgt, err, note);
    return mqtt_publish(g_mc, g_info_topic, js, 1);
}

static void do_reboot(const char *why)
{
    LOGI("system: restart (%s)", why);
    if (g_is_nest) { sync(); if (system("/sbin/reboot") != 0) LOGE("reboot failed"); }
}

/* Boot the stock Nest app from now on (nest-ha-boot sees the flag), then reboot. */
static void do_stock(const char *why)
{
    FILE *f = fopen(STOCK_FLAG, "w");
    LOGI("system: switching back to the Nest app (%s, %s)", why, STOCK_FLAG);
    if (f) { fprintf(f, "switched back %s\n", why); fclose(f); }
    else LOGE("cannot write %s", STOCK_FLAG);
    publish_info();               /* HA shows "Nest app" as the boot mode */
    do_reboot(why);
}

static void on_sys_cmd(const char *payload, size_t len)
{
    char cmd[16], err[96];
    update_req r;
    if (json_get_str(payload, len, "cmd", cmd, sizeof cmd)) { LOGI("system: command without \"cmd\""); return; }
    LOGI("system: command %s from HA", cmd);
    if (!strcmp(cmd, "reboot")) g_sys_action = SYS_REBOOT;
    else if (!strcmp(cmd, "stock")) g_sys_action = SYS_STOCK;
    else if (!strcmp(cmd, "info")) g_info_dirty = 1;
    else if (!strcmp(cmd, "update")) {
        g_info_dirty = 1;
        g_upd_note[0] = 0;
        if (update_parse(payload, len, &r, err, sizeof err)) update_fail(r.version, err);
        else if (!g_is_nest) update_fail(r.version, "updates only work on the Nest");
        else update_begin(&r);
    } else LOGI("system: unknown command %s", cmd);
}

/* Settings changed on screen: apply to the backend and save. */
static void on_settings_changed(const settings *s)
{
    if (g_is_nest) {
        backend_nest_click(s->click);
        backend_nest_ring_counts(s->ring_step);
    }
    if (g_set_path && settings_save(s, g_set_path) != 0) LOGE("settings: cannot save %s", g_set_path);
}
static ui_model g_model;
static long g_last_ui_sensors;

/* Everything that must keep running whether or not MQTT is connected:
 * backplate link, ring/click, proximity, screen. Fills *ev with any input event. */
static void local_tick(backend *be, input_event *ev)
{
    long now = mqtt_now_ms();
    be->next_event(be, ev);
    system_tick();
    if (!g_ui) return;
    if (ev->type != EV_NONE) ui_on_input(ev);
    if (be->user_near && be->user_near(be)) ui_on_presence();
    if (now - g_last_ui_sensors >= 2000) {
        sensor_state s;
        if (be->poll_sensors(be, &s) == 0) ui_set_sensors(&s);
        g_last_ui_sensors = now;
    }
    ui_service();
    websetup_service();
    switch (ui_take_action()) {
    case UI_ACT_REBOOT: do_reboot("from Settings"); break;
    case UI_ACT_STOCK: do_stock("in Settings"); break;
    default: break;
    }
}

/* Work that runs whether or not MQTT is connected: updates and HA's system commands. */
static void system_tick(void)
{
    if (update_service()) g_info_dirty = 1;
    if (update_get_state() == UPD_RESTART && !g_upd_restarting) {
        g_upd_restarting = 1;
        publish_info();
        /* Exit; monit starts the staged build (nest-ha-boot start), and only monit does:
         * a restart through nest-ha-boot raced with monit and ran two copies. */
        LOGI("update: exiting so monit starts the new build");
        g_stop = 1;
    }
    if (g_sys_action == SYS_REBOOT) { g_sys_action = SYS_NONE; do_reboot("asked by Home Assistant"); }
    else if (g_sys_action == SYS_STOCK) { g_sys_action = SYS_NONE; do_stock("from Home Assistant"); }
    if (g_info_dirty && g_mc) publish_info();
}

/* Ring held down? The click is the twl4030 power button (KEY_POWER on event2). Used by
 * nest-ha-boot at boot: holding the ring while the Nest starts boots the stock app. */
static int click_held(const char *dev)
{
    unsigned char keys[KEY_MAX / 8 + 1];
    int fd = open(dev, O_RDONLY), held;
    if (fd < 0) return 0;
    memset(keys, 0, sizeof keys);
    held = ioctl(fd, EVIOCGKEY(sizeof keys), keys) >= 0 && ((keys[KEY_POWER / 8] >> (KEY_POWER % 8)) & 1);
    close(fd);
    return held;
}

/* --boot-window: run by nest-ha-boot at boot, before either app starts. Shows a hint and
 * counts ring clicks for a few seconds; enough clicks pick the stock Nest app for this
 * boot (exit 0). Exit 1 = boot nest-ha. Clicks, not a hold: holding the click (the PMIC
 * power button) for several seconds powers the Nest off. */
typedef struct { lv_obj_t *dot[BOOTWIN_CLICKS], *msg; int clicks, beep_fd; } bootwin_screen;

static void bw_beep(int fd)
{
    struct input_event e;
    if (fd < 0) return;
    memset(&e, 0, sizeof e);
    e.type = EV_SND; e.code = SND_TONE; e.value = 2000;
    if (write(fd, &e, sizeof e) < 0) return;
    usleep(5500);
    e.value = 0;
    if (write(fd, &e, sizeof e) < 0) return;
}

static void bw_draw(int clicks, long left_ms, void *ctx)
{
    bootwin_screen *w = (bootwin_screen *)ctx;
    int i;
    char buf[64];
    if (!w->msg) return;
    if (clicks != w->clicks && clicks > 0) bw_beep(w->beep_fd);
    w->clicks = clicks;
    for (i = 0; i < BOOTWIN_CLICKS; i++)
        lv_obj_set_style_bg_color(w->dot[i], i < clicks ? lv_color_hex(0xff8c00) : lv_color_hex(0x3a3a3a), 0);
    snprintf(buf, sizeof buf, "%ld", (left_ms + 999) / 1000);
    lv_label_set_text(w->msg, buf);
    lv_refr_now(NULL);
}

static lv_obj_t *bw_label(const lv_font_t *f, uint32_t col, int y, const char *txt)
{
    lv_obj_t *l = lv_label_create(lv_scr_act());
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(l, txt);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    return l;
}

static int boot_window(const char *dev)
{
    bootwin_screen w;
    int fd = open(dev, O_RDONLY | O_NONBLOCK), held, stock, i;
    if (fd < 0) { fprintf(stderr, "boot window: %s: %s\n", dev, strerror(errno)); return 1; }
    memset(&w, 0, sizeof w);
    held = click_held(dev);
    lv_init();
    if (disp_open("fb") == 0) {
        lv_obj_set_style_bg_color(lv_scr_act(), lv_color_hex(0x000000), 0);
        bw_label(&lv_font_montserrat_20, 0xffffff, -62, "Click the ring 3 times");
        bw_label(&lv_font_montserrat_20, 0xffffff, -36, "for the Nest app");
        for (i = 0; i < BOOTWIN_CLICKS; i++) {
            w.dot[i] = lv_obj_create(lv_scr_act());
            lv_obj_remove_style_all(w.dot[i]);
            lv_obj_set_size(w.dot[i], 22, 22);
            lv_obj_set_style_radius(w.dot[i], LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_opa(w.dot[i], LV_OPA_COVER, 0);
            lv_obj_align(w.dot[i], LV_ALIGN_CENTER, (i - 1) * 40, 10);
        }
        w.msg = bw_label(&lv_font_montserrat_28, 0x9a9a9a, 62, "");
        disp_backlight(100);
    }
    w.beep_fd = open("/dev/input/event0", O_WRONLY | O_NONBLOCK);
    stock = bootwin_run(fd, BOOTWIN_MS, BOOTWIN_CLICKS, held, bw_draw, &w);
    if (w.msg) {   /* say what happens next; the chosen app draws over it */
        lv_obj_clean(lv_scr_act());
        bw_label(&lv_font_montserrat_20, 0xffffff, 0, stock ? "Starting the Nest app..." : "Starting Nest HA...");
        lv_refr_now(NULL);
        disp_close();
    }
    if (w.beep_fd >= 0) close(w.beep_fd);
    close(fd);
    printf("%s\n", stock ? "stock" : "nest-ha");
    return stock ? 0 : 1;
}

/* One nest-ha at a time on the Nest: two copies fight over MQTT (same client id) and the
 * backplate UART. The kernel drops the lock when the process exits, however it exits. */
#define INSTANCE_LOCK "/var/run/nest-ha.lock"

static int single_instance(const char *path)
{
    int fd = open(path, O_CREAT | O_RDWR, 0644);
    if (fd < 0) { LOGE("cannot open %s: %s (not checking for another copy)", path, strerror(errno)); return 0; }
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        LOGE("another nest-ha is already running (%s is locked): exiting", path);
        close(fd);
        return -1;
    }
    return 0;   /* fd stays open: the lock lasts as long as this process */
}

/* The app's own MQTT discovery, or none while the integration owns the entities. */
static int sync_discovery(mqtt_client *c, ha_ctx *h)
{
    return g_integration == 2 ? ha_clear_discovery(c, h) : ha_publish_discovery(c, h);
}

/* Wait ms milliseconds while keeping the device responsive (used while offline). */
static void local_wait(backend *be, long ms)
{
    long end = mqtt_now_ms() + ms;
    while (!g_stop && mqtt_now_ms() < end) {
        input_event ev;
        local_tick(be, &ev);
        usleep(10000);
    }
}

/* Sample data for --screenshots. */
static const char DEMO_ENTITIES[] =
    "[{\"id\":\"light.living_room\",\"name\":\"Living room\"},"
    "{\"id\":\"light.kitchen\",\"name\":\"Kitchen\"},"
    "{\"id\":\"media_player.sonos\",\"name\":\"Sonos\"},"
    "{\"id\":\"switch.fan\",\"name\":\"Fan\"},"
    "{\"id\":\"scene.movie_night\",\"name\":\"Movie night\"}]";

static int shot(const char *dir, const char *name)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s.png", dir, name);
    if (ui_screenshot(path) != 0) { LOGE("screenshot %s failed", path); return 1; }
    return 0;
}

static int screenshots(const char *dir)
{
    static const struct { const char *id, *st; } states[] = {
        { "light.living_room", "{\"state\":\"on\",\"level\":70}" },
        { "light.kitchen", "{\"state\":\"off\",\"level\":0}" },
        { "media_player.sonos", "{\"state\":\"playing\",\"level\":35}" },
        { "switch.fan", "{\"state\":\"on\"}" },
    };
    sensor_state s;
    size_t i;
    int rc = 0;

    s.temperature_c = 22.76; s.humidity_pct = 43.4; s.light = NAN; s.occupancy = 1; s.backplate = -1;
    ui_set_sensors(&s);
    ui_set_model(&g_model);
    ui_service();
    rc |= shot(dir, "01-home-no-entities");

    ui_model_set_config(&g_model, DEMO_ENTITIES, strlen(DEMO_ENTITIES));
    for (i = 0; i < sizeof states / sizeof states[0]; i++)
        ui_model_set_state(&g_model, states[i].id, states[i].st, strlen(states[i].st));
    ui_service();
    rc |= shot(dir, "02-home");
    ui_force(UI_BROWSE, 0); rc |= shot(dir, "03-light-on");
    ui_force(UI_BROWSE, 1); rc |= shot(dir, "04-light-off");
    ui_force(UI_ADJUST, 0); rc |= shot(dir, "05-light-adjust");
    ui_force(UI_BROWSE, 2); rc |= shot(dir, "06-media");
    ui_force(UI_ADJUST, 2); rc |= shot(dir, "07-media-volume");
    ui_force(UI_BROWSE, 3); rc |= shot(dir, "08-switch");
    ui_force(UI_BROWSE, 4); rc |= shot(dir, "09-scene");

    /* Weather backdrops on the home screen. */
    static const struct { const char *name, *json; } wx[] = {
            { "10-weather-sunny", "{\"condition\":\"sunny\",\"temperature\":58,\"unit\":\"F\",\"high\":63,\"low\":44,\"night\":false}" },
            { "11-weather-partly", "{\"condition\":\"partlycloudy\",\"temperature\":51,\"unit\":\"F\",\"high\":55,\"low\":40,\"night\":false}" },
            { "12-weather-cloudy", "{\"condition\":\"cloudy\",\"temperature\":43,\"unit\":\"F\",\"high\":47,\"low\":36,\"night\":false}" },
            { "13-weather-rain", "{\"condition\":\"rainy\",\"temperature\":41,\"unit\":\"F\",\"high\":45,\"low\":38,\"night\":false}" },
            { "14-weather-snow", "{\"condition\":\"snowy\",\"temperature\":28,\"unit\":\"F\",\"high\":31,\"low\":19,\"night\":false}" },
            { "15-weather-storm", "{\"condition\":\"lightning-rainy\",\"temperature\":66,\"unit\":\"F\",\"high\":74,\"low\":60,\"night\":false}" },
            { "16-weather-fog", "{\"condition\":\"fog\",\"temperature\":39,\"unit\":\"F\",\"night\":false}" },
            { "17-weather-clear-night", "{\"condition\":\"clear-night\",\"temperature\":34,\"unit\":\"F\",\"high\":48,\"low\":30,\"night\":true}" },
            { "18-weather-cloudy-night", "{\"condition\":\"partlycloudy\",\"temperature\":36,\"unit\":\"F\",\"high\":48,\"low\":30,\"night\":true}" },
            { "19-weather-celsius", "{\"condition\":\"rainy\",\"temperature\":5,\"unit\":\"C\",\"high\":7,\"low\":3,\"night\":false}" },
    };
    {
        for (i = 0; i < sizeof wx / sizeof wx[0]; i++) {
            ui_model_set_weather(&g_model, wx[i].json, strlen(wx[i].json));
            ui_force(UI_HOME, 0);
            ui_service();
            rc |= shot(dir, wx[i].name);
        }
    }

    /* Forecast, calendar and glance screens (they come before the devices on the ring). */
    {
        static const char fc[] =
            "{\"unit\":\"F\",\"days\":["
            "{\"day\":\"Tue\",\"cond\":\"cloudy\",\"hi\":47,\"lo\":36,\"rain\":10},"
            "{\"day\":\"Wed\",\"cond\":\"rainy\",\"hi\":45,\"lo\":38,\"rain\":80},"
            "{\"day\":\"Thu\",\"cond\":\"partlycloudy\",\"hi\":50,\"lo\":35,\"rain\":20},"
            "{\"day\":\"Fri\",\"cond\":\"snowy\",\"hi\":33,\"lo\":24,\"rain\":60},"
            "{\"day\":\"Sat\",\"cond\":\"sunny\",\"hi\":41,\"lo\":27,\"rain\":0}],"
            "\"hours\":["
            "{\"time\":\"4 PM\",\"cond\":\"cloudy\",\"temp\":44},"
            "{\"time\":\"5 PM\",\"cond\":\"cloudy\",\"temp\":43},"
            "{\"time\":\"6 PM\",\"cond\":\"rainy\",\"temp\":41},"
            "{\"time\":\"7 PM\",\"cond\":\"rainy\",\"temp\":40}]}";
        static const char fc_days_only[] =
            "{\"unit\":\"F\",\"days\":["
            "{\"day\":\"Tue\",\"cond\":\"lightning-rainy\",\"hi\":66,\"lo\":58,\"rain\":90},"
            "{\"day\":\"Wed\",\"cond\":\"partlycloudy\",\"hi\":70,\"lo\":55,\"rain\":10},"
            "{\"day\":\"Thu\",\"cond\":\"sunny\",\"hi\":74,\"lo\":57,\"rain\":0},"
            "{\"day\":\"Fri\",\"cond\":\"fog\",\"hi\":63,\"lo\":52},"
            "{\"day\":\"Sat\",\"cond\":\"windy\",\"hi\":61,\"lo\":49,\"rain\":30}]}";
        static const char pages[] =
            "[{\"id\":\"calendar\",\"title\":\"Calendar\",\"items\":["
            "{\"label\":\"Dentist\",\"value\":\"Today 3:30 PM\"},"
            "{\"label\":\"Soccer practice\",\"value\":\"Tomorrow 5:00 PM\"},"
            "{\"label\":\"Mom's birthday\",\"value\":\"Thu, all day\"},"
            "{\"label\":\"School concert in the main gym\",\"value\":\"Fri 6:30 PM\"}]},"
            "{\"id\":\"glance\",\"title\":\"Glance\",\"items\":["
            "{\"label\":\"Trash pickup\",\"value\":\"Tomorrow\"},"
            "{\"label\":\"Packages\",\"value\":\"2 arriving today\"},"
            "{\"label\":\"Energy today\",\"value\":\"14.2 kWh\"},"
            "{\"label\":\"Front door\",\"value\":\"Locked\"}]}]";
        ui_model_set_weather(&g_model, wx[2].json, strlen(wx[2].json));
        ui_model_set_forecast(&g_model, fc, strlen(fc));
        ui_model_set_pages(&g_model, pages, strlen(pages));
        ui_service();
        ui_force(UI_BROWSE, 0); rc |= shot(dir, "20-forecast");
        ui_force(UI_BROWSE, 1); rc |= shot(dir, "21-calendar");
        ui_force(UI_BROWSE, 2); rc |= shot(dir, "22-glance");
        ui_force(UI_BROWSE, 3); rc |= shot(dir, "23-first-device-after-pages");
        ui_model_set_forecast(&g_model, fc_days_only, strlen(fc_days_only));
        ui_service();
        ui_force(UI_BROWSE, 0); rc |= shot(dir, "24-forecast-days-only");
    }
    {
        static settings demo_set;
        int last;
        settings_defaults(&demo_set);
        net_init("sim");
        websetup_open(18081);
        ui_set_settings(&demo_set, NULL);
        last = 3 + g_model.n;                     /* forecast, calendar, glance, devices, settings */
        ui_force(UI_BROWSE, last); rc |= shot(dir, "25-settings-cover");
        ui_force(UI_SETTINGS, last); ui_force_setting_row(0); rc |= shot(dir, "26-settings-list");
        ui_force_setting_row(3); rc |= shot(dir, "27-settings-list-units");
        ui_force(UI_SET_EDIT, last); ui_force_setting_row(1); rc |= shot(dir, "28-settings-brightness");
        ui_force(UI_WIFI, last); rc |= shot(dir, "29-settings-wifi");
        ui_force(UI_ABOUT, last); rc |= shot(dir, "30-settings-about");
        {   /* first click on Restart: the confirmation */
            input_event ev;
            ui_force(UI_SETTINGS, last); ui_force_setting_row(10);
            ev.type = EV_CLICK; ev.value = 0;
            ui_on_input(&ev);
            rc |= shot(dir, "33-settings-restart");
            ui_force(UI_SETTINGS, last); ui_force_setting_row(9);
            ui_on_input(&ev);                     /* "Nest app": the same confirmation */
            rc |= shot(dir, "36-settings-nest-app");
            ui_take_action();
        }
        websetup_close();
    }
    {
        /* Rooms: lights sharing a room become one stop (after forecast, calendar, glance). */
        static const char rooms[] =
            "[{\"id\":\"light.kitchen_lights\",\"name\":\"Ceiling\",\"room\":\"Kitchen\"},"
            "{\"id\":\"light.kitchen_table\",\"name\":\"Table Chandelier\",\"room\":\"Kitchen\"},"
            "{\"id\":\"light.kitchen_island\",\"name\":\"Island Pendants\",\"room\":\"Kitchen\"},"
            "{\"id\":\"switch.fan\",\"name\":\"Fan\"}]";
        static const char on70[] = "{\"state\":\"on\",\"level\":70}";
        static const char on40[] = "{\"state\":\"on\",\"level\":40}";
        static const char off[] = "{\"state\":\"off\",\"level\":0}";
        ui_model_set_config(&g_model, rooms, strlen(rooms));
        ui_model_set_state(&g_model, "light.kitchen_lights", on70, strlen(on70));
        ui_model_set_state(&g_model, "light.kitchen_table", on40, strlen(on40));
        ui_model_set_state(&g_model, "light.kitchen_island", off, strlen(off));
        ui_service();
        ui_force(UI_BROWSE, 3); rc |= shot(dir, "31-room");
        ui_force(UI_ROOM, 3);   rc |= shot(dir, "32-room-list");
        {   /* a room name too long for the ring scrolls inside it */
            static const char longroom[] =
                "[{\"id\":\"light.b1\",\"name\":\"Main Lights\",\"room\":\"Basement Sitting Area\"},"
                "{\"id\":\"switch.fan\",\"name\":\"Fan\"}]";
            ui_model_set_config(&g_model, longroom, strlen(longroom));
            ui_service();
            ui_force(UI_BROWSE, 3); rc |= shot(dir, "34-room-long-name");
            ui_force(UI_ROOM, 3);   rc |= shot(dir, "35-room-long-list");
            ui_model_set_config(&g_model, rooms, strlen(rooms));
            ui_service();
        }

        /* Themes (ui/theme): the same presets the HA integration offers. */
        {
            static const char *const themes[][2] = {
                { "midnight", "{\"name\":\"Midnight\",\"bg\":\"#060d1f\",\"surface\":\"#1c2a47\",\"text\":\"#e6edfb\","
                              "\"dim\":\"#8595b5\",\"faint\":\"#18233a\",\"accent\":\"#5aa9ff\"}" },
                { "warm",     "{\"name\":\"Warm\",\"bg\":\"#140d08\",\"surface\":\"#3b2a1e\",\"text\":\"#f7ecdf\","
                              "\"dim\":\"#a89078\",\"faint\":\"#2e2219\",\"accent\":\"#ff8c42\"}" },
                { "light",    "{\"name\":\"Light\",\"bg\":\"#f4f3ef\",\"surface\":\"#dcdfe5\",\"text\":\"#1b1b1b\","
                              "\"dim\":\"#5f5f5f\",\"faint\":\"#d4d4d0\",\"accent\":\"#d97a00\",\"light\":true}" },
                { "contrast", "{\"name\":\"High contrast\",\"bg\":\"#000000\",\"surface\":\"#3a3a3a\",\"text\":\"#ffffff\","
                              "\"dim\":\"#d6d6d6\",\"faint\":\"#4a4a4a\",\"accent\":\"#ffd000\"}" },
            };
            size_t t;
            char name[48];
            for (t = 0; t < sizeof themes / sizeof themes[0]; t++) {
                ui_model_set_theme(&g_model, themes[t][1], strlen(themes[t][1]));
                ui_force(UI_HOME, 0); ui_service();
                snprintf(name, sizeof name, "40-theme-%s-home", themes[t][0]);   rc |= shot(dir, name);
                ui_force(UI_BROWSE, 3);
                snprintf(name, sizeof name, "41-theme-%s-room", themes[t][0]);   rc |= shot(dir, name);
                ui_force(UI_ROOM, 3);
                snprintf(name, sizeof name, "42-theme-%s-list", themes[t][0]);   rc |= shot(dir, name);
            }
            ui_model_set_theme(&g_model, "", 0);
            ui_force(UI_HOME, 0); ui_service();
        }
    }
    {
        /* Thermostats (climate entities), after forecast, calendar and glance. */
        static const char cl[] =
            "[{\"id\":\"climate.hallway\",\"name\":\"Hallway\"},{\"id\":\"climate.upstairs\",\"name\":\"Upstairs\"},"
            "{\"id\":\"climate.heat_pump\",\"name\":\"Heat pump\"}]";
        static const char heating[] = "{\"state\":\"heat\",\"climate\":{\"cur\":68,\"target\":71,\"min\":50,\"max\":90,"
            "\"unit\":\"F\",\"action\":\"heating\",\"modes\":[\"off\",\"heat\",\"cool\",\"heat_cool\"],"
            "\"preset\":\"none\",\"presets\":[\"none\",\"eco\"],\"fan\":\"off\",\"fans\":[\"on\",\"off\"]}}";
        static const char range[] = "{\"state\":\"heat_cool\",\"climate\":{\"cur\":74,\"low\":68,\"high\":75,"
            "\"min\":50,\"max\":90,\"unit\":\"F\",\"action\":\"cooling\",\"modes\":[\"off\",\"heat\",\"cool\",\"heat_cool\"],"
            "\"preset\":\"eco\",\"presets\":[\"none\",\"eco\"]}}";
        static const char pump[] = "{\"state\":\"fan_only\",\"climate\":{\"cur\":23.5,\"min\":16,\"max\":30,\"step\":0.5,"
            "\"unit\":\"C\",\"action\":\"fan\",\"modes\":[\"off\",\"auto\",\"cool\",\"dry\",\"fan_only\"],"
            "\"fan\":\"low\",\"fans\":[\"auto\",\"low\",\"high\"]}}";
        ui_model_set_config(&g_model, cl, strlen(cl));
        ui_model_set_state(&g_model, "climate.hallway", heating, strlen(heating));
        ui_model_set_state(&g_model, "climate.upstairs", range, strlen(range));
        ui_model_set_state(&g_model, "climate.heat_pump", pump, strlen(pump));
        ui_service();
        ui_force(UI_BROWSE, 3);    rc |= shot(dir, "50-thermostat-heating");
        ui_force(UI_ADJUST, 3);    rc |= shot(dir, "51-thermostat-dial");
        {   /* turned but not confirmed: the pending setpoint in the accent colour */
            input_event ev;
            ev.type = EV_ROTATE; ev.value = 1;
            ui_on_input(&ev); ui_on_input(&ev);
            rc |= shot(dir, "56-thermostat-pending");
            ev.type = EV_LONG_PRESS; ev.value = 0;
            ui_on_input(&ev);                      /* drop it (mode list), nothing is sent */
            while (ui_pop_cmd(NULL, 0) > 0) { }
        }
        ui_force(UI_BROWSE, 4);    rc |= shot(dir, "52-thermostat-range");
        ui_force(UI_ADJUST, 4);    rc |= shot(dir, "53-thermostat-range-dial");
        ui_force(UI_BROWSE, 5);    rc |= shot(dir, "54-thermostat-heat-pump-fan");
        ui_force(UI_CL_MODES, 3);  rc |= shot(dir, "55-thermostat-modes");
        ui_force(UI_HOME, 0);
    }
    LOGI("screenshots written to %s (%s)", dir, rc ? "with errors" : "ok");
    return rc;
}

int main(int argc, char **argv)
{
    const char *backend_name = "nest", *input = NULL, *backplate = NULL;
    const char *display = "none", *shots = NULL;
    int bp_force = 0, fahrenheit = 1, setup_port = 8081;
    int opt_units = -1, opt_ring = -1, opt_click = -1;
    const char *host = env_or("NEST_HA_HOST", "homeassistant.local");
    int port = atoi(env_or("NEST_HA_PORT", "1883"));
    const char *user = env_or("NEST_HA_USER", NULL);
    const char *pass = env_or("NEST_HA_PASS", NULL);
    const char *node_id = "nest_ha", *name = "Nest";
    int interval = 30, i;
    backend *be;
    ha_ctx ha;
    mqtt_client mc;
    mqtt_opts mo;
    msg_ctx mx;
    char ui_prefix[192], ui_sub[200], cmd_topic[200], sys_topic[200], integ_topic[200];
    struct sigaction sa;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "-v")) { g_verbose = 1; continue; }
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { usage(); return 0; }
        if (!strcmp(a, "--version")) { printf("nest-ha %s\n", NEST_HA_VERSION); return 0; }
        if (!strcmp(a, "--backplate-force")) { bp_force = 1; continue; }
        if (!strcmp(a, "--boot-window")) return boot_window(v ? v : "/dev/input/event2");
        if (!strcmp(a, "--boot-check-click")) {             /* exit 0 if the ring is held */
            int held = click_held(v ? v : "/dev/input/event2");
            printf("%s\n", held ? "held" : "not held");
            return held ? 0 : 1;
        }
        if (!v) { usage(); return 2; }
        if (!strcmp(a, "--backend")) backend_name = v;
        else if (!strcmp(a, "--input")) input = v;
        else if (!strcmp(a, "--backplate")) backplate = v;
        else if (!strcmp(a, "--host")) host = v;
        else if (!strcmp(a, "--port")) port = atoi(v);
        else if (!strcmp(a, "--user")) user = v;
        else if (!strcmp(a, "--pass")) pass = v;
        else if (!strcmp(a, "--node-id")) node_id = v;
        else if (!strcmp(a, "--name")) name = v;
        else if (!strcmp(a, "--interval")) interval = atoi(v);
        else if (!strcmp(a, "--display")) display = v;
        else if (!strcmp(a, "--units")) opt_units = (v[0] == 'F' || v[0] == 'f');
        else if (!strcmp(a, "--ring-step")) opt_ring = atoi(v);
        else if (!strcmp(a, "--click")) opt_click = !strcmp(v, "off") ? 0 : !strcmp(v, "soft") ? 2 : !strcmp(v, "sharp") ? 3 : 1;
        else if (!strcmp(a, "--ring-reverse")) backend_nest_ring_reverse(atoi(v));
        else if (!strcmp(a, "--config")) g_set_path = v;
        else if (!strcmp(a, "--setup-port")) setup_port = atoi(v);
        else if (!strcmp(a, "--screenshots")) shots = v;
        else { usage(); return 2; }
        i++;
    }
    if (interval < 1) interval = 1;
    ui_model_init(&g_model);

    /* Settings: defaults, then the file, then explicit command-line options. */
    g_is_nest = !strcmp(backend_name, "nest");
    if (!g_set_path) g_set_path = g_is_nest ? "/media/data/nest-ha.conf" : "nest-ha.conf";
    settings_defaults(&g_set);
    if (!shots && settings_load(&g_set, g_set_path) == 0) LOGI("settings: loaded %s", g_set_path);
    if (opt_units >= 0) g_set.fahrenheit = opt_units;
    if (opt_ring > 0) g_set.ring_step = opt_ring;
    if (opt_click >= 0) g_set.click = opt_click;
    settings_clamp(&g_set);
    fahrenheit = g_set.fahrenheit;
    backend_nest_click(g_set.click);
    backend_nest_ring_counts(g_set.ring_step);
    net_init(g_is_nest ? "nest" : "sim");

    if (shots) {
        if (ui_open(strcmp(display, "none") ? display : "sim", fahrenheit) != 0) return 1;
        return screenshots(shots);
    }

    be = backend_get(backend_name);
    if (!be) { LOGE("unknown backend %s", backend_name); return 2; }
    if (g_is_nest && single_instance(INSTANCE_LOCK) != 0) return 1;
    if (be == &backend_nest) backend_nest_config(backplate, bp_force);
    if (be->open(be, input) != 0) return 1;
    if (strcmp(display, "none")) {
        if (ui_open(display, fahrenheit) != 0) LOGE("display %s failed; continuing without it", display);
        else {
            g_ui = 1;
            ui_set_model(&g_model);
            ui_set_settings(&g_set, on_settings_changed);
            if (setup_port > 0) websetup_open(setup_port);
        }
    }

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    ha_init(&ha, node_id, name, "homeassistant");
    snprintf(ui_prefix, sizeof ui_prefix, "%s/ui/", ha.base);
    snprintf(ui_sub, sizeof ui_sub, "%s/ui/#", ha.base);
    snprintf(cmd_topic, sizeof cmd_topic, "%s/ui/cmd", ha.base);
    snprintf(sys_topic, sizeof sys_topic, "%s/system/cmd", ha.base);
    snprintf(integ_topic, sizeof integ_topic, "%s/system/integration", ha.base);
    snprintf(g_info_topic, sizeof g_info_topic, "%s/system/info", ha.base);
    memset(&mx, 0, sizeof mx);
    mx.model = &g_model;
    mx.ui_prefix = ui_prefix;
    mx.sys_cmd = sys_topic;
    mx.integ = integ_topic;
    mx.mc = &mc;
    g_start_ms = mqtt_now_ms();
    update_init(NULL, NULL, host);
    if (g_is_nest && update_take_result(g_upd_note, sizeof g_upd_note)) {
        LOGI("update: %s", g_upd_note);
        update_fail(NULL, g_upd_note);
    }

    memset(&mo, 0, sizeof mo);
    mo.host = host;
    mo.port = port;
    mo.client_id = node_id;
    mo.username = user;
    mo.password = pass;
    mo.will_topic = ha.avail_topic;
    mo.will_msg = "offline";
    mo.will_retain = 1;
    mo.keepalive_s = 30;

    while (!g_stop) {
        long last_pub = 0;
        memset(&mc, 0, sizeof mc);
        mc.fd = -1;
        mc.on_msg = on_msg;
        mc.cb_ctx = &mx;
        if (mqtt_connect(&mc, &mo) != 0) {
            local_wait(be, 5000);
            continue;
        }
        mqtt_subscribe(&mc, "homeassistant/status"); /* re-announce when HA restarts */
        mqtt_subscribe(&mc, ui_sub);                 /* entities + states for the screen */
        mqtt_subscribe(&mc, sys_topic);              /* restart / Nest app / update from HA */
        mqtt_subscribe(&mc, integ_topic);            /* is the Nest HA Hub integration there? */
        /* Retained messages, the integration's flag among them, come right after the
         * subscriptions: wait for them briefly so the app doesn't announce entities the
         * integration owns. */
        {
            long until = mqtt_now_ms() + 1500;
            int lost = 0;
            while (!g_stop && !lost && mqtt_now_ms() < until) {
                input_event ev;
                local_tick(be, &ev);
                lost = mqtt_loop(&mc, 20) != 0;
            }
            g_integ_changed = 0;
            if (lost || sync_discovery(&mc, &ha) != 0 || ha_publish_online(&mc, &ha) != 0) {
                mqtt_disconnect(&mc);
                local_wait(be, 5000);
                continue;
            }
        }
        g_mc = &mc;
        /* Connected: if this is a fresh update, it works; nest-ha-boot won't roll it back. */
        if (g_is_nest && update_confirm(g_upd_note, sizeof g_upd_note)) { /* reported below */ }
        if (publish_info() != 0) { g_mc = NULL; mqtt_disconnect(&mc); local_wait(be, 5000); continue; }

        while (!g_stop) {
            input_event ev;
            char cmd[256];
            long now = mqtt_now_ms();
            if (g_integ_changed) {
                g_integ_changed = 0;
                LOGI("ha: Nest HA Hub integration: %s", g_integration == 2 ? "owns the entities" :
                     g_integration == 1 ? "taking over the entities" : "not there");
                if (sync_discovery(&mc, &ha) != 0) break;
                g_info_dirty = 1;
                last_pub = 0;
            }
            if (mx.rediscover) {
                mx.rediscover = 0;
                if (sync_discovery(&mc, &ha) != 0 || ha_publish_online(&mc, &ha) != 0) break;
                g_info_dirty = 1;
                last_pub = 0; /* push fresh state too */
            }
            if (now - last_pub >= interval * 1000L) {
                sensor_state s;
                if (be->poll_sensors(be, &s) == 0 && ha_publish_state(&mc, &ha, &s) != 0) break;
                last_pub = now;
            }
            local_tick(be, &ev);
            if (ev.type != EV_NONE && ha_publish_event(&mc, &ha, &ev) != 0) break;
            while (g_ui && ui_pop_cmd(cmd, sizeof cmd) > 0) {
                LOGD("ui cmd %s", cmd);
                if (mqtt_publish(&mc, cmd_topic, cmd, 0) != 0) break;
            }
            if (mqtt_loop(&mc, g_ui ? 10 : 50) != 0) break;
        }
        g_mc = NULL;
        if (!g_stop) {
            LOGE("connection lost, reconnecting");
            mqtt_disconnect(&mc);
            local_wait(be, 2000);
        }
    }

    mqtt_publish(&mc, ha.avail_topic, "offline", 1);
    mqtt_disconnect(&mc);
    websetup_close();
    if (g_ui) ui_close();
    be->close(be);
    return 0;
}
