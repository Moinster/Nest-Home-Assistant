/* HA entities shown on the Nest's screen, and the commands the ring sends back.
 * No LVGL here, so it is unit-tested on the PC (tests/test_ui_model.c).
 *
 * MQTT topics (base = nest_ha/<node_id>), see docs/ui.md:
 *   <base>/ui/entities          HA -> Nest, retained: [{"id":"light.kitchen","name":"Kitchen"}, ...]
 *                               optional "type" (default from the id's domain) and "room"
 *                               (entities with the same room share one Room screen)
 *   <base>/ui/state/<entity_id> HA -> Nest: {"state":"on","level":60,"dim":true}
 *                               level 0..100 and dim (light can dim) optional
 *   <base>/ui/weather           HA -> Nest, retained: {"condition":"rainy","temperature":43,
 *                               "unit":"F","high":50,"low":38,"night":false}  (HA condition names)
 *   <base>/ui/forecast          HA -> Nest, retained: {"unit":"F",
 *                               "days":[{"day":"Tue","cond":"rainy","hi":47,"lo":36,"rain":60}, ...],
 *                               "hours":[{"time":"4 PM","cond":"cloudy","temp":44}, ...]}
 *   <base>/ui/pages             HA -> Nest, retained: [{"id":"calendar","title":"Calendar",
 *                               "items":[{"label":"Dentist","value":"Today 3:00 PM"}, ...]}, ...]
 *                               (calendar events, "glance" sensor values; shown in this order)
 *   <base>/ui/layout            HA -> Nest, retained: the ring rotation, in order:
 *                               {"version":1,"theme":null,"screens":[{"type":"forecast"},
 *                               {"type":"page","id":"calendar"},{"type":"entity","entity_id":"light.x"},
 *                               {"type":"room","name":"Kitchen"}]}  (Home and Settings are implicit.)
 *                               Without one, the rotation comes from entities + pages as before.
 *   <base>/ui/theme             HA -> Nest, retained: colours as "#rrggbb":
 *                               {"version":1,"name":"Midnight","bg":"#050b18","surface":"#1a2740",
 *                               "text":"#e8eefc","dim":"#7f8fb0","faint":"#1a2436","accent":"#40a0ff",
 *                               "light":false}  (missing fields: the classic look)
 *   <base>/ui/cmd               Nest -> HA: {"entity_id":"light.kitchen","action":"toggle"}
 *                                           {"entity_id":"light.kitchen","action":"set_level","level":60}
 */
#ifndef NEST_HA_UI_MODEL_H
#define NEST_HA_UI_MODEL_H

#include <stddef.h>

#define UI_MAX_ENTITIES 16

typedef enum {
    ENT_LIGHT = 0,  /* toggle + brightness */
    ENT_SWITCH,     /* toggle (switch, fan, input_boolean) */
    ENT_MEDIA,      /* toggle (play/pause) + volume */
    ENT_SCENE,      /* activate (scene, script) */
    ENT_OTHER       /* display only */
} ent_type;

typedef struct {
    char id[64];
    char name[32];
    char room[24];  /* "" = shown on its own; otherwise grouped on a Room screen */
    ent_type type;
    int known;      /* a state has been received */
    int on;         /* 1 on/playing, 0 off */
    int level;      /* 0..100, -1 if none */
    int last_level; /* last level > 0 seen (to restore when turning back on), 0 if none */
    int dimmable;   /* lights: 0 for on/off-only ("dim":false from HA) */
    char state[16]; /* raw HA state, e.g. "on", "playing", "unavailable" */
} ui_entity;

/* Outdoor weather for the home screen. temp/high/low are NaN when missing. */
typedef struct {
    int known;
    char condition[24]; /* HA condition: sunny, clear-night, partlycloudy, cloudy, rainy, ... */
    double temp, high, low;
    int fahrenheit;     /* unit of temp/high/low */
    int night;
} ui_weather;

#define UI_FC_DAYS   5
#define UI_FC_HOURS  4
#define UI_MAX_PAGES 3
#define UI_PAGE_ITEMS 5

typedef struct { char day[8]; char cond[24]; double hi, lo; int rain; } ui_fc_day;   /* rain: %, -1 n/a */
typedef struct { char time[8]; char cond[24]; double temp; } ui_fc_hour;

typedef struct {
    int known, fahrenheit;
    int n_days, n_hours;
    ui_fc_day d[UI_FC_DAYS];
    ui_fc_hour h[UI_FC_HOURS];
} ui_forecast;

typedef struct { char label[40]; char value[28]; } ui_page_item;

typedef struct {
    char id[16];       /* "calendar", "glance", ... (picks the icon) */
    char title[24];
    int n;
    ui_page_item it[UI_PAGE_ITEMS];
} ui_page;

/* The ring rotation sent by HA (ui/layout). Home and Settings are not listed: they are
 * always there. Screens that point at nothing (unknown entity, empty page) are skipped. */
#define UI_MAX_SCREENS 24
#define UI_LAYOUT_VERSION 1
typedef enum { SCR_FORECAST = 0, SCR_PAGE, SCR_ENTITY, SCR_ROOM } ui_screen_type;
typedef struct {
    ui_screen_type type;
    char key[64];   /* page id, entity_id or room name; "" for forecast */
} ui_screen;
typedef struct {
    int known;      /* a layout message was received: it replaces the derived rotation */
    int n;
    ui_screen s[UI_MAX_SCREENS];
    char theme[24]; /* reserved (phase 3); "" when null/missing */
} ui_layout;

/* Screen colours (0xRRGGBB). Defaults: the classic black look with Nest orange. */
typedef struct {
    char name[24];
    unsigned bg, surface, text, dim, faint, accent;
    int light;      /* light background: the weather sky is drawn paler */
} ui_theme;

typedef struct {
    ui_entity e[UI_MAX_ENTITIES];
    int n;
    ui_weather wx;
    ui_forecast fc;
    ui_page pages[UI_MAX_PAGES];
    int n_pages;
    ui_layout layout;
    ui_theme theme;
    unsigned theme_version; /* bumped when the theme changes */
    unsigned version; /* bumped on every change, so the UI knows to redraw */
} ui_model;

void ui_model_init(ui_model *m);
/* Replace the entity list from the entities JSON array. States of entities that are
 * still listed are kept. Returns the number of entities, or -1 on a malformed message. */
int ui_model_set_config(ui_model *m, const char *json, size_t len);
/* Apply a state message for entity_id. Returns 0 if the entity is listed. */
int ui_model_set_state(ui_model *m, const char *entity_id, const char *json, size_t len);
/* Apply a weather message. Returns 0 if it had a condition. */
int ui_model_set_weather(ui_model *m, const char *json, size_t len);
/* Apply forecast / pages messages. Return 0 on success, -1 if malformed (old data kept). */
int ui_model_set_forecast(ui_model *m, const char *json, size_t len);
int ui_model_set_pages(ui_model *m, const char *json, size_t len);
/* Apply a layout message. An empty payload (retained message cleared) drops the layout,
 * so the rotation is derived from entities + pages again. Returns the number of screens
 * kept (unknown types are ignored), or -1 if malformed (old layout kept). */
int ui_model_set_layout(ui_model *m, const char *json, size_t len);
/* The classic theme (what the Nest shows without a theme message). */
void ui_theme_default(ui_theme *t);
/* Apply a theme message: colours given as "#rrggbb" replace the classic ones; others keep
 * the classic value. An empty payload goes back to classic. Returns 0, or -1 if malformed
 * (old theme kept). */
int ui_model_set_theme(ui_model *m, const char *json, size_t len);
/* Does the entity have an adjustable level (brightness / volume)? */
int ui_entity_has_level(const ui_entity *e);
/* Format commands; return length or -1. */
int ui_cmd_toggle(const ui_entity *e, char *out, size_t cap);
int ui_cmd_set_level(const ui_entity *e, int level, char *out, size_t cap);
/* turn_on / turn_off (used by a room's "All lights"). */
int ui_cmd_set_on(const ui_entity *e, int on, char *out, size_t cap);
const char *ui_entity_state_text(const ui_entity *e, char *buf, size_t cap);

#endif
