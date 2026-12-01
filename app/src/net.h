/* Wi-Fi status / scan / connect for the Settings screen and the setup page.
 *   "nest": the Nest's connman (D-Bus via dbus-send, provisioning file for new networks)
 *   "sim":  fake data for the PC simulator and tests */
#ifndef NEST_HA_NET_H
#define NEST_HA_NET_H

#define NET_MAX_APS 12

typedef struct {
    char ssid[33];
    int strength;      /* 0..100 */
    int secured;
} net_ap;

typedef struct {
    int connected;
    char ssid[33];
    char ip[16];
    int strength;      /* 0..100, -1 unknown */
} net_status;

/* Pick the implementation: "nest" or "sim". */
void net_init(const char *impl);
int  net_get_status(net_status *st);
/* Fill up to max networks, strongest first. Returns the count (0 on failure). */
int  net_scan(net_ap *aps, int max);
/* Ask the system to join ssid with passphrase (empty for open networks).
 * Returns 0 if the request was accepted (the connection itself happens asynchronously). */
int  net_connect(const char *ssid, const char *passphrase);
/* Validate user input before net_connect: printable, SSID 1..32, WPA passphrase 8..63. */
int  net_valid_ssid(const char *ssid);
int  net_valid_passphrase(const char *pass);

#endif
