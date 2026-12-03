/* Home Assistant MQTT discovery + state publishing. */
#ifndef NEST_HA_HA_H
#define NEST_HA_HA_H

#include "mqtt.h"
#include "sensors.h"

typedef struct {
    const char *node_id;        /* e.g. "nest_living_room" */
    const char *name;           /* friendly device name */
    const char *discovery_prefix; /* "homeassistant" */
    char base[128];             /* "nest_ha/<node_id>" */
    char avail_topic[160];
} ha_ctx;

void ha_init(ha_ctx *h, const char *node_id, const char *name, const char *prefix);
int  ha_publish_discovery(mqtt_client *c, ha_ctx *h);
/* Remove the app's own discovery configs (empty retained payloads): the Nest HA Hub
 * integration then owns these entities on its single device (docs/integration.md). */
int  ha_clear_discovery(mqtt_client *c, ha_ctx *h);
int  ha_publish_state(mqtt_client *c, ha_ctx *h, const sensor_state *s);
int  ha_publish_event(mqtt_client *c, ha_ctx *h, const input_event *ev);
int  ha_publish_online(mqtt_client *c, ha_ctx *h);

#endif
