/* Wi-Fi status / scan / connect; see net.h.
 *
 * Nest: status from `iw dev wlan0 link` + SIOCGIFADDR, scan from `iw dev wlan0 scan`,
 * and joining a network by writing a connman provisioning file
 * (<connman dir>/nest-ha-wifi.config), which connman picks up and connects to.
 * Parsing uses sscanf/integers only: strtod() is broken on the Nest's libc. */
#define _GNU_SOURCE
#include "net.h"
#include "log.h"

#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#ifndef NET_CONNMAN_DIR
#define NET_CONNMAN_DIR "/var/lib/connman"   /* -> /media/user-config/connman on the Nest (checked 2026-12-01) */
#endif
#define NET_IFACE "wlan0"
#define NET_IW    "/usr/sbin/iw"   /* full path: /usr/sbin is not on the PATH over ssh/init */

static int g_sim = 1;
static char g_sim_ssid[33] = "HomeNet";

void net_init(const char *impl) { g_sim = !impl || strcmp(impl, "nest") != 0; }

int net_valid_ssid(const char *s)
{
    size_t n = strlen(s), i;
    if (n < 1 || n > 32) return 0;
    for (i = 0; i < n; i++) if ((unsigned char)s[i] < 0x20 || s[i] == 0x7f) return 0;
    return 1;
}

int net_valid_passphrase(const char *p)
{
    size_t n = strlen(p), i;
    if (n == 0) return 1;                 /* open network */
    if (n < 8 || n > 63) return 0;
    for (i = 0; i < n; i++) if ((unsigned char)p[i] < 0x20 || p[i] == 0x7f) return 0;
    return 1;
}

static int dbm_to_pct(int dbm)
{
    int p = 2 * (dbm + 100);
    return p < 0 ? 0 : p > 100 ? 100 : p;
}

static void get_ip(char *out, size_t cap)
{
    struct ifreq ifr;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    out[0] = 0;
    if (fd < 0) return;
    memset(&ifr, 0, sizeof ifr);
    snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%s", NET_IFACE);
    if (ioctl(fd, SIOCGIFADDR, &ifr) == 0) {
        struct sockaddr_in *sin = (struct sockaddr_in *)&ifr.ifr_addr;
        snprintf(out, cap, "%s", inet_ntoa(sin->sin_addr));
    }
    close(fd);
}

int net_get_status(net_status *st)
{
    FILE *f;
    char line[256];
    memset(st, 0, sizeof *st);
    st->strength = -1;
    if (g_sim) {
        st->connected = 1;
        snprintf(st->ssid, sizeof st->ssid, "%s", g_sim_ssid);
        snprintf(st->ip, sizeof st->ip, "192.168.1.50");
        st->strength = 72;
        return 0;
    }
    get_ip(st->ip, sizeof st->ip);
    if (!(f = popen(NET_IW " dev " NET_IFACE " link 2>/dev/null", "r"))) return -1;
    while (fgets(line, sizeof line, f)) {
        int dbm;
        char *p = strstr(line, "SSID: ");
        if (p) {
            p += 6;
            p[strcspn(p, "\r\n")] = 0;
            snprintf(st->ssid, sizeof st->ssid, "%s", p);
            st->connected = 1;
        } else if (sscanf(line, " signal: %d dBm", &dbm) == 1) {
            st->strength = dbm_to_pct(dbm);
        }
    }
    pclose(f);
    return 0;
}

static int cmp_ap(const void *a, const void *b)
{
    return ((const net_ap *)b)->strength - ((const net_ap *)a)->strength;
}

int net_scan(net_ap *aps, int max)
{
    FILE *f;
    char line[256];
    int n = 0, cur = -1, i;
    if (g_sim) {
        static const net_ap fake[] = {
            { "HomeNet", 72, 1 }, { "HomeNet-Guest", 60, 1 }, { "Neighbor 5G", 30, 1 }, { "CoffeeShop", 18, 0 },
        };
        for (i = 0; i < (int)(sizeof fake / sizeof fake[0]) && n < max; i++) aps[n++] = fake[i];
        return n;
    }
    if (!(f = popen(NET_IW " dev " NET_IFACE " scan 2>/dev/null", "r"))) return 0;
    while (fgets(line, sizeof line, f)) {
        int dbm;
        char *p;
        if (!strncmp(line, "BSS ", 4)) {
            if (n >= max) break;
            cur = n++;
            memset(&aps[cur], 0, sizeof aps[cur]);
        } else if (cur >= 0 && (p = strstr(line, "SSID: ")) != NULL && line[0] == '\t' && line[1] == 'S') {
            p += 6;
            p[strcspn(p, "\r\n")] = 0;
            snprintf(aps[cur].ssid, sizeof aps[cur].ssid, "%s", p);
        } else if (cur >= 0 && sscanf(line, " signal: %d", &dbm) == 1) {
            aps[cur].strength = dbm_to_pct(dbm);
        } else if (cur >= 0 && (strstr(line, "RSN:") || strstr(line, "WPA:") || strstr(line, "Privacy"))) {
            aps[cur].secured = 1;
        }
    }
    pclose(f);
    /* Drop hidden networks and duplicates (same SSID: keep the strongest). */
    qsort(aps, n, sizeof *aps, cmp_ap);
    for (i = 0; i < n; i++) {
        int j, dup = !aps[i].ssid[0];
        for (j = 0; j < i && !dup; j++) dup = !strcmp(aps[i].ssid, aps[j].ssid);
        if (dup) { memmove(&aps[i], &aps[i + 1], (n - i - 1) * sizeof *aps); n--; i--; }
    }
    return n;
}

int net_connect(const char *ssid, const char *pass)
{
    char path[256], tmp[260];
    FILE *f;
    if (!net_valid_ssid(ssid) || !net_valid_passphrase(pass)) return -1;
    if (strchr(ssid, '\n') || strchr(pass, '\n')) return -1;
    if (g_sim) {
        snprintf(g_sim_ssid, sizeof g_sim_ssid, "%s", ssid);
        LOGI("net(sim): connect to '%s'", ssid);
        return 0;
    }
    snprintf(path, sizeof path, "%s/nest-ha-wifi.config", NET_CONNMAN_DIR);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (!(f = fopen(tmp, "w"))) { LOGE("net: cannot write %s", tmp); return -1; }
    fprintf(f, "# Written by nest-ha (Settings > Wi-Fi)\n[service_nest_ha]\nType = wifi\nName = %s\n", ssid);
    if (pass[0]) fprintf(f, "Passphrase = %s\n", pass);
    if (fclose(f) != 0 || rename(tmp, path) != 0) { unlink(tmp); return -1; }
    LOGI("net: provisioned Wi-Fi '%s' for connman", ssid);
    return 0;
}
