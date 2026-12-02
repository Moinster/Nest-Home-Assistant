/* Unit tests for json.c and ui_model.c (the MQTT side of the screen UI). make test */
#include "../src/json.h"
#include "../src/ui_model.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int g_fail, g_pass;
#define CHECK(cond, ...) do { \
    if (cond) g_pass++; \
    else { g_fail++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
           fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

#define S(x) x, strlen(x)

static void test_json(void)
{
    const char *js = " { \"a\" : \"x\\\"y\", \"n\": -12.5, \"b\":true, \"o\":{\"k\":[1,2]}, \"arr\":[{\"id\":\"q\"}, {\"id\":\"r\"}] }";
    const char *v, *el;
    size_t vl, pos = 0, ell;
    char buf[32];
    double d;
    int count = 0;

    CHECK(json_get_str(S(js), "a", buf, sizeof buf) == 0 && !strcmp(buf, "x\"y"), "string unescape: %s", buf);
    CHECK(json_get_num(S(js), "n", &d) == 0 && d == -12.5, "number");
    CHECK(json_get_num(S("{\"a\":63.6}"), "a", &d) == 0 && d > 63.59 && d < 63.61, "decimal %f", d);
    CHECK(json_get_num(S("{\"a\":1.5e2}"), "a", &d) == 0 && d == 150, "exponent %f", d);
    CHECK(json_get_num(S("{\"a\":-2E-1}"), "a", &d) == 0 && d < -0.19 && d > -0.21, "neg exponent %f", d);
    CHECK(json_get_num(S("{\"a\":0}"), "a", &d) == 0 && d == 0, "zero");
    CHECK(json_get_num(S("{\"a\":-}"), "a", &d) == -1, "bare minus rejected");
    CHECK(json_find(S(js), "b", &v, &vl) == 'b', "bool");
    CHECK(json_find(S(js), "o", &v, &vl) == 'o' && vl == 11 && !memcmp(v, "{\"k\":[1,2]}", 11), "nested object skipped (%zu)", vl);
    CHECK(json_find(S(js), "k", &v, &vl) == 0, "nested key not found at top level");
    CHECK(json_find(S(js), "missing", &v, &vl) == 0, "missing key");
    CHECK(json_find(S(js), "arr", &v, &vl) == 'a', "array");
    while (json_array_next(v, vl, &pos, &el, &ell)) {
        CHECK(json_get_str(el, ell, "id", buf, sizeof buf) == 0, "array element id");
        count++;
    }
    CHECK(count == 2, "array count %d", count);
    CHECK(json_find(S("not json"), "a", &v, &vl) == 0, "garbage");
    CHECK(json_find(S("{\"a\":"), "a", &v, &vl) == 0 || vl == 0, "truncated");
    CHECK(json_put_str(buf, sizeof buf, "a\"b\\c") == 9 && !strcmp(buf, "\"a\\\"b\\\\c\""), "put_str %s", buf);
    CHECK(json_put_str(buf, 4, "toolong") == -1, "put_str overflow");
}

static void test_model(void)
{
    ui_model m;
    char out[200];
    const char *cfg = "[{\"id\":\"light.kitchen\",\"name\":\"Kitchen\"},"
                      "{\"id\":\"media_player.sonos\"},"
                      "{\"id\":\"switch.fan\",\"name\":\"Fan\",\"type\":\"switch\"},"
                      "{\"id\":\"scene.movie\",\"name\":\"Movie\"},"
                      "{\"name\":\"no id\"},{\"id\":\"nodot\"}]";
    unsigned v0;

    ui_model_init(&m);
    CHECK(ui_model_set_config(&m, S(cfg)) == 4, "4 valid entities (got %d)", m.n);
    CHECK(m.e[0].type == ENT_LIGHT && !strcmp(m.e[0].name, "Kitchen"), "light");
    CHECK(m.e[1].type == ENT_MEDIA && !strcmp(m.e[1].name, "sonos"), "media default name '%s'", m.e[1].name);
    CHECK(m.e[2].type == ENT_SWITCH && m.e[3].type == ENT_SCENE, "switch/scene");
    CHECK(!m.e[0].known && m.e[0].level == -1, "no state yet");

    v0 = m.version;
    CHECK(ui_model_set_state(&m, "light.kitchen", S("{\"state\":\"on\",\"level\":63.6}")) == 0, "state applied");
    CHECK(m.e[0].on && m.e[0].level == 64 && m.e[0].known && m.version != v0, "light on 64%%");
    CHECK(ui_model_set_state(&m, "switch.fan", S("off")) == 0 && !m.e[2].on && m.e[2].known, "plain payload");
    CHECK(ui_model_set_state(&m, "media_player.sonos", S("{\"state\":\"playing\",\"level\":250}")) == 0 &&
          m.e[1].on && m.e[1].level == 100, "media clamps level");
    CHECK(ui_entity_has_level(&m.e[0]), "lights dim by default");
    CHECK(ui_model_set_state(&m, "light.kitchen", S("{\"state\":\"on\",\"level\":null,\"dim\":false}")) == 0 &&
          !ui_entity_has_level(&m.e[0]) && m.e[0].on, "plug-style light: on/off only");
    CHECK(ui_model_set_state(&m, "light.kitchen", S("{\"state\":\"on\",\"level\":64,\"dim\":true}")) == 0 &&
          ui_entity_has_level(&m.e[0]) && m.e[0].last_level == 64, "dimmable again, last level kept");
    CHECK(ui_model_set_state(&m, "light.unknown", S("{\"state\":\"on\"}")) == -1, "unknown entity ignored");

    /* Config refresh keeps states of entities that remain. */
    CHECK(ui_model_set_config(&m, S("{\"entities\":[{\"id\":\"switch.fan\"},{\"id\":\"light.kitchen\"}]}")) == 2, "wrapped config");
    CHECK(!strcmp(m.e[1].id, "light.kitchen") && m.e[1].on && m.e[1].level == 64, "state kept across config");
    CHECK(ui_model_set_config(&m, S("{\"x\":1}")) == -1, "bad config rejected");

    CHECK(ui_cmd_toggle(&m.e[1], out, sizeof out) > 0 &&
          !strcmp(out, "{\"entity_id\":\"light.kitchen\",\"action\":\"toggle\"}"), "toggle cmd %s", out);
    CHECK(ui_cmd_set_level(&m.e[1], 130, out, sizeof out) > 0 &&
          !strcmp(out, "{\"entity_id\":\"light.kitchen\",\"action\":\"set_level\",\"level\":100}"), "level cmd %s", out);
    CHECK(ui_cmd_set_level(&m.e[0], 50, out, sizeof out) == -1, "switch has no level");

    ui_model_set_config(&m, S("[{\"id\":\"scene.movie\"}]"));
    CHECK(ui_cmd_toggle(&m.e[0], out, sizeof out) > 0 && strstr(out, "\"activate\""), "scene activates");
}


static void test_weather(void)
{
    ui_model m;
    const char *live = "{\"condition\":\"cloudy\",\"temperature\":43,\"unit\":\"F\",\"high\":47,\"low\":36,\"night\":false}";
    unsigned v0;
    ui_model_init(&m);
    CHECK(!m.wx.known && isnan(m.wx.temp), "no weather initially");
    v0 = m.version;
    /* Exact payload HA's blueprint template rendered for weather.forecast_home. */
    CHECK(ui_model_set_weather(&m, S(live)) == 0, "live payload");
    CHECK(m.wx.known && !strcmp(m.wx.condition, "cloudy") && m.wx.temp == 43 && m.wx.high == 47 &&
          m.wx.low == 36 && m.wx.fahrenheit && !m.wx.night && m.version != v0, "fields");
    CHECK(ui_model_set_weather(&m, S("{\"condition\":\"rainy\",\"temperature\":5.5,\"unit\":\"C\",\"high\":null,\"low\":null,\"night\":true}")) == 0 &&
          !m.wx.fahrenheit && m.wx.night && isnan(m.wx.high) && isnan(m.wx.low), "celsius, night, no forecast");
    CHECK(ui_model_set_weather(&m, S("{\"condition\":\"clear-night\"}")) == 0 && m.wx.night && isnan(m.wx.temp),
          "clear-night implies night");
    CHECK(ui_model_set_weather(&m, S("{\"temperature\":40}")) == -1 && !strcmp(m.wx.condition, "clear-night"),
          "no condition: ignored, last value kept");
    /* Entity config changes don't touch the weather. */
    ui_model_set_config(&m, S("[{\"id\":\"switch.fan\"}]"));
    CHECK(m.wx.known && !strcmp(m.wx.condition, "clear-night"), "weather survives config");
}

static void test_forecast_pages(void)
{
    ui_model m;
    const char *fc = "{\"unit\":\"F\",\"days\":[{\"day\":\"Tue\",\"cond\":\"cloudy\",\"hi\":47,\"lo\":36,\"rain\":10},"
                     "{\"day\":\"Wed\",\"cond\":\"rainy\",\"hi\":45.6,\"lo\":null,\"rain\":null},{\"cond\":\"x\"},"
                     "{\"day\":\"Thu\"},{\"day\":\"Fri\"},{\"day\":\"Sat\"},{\"day\":\"Sun\"}],"
                     "\"hours\":[{\"time\":\"4 PM\",\"cond\":\"cloudy\",\"temp\":44}]}";
    const char *pages = "[{\"id\":\"calendar\",\"title\":\"Calendar\",\"items\":[{\"label\":\"Dentist\",\"value\":\"Today 3 PM\"},"
                        "{\"label\":\"No value\"},{\"value\":\"no label\"}]},"
                        "{\"id\":\"glance\",\"title\":\"Glance\",\"items\":[]},{\"items\":[]},"
                        "{\"title\":\"Extra\"},{\"title\":\"Too many\"}]";
    ui_model_init(&m);
    CHECK(ui_model_set_forecast(&m, S(fc)) == 0 && m.fc.known && m.fc.fahrenheit, "forecast parsed");
    CHECK(m.fc.n_days == 5 && !strcmp(m.fc.d[4].day, "Sat"), "max 5 days, entry without day skipped (%d)", m.fc.n_days);
    CHECK(m.fc.d[0].hi == 47 && m.fc.d[0].rain == 10 && isnan(m.fc.d[1].lo) && m.fc.d[1].rain == -1, "values / nulls");
    CHECK(m.fc.n_hours == 1 && !strcmp(m.fc.h[0].time, "4 PM") && m.fc.h[0].temp == 44, "hours");
    CHECK(ui_model_set_forecast(&m, S("{\"unit\":\"F\"}")) == -1 && m.fc.n_days == 5, "no days: rejected, old kept");

    CHECK(ui_model_set_pages(&m, S(pages)) == 0, "pages parsed");
    CHECK(m.n_pages == 3, "max 3 pages, untitled skipped (%d)", m.n_pages);
    CHECK(!strcmp(m.pages[0].id, "calendar") && m.pages[0].n == 2 && !m.pages[0].it[1].value[0], "items, label required");
    CHECK(m.pages[1].n == 0 && !strcmp(m.pages[2].title, "Extra"), "empty page kept (UI skips it)");
    CHECK(ui_model_set_pages(&m, S("[]")) == 0 && m.n_pages == 0, "cleared");
    CHECK(ui_model_set_pages(&m, S("{}")) == -1, "not an array");
}

static void test_rooms(void)
{
    ui_model m;
    char out[200];
    const char *cfg = "[{\"id\":\"light.k1\",\"name\":\"Ceiling\",\"room\":\"Kitchen\"},"
                      "{\"id\":\"switch.fan\",\"name\":\"Fan\"},"
                      "{\"id\":\"light.k2\",\"name\":\"Table\",\"room\":\"Kitchen\"}]";
    ui_model_init(&m);
    CHECK(ui_model_set_config(&m, S(cfg)) == 3, "3 entities");
    CHECK(!strcmp(m.e[0].room, "Kitchen") && !m.e[1].room[0] && !strcmp(m.e[2].room, "Kitchen"), "rooms parsed");
    CHECK(ui_cmd_set_on(&m.e[0], 1, out, sizeof out) > 0 &&
          !strcmp(out, "{\"entity_id\":\"light.k1\",\"action\":\"turn_on\"}"), "turn_on %s", out);
    CHECK(ui_cmd_set_on(&m.e[2], 0, out, sizeof out) > 0 && strstr(out, "\"turn_off\""), "turn_off");
}

static void test_layout(void)
{
    static ui_model m;
    unsigned v0;
    const char *full = "{\"version\":1,\"theme\":null,\"screens\":["
        "{\"type\":\"forecast\"},{\"type\":\"page\",\"id\":\"calendar\"},"
        "{\"type\":\"entity\",\"entity_id\":\"light.kitchen\"},{\"type\":\"room\",\"name\":\"Great Room\"},"
        "{\"type\":\"camera\",\"entity_id\":\"camera.door\"},{\"type\":\"entity\"},{\"id\":\"x\"}]}";
    ui_model_init(&m);
    CHECK(!m.layout.known, "no layout at start");
    v0 = m.version;
    CHECK(ui_model_set_layout(&m, S(full)) == 4 && m.layout.known && m.version != v0, "4 screens kept (%d)", m.layout.n);
    CHECK(m.layout.s[0].type == SCR_FORECAST && m.layout.s[1].type == SCR_PAGE && !strcmp(m.layout.s[1].key, "calendar") &&
          m.layout.s[2].type == SCR_ENTITY && !strcmp(m.layout.s[2].key, "light.kitchen") &&
          m.layout.s[3].type == SCR_ROOM && !strcmp(m.layout.s[3].key, "Great Room"), "types and keys in order");
    CHECK(!m.layout.theme[0], "theme null -> empty");
    CHECK(ui_model_set_layout(&m, S("{\"version\":2,\"theme\":\"dark\",\"screens\":[{\"type\":\"forecast\",\"extra\":1}]}")) == 1 &&
          !strcmp(m.layout.theme, "dark"), "newer version read as far as understood");
    CHECK(ui_model_set_layout(&m, S("{\"version\":1,\"screens\":[]}")) == 0 && m.layout.known && m.layout.n == 0,
          "empty screens: known, nothing but Home + Settings");
    CHECK(ui_model_set_layout(&m, S("not json")) == -1 && m.layout.known, "bad JSON: old layout kept");
    CHECK(ui_model_set_layout(&m, S("{\"version\":1}")) == -1, "no screens array: rejected");
    CHECK(ui_model_set_layout(&m, S("[1,2]")) == -1, "array instead of object: rejected");
    CHECK(ui_model_set_layout(&m, "", 0) == 0 && !m.layout.known, "cleared (empty retained) -> derived rotation");
    CHECK(ui_model_set_layout(&m, S(full)) == 4 && ui_model_set_config(&m, S("[{\"id\":\"light.kitchen\"}]")) == 1 &&
          m.layout.known && m.layout.n == 4, "entity list update keeps the layout");
}

static void test_climate(void)
{
    static ui_model m;
    char out[256];
    const ui_entity *e;
    /* Three shapes: a Nest (range, presets), a heat-only boiler, a °C heat pump with fan modes. */
    ui_model_init(&m);
    CHECK(ui_model_set_config(&m, S("[{\"id\":\"climate.nest\",\"name\":\"Hallway\"},{\"id\":\"climate.boiler\"},"
                                    "{\"id\":\"climate.heatpump\",\"name\":\"Heat pump\"}]")) == 3, "climate config");
    CHECK(m.e[0].type == ENT_CLIMATE && m.e[2].type == ENT_CLIMATE, "climate type from the domain");

    CHECK(ui_model_set_state(&m, "climate.nest", S("{\"state\":\"heat_cool\",\"level\":null,\"dim\":true,\"climate\":"
        "{\"cur\":70,\"target\":null,\"low\":68,\"high\":75,\"min\":50,\"max\":90,\"step\":null,\"unit\":\"F\","
        "\"action\":\"cooling\",\"hum\":45,\"modes\":[\"off\",\"heat\",\"cool\",\"heat_cool\"],"
        "\"preset\":\"none\",\"presets\":[\"none\",\"eco\"],\"fan\":null,\"fans\":[]}}")) == 0, "nest state");
    e = &m.e[0];
    CHECK(e->on && e->cl.known && e->cl.fahrenheit && e->cl.low == 68 && e->cl.high == 75 && e->cl.target != e->cl.target,
          "nest: range, no single target");
    CHECK(e->cl.modes == ((1u << CLM_OFF) | (1u << CLM_HEAT) | (1u << CLM_COOL) | (1u << CLM_HEAT_COOL)), "nest modes");
    CHECK(e->cl.n_presets == 2 && !strcmp(e->cl.presets[1], "eco") && !strcmp(e->cl.preset, "none") && e->cl.n_fans == 0,
          "nest presets, no fan modes");
    CHECK(!strcmp(e->cl.action, "cooling") && e->cl.cur == 70 && e->cl.hum == 45, "nest action, inside temp, humidity");
    CHECK(!strcmp(ui_entity_state_text(e, out, sizeof out), "Heat/Cool"), "state text: mode label");

    CHECK(ui_model_set_state(&m, "climate.boiler", S("{\"state\":\"heat\",\"climate\":{\"cur\":19.5,\"target\":21,"
        "\"min\":7,\"max\":30,\"step\":0.5,\"unit\":\"C\",\"modes\":[\"heat\",\"off\"]}}")) == 0, "boiler state");
    e = &m.e[1];
    CHECK(!e->cl.fahrenheit && e->cl.target == 21 && e->cl.step == 0.5 && !e->cl.action[0] && e->cl.n_presets == 0,
          "heat-only °C: one target, no action, no presets");
    CHECK(ui_cmd_climate_temp(e, 21.5, out, sizeof out) > 0 &&
          !strcmp(out, "{\"entity_id\":\"climate.boiler\",\"action\":\"set_temperature\",\"temperature\":21.5}"),
          "set_temperature 21.5 (%s)", out);
    CHECK(ui_cmd_climate_temp(e, 22, out, sizeof out) > 0 && strstr(out, "\"temperature\":22}"), "whole numbers without .0");

    CHECK(ui_model_set_state(&m, "climate.heatpump", S("{\"state\":\"fan_only\",\"climate\":{\"cur\":23,\"target\":null,"
        "\"unit\":\"C\",\"action\":\"fan\",\"modes\":[\"off\",\"auto\",\"cool\",\"dry\",\"fan_only\",\"bogus\"],"
        "\"fan\":\"low\",\"fans\":[\"auto\",\"low\",\"medium\",\"high\",\"top\",\"turbo\",\"extra\"]}}")) == 0, "heat pump");
    e = &m.e[2];
    CHECK(e->on && e->cl.modes == ((1u << CLM_OFF) | (1u << CLM_AUTO) | (1u << CLM_COOL) | (1u << CLM_DRY) | (1u << CLM_FAN)),
          "heat pump modes (unknown names ignored)");
    CHECK(e->cl.n_fans == UI_CL_NAMES && !strcmp(e->cl.fan, "low"), "fan modes, capped at %d", UI_CL_NAMES);
    CHECK(e->cl.target != e->cl.target, "fan_only: no target");
    CHECK(ui_cmd_climate_range(&m.e[0], 67, 76.5, out, sizeof out) > 0 &&
          !strcmp(out, "{\"entity_id\":\"climate.nest\",\"action\":\"set_temperature\",\"low\":67,\"high\":76.5}"),
          "range command (%s)", out);
    CHECK(ui_cmd_climate_named(e, "set_hvac_mode", "mode", "dry", out, sizeof out) > 0 &&
          !strcmp(out, "{\"entity_id\":\"climate.heatpump\",\"action\":\"set_hvac_mode\",\"mode\":\"dry\"}"), "mode command");
    CHECK(ui_cmd_climate_named(e, "set_fan_mode", "fan", "turbo", out, sizeof out) > 0 && strstr(out, "\"fan\":\"turbo\""),
          "fan command");
    CHECK(ui_cmd_climate_temp(&m.e[0], 70, out, sizeof out) > 0, "nest: single target command too");
    CHECK(ui_model_set_state(&m, "climate.heatpump", S("{\"state\":\"off\"}")) == 0 && !m.e[2].on, "off");
}

static void test_theme(void)
{
    static ui_model m;
    unsigned tv;
    ui_model_init(&m);
    CHECK(m.theme.bg == 0x000000 && m.theme.accent == 0xffb030 && !m.theme.light && !strcmp(m.theme.name, "Classic"),
          "classic theme by default");
    tv = m.theme_version;
    CHECK(ui_model_set_theme(&m, S("{\"version\":1,\"name\":\"Light\",\"bg\":\"#F2F2F0\",\"text\":\"1a1a1a\","
                                   "\"accent\":\"#zzzzzz\",\"dim\":\"#12345\",\"light\":true}")) == 0, "theme parsed");
    CHECK(m.theme.bg == 0xf2f2f0 && m.theme.text == 0x1a1a1a && m.theme.light && !strcmp(m.theme.name, "Light"),
          "colours with or without #, upper case");
    CHECK(m.theme.accent == 0xffb030 && m.theme.dim == 0x8a8a8a && m.theme.surface == 0x2a2f38,
          "bad or missing colours keep the classic ones");
    CHECK(m.theme_version != tv, "theme version bumped");
    tv = m.theme_version;
    CHECK(ui_model_set_theme(&m, S("{\"version\":1,\"name\":\"Light\",\"bg\":\"#F2F2F0\",\"text\":\"1a1a1a\","
                                   "\"accent\":\"#zzzzzz\",\"dim\":\"#12345\",\"light\":true}")) == 0 &&
          m.theme_version == tv, "same theme again: no redraw");
    CHECK(ui_model_set_theme(&m, S("[1]")) == -1 && m.theme.light, "malformed: old theme kept");
    CHECK(ui_model_set_theme(&m, "", 0) == 0 && m.theme.bg == 0 && !m.theme.light && m.theme_version != tv,
          "cleared: back to classic");
}

int main(void)
{
    test_json();
    test_model();
    test_weather();
    test_forecast_pages();
    test_rooms();
    test_layout();
    test_theme();
    test_climate();
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
