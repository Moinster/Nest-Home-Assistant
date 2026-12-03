/* Drives the real UI (LVGL, headless "sim" display) with ring/click events and checks
 * the screen state machine and the commands it sends to HA. make test */
#include "../src/ui.h"
#include "../src/ui_model.h"
#include "../src/settings.h"
#include "../src/net.h"
#include "../src/disp.h"
#include "lvgl/lvgl.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int g_verbose = 0;
static int g_changed;
static settings g_last;
static void on_changed(const settings *s) { g_changed++; g_last = *s; }
static int g_fail, g_pass;
#define CHECK(cond, ...) do { \
    if (cond) g_pass++; \
    else { g_fail++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
           fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static int g_trace;
static void in(input_event_type t, int v)
{
    input_event ev;
    ev.type = t;
    ev.value = v;
    ui_on_input(&ev);
    ui_service();
    if (g_trace) fprintf(stderr, "  in(%d,%d) -> mode %d sel %d\n", t, v, ui_get_mode(), ui_get_sel());
}

/* Pop one command; "" if none. */
static const char *cmd(void)
{
    static char buf[256];
    if (ui_pop_cmd(buf, sizeof buf) <= 0) buf[0] = 0;
    return buf;
}

int main(void)
{
    static ui_model m;
    const char *cfg = "[{\"id\":\"light.kitchen\",\"name\":\"Kitchen\"},"
                      "{\"id\":\"switch.fan\",\"name\":\"Fan\"},"
                      "{\"id\":\"scene.movie\",\"name\":\"Movie\"}]";
    sensor_state s;

    CHECK(ui_open("sim", 1) == 0, "ui_open");
    ui_model_init(&m);
    ui_set_model(&m);
    s.temperature_c = 21.0; s.humidity_pct = 40; s.illuminance_lx = NAN; s.occupancy = 0;
    ui_set_sensors(&s);
    ui_service();

    /* No entities: turning stays on HOME. */
    in(EV_ROTATE, 1);
    CHECK(ui_get_mode() == UI_HOME, "no entities -> stay home");

    ui_model_set_config(&m, cfg, strlen(cfg));
    ui_model_set_state(&m, "light.kitchen", "{\"state\":\"off\",\"level\":0}", 29);
    ui_service();

    /* Turn clockwise: first entity. Counter-clockwise from home would pick the last. */
    in(EV_ROTATE, 1);
    CHECK(ui_get_mode() == UI_BROWSE && ui_get_sel() == 0, "home -> browse #0");
    in(EV_ROTATE, 1);
    in(EV_ROTATE, 1);
    CHECK(ui_get_sel() == 2, "browse forward to #2");
    in(EV_ROTATE, 1);
    CHECK(ui_get_mode() == UI_HOME, "past the last stop: home is in the rotation");
    in(EV_ROTATE, 1);
    CHECK(ui_get_mode() == UI_BROWSE && ui_get_sel() == 0, "then #0 again");
    in(EV_ROTATE, -1);
    CHECK(ui_get_mode() == UI_HOME, "back past #0: home");
    in(EV_ROTATE, -1);
    CHECK(ui_get_mode() == UI_BROWSE && ui_get_sel() == 2, "then the last stop (#2)");

    /* Scene: click activates, stays in browse. */
    in(EV_CLICK, 0);
    CHECK(!strcmp(cmd(), "{\"entity_id\":\"scene.movie\",\"action\":\"activate\"}"), "scene activate");
    CHECK(ui_get_mode() == UI_BROWSE, "scene stays in browse");

    /* Switch: click opens the dial; clockwise = on, counter-clockwise = off, click closes. */
    in(EV_ROTATE, -1);
    in(EV_CLICK, 0);
    CHECK(*cmd() == 0 && ui_get_mode() == UI_ADJUST, "switch: click opens the dial, no command");
    in(EV_ROTATE, 1);
    CHECK(!strcmp(cmd(), "{\"entity_id\":\"switch.fan\",\"action\":\"turn_on\"}"), "switch: clockwise = on");
    in(EV_ROTATE, 1);
    CHECK(*cmd() == 0, "switch: already on, nothing more");
    in(EV_ROTATE, -1);
    CHECK(!strcmp(cmd(), "{\"entity_id\":\"switch.fan\",\"action\":\"turn_off\"}"), "switch: counter-clockwise = off");
    in(EV_LONG_PRESS, 0);
    CHECK(!strcmp(cmd(), "{\"entity_id\":\"switch.fan\",\"action\":\"toggle\"}"), "switch: hold toggles");
    in(EV_CLICK, 0);
    CHECK(*cmd() == 0 && ui_get_mode() == UI_BROWSE, "switch: click closes the dial");

    /* Light (off): click opens the dial; the first notch clockwise turns it on, then brightness. */
    in(EV_ROTATE, -1);
    in(EV_CLICK, 0);
    CHECK(*cmd() == 0 && ui_get_mode() == UI_ADJUST, "light: click opens the dial, no command");
    in(EV_ROTATE, 1);
    CHECK(!strcmp(cmd(), "{\"entity_id\":\"light.kitchen\",\"action\":\"turn_on\"}"), "light: clockwise from off = on");
    in(EV_ROTATE, -2);
    in(EV_ROTATE, -2);
    /* Throttled to one command per 250 ms: closing flushes the final level. */
    in(EV_CLICK, 0);
    {
        const char *c = cmd(), *last = c;
        char keep[256];
        snprintf(keep, sizeof keep, "%s", c);
        while (*(c = cmd())) last = c, snprintf(keep, sizeof keep, "%s", last);
        CHECK(!strcmp(keep, "{\"entity_id\":\"light.kitchen\",\"action\":\"set_level\",\"level\":80}"),
              "final level 80 (got %s)", keep);
    }
    CHECK(ui_get_mode() == UI_BROWSE, "click: dial -> browse");
    in(EV_CLICK, 0);
    in(EV_LONG_PRESS, 0);
    CHECK(!strcmp(cmd(), "{\"entity_id\":\"light.kitchen\",\"action\":\"toggle\"}") && ui_get_mode() == UI_ADJUST,
          "light: hold toggles, dial stays open");
    in(EV_CLICK, 0);
    CHECK(*cmd() == 0 && ui_get_mode() == UI_BROWSE, "nothing pending on close");
    in(EV_LONG_PRESS, 0);
    CHECK(ui_get_mode() == UI_HOME, "long-press: browse -> home");

    /* Entities removed while browsing -> back home. */
    in(EV_ROTATE, 1);
    ui_model_set_config(&m, "[]", 2);
    ui_service();
    CHECK(ui_get_mode() == UI_HOME, "entity list emptied -> home");
    CHECK(*cmd() == 0, "no stray commands");

    /* Forecast and info pages come first on the ring; empty pages are skipped. */
    ui_model_set_config(&m, cfg, strlen(cfg));
    {
        static const char fc[] = "{\"unit\":\"F\",\"days\":[{\"day\":\"Tue\",\"cond\":\"rainy\",\"hi\":45,\"lo\":38}]}";
        static const char pg[] = "[{\"id\":\"calendar\",\"title\":\"Calendar\",\"items\":[]},"
                                 "{\"id\":\"glance\",\"title\":\"Glance\",\"items\":[{\"label\":\"Trash\",\"value\":\"Tue\"}]}]";
        CHECK(ui_model_set_forecast(&m, fc, strlen(fc)) == 0 && ui_model_set_pages(&m, pg, strlen(pg)) == 0 &&
              m.n_pages == 2 && m.pages[1].n == 1, "flow fixtures parsed");
    }
    ui_service();
    in(EV_ROTATE, 1);
    CHECK(ui_get_mode() == UI_BROWSE && ui_get_sel() == 0, "home -> forecast first");
    in(EV_CLICK, 0);
    CHECK(*cmd() == 0 && ui_get_mode() == UI_BROWSE, "click on forecast does nothing");
    in(EV_ROTATE, 1);
    CHECK(ui_get_sel() == 1, "-> glance (empty calendar skipped)");
    in(EV_ROTATE, 1);
    in(EV_CLICK, 0);
    CHECK(ui_get_mode() == UI_ADJUST && ui_get_sel() == 2, "then the first device");
    in(EV_CLICK, 0);
    in(EV_LONG_PRESS, 0);
    in(EV_ROTATE, -1);
    CHECK(ui_get_sel() == 4, "counter-clockwise from home -> last device (sel %d)", ui_get_sel());

    /* Rooms: lights with the same room share one stop; click lists them. */
    {
        static const char rc[] =
            "[{\"id\":\"light.k1\",\"name\":\"Ceiling\",\"room\":\"Kitchen\"},"
            "{\"id\":\"switch.fan\",\"name\":\"Fan\"},"
            "{\"id\":\"light.k2\",\"name\":\"Table\",\"room\":\"Kitchen\"},"
            "{\"id\":\"light.k3\",\"name\":\"Island\",\"room\":\"Kitchen\"}]";
        static const char st_on[] = "{\"state\":\"on\",\"level\":40}";
        ui_model_set_config(&m, rc, strlen(rc));
        ui_model_set_state(&m, "light.k2", st_on, strlen(st_on));
        ui_service();
        in(EV_LONG_PRESS, 0);
        in(EV_LONG_PRESS, 0);
        in(EV_LONG_PRESS, 0);                                 /* home */
        in(EV_ROTATE, 1);                                     /* forecast */
        in(EV_ROTATE, 1);                                     /* glance */
        in(EV_ROTATE, 1);                                     /* Kitchen room (first light's position) */
        CHECK(ui_get_mode() == UI_BROWSE && ui_get_sel() == 2, "room stop (sel %d)", ui_get_sel());
        in(EV_ROTATE, 1);
        CHECK(ui_get_sel() == 3, "then the fan: 3 lights = 1 stop (sel %d)", ui_get_sel());
        in(EV_ROTATE, -1);
        in(EV_CLICK, 0);
        CHECK(ui_get_mode() == UI_ROOM, "click opens the room list");
        in(EV_CLICK, 0);                                      /* row 1: All lights, one is on -> all off */
        {
            char first[256];
            snprintf(first, sizeof first, "%s", cmd());
            CHECK(!strcmp(first, "{\"entity_id\":\"light.k2\",\"action\":\"turn_off\"}") && *cmd() == 0,
                  "All lights: only the lit one is turned off (got %s, mode %d)", first, ui_get_mode());
        }
        in(EV_ROTATE, 1);
        in(EV_ROTATE, 1);                                     /* row 3: Table */
        in(EV_CLICK, 0);
        CHECK(*cmd() == 0 && ui_get_mode() == UI_ADJUST, "click opens the light's dial");
        in(EV_LONG_PRESS, 0);
        CHECK(!strcmp(cmd(), "{\"entity_id\":\"light.k2\",\"action\":\"toggle\"}") && ui_get_mode() == UI_ADJUST,
              "hold toggles the room's light");
        in(EV_CLICK, 0);
        CHECK(ui_get_mode() == UI_ROOM, "click: back to the room list");
        in(EV_ROTATE, 1);                                     /* row 4: Island */
        in(EV_CLICK, 0);
        in(EV_ROTATE, 1);
        CHECK(!strcmp(cmd(), "{\"entity_id\":\"light.k3\",\"action\":\"turn_on\"}"), "dial controls only that light");
        in(EV_CLICK, 0);
        while (*cmd()) ;
        CHECK(ui_get_mode() == UI_ROOM, "back to the list again");
        { int k; for (k = 0; k < 9; k++) in(EV_ROTATE, -1); }   /* clamps at row 0: Back */
        in(EV_CLICK, 0);
        CHECK(ui_get_mode() == UI_BROWSE && ui_get_sel() == 2, "Back row: back to browsing at the room");
        while (*cmd()) ;
        ui_model_set_config(&m, cfg, strlen(cfg));            /* restore for the settings checks */
    }

    /* Settings: last stop on the ring; click opens the list, rows change values. */
    {
        static settings s;
        settings_defaults(&s);
        net_init("sim");
        ui_set_settings(&s, on_changed);
        in(EV_LONG_PRESS, 0);
        in(EV_LONG_PRESS, 0);                    /* home */
        in(EV_ROTATE, -1);                       /* counter-clockwise: the last stop */
        CHECK(ui_get_mode() == UI_BROWSE && ui_get_sel() == 5, "settings is the last stop (sel %d)", ui_get_sel());
        in(EV_CLICK, 0);
        CHECK(ui_get_mode() == UI_SETTINGS, "click opens the settings list");
        in(EV_ROTATE, 1);
        in(EV_ROTATE, 1);                        /* row 2: ring click */
        in(EV_CLICK, 0);
        CHECK(g_changed == 1 && g_last.click == 2 && s.click == 2, "ring click: classic -> soft, saved");
        in(EV_ROTATE, 1);                        /* row 3: units */
        in(EV_CLICK, 0);
        CHECK(g_changed == 2 && !g_last.fahrenheit, "units switched to C");
        in(EV_ROTATE, -1);
        in(EV_ROTATE, -1);                       /* row 1: brightness */
        in(EV_CLICK, 0);
        CHECK(ui_get_mode() == UI_SET_EDIT, "brightness edit mode");
        in(EV_ROTATE, -3);
        in(EV_CLICK, 0);
        CHECK(ui_get_mode() == UI_SETTINGS && g_last.brightness == 70, "brightness 70 saved (%d)", g_last.brightness);
        { int k; for (k = 0; k < 5; k++) in(EV_ROTATE, -1); }   /* clamps at row 0: Back */
        in(EV_ROTATE, 1);                        /* row 1: Wi-Fi */
        in(EV_CLICK, 0);
        CHECK(ui_get_mode() == UI_WIFI, "Wi-Fi page");
        in(EV_CLICK, 0);
        CHECK(ui_get_mode() == UI_SETTINGS, "click: back to the list");
        in(EV_ROTATE, -1);                       /* row 0: Back */
        in(EV_CLICK, 0);
        CHECK(ui_get_mode() == UI_BROWSE, "Back row: back to browsing");
        in(EV_CLICK, 0);
        CHECK(ui_get_mode() == UI_SETTINGS, "reopen");
        in(EV_LONG_PRESS, 0);
        CHECK(ui_get_mode() == UI_BROWSE, "hold still goes back");
        CHECK(ui_take_action() == UI_ACT_NONE, "no action requested");
        CHECK(*cmd() == 0, "settings send nothing to HA");
    }

    /* Layout from HA (ui/layout): it sets the rotation; Home + Settings always stay. */
    {
        static const char lay[] = "{\"version\":1,\"screens\":[{\"type\":\"entity\",\"entity_id\":\"switch.fan\"},"
            "{\"type\":\"page\",\"id\":\"glance\"},{\"type\":\"entity\",\"entity_id\":\"light.kitchen\"},"
            "{\"type\":\"entity\",\"entity_id\":\"light.gone\"},{\"type\":\"room\",\"name\":\"Nowhere\"},"
            "{\"type\":\"page\",\"id\":\"calendar\"}]}";
        static const char lay2[] = "{\"version\":1,\"screens\":[{\"type\":\"entity\",\"entity_id\":\"light.kitchen\"},"
            "{\"type\":\"entity\",\"entity_id\":\"switch.fan\"}]}";
        static const char lay3[] = "{\"version\":1,\"screens\":[{\"type\":\"entity\",\"entity_id\":\"switch.fan\"}]}";
        static const char none[] = "{\"version\":1,\"screens\":[]}";
        in(EV_LONG_PRESS, 0);                                     /* home */
        CHECK(ui_get_mode() == UI_HOME, "home before the layout tests");
        ui_model_set_layout(&m, lay, strlen(lay));
        ui_service();
        in(EV_ROTATE, -1);
        CHECK(ui_get_mode() == UI_BROWSE && ui_get_sel() == 3,
              "layout: fan, glance, kitchen + Settings (unknown entity/room, empty page skipped) (sel %d)", ui_get_sel());
        in(EV_ROTATE, 1);
        in(EV_ROTATE, 1);                                         /* home, then the first layout screen */
        in(EV_CLICK, 0);
        in(EV_ROTATE, 1);
        CHECK(!strcmp(cmd(), "{\"entity_id\":\"switch.fan\",\"action\":\"turn_on\"}"), "first screen is the fan");
        in(EV_CLICK, 0);
        in(EV_ROTATE, 1);
        in(EV_ROTATE, 1);
        CHECK(ui_get_mode() == UI_BROWSE && ui_get_sel() == 2, "on the kitchen light (sel %d)", ui_get_sel());
        ui_model_set_layout(&m, lay2, strlen(lay2));               /* live: kitchen moves to the front */
        ui_service();
        CHECK(ui_get_mode() == UI_BROWSE && ui_get_sel() == 0, "new layout: stays on the kitchen light (sel %d)", ui_get_sel());
        ui_model_set_layout(&m, lay3, strlen(lay3));               /* kitchen no longer listed */
        ui_service();
        CHECK(ui_get_mode() == UI_HOME, "screen removed by the layout: back home");
        ui_model_set_layout(&m, none, strlen(none));
        ui_service();
        in(EV_ROTATE, 1);
        CHECK(ui_get_mode() == UI_BROWSE && ui_get_sel() == 0, "empty layout: Settings is the only stop");
        in(EV_CLICK, 0);
        CHECK(ui_get_mode() == UI_SETTINGS, "and it opens Settings");
        in(EV_LONG_PRESS, 0);
        in(EV_LONG_PRESS, 0);
        ui_model_set_layout(&m, "", 0);                            /* cleared: derived rotation again */
        ui_service();
        in(EV_ROTATE, -1);
        CHECK(ui_get_mode() == UI_BROWSE && ui_get_sel() == 5, "no layout: forecast, glance, 3 devices + Settings (sel %d)", ui_get_sel());
        while (*cmd()) ;
    }

    /* A theme from HA applies live: same screen, nothing sent. */
    {
        static const char th[] = "{\"name\":\"Light\",\"bg\":\"#f4f3ef\",\"text\":\"#1b1b1b\",\"light\":true}";
        ui_mode mode = ui_get_mode();
        int sel = ui_get_sel();
        ui_model_set_theme(&m, th, strlen(th));
        ui_service();
        CHECK(ui_get_mode() == mode && ui_get_sel() == sel && *cmd() == 0, "theme applied in place");
        ui_model_set_theme(&m, "", 0);
        ui_service();
        CHECK(ui_get_mode() == mode && ui_get_sel() == sel, "back to classic in place");
    }

    /* Settings -> Restart needs a second click. */
    in(EV_CLICK, 0);                                              /* settings list, row Wi-Fi */
    { int k; for (k = 0; k < 12; k++) in(EV_ROTATE, 1); }         /* clamps at the last row: Restart */
    in(EV_CLICK, 0);
    CHECK(ui_get_mode() == UI_SETTINGS && ui_take_action() == UI_ACT_NONE, "first click on Restart only asks");
    in(EV_CLICK, 0);
    CHECK(ui_take_action() == UI_ACT_REBOOT, "second click restarts");
    in(EV_ROTATE, -1);                                            /* "Nest app", just above Restart */
    in(EV_CLICK, 0);
    CHECK(ui_get_mode() == UI_SETTINGS && ui_take_action() == UI_ACT_NONE, "first click on Nest app only asks");
    in(EV_ROTATE, 1); in(EV_ROTATE, -1);                          /* moving away cancels the confirm */
    in(EV_CLICK, 0);
    CHECK(ui_take_action() == UI_ACT_NONE, "confirm cancelled by moving");
    in(EV_CLICK, 0);
    CHECK(ui_take_action() == UI_ACT_STOCK, "second click: back to the Nest app");

    /* Thermostats: setpoint dial, low/high range, mode list. */
    {
        static const char cc[] = "[{\"id\":\"climate.nest\",\"name\":\"Hallway\"},{\"id\":\"climate.boiler\",\"name\":\"Boiler\"}]";
        static const char nest[] = "{\"state\":\"heat_cool\",\"climate\":{\"cur\":70,\"low\":68,\"high\":75,\"min\":50,"
            "\"max\":90,\"unit\":\"F\",\"action\":\"idle\",\"modes\":[\"off\",\"heat\",\"cool\",\"heat_cool\"],"
            "\"preset\":\"none\",\"presets\":[\"none\",\"eco\"]}}";
        static const char boiler[] = "{\"state\":\"heat\",\"climate\":{\"cur\":19.5,\"target\":21,\"min\":7,\"max\":30,"
            "\"step\":0.5,\"unit\":\"C\",\"action\":\"heating\",\"modes\":[\"heat\",\"off\"]}}";
        while (*cmd()) ;
        in(EV_LONG_PRESS, 0);
        in(EV_LONG_PRESS, 0);                                         /* home */
        ui_model_set_config(&m, cc, strlen(cc));
        ui_model_set_state(&m, "climate.nest", nest, strlen(nest));
        ui_model_set_state(&m, "climate.boiler", boiler, strlen(boiler));
        ui_service();
        in(EV_ROTATE, 1); in(EV_ROTATE, 1); in(EV_ROTATE, 1);          /* forecast, glance, the Nest */
        CHECK(ui_get_mode() == UI_BROWSE && ui_get_sel() == 2, "thermostat stop (sel %d)", ui_get_sel());
        in(EV_CLICK, 0);
        CHECK(ui_get_mode() == UI_ADJUST && *cmd() == 0, "click opens the thermostat dial");
        in(EV_ROTATE, -1);                                            /* low 68 -> 67 */
        CHECK(*cmd() == 0, "nothing sent while turning");
        in(EV_CLICK, 0);                                              /* range: on to the high setpoint */
        CHECK(ui_get_mode() == UI_ADJUST, "click in a range: low -> high");
        in(EV_ROTATE, 1); in(EV_ROTATE, 1);                           /* high 75 -> 77 */
        in(EV_CLICK, 0);                                              /* close: the change is sent */
        CHECK(!strcmp(cmd(), "{\"entity_id\":\"climate.nest\",\"action\":\"set_temperature\",\"low\":67,\"high\":77}") &&
              ui_get_mode() == UI_BROWSE, "range sent on close");
        in(EV_CLICK, 0);
        in(EV_LONG_PRESS, 0);
        CHECK(ui_get_mode() == UI_CL_MODES, "hold: the mode list");
        in(EV_ROTATE, 1); in(EV_ROTATE, 1);                           /* Back, Off, Heat, [Cool] */
        in(EV_CLICK, 0);
        CHECK(!strcmp(cmd(), "{\"entity_id\":\"climate.nest\",\"action\":\"set_hvac_mode\",\"mode\":\"cool\"}") &&
              ui_get_mode() == UI_ADJUST, "pick Cool, back to the dial");
        in(EV_LONG_PRESS, 0);
        { int k; for (k = 0; k < 9; k++) in(EV_ROTATE, 1); }          /* clamps at the last row: Preset Eco */
        in(EV_CLICK, 0);
        CHECK(!strcmp(cmd(), "{\"entity_id\":\"climate.nest\",\"action\":\"set_preset_mode\",\"preset\":\"eco\"}"),
              "preset Eco");
        in(EV_CLICK, 0);                                              /* range: low -> high */
        in(EV_CLICK, 0);                                              /* close */
        in(EV_ROTATE, 1);                                             /* the boiler (°C, 0.5 steps) */
        in(EV_CLICK, 0);
        in(EV_ROTATE, 1); in(EV_ROTATE, 1); in(EV_ROTATE, 1);
        in(EV_CLICK, 0);
        CHECK(!strcmp(cmd(), "{\"entity_id\":\"climate.boiler\",\"action\":\"set_temperature\",\"temperature\":22.5}"),
              "single setpoint in 0.5 °C steps");
        /* Turning alone sends nothing; leaving without the confirming click drops the change. */
        in(EV_CLICK, 0);
        in(EV_ROTATE, 1); in(EV_ROTATE, 1);
        CHECK(*cmd() == 0, "no command while turning");
        in(EV_LONG_PRESS, 0);                                         /* to the mode list: dropped */
        in(EV_LONG_PRESS, 0);                                         /* back to the dial */
        in(EV_CLICK, 0);                                              /* nothing pending: just closes */
        CHECK(*cmd() == 0 && ui_get_mode() == UI_BROWSE, "unconfirmed change dropped");
        in(EV_CLICK, 0);
        in(EV_ROTATE, 100);
        for (int k = 0; k < 40; k++) in(EV_ROTATE, 1);
        in(EV_CLICK, 0);
        CHECK(strstr(cmd(), "\"temperature\":30}") != NULL, "clamped at the max");
        while (*cmd()) ;
    }

    {
        /* Screen off, then something else (the Linux console) paints over the framebuffer:
         * waking -- by motion or by a click -- must redraw the whole screen, not just the
         * labels that changed (2026-12-03: home came back without the weather). */
        static const char wx[] = "{\"condition\":\"sunny\",\"temperature\":58,\"unit\":\"F\",\"high\":63,\"low\":44,\"night\":false}";
        const size_t rows = 230, len = (size_t)DISP_W * rows * 4;   /* above the clock */
        uint32_t *before = malloc(len);
        int pass;
        ui_model_set_weather(&m, wx, strlen(wx));
        ui_force(UI_HOME, 0);
        memcpy(before, disp_pixels(), len);
        for (pass = 0; pass < 2; pass++) {
            disp_backlight(0);
            memset(disp_pixels(), 0, len);
            if (pass == 0) ui_on_presence(); else in(EV_CLICK, 0);
            lv_refr_now(NULL);
            CHECK(disp_backlight_pct() > 0, "%s turns the screen on", pass ? "click" : "motion");
            CHECK(!memcmp(before, disp_pixels(), len), "%s redraws the whole home screen", pass ? "click" : "motion");
        }
        CHECK(ui_get_mode() == UI_HOME, "the waking click only wakes");
        free(before);
    }

    ui_close();
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
