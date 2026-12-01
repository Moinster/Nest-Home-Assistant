/* nest-ha: Nest Gen 2 -> Home Assistant over MQTT.
 *
 * Usage: nest-ha [--backend sim|nest] [--input DEV[,DEV]] [--backplate /dev/ttyO2]
 *                [--host H] [--port P] [--user U] [--pass P]
 *                [--node-id ID] [--name NAME] [--interval SECONDS] [-v]
 * Environment variables NEST_HA_HOST / _PORT / _USER / _PASS are used as defaults.
 */
#define _GNU_SOURCE
#include "ha.h"
#include "log.h"
#include "mqtt.h"
#include "sensors.h"
#include "version.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int g_verbose = 0;
static volatile sig_atomic_t g_stop = 0;

extern backend backend_sim;
extern backend backend_nest;
void backend_nest_config(const char *backplate_dev, int force);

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

static void on_msg(const char *topic, const char *payload, size_t len, void *ctx)
{
    int *rediscover = (int *)ctx;
    LOGD("rx %s: %.*s", topic, (int)len, payload);
    /* HA announces "online" after a restart: re-send discovery + availability. */
    if (!strcmp(topic, "homeassistant/status") && len == 6 && !memcmp(payload, "online", 6))
        *rediscover = 1;
    /* Future: HA -> device (display text, selected entity, brightness feedback). */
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
            "  --host H --port P    MQTT broker (env NEST_HA_HOST/PORT)\n"
            "  --user U --pass P    MQTT credentials (env NEST_HA_USER/PASS)\n"
            "  --node-id ID         HA node id (default nest_ha)\n"
            "  --name NAME          HA device name (default \"Nest\")\n"
            "  --interval S         sensor publish interval (default 30)\n"
            "  -v                   verbose\n", NEST_HA_VERSION);
}

int main(int argc, char **argv)
{
    const char *backend_name = "nest", *input = NULL, *backplate = NULL;
    int bp_force = 0;
    const char *host = env_or("NEST_HA_HOST", "homeassistant.local");
    int port = atoi(env_or("NEST_HA_PORT", "1883"));
    const char *user = env_or("NEST_HA_USER", NULL);
    const char *pass = env_or("NEST_HA_PASS", NULL);
    const char *node_id = "nest_ha", *name = "Nest";
    int interval = 30, i, rediscover = 0;
    backend *be;
    ha_ctx ha;
    mqtt_client mc;
    mqtt_opts mo;
    struct sigaction sa;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "-v")) { g_verbose = 1; continue; }
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { usage(); return 0; }
        if (!strcmp(a, "--backplate-force")) { bp_force = 1; continue; }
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
        else { usage(); return 2; }
        i++;
    }
    if (interval < 1) interval = 1;

    be = backend_get(backend_name);
    if (!be) { LOGE("unknown backend %s", backend_name); return 2; }
    if (be == &backend_nest) backend_nest_config(backplate, bp_force);
    if (be->open(be, input) != 0) return 1;

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    ha_init(&ha, node_id, name, "homeassistant");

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
        mc.cb_ctx = &rediscover;
        if (mqtt_connect(&mc, &mo) != 0) {
            sleep(5);
            continue;
        }
        if (ha_publish_discovery(&mc, &ha) != 0 || ha_publish_online(&mc, &ha) != 0) {
            mqtt_disconnect(&mc);
            sleep(5);
            continue;
        }
        mqtt_subscribe(&mc, "homeassistant/status"); /* re-announce when HA restarts */

        while (!g_stop) {
            input_event ev;
            long now = mqtt_now_ms();
            if (rediscover) {
                rediscover = 0;
                if (ha_publish_discovery(&mc, &ha) != 0 || ha_publish_online(&mc, &ha) != 0) break;
                last_pub = 0; /* push fresh state too */
            }
            if (now - last_pub >= interval * 1000L) {
                sensor_state s;
                if (be->poll_sensors(be, &s) == 0 && ha_publish_state(&mc, &ha, &s) != 0) break;
                last_pub = now;
            }
            be->next_event(be, &ev);
            if (ev.type != EV_NONE && ha_publish_event(&mc, &ha, &ev) != 0) break;
            if (mqtt_loop(&mc, 50) != 0) break;
        }
        if (!g_stop) {
            LOGE("connection lost, reconnecting");
            mqtt_disconnect(&mc);
            sleep(2);
        }
    }

    mqtt_publish(&mc, ha.avail_topic, "offline", 1);
    mqtt_disconnect(&mc);
    be->close(be);
    return 0;
}
