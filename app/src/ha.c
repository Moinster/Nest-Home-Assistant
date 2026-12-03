#include "ha.h"
#include "log.h"
#include "version.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

void ha_init(ha_ctx *h, const char *node_id, const char *name, const char *prefix)
{
    h->node_id = node_id;
    h->name = name;
    h->discovery_prefix = prefix;
    snprintf(h->base, sizeof h->base, "nest_ha/%s", node_id);
    snprintf(h->avail_topic, sizeof h->avail_topic, "%s/status", h->base);
}

static void device_json(ha_ctx *h, char *out, size_t cap)
{
    snprintf(out, cap,
             "\"dev\":{\"ids\":[\"%s\"],\"name\":\"%s\",\"mf\":\"Nest (custom firmware)\","
             "\"mdl\":\"Learning Thermostat Gen 2\",\"sw\":\"nest-ha %s\"},"
             "\"avty_t\":\"%s\"",
             h->node_id, h->name, NEST_HA_VERSION, h->avail_topic);
}

/* One sensor-style discovery config. extra = additional JSON fields (no leading comma). */
static int pub_cfg(mqtt_client *c, ha_ctx *h, const char *component, const char *obj,
                   const char *label, const char *extra)
{
    char topic[256], payload[1024], dev[512];
    device_json(h, dev, sizeof dev);
    snprintf(topic, sizeof topic, "%s/%s/%s/%s/config", h->discovery_prefix, component,
             h->node_id, obj);
    snprintf(payload, sizeof payload,
             "{\"name\":\"%s\",\"uniq_id\":\"%s_%s\",%s,%s}",
             label, h->node_id, obj, extra, dev);
    LOGD("discovery %s -> %s", topic, payload);
    return mqtt_publish(c, topic, payload, 1);
}

int ha_publish_discovery(mqtt_client *c, ha_ctx *h)
{
    char st[192], extra[512];
    int rc = 0;
    snprintf(st, sizeof st, "%s/state", h->base);

    snprintf(extra, sizeof extra,
             "\"stat_t\":\"%s\",\"dev_cla\":\"temperature\",\"unit_of_meas\":\"\\u00b0C\","
             "\"stat_cla\":\"measurement\",\"val_tpl\":\"{{ value_json.temperature }}\"", st);
    rc |= pub_cfg(c, h, "sensor", "temperature", "Temperature", extra);

    snprintf(extra, sizeof extra,
             "\"stat_t\":\"%s\",\"dev_cla\":\"humidity\",\"unit_of_meas\":\"%%\","
             "\"stat_cla\":\"measurement\",\"val_tpl\":\"{{ value_json.humidity }}\"", st);
    rc |= pub_cfg(c, h, "sensor", "humidity", "Humidity", extra);

    /* Ambient light as the sensor's raw visible count: there is no lux calibration, so no
     * illuminance class or lx unit. Replaces the old "Light level" (lx) sensor, which only
     * ever said "unknown": its retained config is cleared so HA removes that entity. */
    snprintf(extra, sizeof extra,
             "\"stat_t\":\"%s\",\"stat_cla\":\"measurement\",\"ic\":\"mdi:brightness-5\","
             "\"val_tpl\":\"{{ value_json.light }}\"", st);
    rc |= pub_cfg(c, h, "sensor", "light", "Ambient light", extra);
    {
        char old[256];
        snprintf(old, sizeof old, "%s/sensor/%s/illuminance/config", h->discovery_prefix, h->node_id);
        rc |= mqtt_publish(c, old, "", 1);
    }

    snprintf(extra, sizeof extra,
             "\"stat_t\":\"%s\",\"dev_cla\":\"occupancy\","
             "\"val_tpl\":\"{{ value_json.occupancy }}\",\"pl_on\":\"ON\",\"pl_off\":\"OFF\"", st);
    rc |= pub_cfg(c, h, "binary_sensor", "occupancy", "Occupancy", extra);

    /* Ring / click as an MQTT event entity. */
    snprintf(extra, sizeof extra,
             "\"stat_t\":\"%s/event\","
             "\"evt_typ\":[\"rotate_cw\",\"rotate_ccw\",\"click\",\"long_press\"]", h->base);
    rc |= pub_cfg(c, h, "event", "ring", "Ring", extra);

    return rc ? -1 : 0;
}

/* Every config the app has ever published (incl. the old lx sensor). */
static const struct { const char *component, *obj; } CONFIGS[] = {
    { "sensor", "temperature" }, { "sensor", "humidity" }, { "sensor", "light" },
    { "sensor", "illuminance" }, { "binary_sensor", "occupancy" }, { "event", "ring" },
};

int ha_clear_discovery(mqtt_client *c, ha_ctx *h)
{
    char topic[256];
    size_t i;
    int rc = 0;
    for (i = 0; i < sizeof CONFIGS / sizeof CONFIGS[0]; i++) {
        snprintf(topic, sizeof topic, "%s/%s/%s/%s/config", h->discovery_prefix, CONFIGS[i].component,
                 h->node_id, CONFIGS[i].obj);
        rc |= mqtt_publish(c, topic, "", 1);
    }
    LOGI("ha: discovery cleared (the Nest HA Hub integration owns the entities)");
    return rc ? -1 : 0;
}

/* NaN/Inf test on the bit pattern: the Nest's 2008 ARM toolchain's isnan() let a NaN
 * through, which printed "nan" and made HA drop the whole (now invalid) JSON. */
static int not_finite(double v)
{
    uint64_t b;
    memcpy(&b, &v, sizeof b);
    return ((b >> 52) & 0x7ff) == 0x7ff;
}

static void fmt_num(char *out, size_t cap, double v, int decimals)
{
    if (not_finite(v)) snprintf(out, cap, "null");
    else snprintf(out, cap, "%.*f", decimals, v);
}

int ha_publish_state(mqtt_client *c, ha_ctx *h, const sensor_state *s)
{
    char topic[192], payload[256], t[32], hu[32], lx[32];
    const char *occ = s->occupancy < 0 ? "null" : (s->occupancy ? "\"ON\"" : "\"OFF\"");
    const char *bp = s->backplate < 0 ? "null" : (s->backplate ? "true" : "false");
    fmt_num(t, sizeof t, s->temperature_c, 1);
    fmt_num(hu, sizeof hu, s->humidity_pct, 0);
    fmt_num(lx, sizeof lx, s->light, 0);
    snprintf(topic, sizeof topic, "%s/state", h->base);
    snprintf(payload, sizeof payload,
             "{\"temperature\":%s,\"humidity\":%s,\"light\":%s,\"occupancy\":%s,\"backplate\":%s}",
             t, hu, lx, occ, bp);
    return mqtt_publish(c, topic, payload, 1);
}

int ha_publish_event(mqtt_client *c, ha_ctx *h, const input_event *ev)
{
    char topic[192], payload[128];
    const char *type;
    int steps = 1;
    switch (ev->type) {
    case EV_ROTATE:
        type = ev->value > 0 ? "rotate_cw" : "rotate_ccw";
        steps = ev->value > 0 ? ev->value : -ev->value;
        break;
    case EV_CLICK: type = "click"; break;
    case EV_LONG_PRESS: type = "long_press"; break;
    default: return 0;
    }
    snprintf(topic, sizeof topic, "%s/event", h->base);
    snprintf(payload, sizeof payload, "{\"event_type\":\"%s\",\"steps\":%d}", type, steps);
    LOGD("event %s", payload);
    return mqtt_publish(c, topic, payload, 0);
}

int ha_publish_online(mqtt_client *c, ha_ctx *h)
{
    return mqtt_publish(c, h->avail_topic, "online", 1);
}
