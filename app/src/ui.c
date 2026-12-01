/* On-screen UI; see ui.h. */
#define _GNU_SOURCE
#include "ui.h"
#include "disp.h"
#include "log.h"
#include "ui_tick.h"
#include "ui_weather.h"
#include "lvgl/lvgl.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#define IDLE_HOME_MS    30000L   /* back to HOME */
#define IDLE_DIM_MS     30000L   /* dim backlight */
#define IDLE_OFF_MS     120000L  /* backlight off */
#define ADJUST_IDLE_MS  6000L    /* ADJUST -> BROWSE */
#define LEVEL_SEND_MS   250L     /* throttle set_level commands while turning */
#define BL_ACTIVE       100
#define BL_DIM          20
#define LEVEL_STEP      5
#define CMDQ            8

static struct {
    int open, fahrenheit;
    ui_mode mode;
    int sel;
    const ui_model *model;
    unsigned model_ver;
    sensor_state sensors;
    int sensors_ver, drawn_sensors_ver;
    long last_input_ms;
    /* adjust */
    int adj_level, adj_dirty;
    long adj_last_send_ms;
    char cmdq[CMDQ][192];
    int cq_head, cq_n;
    char last_clock[8];
    /* widgets */
    lv_obj_t *home, *clock, *temp, *temp_unit, *hum, *hint, *temp_arc, *wx_layer, *outside, *hilo;
    char wx_drawn[32];        /* condition + night the backdrop was drawn for */
    lv_obj_t *ent, *e_arc, *e_icon, *e_name, *e_state, *e_level, *e_pos, *e_hint;
} U;

uint32_t ui_tick_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000UL + ts.tv_nsec / 1000000UL);
}

static long now_ms(void) { return (long)ui_tick_ms(); }

/* ---- colours / helpers ---- */
#define C_BG      lv_color_hex(0x000000)
#define C_TEXT    lv_color_hex(0xf2f2f2)
#define C_DIM     lv_color_hex(0x8a8a8a)
#define C_FAINT   lv_color_hex(0x2a2a2a)
#define C_LIGHT   lv_color_hex(0xffb030)
#define C_MEDIA   lv_color_hex(0x40a0ff)
#define C_SWITCH  lv_color_hex(0x50d070)
#define C_TEMP    lv_color_hex(0xff7a30)

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t col, lv_coord_t y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, col, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    lv_label_set_text(l, "");
    return l;
}

static lv_obj_t *ring_arc(lv_obj_t *parent, lv_coord_t size, lv_coord_t width)
{
    lv_obj_t *a = lv_arc_create(parent);
    lv_obj_set_size(a, size, size);
    lv_obj_center(a);
    lv_arc_set_bg_angles(a, 135, 45);   /* 270 degree gauge, open at the bottom */
    lv_arc_set_range(a, 0, 100);
    lv_arc_set_value(a, 0);
    lv_obj_remove_style(a, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, C_FAINT, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, 1, LV_PART_INDICATOR);
    return a;
}

static lv_obj_t *page(void)
{
    lv_obj_t *p = lv_obj_create(lv_scr_act());
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, DISP_W, DISP_H);
    lv_obj_center(p);
    lv_obj_clear_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    return p;
}

static void build(void)
{
    lv_obj_t *scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, C_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    /* HOME */
    U.home = page();
    U.wx_layer = lv_obj_create(U.home);           /* weather backdrop, behind everything */
    lv_obj_remove_style_all(U.wx_layer);
    lv_obj_set_size(U.wx_layer, DISP_W, DISP_H);
    lv_obj_set_pos(U.wx_layer, 0, 0);
    lv_obj_clear_flag(U.wx_layer, LV_OBJ_FLAG_SCROLLABLE);
    U.temp_arc = ring_arc(U.home, 296, 6);
    lv_obj_set_style_arc_color(U.temp_arc, C_TEMP, LV_PART_INDICATOR);
    /* Positions are set in layout_home(): with weather the art takes the top and the
     * clock moves to the bottom. */
    U.clock = label(U.home, &lv_font_montserrat_28, C_DIM, 0);
    U.temp = label(U.home, &lv_font_montserrat_48, C_TEXT, 0);
    U.temp_unit = label(U.home, &lv_font_montserrat_20, C_DIM, 0);
    U.hum = label(U.home, &lv_font_montserrat_20, C_DIM, 0);
    U.outside = label(U.home, &lv_font_montserrat_20, C_DIM, 0);
    U.hilo = label(U.home, &lv_font_montserrat_14, C_DIM, 0);
    U.hint = label(U.home, &lv_font_montserrat_14, C_DIM, 0);

    /* ENTITY */
    U.ent = page();
    U.e_arc = ring_arc(U.ent, 296, 14);
    U.e_icon = label(U.ent, &lv_font_montserrat_28, C_DIM, -70);
    U.e_name = label(U.ent, &lv_font_montserrat_28, C_TEXT, -22);
    lv_label_set_long_mode(U.e_name, LV_LABEL_LONG_DOT);
    lv_obj_set_width(U.e_name, 220);
    U.e_state = label(U.ent, &lv_font_montserrat_20, C_DIM, 18);
    U.e_level = label(U.ent, &lv_font_montserrat_48, C_TEXT, 22);
    U.e_hint = label(U.ent, &lv_font_montserrat_14, C_DIM, 74);
    U.e_pos = label(U.ent, &lv_font_montserrat_14, C_DIM, 122);
}

/* ---- drawing ---- */

static void fmt_temp(char *out, size_t cap, double c)
{
    if (isnan(c) || c != c) { snprintf(out, cap, "--"); return; }
    snprintf(out, cap, "%d", (int)lrint(U.fahrenheit ? c * 9.0 / 5.0 + 32.0 : c));
}

/* Outdoor temperature in the display unit; w_f: the value is in °F. */
static int out_deg(double v, int w_f)
{
    if (w_f && !U.fahrenheit) v = (v - 32.0) * 5.0 / 9.0;
    if (!w_f && U.fahrenheit) v = v * 9.0 / 5.0 + 32.0;
    return (int)lrint(v);
}

static void layout_home(int weather)
{
    if (weather) {
        lv_obj_set_style_text_font(U.clock, &lv_font_montserrat_20, 0);
        lv_obj_align(U.temp, LV_ALIGN_CENTER, 0, -6);
        lv_obj_align(U.hum, LV_ALIGN_CENTER, 0, 40);
        lv_obj_align(U.outside, LV_ALIGN_CENTER, 0, 66);
        lv_obj_align(U.hilo, LV_ALIGN_CENTER, 0, 88);
        lv_obj_align(U.clock, LV_ALIGN_CENTER, 0, 114);
        lv_obj_add_flag(U.hint, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_set_style_text_font(U.clock, &lv_font_montserrat_28, 0);
        lv_obj_align(U.clock, LV_ALIGN_CENTER, 0, -88);
        lv_obj_align(U.temp, LV_ALIGN_CENTER, 0, -8);
        lv_obj_align(U.hum, LV_ALIGN_CENTER, 0, 44);
        lv_obj_align(U.hint, LV_ALIGN_CENTER, 0, 96);
        lv_obj_clear_flag(U.hint, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_align_to(U.temp_unit, U.temp, LV_ALIGN_OUT_RIGHT_TOP, 4, 6);
}

static void draw_weather(void)
{
    const ui_weather *w = U.model ? &U.model->wx : NULL;
    char key[32], buf[48];
    if (!w || !w->known) {
        if (U.wx_drawn[0]) { ui_weather_draw(U.wx_layer, NULL); U.wx_drawn[0] = 0; }
        lv_label_set_text(U.outside, "");
        lv_label_set_text(U.hilo, "");
        layout_home(0);
        return;
    }
    snprintf(key, sizeof key, "%s/%d", w->condition, w->night);
    if (strcmp(key, U.wx_drawn)) {       /* only redraw the art when the sky changes */
        ui_weather_draw(U.wx_layer, w);
        snprintf(U.wx_drawn, sizeof U.wx_drawn, "%s", key);
    }
    if (w->temp == w->temp)
        snprintf(buf, sizeof buf, "%s  %d°", ui_weather_name(w->condition), out_deg(w->temp, w->fahrenheit));
    else
        snprintf(buf, sizeof buf, "%s", ui_weather_name(w->condition));
    lv_label_set_text(U.outside, buf);
    if (w->high == w->high && w->low == w->low)
        snprintf(buf, sizeof buf, "High %d°   Low %d°", out_deg(w->high, w->fahrenheit), out_deg(w->low, w->fahrenheit));
    else
        buf[0] = 0;
    lv_label_set_text(U.hilo, buf);
    layout_home(1);
}

static void draw_home(void)
{
    char t[16], h[32];
    double c = U.sensors.temperature_c, lo = U.fahrenheit ? 50 : 10, hi = U.fahrenheit ? 90 : 32;
    fmt_temp(t, sizeof t, c);
    lv_label_set_text(U.temp, t);
    lv_label_set_text(U.temp_unit, U.fahrenheit ? "°F" : "°C");
    lv_obj_align_to(U.temp_unit, U.temp, LV_ALIGN_OUT_RIGHT_TOP, 4, 6);
    if (U.sensors.humidity_pct == U.sensors.humidity_pct)
        snprintf(h, sizeof h, "Humidity %d%%", (int)lrint(U.sensors.humidity_pct));
    else
        snprintf(h, sizeof h, "Humidity --");
    lv_label_set_text(U.hum, h);
    if (c == c) {
        double v = U.fahrenheit ? c * 9.0 / 5.0 + 32.0 : c;
        int pct = (int)((v - lo) * 100.0 / (hi - lo));
        lv_arc_set_value(U.temp_arc, pct < 0 ? 0 : pct > 100 ? 100 : pct);
    }
    lv_label_set_text(U.hint, U.model && U.model->n ? "Turn to control" : "No entities from HA yet");
    draw_weather();
    U.drawn_sensors_ver = U.sensors_ver;
}

static void draw_clock(void)
{
    char buf[8];
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    snprintf(buf, sizeof buf, "%d:%02d", tm.tm_hour, tm.tm_min);
    if (strcmp(buf, U.last_clock)) {
        strcpy(U.last_clock, buf);
        lv_label_set_text(U.clock, buf);
    }
}

static const char *icon_for(ent_type t)
{
    switch (t) {
    case ENT_LIGHT:  return LV_SYMBOL_CHARGE;
    case ENT_SWITCH: return LV_SYMBOL_POWER;
    case ENT_MEDIA:  return LV_SYMBOL_AUDIO;
    case ENT_SCENE:  return LV_SYMBOL_PLAY;
    default:         return LV_SYMBOL_LIST;
    }
}

static lv_color_t color_for(ent_type t)
{
    return t == ENT_LIGHT ? C_LIGHT : t == ENT_MEDIA ? C_MEDIA : C_SWITCH;
}

static void draw_entity(void)
{
    const ui_entity *e;
    char st[32], pos[16], lv[8];
    int adjust = U.mode == UI_ADJUST, has_level, level;
    lv_color_t col;

    if (!U.model || U.model->n == 0) return;
    if (U.sel >= U.model->n) U.sel = U.model->n - 1;
    e = &U.model->e[U.sel];
    has_level = ui_entity_has_level(e);
    level = adjust ? U.adj_level : (e->level >= 0 ? e->level : (e->on ? 100 : 0));
    col = color_for(e->type);

    lv_label_set_text(U.e_icon, icon_for(e->type));
    lv_obj_set_style_text_color(U.e_icon, e->on || e->type == ENT_SCENE ? col : C_DIM, 0);
    lv_label_set_text(U.e_name, e->name);

    lv_obj_set_style_arc_color(U.e_arc, e->on || adjust ? col : C_DIM, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(U.e_arc, adjust ? 22 : 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(U.e_arc, adjust ? 22 : 10, LV_PART_MAIN);
    lv_arc_set_value(U.e_arc, has_level ? level : (e->on ? 100 : 0));

    if (adjust) {
        snprintf(lv, sizeof lv, "%d%%", level);
        lv_label_set_text(U.e_level, lv);
        lv_obj_clear_flag(U.e_level, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(U.e_state, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(U.e_hint, e->type == ENT_MEDIA ? "Turn for volume" : "Turn for brightness");
    } else {
        lv_label_set_text(U.e_state, ui_entity_state_text(e, st, sizeof st));
        lv_obj_clear_flag(U.e_state, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(U.e_level, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(U.e_hint, e->type == ENT_SCENE ? "Click: run" :
                                    e->type == ENT_OTHER ? "" : "Click: on / off");
    }
    snprintf(pos, sizeof pos, "%d / %d", U.sel + 1, U.model->n);
    lv_label_set_text(U.e_pos, pos);
}

static void show(ui_mode m)
{
    if (m != UI_HOME && (!U.model || U.model->n == 0)) m = UI_HOME;
    U.mode = m;
    if (m == UI_HOME) {
        lv_obj_clear_flag(U.home, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(U.ent, LV_OBJ_FLAG_HIDDEN);
        draw_home();
    } else {
        lv_obj_add_flag(U.home, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(U.ent, LV_OBJ_FLAG_HIDDEN);
        draw_entity();
    }
}

/* ---- commands ---- */

static void push_cmd(const char *json)
{
    int slot;
    if (U.cq_n == CMDQ) { U.cq_head = (U.cq_head + 1) % CMDQ; U.cq_n--; } /* drop oldest */
    slot = (U.cq_head + U.cq_n) % CMDQ;
    snprintf(U.cmdq[slot], sizeof U.cmdq[slot], "%s", json);
    U.cq_n++;
}

int ui_pop_cmd(char *out, size_t cap)
{
    int n;
    if (!U.cq_n) return 0;
    n = snprintf(out, cap, "%s", U.cmdq[U.cq_head]);
    U.cq_head = (U.cq_head + 1) % CMDQ;
    U.cq_n--;
    return n;
}

static void send_level(void)
{
    char buf[192];
    if (U.model && U.sel < U.model->n &&
        ui_cmd_set_level(&U.model->e[U.sel], U.adj_level, buf, sizeof buf) > 0)
        push_cmd(buf);
    U.adj_dirty = 0;
    U.adj_last_send_ms = now_ms();
}

/* ---- input ---- */

static int wake(void)
{
    int was_off = disp_backlight_pct() == 0;
    U.last_input_ms = now_ms();
    disp_backlight(BL_ACTIVE);
    return was_off;
}

void ui_on_presence(void)
{
    if (!U.open) return;
    if (disp_backlight_pct() < BL_ACTIVE) {
        disp_backlight(BL_ACTIVE);
        U.last_input_ms = now_ms() - IDLE_DIM_MS + 10000; /* stay lit ~10 s, then dim again */
    }
}

void ui_on_input(const input_event *ev)
{
    const ui_entity *e;
    char buf[192];
    int n = U.model ? U.model->n : 0;
    if (!U.open || ev->type == EV_NONE) return;
    if (wake()) return; /* screen was off: this input only wakes it */

    switch (U.mode) {
    case UI_HOME:
        if (ev->type == EV_ROTATE && n) { U.sel = ev->value > 0 ? 0 : n - 1; show(UI_BROWSE); }
        break;
    case UI_BROWSE:
        if (ev->type == EV_ROTATE) {
            U.sel = ((U.sel + (ev->value > 0 ? 1 : -1)) % n + n) % n;
            draw_entity();
        } else if (ev->type == EV_CLICK) {
            e = &U.model->e[U.sel];
            if (ui_cmd_toggle(e, buf, sizeof buf) > 0) push_cmd(buf);
            if (ui_entity_has_level(e)) {
                /* Optimistic: turning on shows the last level (or 100), off shows 0. */
                U.adj_level = e->on ? 0 : (e->level > 0 ? e->level : 100);
                U.adj_dirty = 0;
                show(UI_ADJUST);
            }
        } else if (ev->type == EV_LONG_PRESS) {
            show(UI_HOME);
        }
        break;
    case UI_ADJUST:
        if (ev->type == EV_ROTATE) {
            U.adj_level += ev->value * LEVEL_STEP;
            if (U.adj_level < 0) U.adj_level = 0;
            if (U.adj_level > 100) U.adj_level = 100;
            U.adj_dirty = 1;
            draw_entity();
        } else if (ev->type == EV_CLICK) {
            e = &U.model->e[U.sel];
            if (ui_cmd_toggle(e, buf, sizeof buf) > 0) push_cmd(buf);
            U.adj_level = U.adj_level > 0 ? 0 : (e->level > 0 ? e->level : 100);
            draw_entity();
        } else if (ev->type == EV_LONG_PRESS) {
            if (U.adj_dirty) send_level();
            show(UI_BROWSE);
        }
        break;
    }
}

/* ---- public ---- */

int ui_open(const char *display, int fahrenheit)
{
    memset(&U, 0, sizeof U);
    lv_init();
    if (disp_open(display) != 0) return -1;
    U.fahrenheit = fahrenheit;
    U.sensors.temperature_c = U.sensors.humidity_pct = U.sensors.illuminance_lx = NAN;
    U.sensors.occupancy = -1;
    build();
    U.open = 1;
    U.last_input_ms = now_ms();
    disp_backlight(BL_ACTIVE);
    show(UI_HOME);
    draw_clock();
    lv_timer_handler();
    return 0;
}

void ui_set_sensors(const sensor_state *s)
{
    if (!U.open) return;
    U.sensors = *s;
    U.sensors_ver++;
}

void ui_set_model(const ui_model *m)
{
    U.model = m;
    U.model_ver = m ? m->version - 1 : 0; /* force a redraw */
}

void ui_service(void)
{
    long now, idle;
    if (!U.open) return;
    now = now_ms();
    idle = now - U.last_input_ms;

    if (U.model && U.model->version != U.model_ver) {
        U.model_ver = U.model->version;
        if (U.mode != UI_HOME) {
            if (U.model->n == 0) show(UI_HOME);
            else if (U.mode == UI_BROWSE) draw_entity();
        } else {
            draw_home();
        }
    }
    if (U.mode == UI_HOME && U.sensors_ver != U.drawn_sensors_ver) draw_home();

    if (U.mode == UI_ADJUST) {
        if (U.adj_dirty && now - U.adj_last_send_ms >= LEVEL_SEND_MS) send_level();
        if (idle > ADJUST_IDLE_MS) { if (U.adj_dirty) send_level(); show(UI_BROWSE); }
    }
    if (U.mode != UI_HOME && idle > IDLE_HOME_MS) show(UI_HOME);
    if (idle > IDLE_OFF_MS) disp_backlight(0);
    else if (idle > IDLE_DIM_MS && disp_backlight_pct() > BL_DIM) disp_backlight(BL_DIM);

    draw_clock();
    lv_timer_handler();
}

void ui_force(ui_mode mode, int sel)
{
    U.sel = sel;
    if (mode == UI_ADJUST && U.model && sel < U.model->n) {
        const ui_entity *e = &U.model->e[sel];
        U.adj_level = e->level >= 0 ? e->level : 50;
    }
    show(mode);
    lv_refr_now(NULL);
}

int ui_screenshot(const char *png_path)
{
    lv_refr_now(NULL);
    return disp_screenshot(png_path);
}

ui_mode ui_get_mode(void) { return U.mode; }
int ui_get_sel(void) { return U.sel; }

void ui_close(void)
{
    if (!U.open) return;
    disp_close();
    U.open = 0;
}
