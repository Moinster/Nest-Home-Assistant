/* On-screen UI; see ui.h. */
#define _GNU_SOURCE
#include "ui.h"
#include "disp.h"
#include "log.h"
#include "ui_tick.h"
#include "ui_weather.h"
#include "net.h"
#include "websetup.h"
#include "version.h"
#include "lvgl/lvgl.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#define IDLE_HOME_MS    30000L   /* back to HOME */
#define IDLE_DIM_MS     (U.set ? U.set->dim_s * 1000L : 30000L)   /* dim backlight */
#define IDLE_OFF_MS     (U.set ? U.set->off_s * 1000L : 120000L)  /* backlight off */
#define IDLE_WIFI_MS    300000L  /* the Wi-Fi setup screen stays open longer */
#define ADJUST_IDLE_MS  10000L   /* the dial closes itself after this long */
#define LEVEL_SEND_MS   250L     /* throttle set_level commands while turning */
#define BL_ACTIVE       (U.set ? U.set->brightness : 100)
#define BL_DIM          20
#define LEVEL_STEP      5
#define CMDQ            8

static struct {
    int open, fahrenheit;
    ui_mode mode;
    int sel;
    char sel_key[96];         /* what the selected slot shows (slot_key), to follow it */
    const ui_model *model;
    unsigned model_ver;
    sensor_state sensors;
    int sensors_ver, drawn_sensors_ver;
    long last_input_ms;
    /* adjust */
    int adj_level, adj_dirty, adj_on;   /* the dial: level 0..100, or on/off for plugs */
    double cl_t, cl_lo, cl_hi;          /* thermostat dial: setpoint, or low/high range */
    int cl_sel, cl_dirty, cl_row;       /* range: 0 low / 1 high; unsent change; mode list row */
    long adj_last_send_ms;
    char cmdq[CMDQ][192];
    int cq_head, cq_n;
    char last_clock[12];
    /* widgets */
    lv_obj_t *home, *clock, *temp, *temp_unit, *hum, *hint, *wx_layer, *outside, *hilo;
    char wx_drawn[32];        /* condition + night the backdrop was drawn for */
    lv_obj_t *ent, *e_arc, *e_icon, *e_name, *e_state, *e_level, *e_pos, *e_hint;
    lv_obj_t *fcv, *pgv;      /* forecast and list (calendar/glance) views, rebuilt on draw */
    lv_obj_t *setv;           /* settings cover / list / Wi-Fi / about, rebuilt on draw */
    lv_obj_t *roomv;          /* room cover / list, rebuilt on draw */
    lv_obj_t *clv;            /* thermostat mode list, rebuilt on draw */
    int focus;                /* entity opened from a room list, -1 if none */
    int room_row;             /* 0 = "All lights", k = k-th light of the room */
    settings *set;
    void (*set_changed)(const settings *s);
    int set_row, wifi_pin;
    long wifi_drawn_ms, confirm_ms;
    char wifi_sig[200];       /* what the Wi-Fi page shows; redrawn only when it changes */
    ui_action action;
} U;

static void show(ui_mode m);
static void push_cmd(const char *json);
static void send_level(void);
static void scroll_label(lv_obj_t *l);
static void set_text_keep(lv_obj_t *l, const char *txt);
static void at_scroll(lv_obj_t *parent, const lv_font_t *f, lv_color_t col, int y, int w, const char *txt);

/* The ring steps through "slots". With a layout from HA (ui/layout) they follow it;
 * without one they are derived: forecast, info pages, then the HA entities (rooms at
 * their first light). Settings is always last, Home sits before the first slot.
 * Slots without data are skipped. */
typedef enum { SL_FORECAST = 0, SL_PAGE, SL_ENTITY, SL_ROOM, SL_SETTINGS } slot_kind;
typedef struct { slot_kind k; int i; } slot_t;
#define MAX_SLOTS (2 + UI_MAX_SCREENS + UI_MAX_PAGES + UI_MAX_ENTITIES)

static int build_slots(slot_t *out)
{
    int n = 0, i;
    if (!U.model) {
        if (U.set) { out[0].k = SL_SETTINGS; out[0].i = 0; return 1; }
        return 0;
    }
    if (U.model->layout.known) {
        const ui_layout *L = &U.model->layout;
        int j;
        for (j = 0; j < L->n; j++) {
            const ui_screen *sc = &L->s[j];
            int at = -1;
            slot_kind k = SL_ENTITY;
            switch (sc->type) {
            case SCR_FORECAST:
                if (U.model->fc.known && U.model->fc.n_days > 0) { k = SL_FORECAST; at = 0; }
                break;
            case SCR_PAGE:
                for (i = 0; i < U.model->n_pages && at < 0; i++)
                    if (!strcmp(U.model->pages[i].id, sc->key) && U.model->pages[i].n > 0) { k = SL_PAGE; at = i; }
                break;
            case SCR_ENTITY:
                for (i = 0; i < U.model->n && at < 0; i++)
                    if (!strcmp(U.model->e[i].id, sc->key)) { k = SL_ENTITY; at = i; }
                break;
            case SCR_ROOM:     /* the room's first light stands for it */
                for (i = 0; i < U.model->n && at < 0; i++)
                    if (!strcmp(U.model->e[i].room, sc->key)) { k = SL_ROOM; at = i; }
                break;
            }
            if (at >= 0) { out[n].k = k; out[n].i = at; n++; }
        }
        if (U.set) { out[n].k = SL_SETTINGS; out[n].i = 0; n++; }
        return n;
    }
    if (U.model->fc.known && U.model->fc.n_days > 0) { out[n].k = SL_FORECAST; out[n].i = 0; n++; }
    for (i = 0; i < U.model->n_pages; i++)
        if (U.model->pages[i].n > 0) { out[n].k = SL_PAGE; out[n].i = i; n++; }
    for (i = 0; i < U.model->n; i++) {
        const ui_entity *e = &U.model->e[i];
        int j, seen = 0;
        if (!e->room[0]) { out[n].k = SL_ENTITY; out[n].i = i; n++; continue; }
        /* One Room stop per room, where its first light appears in the list. */
        for (j = 0; j < i && !seen; j++) seen = !strcmp(U.model->e[j].room, e->room);
        if (!seen) { out[n].k = SL_ROOM; out[n].i = i; n++; }
    }
    if (U.set) { out[n].k = SL_SETTINGS; out[n].i = 0; n++; }
    return n;
}

static int slot_count(void)
{
    slot_t s[MAX_SLOTS];
    return build_slots(s);
}

static slot_t slot_at(int sel)
{
    slot_t s[MAX_SLOTS], none = { SL_ENTITY, -1 };
    int n = build_slots(s);
    return sel >= 0 && sel < n ? s[sel] : none;
}

/* What a slot shows, independent of its position: kind + entity id / room / page id. */
static void slot_key(slot_t s, char *out, size_t cap)
{
    const char *k = "";
    if (U.model && s.i >= 0) {
        if (s.k == SL_ENTITY) k = U.model->e[s.i].id;
        else if (s.k == SL_ROOM) k = U.model->e[s.i].room;
        else if (s.k == SL_PAGE) k = U.model->pages[s.i].id;
    }
    snprintf(out, cap, "%d:%s", (int)s.k, k);
}

/* The entity under the selection, or NULL if the selection is not an entity. */
static const ui_entity *cur_entity(void)
{
    slot_t s = slot_at(U.sel);
    if (U.focus >= 0 && U.model && U.focus < U.model->n) return &U.model->e[U.focus];
    return s.k == SL_ENTITY && s.i >= 0 && U.model ? &U.model->e[s.i] : NULL;
}

uint32_t ui_tick_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000UL + ts.tv_nsec / 1000000UL);
}

static long now_ms(void) { return (long)ui_tick_ms(); }

/* Round to nearest int. Not lrint(): on the Nest's 2008 ARM libm it returns garbage
 * (2147483647), found in the first on-device test. */
static int iround(double v)
{
    return v >= 0 ? (int)(v + 0.5) : -(int)(-v + 0.5);
}

/* ---- colours / helpers ---- */
/* Theme colours (ui/theme from HA; the classic look until one arrives). Device-type
 * colours (speakers blue, switches green) stay the same in every theme. */
static struct { lv_color_t bg, surface, text, dim, faint, accent, edit; int light; unsigned ver, accent_hex; } P;
#define C_BG      P.bg
#define C_TEXT    P.text
#define C_DIM     P.dim
#define C_FAINT   P.faint
#define C_SURF    P.surface
#define C_LIGHT   P.accent      /* lights on, highlights, the PIN */
#define C_EDIT    P.edit        /* the pill of a setting being changed */
#define C_MEDIA   lv_color_hex(0x40a0ff)
#define C_SWITCH  lv_color_hex(0x50d070)

static void palette_from(const ui_theme *t)
{
    P.bg = lv_color_hex(t->bg);
    P.surface = lv_color_hex(t->surface);
    P.text = lv_color_hex(t->text);
    P.dim = lv_color_hex(t->dim);
    P.faint = lv_color_hex(t->faint);
    P.accent = lv_color_hex(t->accent);
    P.accent_hex = t->accent & 0xffffff;
    P.edit = lv_color_mix(P.accent, P.bg, 90);   /* ~35 % accent over the background */
    P.light = t->light;
    ui_weather_set_theme(t->bg, t->light);
}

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
    ui_theme classic;
    ui_theme_default(&classic);
    palette_from(&classic);
    lv_obj_set_style_bg_color(scr, C_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    /* HOME */
    U.home = page();
    U.wx_layer = lv_obj_create(U.home);           /* weather backdrop, behind everything */
    lv_obj_remove_style_all(U.wx_layer);
    lv_obj_set_size(U.wx_layer, DISP_W, DISP_H);
    lv_obj_set_pos(U.wx_layer, 0, 0);
    lv_obj_clear_flag(U.wx_layer, LV_OBJ_FLAG_SCROLLABLE);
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
    scroll_label(U.e_name);
    lv_obj_set_width(U.e_name, 220);
    U.e_state = label(U.ent, &lv_font_montserrat_20, C_DIM, 18);
    U.e_level = label(U.ent, &lv_font_montserrat_48, C_TEXT, 22);
    U.e_hint = label(U.ent, &lv_font_montserrat_14, C_DIM, 74);
    U.e_pos = label(U.ent, &lv_font_montserrat_14, C_DIM, 122);

    U.fcv = page();
    U.pgv = page();
    U.setv = page();
    U.roomv = page();
    U.clv = page();
}

/* ---- drawing ---- */

/* NaN/Inf test on the bit pattern. Not isnan(): on the Nest's 2008 C library it is
 * unreliable (it read leftover floating-point state, so the home temperature flashed
 * "--" and then stuck there after other drawing, e.g. the Light theme's sky). */
static int not_finite(double v)
{
    uint64_t b;
    memcpy(&b, &v, sizeof b);
    return ((b >> 52) & 0x7ff) == 0x7ff;
}

static void fmt_temp(char *out, size_t cap, double c)
{
    if (not_finite(c)) { snprintf(out, cap, "--"); return; }
    snprintf(out, cap, "%d", iround(U.fahrenheit ? c * 9.0 / 5.0 + 32.0 : c));
}

/* Outdoor temperature in the display unit; w_f: the value is in °F. */
static int out_deg(double v, int w_f)
{
    if (w_f && !U.fahrenheit) v = (v - 32.0) * 5.0 / 9.0;
    if (!w_f && U.fahrenheit) v = v * 9.0 / 5.0 + 32.0;
    return iround(v);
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
    double c = U.sensors.temperature_c;
    fmt_temp(t, sizeof t, c);
    lv_label_set_text(U.temp, t);
    lv_label_set_text(U.temp_unit, U.fahrenheit ? "°F" : "°C");
    lv_obj_align_to(U.temp_unit, U.temp, LV_ALIGN_OUT_RIGHT_TOP, 4, 6);
    if (U.sensors.humidity_pct == U.sensors.humidity_pct)
        snprintf(h, sizeof h, "Humidity %d%%", iround(U.sensors.humidity_pct));
    else
        snprintf(h, sizeof h, "Humidity --");
    lv_label_set_text(U.hum, h);
    lv_label_set_text(U.hint, U.model && U.model->n ? "Turn to control" : "No entities from HA yet");
    draw_weather();
    U.drawn_sensors_ver = U.sensors_ver;
}

static void draw_clock(void)
{
    char buf[12];
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    if (U.set && !U.set->clock24)
        snprintf(buf, sizeof buf, "%d:%02d %s", tm.tm_hour % 12 ? tm.tm_hour % 12 : 12, tm.tm_min,
                 tm.tm_hour < 12 ? "AM" : "PM");
    else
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

static int col_eq(lv_color_t a, lv_color_t b) { return lv_color_to32(a) == lv_color_to32(b); }

/* ---- thermostats (climate entities) ----
 * Browse: what it is doing (Heating / Cooling / Idle...), the name, the setpoint big
 * (or low - high in a range mode, or the mode when there is no setpoint), and
 * "Inside 70°  Heat" below. The ring is coloured by what the HVAC is doing. */

#define C_HEATING lv_color_hex(0xff7a30)
#define C_COOLING lv_color_hex(0x40a0ff)
#define C_DRYING  lv_color_hex(0xe0b040)
#define C_FANNING lv_color_hex(0x50d0c0)

static int cl_finite(double v) { return !not_finite(v); }

/* A low/high range is being used (HA gives no single target then). */
static int cl_is_range(const ui_climate *c)
{
    return cl_finite(c->low) && cl_finite(c->high) && !cl_finite(c->target);
}

static int cl_has_setpoint(const ui_entity *e)
{
    return e->cl.known && strcmp(e->state, "off") && (cl_finite(e->cl.target) || cl_is_range(&e->cl));
}

static double cl_step(const ui_climate *c)
{
    if (cl_finite(c->step) && c->step > 0.01) return c->step;
    return c->fahrenheit ? 1.0 : 0.5;
}

static void cl_fmt(char *out, size_t cap, const ui_climate *c, double v)
{
    if (!cl_finite(v)) { snprintf(out, cap, "--"); return; }
    if (cl_step(c) < 0.99) snprintf(out, cap, "%.1f", v);
    else snprintf(out, cap, "%d", iround(v));
}

static lv_color_t cl_action_color(const ui_entity *e)
{
    const char *a = e->cl.action;
    if (!strcmp(e->state, "off") || !strcmp(a, "off")) return C_FAINT;
    if (!strcmp(a, "heating") || !strcmp(a, "preheating") || !strcmp(a, "defrosting")) return C_HEATING;
    if (!strcmp(a, "cooling")) return C_COOLING;
    if (!strcmp(a, "drying")) return C_DRYING;
    if (!strcmp(a, "fan")) return C_FANNING;
    return C_DIM;
}

static const char *cl_action_text(const ui_entity *e)
{
    const char *a = e->cl.action;
    int m = ui_clm_index(e->state);
    if (!strcmp(e->state, "off")) return "Off";
    if (!strcmp(a, "heating")) return "Heating";
    if (!strcmp(a, "preheating")) return "Preheating";
    if (!strcmp(a, "defrosting")) return "Defrosting";
    if (!strcmp(a, "cooling")) return "Cooling";
    if (!strcmp(a, "drying")) return "Drying";
    if (!strcmp(a, "fan")) return "Fan";
    if (!strcmp(a, "idle")) return "Idle";
    if (!strcmp(a, "off")) return "Off";
    return m >= 0 ? UI_CLM_LABELS[m] : "";
}

/* Preset / fan names for display: "away" -> "Away", "boost_mode" -> "Boost mode". */
static void cl_pretty(char *out, size_t cap, const char *name)
{
    size_t i;
    snprintf(out, cap, "%s", name);
    for (i = 0; out[i]; i++) if (out[i] == '_') out[i] = ' ';
    if (out[0] >= 'a' && out[0] <= 'z') out[0] = (char)(out[0] - 'a' + 'A');
}

static void draw_climate(const ui_entity *e, int adjust)
{
    const ui_climate *c = &e->cl;
    char big[48], a[16], b[16], line[96], pr[20];
    double lo = adjust ? U.cl_lo : c->low, hi = adjust ? U.cl_hi : c->high, t = adjust ? U.cl_t : c->target;
    double shown = cl_is_range(c) ? (adjust && U.cl_sel == 0 ? lo : hi) : t;
    lv_color_t col = cl_action_color(e);
    int pct = 0, m = ui_clm_index(e->state);

    lv_label_set_text(U.e_icon, e->known ? cl_action_text(e) : "...");
    lv_obj_set_style_text_color(U.e_icon, col_eq(col, C_DIM) || col_eq(col, C_FAINT) ? C_DIM : col, 0);
    set_text_keep(U.e_name, e->name);

    /* Big: the setpoint(s); the selected one of a range in the accent colour. */
    lv_label_set_recolor(U.e_level, 1);
    if (!e->known || !c->known) snprintf(big, sizeof big, "...");
    else if (!strcmp(e->state, "off")) snprintf(big, sizeof big, "Off");
    else if (cl_is_range(c)) {
        cl_fmt(a, sizeof a, c, lo);
        cl_fmt(b, sizeof b, c, hi);
        if (adjust && U.cl_sel == 0) snprintf(big, sizeof big, "#%06x %s# - %s", P.accent_hex, a, b);
        else if (adjust) snprintf(big, sizeof big, "%s - #%06x %s#", a, P.accent_hex, b);
        else snprintf(big, sizeof big, "%s - %s", a, b);
    } else if (cl_finite(t)) {
        cl_fmt(a, sizeof a, c, t);
        if (adjust && U.cl_dirty) snprintf(big, sizeof big, "#%06x %s\xc2\xb0#", P.accent_hex, a);   /* pending */
        else snprintf(big, sizeof big, "%s\xc2\xb0", a);
    } else snprintf(big, sizeof big, "%s", m >= 0 ? UI_CLM_LABELS[m] : e->state);
    lv_label_set_text(U.e_level, big);
    lv_obj_clear_flag(U.e_level, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(U.e_state, LV_OBJ_FLAG_HIDDEN);

    /* Below: inside temperature, mode, preset. */
    cl_fmt(a, sizeof a, c, c->cur);
    snprintf(line, sizeof line, "Inside %s\xc2\xb0  %s", a, m >= 0 ? UI_CLM_LABELS[m] : "");
    if (c->preset[0] && strcmp(c->preset, "none")) {
        cl_pretty(pr, sizeof pr, c->preset);
        snprintf(line + strlen(line), sizeof line - strlen(line), "  %s", pr);
    }
    lv_label_set_text(U.e_hint, line);

    /* Ring: where the (selected) setpoint sits between min and max. */
    if (cl_has_setpoint(e) && cl_finite(c->min) && cl_finite(c->max) && c->max > c->min && cl_finite(shown))
        pct = iround((shown - c->min) * 100.0 / (c->max - c->min));
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    lv_obj_set_style_arc_color(U.e_arc, adjust && cl_has_setpoint(e) && col_eq(col, C_DIM) ? C_LIGHT : col,
                               LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(U.e_arc, adjust ? 22 : 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(U.e_arc, adjust ? 22 : 10, LV_PART_MAIN);
    lv_arc_set_value(U.e_arc, pct);
}

/* The dial's hint (in place of the position line). */
static const char *cl_dial_hint(const ui_entity *e)
{
    if (cl_has_setpoint(e) && cl_is_range(&e->cl) && U.cl_sel == 0) return "Click: high  Hold: modes";
    if (U.cl_dirty) return "Click: set  Hold: modes";
    return "Hold: modes  Click: back";
}

static void draw_entity(void)
{
    const ui_entity *e;
    char st[32], pos[64], lv[16];
    int adjust = U.mode == UI_ADJUST, has_level, level;
    lv_color_t col;

    if (!(e = cur_entity())) return;
    if (e->type == ENT_CLIMATE) {
        draw_climate(e, adjust);
    } else {
    lv_label_set_recolor(U.e_level, 0);
    has_level = ui_entity_has_level(e);
    level = adjust ? (has_level ? U.adj_level : (U.adj_on ? 100 : 0))
                   : (e->level >= 0 ? e->level : (e->on ? 100 : 0));
    col = color_for(e->type);

    lv_label_set_text(U.e_icon, icon_for(e->type));
    lv_obj_set_style_text_color(U.e_icon, e->on || e->type == ENT_SCENE ? col : C_DIM, 0);
    set_text_keep(U.e_name, e->name);

    lv_obj_set_style_arc_color(U.e_arc, (adjust ? level > 0 : e->on) ? col : C_DIM, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(U.e_arc, adjust ? 22 : 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(U.e_arc, adjust ? 22 : 10, LV_PART_MAIN);
    lv_arc_set_value(U.e_arc, has_level ? level : (e->on ? 100 : 0));

    if (adjust) {
        if (has_level && level > 0) snprintf(lv, sizeof lv, "%d%%", level);
        else snprintf(lv, sizeof lv, "%s", level > 0 ? "On" : "Off");
        lv_label_set_text(U.e_level, lv);
        lv_obj_clear_flag(U.e_level, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(U.e_state, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(U.e_hint, e->type == ENT_MEDIA ? "Hold: play/pause  Click: back" : "Hold: on/off  Click: back");
    } else {
        lv_label_set_text(U.e_state, ui_entity_state_text(e, st, sizeof st));
        lv_obj_clear_flag(U.e_state, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(U.e_level, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(U.e_hint, e->type == ENT_SCENE ? "Click: run" :
                                    e->type == ENT_OTHER ? "" : "Click to control");
    }
    }
    if (U.focus >= 0) {
        int i, n = 0;
        for (i = 0; i < U.model->n; i++) n += !strcmp(U.model->e[i].room, e->room);
        snprintf(pos, sizeof pos, "%s  %d / %d", e->room, U.room_row - 1, n);   /* row 2 = 1st light */
    } else {
        snprintf(pos, sizeof pos, "%d / %d", U.sel + 1, slot_count());
    }
    lv_label_set_text(U.e_pos, e->type == ENT_CLIMATE && adjust ? cl_dial_hint(e) : pos);
}

/* ---- forecast and list views (rebuilt on each draw; they change rarely) ---- */

static lv_obj_t *at(lv_obj_t *parent, const lv_font_t *f, lv_color_t col, int x, int y, const char *txt)
{
    lv_obj_t *l = label(parent, f, col, y);
    lv_label_set_text(l, txt);
    lv_obj_align(l, LV_ALIGN_CENTER, x, y);
    return l;
}

/* Text too long for its box scrolls sideways (marquee) instead of ending in "...":
 * it waits ~1.5 s at the start of every loop so the beginning is readable.
 * Text that fits does not move. */
static void scroll_label(lv_obj_t *l)
{
    static lv_anim_t tmpl;
    static int ready;
    if (!ready) {
        lv_anim_init(&tmpl);
        lv_anim_set_delay(&tmpl, 1500);
        lv_anim_set_repeat_delay(&tmpl, 1500);
        ready = 1;
    }
    lv_label_set_long_mode(l, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_anim(l, &tmpl, 0);
    lv_obj_set_style_anim_speed(l, 35, 0);   /* px/s */
}

/* Set text only when it changed, so a scrolling label does not restart on every redraw. */
static void set_text_keep(lv_obj_t *l, const char *txt)
{
    if (strcmp(lv_label_get_text(l), txt)) lv_label_set_text(l, txt);
}

static void pos_label(lv_obj_t *parent)
{
    char pos[16];
    snprintf(pos, sizeof pos, "%d / %d", U.sel + 1, slot_count());
    at(parent, &lv_font_montserrat_14, C_DIM, 0, 126, pos);
}

static void draw_forecast(void)
{
    const ui_forecast *f = &U.model->fc;
    char buf[32];
    int i, y0, rows, hours = f->n_hours >= 2;
    lv_obj_clean(U.fcv);
    at(U.fcv, &lv_font_montserrat_14, C_DIM, 0, -126, "Forecast");
    if (hours) {
        int nh = f->n_hours > UI_FC_HOURS ? UI_FC_HOURS : f->n_hours;
        for (i = 0; i < nh; i++) {
            int x = (i * 2 - (nh - 1)) * 30;    /* columns 60 px apart, centred */
            at(U.fcv, &lv_font_montserrat_14, C_DIM, x, -102, f->h[i].time);
            ui_weather_icon(U.fcv, 160 + x, 160 - 78, 28, f->h[i].cond, 0);
            if (f->h[i].temp == f->h[i].temp) {
                snprintf(buf, sizeof buf, "%d°", out_deg(f->h[i].temp, f->fahrenheit));
                at(U.fcv, &lv_font_montserrat_14, C_TEXT, x, -54, buf);
            }
        }
        y0 = -16; rows = 4;
    } else {
        y0 = -84; rows = 5;
    }
    if (rows > f->n_days) rows = f->n_days;
    for (i = 0; i < rows; i++) {
        const ui_fc_day *d = &f->d[i];
        int y = y0 + i * 34;
        at(U.fcv, &lv_font_montserrat_20, C_TEXT, -92, y, i ? d->day : "Today");
        ui_weather_icon(U.fcv, 160 - 40, 160 + y, 28, d->cond, 0);
        if (d->rain >= 20) {
            snprintf(buf, sizeof buf, "%d%%", d->rain);
            at(U.fcv, &lv_font_montserrat_14, lv_color_hex(0x5aa0e0), 2, y, buf);
        }
        if (d->hi == d->hi) {
            snprintf(buf, sizeof buf, "%d°", out_deg(d->hi, f->fahrenheit));
            at(U.fcv, &lv_font_montserrat_20, C_TEXT, 50, y, buf);
        }
        if (d->lo == d->lo) {
            snprintf(buf, sizeof buf, "%d°", out_deg(d->lo, f->fahrenheit));
            at(U.fcv, &lv_font_montserrat_20, C_DIM, 96, y, buf);
        }
    }
    pos_label(U.fcv);
}

static void draw_page(int idx)
{
    const ui_page *pg = &U.model->pages[idx];
    int glance = !strcmp(pg->id, "glance"), i, n = pg->n > 4 ? 4 : pg->n;
    lv_color_t accent = glance ? lv_color_hex(0x50d0c0) : lv_color_hex(0x8c9cff);
    lv_obj_clean(U.pgv);
    at(U.pgv, &lv_font_montserrat_20, accent, 0, -118, glance ? LV_SYMBOL_EYE_OPEN : LV_SYMBOL_LIST);
    at_scroll(U.pgv, &lv_font_montserrat_20, C_TEXT, -92, 220, pg->title);
    for (i = 0; i < n; i++) {
        const ui_page_item *it = &pg->it[i];
        int y = -52 + i * 44;
        /* Calendar: event big, time small. Glance: name small, value big. */
        lv_obj_t *a = at(U.pgv, glance ? &lv_font_montserrat_14 : &lv_font_montserrat_20,
                         glance ? C_DIM : C_TEXT, 0, glance ? y - 8 : y, it->label);
        lv_obj_t *b = at(U.pgv, glance ? &lv_font_montserrat_20 : &lv_font_montserrat_14,
                         glance ? C_TEXT : C_DIM, 0, glance ? y + 12 : y + 20, it->value);
        scroll_label(a);
        scroll_label(b);
        lv_obj_set_size(a, 230, lv_font_get_line_height(lv_obj_get_style_text_font(a, 0)));
        lv_obj_set_size(b, 230, lv_font_get_line_height(lv_obj_get_style_text_font(b, 0)));
        lv_obj_align(a, LV_ALIGN_CENTER, 0, glance ? y - 8 : y);
        lv_obj_align(b, LV_ALIGN_CENTER, 0, glance ? y + 12 : y + 20);
    }
    pos_label(U.pgv);
}

/* ---- settings ---- */

enum { R_BACK = 0, R_WIFI, R_BRIGHT, R_CLICK, R_UNITS, R_CLOCK, R_RING, R_OFF, R_ABOUT, R_STOCK, R_RESTART, R_COUNT };
static const char *const ROW_NAMES[R_COUNT] = {
    LV_SYMBOL_LEFT "  Back", "Wi-Fi", "Brightness", "Ring click", "Units", "Clock", "Ring speed", "Screen off", "About", "Nest app", "Restart"
};

static void row_value(int r, char *buf, size_t cap)
{
    settings *s = U.set;
    buf[0] = 0;
    switch (r) {
    case R_WIFI: {
        net_status st;
        net_get_status(&st);
        snprintf(buf, cap, "%s", st.connected ? st.ssid : "Off");
        break;
    }
    case R_BRIGHT: snprintf(buf, cap, "%d%%", s->brightness); break;
    case R_CLICK: {
        static const char *const st[4] = { "Off", "Classic", "Soft", "Sharp" };
        snprintf(buf, cap, "%s", st[s->click & 3]);
        break;
    }
    case R_CLOCK:  snprintf(buf, cap, "%s", s->clock24 ? "24 h" : "12 h"); break;
    case R_UNITS:  snprintf(buf, cap, "%s", s->fahrenheit ? "\xc2\xb0" "F" : "\xc2\xb0" "C"); break;
    case R_RING:   snprintf(buf, cap, "%s", s->ring_step <= 44 ? "Fast" : s->ring_step >= 62 ? "Slow" : "Normal"); break;
    case R_OFF:
        if (s->off_s >= 24 * 3600) snprintf(buf, cap, "Never");
        else snprintf(buf, cap, "%d min", s->off_s / 60);
        break;
    case R_RESTART: snprintf(buf, cap, "%s", U.confirm_ms && now_ms() - U.confirm_ms < 4000 ? "Confirm?" : ""); break;
    case R_STOCK:   snprintf(buf, cap, "%s", U.confirm_ms && now_ms() - U.confirm_ms < 4000 ? "Confirm?" : "Switch"); break;
    default: break;
    }
}

static void settings_changed(void)
{
    settings_clamp(U.set);
    U.fahrenheit = U.set->fahrenheit;
    if (U.set_changed) U.set_changed(U.set);
}

static void draw_settings_cover(void)
{
    char pos[16];
    lv_obj_clean(U.setv);
    at(U.setv, &lv_font_montserrat_48, C_DIM, 0, -40, LV_SYMBOL_SETTINGS);
    at(U.setv, &lv_font_montserrat_28, C_TEXT, 0, 20, "Settings");
    at(U.setv, &lv_font_montserrat_14, C_DIM, 0, 60, "Click to open");
    snprintf(pos, sizeof pos, "%d / %d", U.sel + 1, slot_count());
    at(U.setv, &lv_font_montserrat_14, C_DIM, 0, 126, pos);
}

static void draw_settings_list(void)
{
    int i;
    char val[40];
    lv_obj_clean(U.setv);
    at(U.setv, &lv_font_montserrat_14, C_DIM, 0, -126, "Settings");
    /* 5 visible rows, the selected one in the middle. */
    for (i = -2; i <= 2; i++) {
        int r = U.set_row + i, y = i * 40, sel = i == 0;
        lv_obj_t *l, *v;
        if (r < 0 || r >= R_COUNT) continue;
        if (sel) {
            lv_obj_t *pill = lv_obj_create(U.setv);
            lv_obj_remove_style_all(pill);
            lv_obj_set_size(pill, 260, 36);
            lv_obj_align(pill, LV_ALIGN_CENTER, 0, y);
            lv_obj_set_style_radius(pill, 18, 0);
            lv_obj_set_style_bg_color(pill, U.mode == UI_SET_EDIT ? C_EDIT : C_SURF, 0);
            lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        }
        row_value(r, val, sizeof val);
        l = at(U.setv, &lv_font_montserrat_20, sel ? C_TEXT : C_DIM, 0, y, ROW_NAMES[r]);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_width(l, 130);
        lv_obj_align(l, LV_ALIGN_CENTER, -50, y);
        v = at(U.setv, &lv_font_montserrat_20, sel && U.mode == UI_SET_EDIT ? C_LIGHT : sel ? C_TEXT : C_DIM, 0, y, val);
        if (sel) scroll_label(v); else lv_label_set_long_mode(v, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_size(v, 100, lv_font_get_line_height(&lv_font_montserrat_20));
        lv_obj_align(v, LV_ALIGN_CENTER, 65, y);
    }
    at(U.setv, &lv_font_montserrat_14, C_DIM, 0, 118,
       U.mode == UI_SET_EDIT ? "Turn to change, click to save" :
       U.set_row == R_RESTART && U.confirm_ms && now_ms() - U.confirm_ms < 4000 ? "Click again to restart" :
       U.set_row == R_STOCK && U.confirm_ms && now_ms() - U.confirm_ms < 4000 ? "Click again: back to the Nest app" :
       U.set_row == R_STOCK ? "Boot the original Nest app" : "");
}

/* The selected "< Back" button at the bottom of a page: click (or hold) goes back. */
static void back_button(lv_obj_t *parent, int y)
{
    lv_obj_t *pill = lv_obj_create(parent);
    lv_obj_remove_style_all(pill);
    lv_obj_set_size(pill, 120, 32);
    lv_obj_align(pill, LV_ALIGN_CENTER, 0, y);
    lv_obj_set_style_radius(pill, 16, 0);
    lv_obj_set_style_bg_color(pill, C_SURF, 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    at(parent, &lv_font_montserrat_20, C_TEXT, 0, y, LV_SYMBOL_LEFT "  Back");
}

/* A centred line that scrolls when it is wider than w (long network names, messages). */
static void at_scroll(lv_obj_t *parent, const lv_font_t *f, lv_color_t col, int y, int w, const char *txt)
{
    lv_obj_t *l = at(parent, f, col, 0, y, txt);
    scroll_label(l);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_size(l, w, lv_font_get_line_height(f));
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
}

static void wifi_signature(char *out, size_t cap)
{
    net_status st;
    net_get_status(&st);
    /* Strength in 10 % steps, so a flickering signal doesn't restart scrolling text. */
    snprintf(out, cap, "%d|%s|%d|%s|%d|%d|%s", st.connected, st.ssid, st.strength / 10, st.ip,
             websetup_port(), U.wifi_pin, websetup_message());
}

static void draw_wifi(void)
{
    net_status st;
    char buf[96];
    lv_obj_t *qr;
    net_get_status(&st);
    lv_obj_clean(U.setv);
    at(U.setv, &lv_font_montserrat_20, C_TEXT, 0, -122, "Wi-Fi");
    if (st.connected && st.strength >= 0) snprintf(buf, sizeof buf, "%s  %d%%", st.ssid, st.strength);
    else snprintf(buf, sizeof buf, "%s", st.connected ? st.ssid : "Not connected");
    at_scroll(U.setv, &lv_font_montserrat_14, C_DIM, -100, 200, buf);
    if (st.ip[0] && websetup_port() > 0 && U.wifi_pin >= 0) {
        snprintf(buf, sizeof buf, "http://%s:%d/", st.ip, websetup_port());
        qr = lv_qrcode_create(U.setv, 100, lv_color_hex(0x000000), lv_color_hex(0xffffff));
        lv_qrcode_update(qr, buf, strlen(buf));
        lv_obj_set_style_border_color(qr, lv_color_hex(0xffffff), 0);
        lv_obj_set_style_border_width(qr, 5, 0);
        lv_obj_align(qr, LV_ALIGN_CENTER, 0, -32);
        at(U.setv, &lv_font_montserrat_14, C_DIM, 0, 32, buf);
        snprintf(buf, sizeof buf, "PIN  %04d", U.wifi_pin);
        at(U.setv, &lv_font_montserrat_28, C_LIGHT, 0, 60, buf);
    } else {
        at(U.setv, &lv_font_montserrat_14, C_DIM, 0, -20, "Setup page unavailable");
    }
    wifi_signature(U.wifi_sig, sizeof U.wifi_sig);
    snprintf(buf, sizeof buf, "%s", websetup_message()[0] ? websetup_message() : "Scan, then enter the PIN");
    at_scroll(U.setv, &lv_font_montserrat_14, C_DIM, 88, 240, buf);
    back_button(U.setv, 120);
    U.wifi_drawn_ms = now_ms();
}

static void draw_about(void)
{
    net_status st;
    char buf[64];
    struct timespec ts;
    long up;
    net_get_status(&st);
    clock_gettime(CLOCK_MONOTONIC, &ts);
    up = ts.tv_sec;
    lv_obj_clean(U.setv);
    at(U.setv, &lv_font_montserrat_20, C_TEXT, 0, -100, "About");
    snprintf(buf, sizeof buf, "nest-ha %s", NEST_HA_VERSION);
    at(U.setv, &lv_font_montserrat_20, C_DIM, 0, -60, buf);
    snprintf(buf, sizeof buf, "IP %s", st.ip[0] ? st.ip : "--");
    at(U.setv, &lv_font_montserrat_20, C_DIM, 0, -28, buf);
    snprintf(buf, sizeof buf, "Wi-Fi %s", st.connected ? st.ssid : "off");
    at_scroll(U.setv, &lv_font_montserrat_20, C_DIM, 4, 240, buf);
    snprintf(buf, sizeof buf, "Up %ldd %ldh %ldm", up / 86400, up / 3600 % 24, up / 60 % 60);
    at(U.setv, &lv_font_montserrat_20, C_DIM, 0, 36, buf);
    back_button(U.setv, 100);
}

static void draw_settings(void)
{
    if (U.mode == UI_WIFI) draw_wifi();
    else if (U.mode == UI_ABOUT) draw_about();
    else if (U.mode == UI_SETTINGS || U.mode == UI_SET_EDIT) draw_settings_list();
    else draw_settings_cover();
}

static void wifi_open(int on)
{
    U.wifi_pin = websetup_enable(on);
}

/* Click on a settings row. */
static void settings_click(void)
{
    settings *s = U.set;
    switch (U.set_row) {
    case R_BACK:   U.mode = UI_BROWSE; break;
    case R_WIFI:   wifi_open(1); U.mode = UI_WIFI; break;
    case R_BRIGHT: U.mode = U.mode == UI_SET_EDIT ? UI_SETTINGS : UI_SET_EDIT; break;
    case R_CLICK:  s->click = (s->click + 1) % 4; settings_changed(); break;
    case R_CLOCK:  s->clock24 = !s->clock24; U.last_clock[0] = 0; settings_changed(); break;
    case R_UNITS:  s->fahrenheit = !s->fahrenheit; settings_changed(); break;
    case R_RING:   s->ring_step = s->ring_step <= 44 ? 52 : s->ring_step < 62 ? 72 : 36; settings_changed(); break;
    case R_OFF: {
        static const int opts[] = { 60, 120, 300, 600, 24 * 3600 };
        int i, n = (int)(sizeof opts / sizeof opts[0]);
        for (i = 0; i < n && opts[i] <= s->off_s; i++) ;
        s->off_s = opts[i % n];
        if (s->dim_s > s->off_s) s->dim_s = s->off_s;
        settings_changed();
        break;
    }
    case R_ABOUT:  U.mode = UI_ABOUT; break;
    case R_RESTART:
    case R_STOCK:   /* both need a second click within 4 s */
        if (U.confirm_ms && now_ms() - U.confirm_ms < 4000) {
            U.action = U.set_row == R_STOCK ? UI_ACT_STOCK : UI_ACT_REBOOT;
            U.confirm_ms = 0;
        } else U.confirm_ms = now_ms();
        break;
    default: break;
    }
}

static void settings_input(const input_event *ev)
{
    switch (U.mode) {
    case UI_SETTINGS:
        if (ev->type == EV_ROTATE) {
            U.set_row += ev->value > 0 ? 1 : -1;
            if (U.set_row < 0) U.set_row = 0;
            if (U.set_row >= R_COUNT) U.set_row = R_COUNT - 1;
            U.confirm_ms = 0;
        } else if (ev->type == EV_CLICK) {
            settings_click();
        } else if (ev->type == EV_LONG_PRESS) {
            U.mode = UI_BROWSE;
        }
        break;
    case UI_SET_EDIT:   /* brightness */
        if (ev->type == EV_ROTATE) {
            U.set->brightness += ev->value * 10;
            settings_clamp(U.set);
            disp_backlight(U.set->brightness);
        } else {
            settings_changed();      /* click or long-press: save */
            U.mode = UI_SETTINGS;
        }
        break;
    case UI_WIFI:
    case UI_ABOUT:
        if (ev->type == EV_LONG_PRESS || ev->type == EV_CLICK) {   /* click or hold: back */
            if (U.mode == UI_WIFI) wifi_open(0);
            U.mode = UI_SETTINGS;
        }
        break;
    default:
        break;
    }
    show(U.mode);
}

void ui_set_settings(settings *s, void (*changed)(const settings *s))
{
    U.set = s;
    U.set_changed = changed;
    if (s) {
        U.fahrenheit = s->fahrenheit;
        disp_backlight(s->brightness);
    }
}

ui_action ui_take_action(void)
{
    ui_action a = U.action;
    U.action = UI_ACT_NONE;
    return a;
}

static void dial_close(void);

/* ---- the thermostat dial and its mode list ----
 * Dial: turn = setpoint in the entity's step (1 °F / 0.5 °C by default). Nothing is sent
 * while turning, so the HVAC doesn't chase every notch: the pending value is drawn in the
 * accent colour and a click sets it (in a low/high range the first click moves from the
 * low to the high setpoint, the second sends both). Leaving any other way (the 10 s
 * timeout, hold for the mode list) drops the change. Hold opens the list of HVAC modes,
 * presets and fan modes the entity has. */

static void cl_load(const ui_entity *e)
{
    U.cl_t = e->cl.target;
    U.cl_lo = e->cl.low;
    U.cl_hi = e->cl.high;
}

static void climate_open(const ui_entity *e)
{
    cl_load(e);
    U.cl_sel = 0;
    U.cl_dirty = 0;
    show(UI_ADJUST);
}

static void cl_send(void)
{
    const ui_entity *e = cur_entity();
    char buf[192];
    U.cl_dirty = 0;
    if (!e || e->type != ENT_CLIMATE) return;
    if (cl_is_range(&e->cl)) {
        if (ui_cmd_climate_range(e, U.cl_lo, U.cl_hi, buf, sizeof buf) > 0) push_cmd(buf);
    } else if (cl_finite(U.cl_t) && ui_cmd_climate_temp(e, U.cl_t, buf, sizeof buf) > 0) {
        push_cmd(buf);
    }
}

static double cl_clamp(const ui_climate *c, double v, double lo, double hi)
{
    if (cl_finite(c->min) && v < c->min) v = c->min;
    if (cl_finite(c->max) && v > c->max) v = c->max;
    if (cl_finite(lo) && v < lo) v = lo;
    if (cl_finite(hi) && v > hi) v = hi;
    return v;
}

static void climate_input(const ui_entity *e, const input_event *ev)
{
    const ui_climate *c = &e->cl;
    if (ev->type == EV_ROTATE) {
        double d = ev->value * cl_step(c), gap = cl_step(c);
        if (!cl_has_setpoint(e)) { draw_entity(); return; }   /* off / fan only: nothing to set */
        if (cl_is_range(c)) {
            if (U.cl_sel == 0) U.cl_lo = cl_clamp(c, U.cl_lo + d, NAN, U.cl_hi - gap);
            else U.cl_hi = cl_clamp(c, U.cl_hi + d, U.cl_lo + gap, NAN);
        } else {
            U.cl_t = cl_clamp(c, U.cl_t + d, NAN, NAN);
        }
        U.cl_dirty = 1;
        draw_entity();
    } else if (ev->type == EV_CLICK) {
        if (cl_has_setpoint(e) && cl_is_range(c) && U.cl_sel == 0) { U.cl_sel = 1; draw_entity(); }
        else {
            if (U.cl_dirty) cl_send();               /* the click confirms */
            dial_close();
        }
    } else if (ev->type == EV_LONG_PRESS) {
        U.cl_dirty = 0;                              /* an unconfirmed change is dropped */
        cl_load(e);
        U.cl_row = 1;
        show(UI_CL_MODES);
    }
}

/* Rows of the mode list: Back, the HVAC modes, the presets, the fan modes. */
typedef struct { int kind, idx; } cl_row_t;   /* kind: 0 back, 1 mode, 2 preset, 3 fan */
#define CL_ROWS (1 + CLM_COUNT + 2 * UI_CL_NAMES)

static int cl_rows(const ui_entity *e, cl_row_t *r)
{
    int n = 0, i;
    r[n].kind = 0; r[n].idx = 0; n++;
    for (i = 0; i < CLM_COUNT; i++) if (e->cl.modes & (1u << i)) { r[n].kind = 1; r[n].idx = i; n++; }
    for (i = 0; i < e->cl.n_presets; i++) { r[n].kind = 2; r[n].idx = i; n++; }
    for (i = 0; i < e->cl.n_fans; i++) { r[n].kind = 3; r[n].idx = i; n++; }
    return n;
}

static void draw_cl_modes(void)
{
    const ui_entity *e = cur_entity();
    cl_row_t rows[CL_ROWS];
    int n, i;
    lv_obj_clean(U.clv);
    if (!e) return;
    n = cl_rows(e, rows);
    if (U.cl_row >= n) U.cl_row = n - 1;
    at_scroll(U.clv, &lv_font_montserrat_14, C_DIM, -126, 170, e->name);
    for (i = -2; i <= 2; i++) {
        int r = U.cl_row + i, y = i * 40, sel = i == 0, cur = 0;
        char name[40], pr[20];
        lv_obj_t *l, *v;
        if (r < 0 || r >= n) continue;
        if (sel) {
            lv_obj_t *pill = lv_obj_create(U.clv);
            lv_obj_remove_style_all(pill);
            lv_obj_set_size(pill, 260, 36);
            lv_obj_align(pill, LV_ALIGN_CENTER, 0, y);
            lv_obj_set_style_radius(pill, 18, 0);
            lv_obj_set_style_bg_color(pill, C_SURF, 0);
            lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        }
        switch (rows[r].kind) {
        case 0: snprintf(name, sizeof name, LV_SYMBOL_LEFT "  Back"); break;
        case 1:
            snprintf(name, sizeof name, "%s", UI_CLM_LABELS[rows[r].idx]);
            cur = !strcmp(e->state, UI_CLM_NAMES[rows[r].idx]);
            break;
        case 2:
            cl_pretty(pr, sizeof pr, e->cl.presets[rows[r].idx]);
            snprintf(name, sizeof name, "Preset: %s", pr);
            cur = !strcmp(e->cl.preset, e->cl.presets[rows[r].idx]);
            break;
        default:
            cl_pretty(pr, sizeof pr, e->cl.fans[rows[r].idx]);
            snprintf(name, sizeof name, "Fan: %s", pr);
            cur = !strcmp(e->cl.fan, e->cl.fans[rows[r].idx]);
            break;
        }
        l = at(U.clv, &lv_font_montserrat_20, cur ? C_LIGHT : sel ? C_TEXT : C_DIM, 0, y, name);
        if (sel) scroll_label(l); else lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_size(l, 190, lv_font_get_line_height(&lv_font_montserrat_20));
        lv_obj_align(l, LV_ALIGN_CENTER, -20, y);
        if (cur) {
            v = at(U.clv, &lv_font_montserrat_20, C_LIGHT, 0, y, LV_SYMBOL_OK);
            lv_obj_align(v, LV_ALIGN_CENTER, 100, y);
        }
    }
    at(U.clv, &lv_font_montserrat_14, C_DIM, 0, 118, "Click: choose  Hold: back");
}

static void cl_modes_input(const input_event *ev)
{
    const ui_entity *e = cur_entity();
    cl_row_t rows[CL_ROWS];
    char buf[192];
    int n;
    if (!e || e->type != ENT_CLIMATE) { show(UI_BROWSE); return; }
    n = cl_rows(e, rows);
    if (ev->type == EV_ROTATE) {
        U.cl_row += ev->value > 0 ? 1 : -1;
        if (U.cl_row < 0) U.cl_row = 0;
        if (U.cl_row >= n) U.cl_row = n - 1;
        draw_cl_modes();
    } else if (ev->type == EV_CLICK) {
        const cl_row_t *r = &rows[U.cl_row];
        int k = -1;
        if (r->kind == 1) k = ui_cmd_climate_named(e, "set_hvac_mode", "mode", UI_CLM_NAMES[r->idx], buf, sizeof buf);
        else if (r->kind == 2) k = ui_cmd_climate_named(e, "set_preset_mode", "preset", e->cl.presets[r->idx], buf, sizeof buf);
        else if (r->kind == 3) k = ui_cmd_climate_named(e, "set_fan_mode", "fan", e->cl.fans[r->idx], buf, sizeof buf);
        if (k > 0) push_cmd(buf);
        U.cl_sel = 0;
        show(UI_ADJUST);                           /* back to the dial; HA's state follows */
    } else if (ev->type == EV_LONG_PRESS) {
        show(UI_ADJUST);
    }
}

/* ---- the dial: one control for every device ----
 * Click a device (or a light in a room) to open it. The ring is then its dial:
 *   dimmable lights / speakers: turn = brightness / volume in 5 % steps, down to 0 = off;
 *                               from off, the first notch clockwise turns it back on
 *   on/off devices (plugs, switches, fans): clockwise = on, counter-clockwise = off
 * Long press = on/off (play/pause for speakers), short click = close. */

static void dial_open(const ui_entity *e)
{
    if (e->type == ENT_CLIMATE) { climate_open(e); return; }
    U.adj_on = e->on;
    U.adj_level = e->on ? (e->level > 0 ? e->level : 100) : 0;
    U.adj_dirty = 0;
    show(UI_ADJUST);
}

static void dial_close(void)
{
    const ui_entity *e = cur_entity();
    if (e && e->type == ENT_CLIMATE) { U.cl_dirty = 0; cl_load(e); }   /* not confirmed: dropped */
    else if (U.adj_dirty) send_level();
    show(U.focus >= 0 ? UI_ROOM : UI_BROWSE);
}

static void dial_input(const input_event *ev)
{
    const ui_entity *e = cur_entity();
    char buf[192];
    if (!e) { dial_close(); return; }
    if (e->type == ENT_CLIMATE) { climate_input(e, ev); return; }
    if (ev->type == EV_ROTATE) {
        if (!ui_entity_has_level(e)) {                       /* on/off by direction */
            int on = ev->value > 0;
            if (on != U.adj_on && ui_cmd_set_on(e, on, buf, sizeof buf) > 0) push_cmd(buf);
            U.adj_on = on;
        } else if (U.adj_level == 0 && ev->value > 0 && e->type == ENT_LIGHT) {
            /* From off: turn back on at its last brightness (HA restores it). */
            if (ui_cmd_set_on(e, 1, buf, sizeof buf) > 0) push_cmd(buf);
            U.adj_level = e->last_level > 0 ? e->last_level : 100;
            U.adj_dirty = 0;
            U.adj_last_send_ms = now_ms();
        } else {
            U.adj_level += ev->value * LEVEL_STEP;
            if (U.adj_level < 0) U.adj_level = 0;
            if (U.adj_level > 100) U.adj_level = 100;
            U.adj_dirty = 1;
        }
        draw_entity();
    } else if (ev->type == EV_LONG_PRESS) {
        if (ui_cmd_toggle(e, buf, sizeof buf) > 0) push_cmd(buf);
        if (e->type == ENT_MEDIA) { /* play/pause: volume unchanged */ }
        else if (ui_entity_has_level(e)) {
            U.adj_level = U.adj_level > 0 ? 0 : (e->last_level > 0 ? e->last_level : 100);
            U.adj_dirty = 0;
        } else {
            U.adj_on = !U.adj_on;
        }
        draw_entity();
    } else if (ev->type == EV_CLICK) {
        dial_close();
    }
}

/* ---- rooms ---- */

/* Members of the room of the selected slot: fills idx[] (max UI_MAX_ENTITIES), returns n. */
static int room_members(int *idx, int *on)
{
    slot_t s = slot_at(U.sel);
    const char *room;
    int i, n = 0;
    if (on) *on = 0;
    if (s.k != SL_ROOM || !U.model) return 0;
    room = U.model->e[s.i].room;
    for (i = 0; i < U.model->n; i++) {
        if (strcmp(U.model->e[i].room, room)) continue;
        idx[n++] = i;
        if (on && U.model->e[i].on) (*on)++;
    }
    return n;
}

static void draw_room_cover(void)
{
    int idx[UI_MAX_ENTITIES], on, n = room_members(idx, &on);
    char buf[48];
    lv_obj_t *arc;
    lv_obj_clean(U.roomv);
    arc = ring_arc(U.roomv, 296, 10);
    lv_obj_set_style_arc_color(arc, on ? C_LIGHT : C_DIM, LV_PART_INDICATOR);
    lv_arc_set_value(arc, n ? on * 100 / n : 0);
    at(U.roomv, &lv_font_montserrat_28, on ? C_LIGHT : C_DIM, 0, -70, LV_SYMBOL_HOME);
    at_scroll(U.roomv, &lv_font_montserrat_28, C_TEXT, -22, 220, n ? U.model->e[idx[0]].room : "");   /* inside the ring */
    if (on == 0) snprintf(buf, sizeof buf, "All off");
    else if (on == n) snprintf(buf, sizeof buf, "All on");
    else snprintf(buf, sizeof buf, "%d of %d on", on, n);
    at(U.roomv, &lv_font_montserrat_20, C_DIM, 0, 18, buf);
    at(U.roomv, &lv_font_montserrat_14, C_DIM, 0, 74, "Click to open");
    snprintf(buf, sizeof buf, "%d / %d", U.sel + 1, slot_count());
    at(U.roomv, &lv_font_montserrat_14, C_DIM, 0, 122, buf);
}

static void draw_room_list(void)
{
    int idx[UI_MAX_ENTITIES], on, n = room_members(idx, &on), i;
    char st[32];
    lv_obj_clean(U.roomv);
    if (!n) return;
    at_scroll(U.roomv, &lv_font_montserrat_14, C_DIM, -126, 170, U.model->e[idx[0]].room);
    if (U.room_row > n + 1) U.room_row = n + 1;
    for (i = -2; i <= 2; i++) {
        int r = U.room_row + i, y = i * 40, sel = i == 0;
        const char *name, *val;
        lv_obj_t *l, *v;
        if (r < 0 || r > n + 1) continue;
        if (sel) {
            lv_obj_t *pill = lv_obj_create(U.roomv);
            lv_obj_remove_style_all(pill);
            lv_obj_set_size(pill, 260, 36);
            lv_obj_align(pill, LV_ALIGN_CENTER, 0, y);
            lv_obj_set_style_radius(pill, 18, 0);
            lv_obj_set_style_bg_color(pill, C_SURF, 0);
            lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        }
        if (r == 0) { name = LV_SYMBOL_LEFT "  Back"; val = ""; }
        else if (r == 1) { name = "All lights"; val = on ? "Turn off" : "Turn on"; }
        else {
            const ui_entity *x = &U.model->e[idx[r - 2]];
            name = x->name;
            /* Compact: "70%", "On" or "Off", so names get the room. */
            if (x->known && x->on && x->level > 0 && x->type == ENT_LIGHT) snprintf(st, sizeof st, "%d%%", x->level);
            else if (x->known) snprintf(st, sizeof st, "%s", x->on ? "On" : "Off");
            else snprintf(st, sizeof st, "...");
            val = st;
        }
        l = at(U.roomv, &lv_font_montserrat_20, sel ? C_TEXT : C_DIM, 0, y, name);
        if (sel) scroll_label(l); else lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_size(l, 175, lv_font_get_line_height(&lv_font_montserrat_20));
        lv_obj_align(l, LV_ALIGN_CENTER, -32, y);
        v = at(U.roomv, &lv_font_montserrat_20,
               r > 1 && U.model->e[idx[r - 2]].on ? C_LIGHT : sel ? C_TEXT : C_DIM, 0, y, val);
        lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_size(v, r == 1 ? 100 : 60, lv_font_get_line_height(&lv_font_montserrat_20));
        lv_obj_align(v, LV_ALIGN_CENTER, r == 1 ? 70 : 90, y);
    }
}

/* "All lights": everything off if any light is on, otherwise everything on. */
static void room_all(void)
{
    int idx[UI_MAX_ENTITIES], on, n = room_members(idx, &on), i;
    char buf[192];
    for (i = 0; i < n; i++) {
        const ui_entity *e = &U.model->e[idx[i]];
        if (on ? !e->on : e->on) continue;
        if (ui_cmd_set_on(e, !on, buf, sizeof buf) > 0) push_cmd(buf);
    }
}

static void room_input(const input_event *ev)
{
    int idx[UI_MAX_ENTITIES], n = room_members(idx, NULL);
    {
        if (ev->type == EV_ROTATE) {
            U.room_row += ev->value > 0 ? 1 : -1;
            if (U.room_row < 0) U.room_row = 0;
            if (U.room_row > n + 1) U.room_row = n + 1;
            show(UI_ROOM);
        } else if (ev->type == EV_CLICK) {
            if (U.room_row == 0) show(UI_BROWSE);                 /* Back */
            else if (U.room_row == 1) { room_all(); show(UI_ROOM); }
            else { U.focus = idx[U.room_row - 2]; dial_open(&U.model->e[U.focus]); }
        } else if (ev->type == EV_LONG_PRESS) {
            show(UI_BROWSE);
        }
    }
}

/* Show the view for the selected slot. */
static void draw_slot(void)
{
    slot_t s = slot_at(U.sel);
    slot_key(s, U.sel_key, sizeof U.sel_key);
    lv_obj_add_flag(U.ent, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(U.fcv, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(U.pgv, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(U.setv, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(U.roomv, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(U.clv, LV_OBJ_FLAG_HIDDEN);
    if (s.i < 0) return;
    if (U.mode == UI_CL_MODES) { lv_obj_clear_flag(U.clv, LV_OBJ_FLAG_HIDDEN); draw_cl_modes(); return; }
    if (s.k == SL_ROOM && U.focus < 0) {
        lv_obj_clear_flag(U.roomv, LV_OBJ_FLAG_HIDDEN);
        if (U.mode == UI_ROOM) draw_room_list(); else draw_room_cover();
        return;
    }
    if (s.k == SL_SETTINGS) { lv_obj_clear_flag(U.setv, LV_OBJ_FLAG_HIDDEN); draw_settings(); return; }
    if (s.k == SL_FORECAST) { lv_obj_clear_flag(U.fcv, LV_OBJ_FLAG_HIDDEN); draw_forecast(); }
    else if (s.k == SL_PAGE) { lv_obj_clear_flag(U.pgv, LV_OBJ_FLAG_HIDDEN); draw_page(s.i); }
    else { lv_obj_clear_flag(U.ent, LV_OBJ_FLAG_HIDDEN); draw_entity(); }   /* incl. a room's light */
}

static void show(ui_mode m)
{
    int n = slot_count();
    if (m != UI_HOME && n == 0) m = UI_HOME;
    if (U.sel >= n) U.sel = n ? n - 1 : 0;
    if (m == UI_ADJUST && !cur_entity()) m = UI_BROWSE;
    if (m == UI_CL_MODES && (!cur_entity() || cur_entity()->type != ENT_CLIMATE)) m = UI_BROWSE;
    if (m >= UI_SETTINGS && slot_at(U.sel).k != SL_SETTINGS) m = UI_BROWSE;
    if (m == UI_ROOM && slot_at(U.sel).k != SL_ROOM) m = UI_BROWSE;
    if (m != UI_ADJUST && m != UI_CL_MODES) U.focus = -1;   /* leaving a room's light */
    if (U.mode == UI_WIFI && m != UI_WIFI) wifi_open(0);   /* leaving Wi-Fi closes the setup page */
    U.mode = m;
    if (m == UI_HOME) {
        lv_obj_clear_flag(U.home, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(U.ent, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(U.fcv, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(U.pgv, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(U.setv, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(U.roomv, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(U.clv, LV_OBJ_FLAG_HIDDEN);
        draw_home();
    } else {
        lv_obj_add_flag(U.home, LV_OBJ_FLAG_HIDDEN);
        draw_slot();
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
    const ui_entity *e = cur_entity();
    if (e && ui_cmd_set_level(e, U.adj_level, buf, sizeof buf) > 0)
        push_cmd(buf);
    U.adj_dirty = 0;
    U.adj_last_send_ms = now_ms();
}

/* ---- input ---- */

static int wake(void)
{
    int was_off = disp_backlight_pct() == 0;
    U.last_input_ms = now_ms();
    if (was_off) { LOGI("ui: screen on (ring)"); disp_wake(); }
    disp_backlight(BL_ACTIVE);
    return was_off;
}

void ui_on_presence(void)
{
    if (!U.open) return;
    if (disp_backlight_pct() < BL_ACTIVE) {
        if (disp_backlight_pct() == 0) { LOGI("ui: screen on (motion)"); disp_wake(); }
        disp_backlight(BL_ACTIVE);
        U.last_input_ms = now_ms() - IDLE_DIM_MS + 10000; /* stay lit ~10 s, then dim again */
    }
}

void ui_on_input(const input_event *ev)
{
    const ui_entity *e;
    char buf[192];
    int n = slot_count();
    if (!U.open || ev->type == EV_NONE) return;
    if (wake()) return; /* screen was off: this input only wakes it */

    if (U.mode >= UI_SETTINGS) { settings_input(ev); return; }
    if (U.mode == UI_ROOM) { room_input(ev); return; }
    if (U.mode == UI_CL_MODES) { cl_modes_input(ev); return; }

    switch (U.mode) {
    case UI_HOME:
        if (ev->type == EV_ROTATE && n) { U.sel = ev->value > 0 ? 0 : n - 1; show(UI_BROWSE); }
        break;
    case UI_BROWSE:
        if (ev->type == EV_ROTATE) {
            /* Home sits between the last stop (Settings) and the first one: it is part of
             * the rotation but not a numbered stop. */
            int next = U.sel + (ev->value > 0 ? 1 : -1);
            if (n == 0 || next < 0 || next >= n) { show(UI_HOME); break; }
            U.sel = next;
            draw_slot();
        } else if (ev->type == EV_CLICK) {
            if (slot_at(U.sel).k == SL_SETTINGS) { U.set_row = R_WIFI; show(UI_SETTINGS); break; }
            if (slot_at(U.sel).k == SL_ROOM) { U.room_row = 1; U.focus = -1; show(UI_ROOM); break; }
            if (!(e = cur_entity())) break;      /* forecast / lists: nothing to control */
            if (e->type == ENT_SCENE) { if (ui_cmd_toggle(e, buf, sizeof buf) > 0) push_cmd(buf); }
            else if (e->type != ENT_OTHER) dial_open(e);
        } else if (ev->type == EV_LONG_PRESS) {
            show(UI_HOME);
        }
        break;
    case UI_ADJUST:
        dial_input(ev);
        break;
    default:            /* settings modes are handled above */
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
    U.focus = -1;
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

/* A new theme: recolour what is built once, then redraw the current screen. */
static void apply_theme(const ui_theme *t)
{
    lv_obj_t *dim[] = { U.clock, U.temp_unit, U.hum, U.outside, U.hilo, U.hint,
                        U.e_icon, U.e_state, U.e_hint, U.e_pos };
    lv_obj_t *text[] = { U.temp, U.e_name, U.e_level };
    size_t i;
    palette_from(t);
    lv_obj_set_style_bg_color(lv_scr_act(), C_BG, 0);
    for (i = 0; i < sizeof dim / sizeof dim[0]; i++) lv_obj_set_style_text_color(dim[i], C_DIM, 0);
    for (i = 0; i < sizeof text / sizeof text[0]; i++) lv_obj_set_style_text_color(text[i], C_TEXT, 0);
    lv_obj_set_style_arc_color(U.e_arc, C_FAINT, LV_PART_MAIN);
    U.wx_drawn[0] = 0;                         /* the sky blends into the new background */
    if (U.mode == UI_HOME) draw_home(); else show(U.mode);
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
        if (U.model->theme_version != P.ver) { P.ver = U.model->theme_version; apply_theme(&U.model->theme); }
        if (U.mode != UI_HOME) {
            /* The rotation may have changed (new layout, entities, pages): stay on the
             * same screen wherever it moved to, or go home if it is gone. */
            slot_t s[MAX_SLOTS];
            char key[96];
            int n = build_slots(s), i, found = -1;
            for (i = 0; i < n && found < 0; i++) { slot_key(s[i], key, sizeof key); if (!strcmp(key, U.sel_key)) found = i; }
            if (found >= 0) U.sel = found;
            if (n == 0 || found < 0) show(UI_HOME);
            else if (U.mode == UI_BROWSE || U.mode == UI_ROOM || U.mode == UI_CL_MODES) show(U.mode);
            else if (U.mode == UI_ADJUST && cur_entity() && cur_entity()->type == ENT_CLIMATE) {
                if (!U.cl_dirty) cl_load(cur_entity());   /* follow HA unless a change is pending */
                draw_entity();
            }
            else if (U.mode == UI_ADJUST && !U.adj_dirty && idle > 1500) {
                /* Nothing pending: follow what HA reports (e.g. the restored brightness). */
                const ui_entity *e = cur_entity();
                if (e) { U.adj_on = e->on; U.adj_level = e->on ? (e->level > 0 ? e->level : 100) : 0; draw_entity(); }
            }
        } else {
            draw_home();
        }
    }
    if (U.mode == UI_HOME && U.sensors_ver != U.drawn_sensors_ver) draw_home();

    if (U.mode == UI_ADJUST) {
        if (U.adj_dirty && now - U.adj_last_send_ms >= LEVEL_SEND_MS) send_level();
        if (idle > ADJUST_IDLE_MS) dial_close();
    }
    if (U.mode == UI_CL_MODES && idle > ADJUST_IDLE_MS) dial_close();
    if (U.mode == UI_WIFI && now - U.wifi_drawn_ms > 3000) {             /* status / message */
        char sig[sizeof U.wifi_sig];
        wifi_signature(sig, sizeof sig);
        if (strcmp(sig, U.wifi_sig)) draw_wifi();
        else U.wifi_drawn_ms = now;
    }
    if (U.confirm_ms && now - U.confirm_ms >= 4000) {       /* Restart not confirmed in time */
        U.confirm_ms = 0;
        if (U.mode == UI_SETTINGS) draw_settings();
    }
    if (U.mode != UI_HOME && idle > (U.mode == UI_WIFI ? IDLE_WIFI_MS : IDLE_HOME_MS)) show(UI_HOME);
    if (U.mode == UI_WIFI) { /* keep the screen lit while setting up Wi-Fi */ }
    else if (idle > IDLE_OFF_MS) {
        if (disp_backlight_pct() != 0) LOGI("ui: screen off (idle)");
        disp_backlight(0);
    }
    else if (idle > IDLE_DIM_MS && disp_backlight_pct() > BL_DIM) disp_backlight(BL_DIM);

    draw_clock();
    lv_timer_handler();
}

void ui_force(ui_mode mode, int sel)
{
    const ui_entity *e;
    U.sel = sel;
    if (mode == UI_WIFI) wifi_open(1);
    if (mode == UI_ADJUST && (e = cur_entity())) {
        U.adj_on = e->on;
        U.adj_level = e->level >= 0 ? e->level : 50;
    }
    if ((mode == UI_ADJUST || mode == UI_CL_MODES) && (e = cur_entity()) && e->type == ENT_CLIMATE) {
        cl_load(e);
        U.cl_sel = 0;
        U.cl_dirty = 0;
        U.cl_row = 1;
    }
    show(mode);
    lv_refr_now(NULL);
}

void ui_force_setting_row(int row) { U.set_row = row; show(U.mode); lv_refr_now(NULL); }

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
