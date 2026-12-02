/* HA entity model for the screen; see ui_model.h. */
#include "ui_model.h"
#include "json.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

void ui_theme_default(ui_theme *t)
{
    memset(t, 0, sizeof *t);
    snprintf(t->name, sizeof t->name, "Classic");
    t->bg = 0x000000;
    t->surface = 0x2a2f38;
    t->text = 0xf2f2f2;
    t->dim = 0x8a8a8a;
    t->faint = 0x2a2a2a;
    t->accent = 0xffb030;
    t->light = 0;
}

void ui_model_init(ui_model *m)
{
    memset(m, 0, sizeof *m);
    m->wx.temp = m->wx.high = m->wx.low = NAN;
    ui_theme_default(&m->theme);
}

/* "#rrggbb" or "rrggbb" -> 0xRRGGBB. Returns 0 on success. */
static int parse_hex_color(const char *s, unsigned *out)
{
    unsigned v = 0;
    int i;
    if (*s == '#') s++;
    for (i = 0; i < 6; i++) {
        char c = s[i];
        unsigned d;
        if (c >= '0' && c <= '9') d = (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (unsigned)(c - 'A' + 10);
        else return -1;
        v = v * 16 + d;
    }
    if (s[6]) return -1;
    *out = v;
    return 0;
}

int ui_model_set_theme(ui_model *m, const char *json, size_t len)
{
    static const char *const keys[] = { "bg", "surface", "text", "dim", "faint", "accent" };
    ui_theme t;
    unsigned *slots[6];
    const char *v;
    size_t vl, k = 0;
    int i;
    ui_theme_default(&t);
    while (k < len && (json[k] == ' ' || json[k] == '\n' || json[k] == '\r' || json[k] == '\t')) k++;
    if (k < len) {
        if (json[k] != '{') return -1;
        slots[0] = &t.bg; slots[1] = &t.surface; slots[2] = &t.text;
        slots[3] = &t.dim; slots[4] = &t.faint; slots[5] = &t.accent;
        for (i = 0; i < 6; i++) {
            char buf[16];
            unsigned c;
            if (json_get_str(json, len, keys[i], buf, sizeof buf) == 0 && parse_hex_color(buf, &c) == 0)
                *slots[i] = c;
        }
        if (json_get_str(json, len, "name", t.name, sizeof t.name) != 0) snprintf(t.name, sizeof t.name, "Custom");
        t.light = json_find(json, len, "light", &v, &vl) == 'b' && vl == 4 && !memcmp(v, "true", 4);
    }
    if (memcmp(&t, &m->theme, sizeof t)) {
        m->theme = t;
        m->theme_version++;
        m->version++;
    }
    return 0;
}

int ui_model_set_weather(ui_model *m, const char *json, size_t len)
{
    ui_weather w;
    char unit[8];
    const char *v;
    size_t vl;
    memset(&w, 0, sizeof w);
    if (json_get_str(json, len, "condition", w.condition, sizeof w.condition) != 0 || !w.condition[0])
        return -1;
    if (json_get_num(json, len, "temperature", &w.temp) != 0) w.temp = NAN;
    if (json_get_num(json, len, "high", &w.high) != 0) w.high = NAN;
    if (json_get_num(json, len, "low", &w.low) != 0) w.low = NAN;
    w.fahrenheit = json_get_str(json, len, "unit", unit, sizeof unit) == 0 && strchr(unit, 'F') != NULL;
    w.night = !strcmp(w.condition, "clear-night") ||
              (json_find(json, len, "night", &v, &vl) == 'b' && vl == 4 && !memcmp(v, "true", 4));
    w.known = 1;
    m->wx = w;
    m->version++;
    return 0;
}

static ent_type type_from_str(const char *t)
{
    if (!strcmp(t, "light")) return ENT_LIGHT;
    if (!strcmp(t, "switch") || !strcmp(t, "fan") || !strcmp(t, "input_boolean")) return ENT_SWITCH;
    if (!strcmp(t, "media_player")) return ENT_MEDIA;
    if (!strcmp(t, "scene") || !strcmp(t, "script")) return ENT_SCENE;
    if (!strcmp(t, "climate")) return ENT_CLIMATE;
    return ENT_OTHER;
}

const char *const UI_CLM_NAMES[CLM_COUNT] = { "off", "heat", "cool", "heat_cool", "auto", "dry", "fan_only" };
const char *const UI_CLM_LABELS[CLM_COUNT] = { "Off", "Heat", "Cool", "Heat/Cool", "Auto", "Dry", "Fan" };

int ui_clm_index(const char *mode)
{
    int i;
    for (i = 0; i < CLM_COUNT; i++)
        if (!strcmp(mode, UI_CLM_NAMES[i])) return i;
    return -1;
}

static double num_or_nan(const char *js, size_t len, const char *key);

/* Strings of a JSON array into names[max][16]; returns the count. */
static int str_array(const char *js, size_t len, const char *key, char names[][16], int max)
{
    const char *arr, *el;
    size_t alen, ellen, pos = 0;
    int n = 0;
    if (json_find(js, len, key, &arr, &alen) != 'a') return 0;
    while (n < max && json_array_next(arr, alen, &pos, &el, &ellen)) {
        size_t k;
        if (ellen < 2 || el[0] != '"') continue;
        k = ellen - 2 < 15 ? ellen - 2 : 15;
        memcpy(names[n], el + 1, k);
        names[n][k] = 0;
        n++;
    }
    return n;
}

static void parse_climate(ui_climate *c, const char *js, size_t len)
{
    char modes[CLM_COUNT + 2][16], unit[4];
    int n, i;
    memset(c, 0, sizeof *c);
    c->cur = num_or_nan(js, len, "cur");
    c->target = num_or_nan(js, len, "target");
    c->low = num_or_nan(js, len, "low");
    c->high = num_or_nan(js, len, "high");
    c->min = num_or_nan(js, len, "min");
    c->max = num_or_nan(js, len, "max");
    c->step = num_or_nan(js, len, "step");
    c->hum = num_or_nan(js, len, "hum");
    c->fahrenheit = json_get_str(js, len, "unit", unit, sizeof unit) == 0 && unit[0] == 'F';
    if (json_get_str(js, len, "action", c->action, sizeof c->action) != 0) c->action[0] = 0;
    n = str_array(js, len, "modes", modes, CLM_COUNT + 2);
    for (i = 0; i < n; i++) {
        int k = ui_clm_index(modes[i]);
        if (k >= 0) c->modes |= 1u << k;
    }
    if (json_get_str(js, len, "preset", c->preset, sizeof c->preset) != 0) c->preset[0] = 0;
    c->n_presets = str_array(js, len, "presets", c->presets, UI_CL_NAMES);
    if (json_get_str(js, len, "fan", c->fan, sizeof c->fan) != 0) c->fan[0] = 0;
    c->n_fans = str_array(js, len, "fans", c->fans, UI_CL_NAMES);
    c->known = 1;
}

static ent_type type_from_id(const char *id)
{
    char dom[32];
    const char *dot = strchr(id, '.');
    size_t n = dot ? (size_t)(dot - id) : 0;
    if (n == 0 || n >= sizeof dom) return ENT_OTHER;
    memcpy(dom, id, n);
    dom[n] = 0;
    return type_from_str(dom);
}

int ui_model_set_config(ui_model *m, const char *json, size_t len)
{
    ui_model old = *m;
    size_t pos = 0, ellen;
    const char *el;
    int n = 0, i;

    /* Accept a bare array or {"entities":[...]} */
    {
        const char *arr;
        size_t alen;
        if (json_find(json, len, "entities", &arr, &alen) == 'a') { json = arr; len = alen; }
    }
    {
        size_t k = 0;
        while (k < len && (json[k] == ' ' || json[k] == '\n' || json[k] == '\r' || json[k] == '\t')) k++;
        if (k >= len || json[k] != '[') return -1;
    }

    memset(m->e, 0, sizeof m->e);
    while (n < UI_MAX_ENTITIES && json_array_next(json, len, &pos, &el, &ellen)) {
        ui_entity *e = &m->e[n];
        char t[24];
        if (json_get_str(el, ellen, "id", e->id, sizeof e->id) != 0 || !strchr(e->id, '.')) continue;
        if (json_get_str(el, ellen, "room", e->room, sizeof e->room) != 0) e->room[0] = 0;
        if (json_get_str(el, ellen, "name", e->name, sizeof e->name) != 0)
            snprintf(e->name, sizeof e->name, "%s", strchr(e->id, '.') + 1);
        e->type = json_get_str(el, ellen, "type", t, sizeof t) == 0 ? type_from_str(t) : type_from_id(e->id);
        e->level = -1;
        e->dimmable = 1;
        for (i = 0; i < old.n; i++) {
            if (!strcmp(old.e[i].id, e->id)) {
                e->known = old.e[i].known;
                e->on = old.e[i].on;
                e->level = old.e[i].level;
                e->last_level = old.e[i].last_level;
                e->dimmable = old.e[i].dimmable;
                memcpy(e->state, old.e[i].state, sizeof e->state);
                break;
            }
        }
        n++;
    }
    m->n = n;
    m->version++;
    return n;
}

static double num_or_nan(const char *js, size_t len, const char *key)
{
    double v;
    return json_get_num(js, len, key, &v) == 0 ? v : NAN;
}

int ui_model_set_forecast(ui_model *m, const char *json, size_t len)
{
    ui_forecast f;
    const char *arr, *el;
    size_t alen, pos, ellen;
    char unit[8];
    memset(&f, 0, sizeof f);
    if (json_find(json, len, "days", &arr, &alen) != 'a') return -1;
    f.fahrenheit = json_get_str(json, len, "unit", unit, sizeof unit) == 0 && strchr(unit, 'F') != NULL;
    pos = 0;
    while (f.n_days < UI_FC_DAYS && json_array_next(arr, alen, &pos, &el, &ellen)) {
        ui_fc_day *d = &f.d[f.n_days];
        double r;
        if (json_get_str(el, ellen, "day", d->day, sizeof d->day) != 0) continue;
        if (json_get_str(el, ellen, "cond", d->cond, sizeof d->cond) != 0) d->cond[0] = 0;
        d->hi = num_or_nan(el, ellen, "hi");
        d->lo = num_or_nan(el, ellen, "lo");
        r = num_or_nan(el, ellen, "rain");
        d->rain = r == r ? (int)(r + 0.5) : -1;
        f.n_days++;
    }
    if (json_find(json, len, "hours", &arr, &alen) == 'a') {
        pos = 0;
        while (f.n_hours < UI_FC_HOURS && json_array_next(arr, alen, &pos, &el, &ellen)) {
            ui_fc_hour *h = &f.h[f.n_hours];
            if (json_get_str(el, ellen, "time", h->time, sizeof h->time) != 0) continue;
            if (json_get_str(el, ellen, "cond", h->cond, sizeof h->cond) != 0) h->cond[0] = 0;
            h->temp = num_or_nan(el, ellen, "temp");
            f.n_hours++;
        }
    }
    f.known = 1;
    m->fc = f;
    m->version++;
    return 0;
}

int ui_model_set_pages(ui_model *m, const char *json, size_t len)
{
    size_t pos = 0, ellen, k = 0;
    const char *el;
    int n = 0;
    while (k < len && (json[k] == ' ' || json[k] == '\n' || json[k] == '\r' || json[k] == '\t')) k++;
    if (k >= len || json[k] != '[') return -1;
    memset(m->pages, 0, sizeof m->pages);
    while (n < UI_MAX_PAGES && json_array_next(json, len, &pos, &el, &ellen)) {
        ui_page *pg = &m->pages[n];
        const char *arr, *it;
        size_t alen, ipos = 0, itlen;
        if (json_get_str(el, ellen, "title", pg->title, sizeof pg->title) != 0) continue;
        if (json_get_str(el, ellen, "id", pg->id, sizeof pg->id) != 0) pg->id[0] = 0;
        if (json_find(el, ellen, "items", &arr, &alen) == 'a') {
            while (pg->n < UI_PAGE_ITEMS && json_array_next(arr, alen, &ipos, &it, &itlen)) {
                ui_page_item *x = &pg->it[pg->n];
                if (json_get_str(it, itlen, "label", x->label, sizeof x->label) != 0) continue;
                if (json_get_str(it, itlen, "value", x->value, sizeof x->value) != 0) x->value[0] = 0;
                pg->n++;
            }
        }
        n++;
    }
    m->n_pages = n;
    m->version++;
    return 0;
}

int ui_model_set_layout(ui_model *m, const char *json, size_t len)
{
    ui_layout l;
    const char *arr, *el;
    size_t alen, ellen, pos = 0, k = 0;
    memset(&l, 0, sizeof l);
    while (k < len && (json[k] == ' ' || json[k] == '\n' || json[k] == '\r' || json[k] == '\t')) k++;
    if (k >= len) {                                   /* cleared: back to the derived rotation */
        memset(&m->layout, 0, sizeof m->layout);
        m->version++;
        return 0;
    }
    if (json[k] != '{' || json_find(json, len, "screens", &arr, &alen) != 'a') return -1;
    /* "version" is informational: a newer schema is read as far as we understand it. */
    if (json_get_str(json, len, "theme", l.theme, sizeof l.theme) != 0) l.theme[0] = 0;
    while (l.n < UI_MAX_SCREENS && json_array_next(arr, alen, &pos, &el, &ellen)) {
        ui_screen *s = &l.s[l.n];
        char type[16];
        if (json_get_str(el, ellen, "type", type, sizeof type) != 0) continue;
        if (!strcmp(type, "forecast")) s->type = SCR_FORECAST;
        else if (!strcmp(type, "page") && json_get_str(el, ellen, "id", s->key, sizeof s->key) == 0) s->type = SCR_PAGE;
        else if (!strcmp(type, "entity") && json_get_str(el, ellen, "entity_id", s->key, sizeof s->key) == 0) s->type = SCR_ENTITY;
        else if (!strcmp(type, "room") && json_get_str(el, ellen, "name", s->key, sizeof s->key) == 0) s->type = SCR_ROOM;
        else continue;                                /* unknown type or missing key */
        if (!s->key[0] && s->type != SCR_FORECAST) continue;
        l.n++;
    }
    l.known = 1;
    m->layout = l;
    m->version++;
    return l.n;
}

int ui_model_set_state(ui_model *m, const char *entity_id, const char *json, size_t len)
{
    int i;
    for (i = 0; i < m->n; i++) {
        ui_entity *e = &m->e[i];
        double lv;
        if (strcmp(e->id, entity_id)) continue;
        if (json_get_str(json, len, "state", e->state, sizeof e->state) != 0) {
            /* Plain payload: "on" / "off" / "playing" ... */
            size_t k = len < sizeof e->state - 1 ? len : sizeof e->state - 1;
            memcpy(e->state, json, k);
            e->state[k] = 0;
        }
        e->on = !strcmp(e->state, "on") || !strcmp(e->state, "playing") || !strcmp(e->state, "open");
        if (e->type == ENT_CLIMATE) {
            const char *cv;
            size_t cl;
            e->on = ui_clm_index(e->state) > CLM_OFF;
            if (json_find(json, len, "climate", &cv, &cl) == 'o') parse_climate(&e->cl, cv, cl);
        }
        if (json_get_num(json, len, "level", &lv) == 0) {
            if (lv < 0) lv = 0;
            if (lv > 100) lv = 100;
            e->level = (int)(lv + 0.5);
            if (e->level > 0) e->last_level = e->level;
        }
        {
            const char *dv;
            size_t dl;
            if (json_find(json, len, "dim", &dv, &dl) == 'b') e->dimmable = dl == 4 && !memcmp(dv, "true", 4);
        }
        e->known = 1;
        m->version++;
        return 0;
    }
    return -1;
}

int ui_entity_has_level(const ui_entity *e)
{
    return (e->type == ENT_LIGHT && e->dimmable) || e->type == ENT_MEDIA;
}

static int cmd(const ui_entity *e, const char *action, int level, char *out, size_t cap)
{
    char id[96];
    int n;
    if (json_put_str(id, sizeof id, e->id) < 0) return -1;
    if (level >= 0)
        n = snprintf(out, cap, "{\"entity_id\":%s,\"action\":\"%s\",\"level\":%d}", id, action, level);
    else
        n = snprintf(out, cap, "{\"entity_id\":%s,\"action\":\"%s\"}", id, action);
    return (n < 0 || (size_t)n >= cap) ? -1 : n;
}

int ui_cmd_toggle(const ui_entity *e, char *out, size_t cap)
{
    if (e->type == ENT_OTHER) return -1;
    return cmd(e, e->type == ENT_SCENE ? "activate" : "toggle", -1, out, cap);
}

int ui_cmd_set_level(const ui_entity *e, int level, char *out, size_t cap)
{
    if (!ui_entity_has_level(e)) return -1;
    if (level < 0) level = 0;
    if (level > 100) level = 100;
    return cmd(e, "set_level", level, out, cap);
}

int ui_cmd_set_on(const ui_entity *e, int on, char *out, size_t cap)
{
    if (e->type == ENT_OTHER || e->type == ENT_SCENE) return -1;
    return cmd(e, on ? "turn_on" : "turn_off", -1, out, cap);
}

/* "70" / "70.5": one decimal only when it isn't whole. */
static void fmt_deg(char *out, size_t cap, double v)
{
    long tenths = (long)((v < 0 ? -v : v) * 10.0 + 0.5);   /* no lrint(): broken on the Nest */
    if (tenths % 10) snprintf(out, cap, "%s%ld.%ld", v < 0 ? "-" : "", tenths / 10, tenths % 10);
    else snprintf(out, cap, "%s%ld", v < 0 ? "-" : "", tenths / 10);
}

int ui_cmd_climate_temp(const ui_entity *e, double t, char *out, size_t cap)
{
    char id[96], v[48];
    int n;
    if (e->type != ENT_CLIMATE || json_put_str(id, sizeof id, e->id) < 0) return -1;
    fmt_deg(v, sizeof v, t);
    n = snprintf(out, cap, "{\"entity_id\":%s,\"action\":\"set_temperature\",\"temperature\":%s}", id, v);
    return (n < 0 || (size_t)n >= cap) ? -1 : n;
}

int ui_cmd_climate_range(const ui_entity *e, double low, double high, char *out, size_t cap)
{
    char id[96], lo[48], hi[48];
    int n;
    if (e->type != ENT_CLIMATE || json_put_str(id, sizeof id, e->id) < 0) return -1;
    fmt_deg(lo, sizeof lo, low);
    fmt_deg(hi, sizeof hi, high);
    n = snprintf(out, cap, "{\"entity_id\":%s,\"action\":\"set_temperature\",\"low\":%s,\"high\":%s}", id, lo, hi);
    return (n < 0 || (size_t)n >= cap) ? -1 : n;
}

int ui_cmd_climate_named(const ui_entity *e, const char *action, const char *key, const char *value,
                         char *out, size_t cap)
{
    char id[96], v[48];
    int n;
    if (e->type != ENT_CLIMATE || json_put_str(id, sizeof id, e->id) < 0 || json_put_str(v, sizeof v, value) < 0)
        return -1;
    n = snprintf(out, cap, "{\"entity_id\":%s,\"action\":\"%s\",\"%s\":%s}", id, action, key, v);
    return (n < 0 || (size_t)n >= cap) ? -1 : n;
}

const char *ui_entity_state_text(const ui_entity *e, char *buf, size_t cap)
{
    if (e->type == ENT_SCENE) snprintf(buf, cap, "Scene");
    else if (e->type == ENT_CLIMATE && e->known && ui_clm_index(e->state) >= 0)
        snprintf(buf, cap, "%s", UI_CLM_LABELS[ui_clm_index(e->state)]);
    else if (!e->known) snprintf(buf, cap, "...");
    else if (!strcmp(e->state, "unavailable") || !strcmp(e->state, "unknown")) snprintf(buf, cap, "Unavailable");
    else if (e->type == ENT_MEDIA) snprintf(buf, cap, "%s", e->on ? "Playing" : (!strcmp(e->state, "off") ? "Off" : "Paused"));
    else if (e->on && e->level >= 0 && e->type == ENT_LIGHT) snprintf(buf, cap, "On  %d%%", e->level);
    else snprintf(buf, cap, "%s", e->on ? "On" : "Off");
    return buf;
}
