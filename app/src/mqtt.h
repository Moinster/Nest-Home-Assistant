/* Minimal MQTT 3.1.1 client: QoS 0 publish/subscribe, keepalive, LWT.
 * Blocking TCP, single connection, no TLS. Written for an old ARM toolchain. */
#ifndef NEST_HA_MQTT_H
#define NEST_HA_MQTT_H

#include <stddef.h>

typedef void (*mqtt_msg_cb)(const char *topic, const char *payload, size_t len, void *ctx);

typedef struct {
    int fd;
    int keepalive_s;
    long last_tx_ms;
    long last_rx_ms;
    int ping_outstanding;
    unsigned short next_id;
    mqtt_msg_cb on_msg;
    void *cb_ctx;
    int last_retain;        /* retain flag of the message being handed to on_msg */
} mqtt_client;

typedef struct {
    const char *host;
    int port;
    const char *client_id;
    const char *username;   /* may be NULL */
    const char *password;   /* may be NULL */
    const char *will_topic; /* may be NULL */
    const char *will_msg;
    int will_retain;
    int keepalive_s;
} mqtt_opts;

int  mqtt_connect(mqtt_client *c, const mqtt_opts *o);
int  mqtt_publish(mqtt_client *c, const char *topic, const char *payload, int retain);
int  mqtt_subscribe(mqtt_client *c, const char *topic);
/* Wait up to timeout_ms for incoming data, dispatch messages, send pings.
 * Returns 0 on success, -1 if the connection is lost. */
int  mqtt_loop(mqtt_client *c, int timeout_ms);
void mqtt_disconnect(mqtt_client *c);
long mqtt_now_ms(void);

#endif
