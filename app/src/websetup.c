/* Tiny Wi-Fi setup web page; see websetup.h. */
#define _GNU_SOURCE
#include "websetup.h"
#include "net.h"
#include "log.h"

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define MAX_REQ      4096
#define MAX_BAD_PINS 5

static int g_fd = -1, g_port, g_on, g_bad;
static char g_pin[8], g_msg[96];

static void new_pin(void)
{
    unsigned v = 0;
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0 || read(fd, &v, sizeof v) != (ssize_t)sizeof v) {
        struct timeval tv;
        gettimeofday(&tv, NULL);
        v = (unsigned)(tv.tv_usec * 2654435761u) ^ (unsigned)tv.tv_sec;
    }
    if (fd >= 0) close(fd);
    snprintf(g_pin, sizeof g_pin, "%04u", v % 10000);
    g_bad = 0;
}

int websetup_open(int port)
{
    struct sockaddr_in a;
    int one = 1;
    g_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (g_fd < 0) return -1;
    setsockopt(g_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(g_fd, (struct sockaddr *)&a, sizeof a) || listen(g_fd, 4)) {
        LOGE("websetup: port %d: %s", port, strerror(errno));
        close(g_fd);
        g_fd = -1;
        return -1;
    }
    fcntl(g_fd, F_SETFL, O_NONBLOCK);
    g_port = port;
    LOGI("websetup: listening on port %d (enabled only from the Wi-Fi screen)", port);
    return 0;
}

int websetup_enable(int on)
{
    g_on = on && g_fd >= 0;
    if (g_on) { new_pin(); g_msg[0] = 0; }
    return g_on ? atoi(g_pin) : -1;
}

int websetup_port(void) { return g_port; }
const char *websetup_message(void) { return g_msg; }

/* ---- helpers ---- */

static void url_decode(char *s)
{
    char *o = s;
    for (; *s; s++) {
        if (*s == '+') *o++ = ' ';
        else if (*s == '%' && s[1] && s[2]) {
            unsigned v;
            if (sscanf(s + 1, "%2x", &v) == 1) { *o++ = (char)v; s += 2; }
        } else *o++ = *s;
    }
    *o = 0;
}

/* Copy form field `key` from an x-www-form-urlencoded body. */
static void form_get(const char *body, const char *key, char *out, size_t cap)
{
    size_t kl = strlen(key);
    const char *p = body;
    out[0] = 0;
    while (p && *p) {
        if (!strncmp(p, key, kl) && p[kl] == '=') {
            const char *v = p + kl + 1;
            size_t n = strcspn(v, "&");
            if (n >= cap) n = cap - 1;
            memcpy(out, v, n);
            out[n] = 0;
            url_decode(out);
            return;
        }
        p = strchr(p, '&');
        if (p) p++;
    }
}

static void html_escape(const char *s, char *out, size_t cap)
{
    size_t k = 0;
    for (; *s && k + 7 < cap; s++) {
        const char *e = *s == '<' ? "&lt;" : *s == '>' ? "&gt;" : *s == '&' ? "&amp;" : *s == '"' ? "&quot;" : NULL;
        if (e) { size_t l = strlen(e); memcpy(out + k, e, l); k += l; }
        else out[k++] = *s;
    }
    out[k] = 0;
}

static void send_all(int fd, const char *s, size_t n)
{
    while (n) {
        ssize_t w = send(fd, s, n, MSG_NOSIGNAL);
        if (w <= 0) return;
        s += w;
        n -= (size_t)w;
    }
}

static void page(int fd, const char *note)
{
    static char body[12000];
    char row[256], esc[100], hdr[160];
    net_ap aps[NET_MAX_APS];
    net_status st;
    int n = 0, i, k;

    net_get_status(&st);
    if (g_on) n = net_scan(aps, NET_MAX_APS);
    html_escape(st.ssid, esc, sizeof esc);
    k = snprintf(body, sizeof body,
        "<!doctype html><html><head><meta name=viewport content='width=device-width,initial-scale=1'>"
        "<title>Nest Wi-Fi setup</title><style>body{font-family:sans-serif;max-width:28em;margin:2em auto;padding:0 1em;"
        "background:#111;color:#eee}input,select,button{font-size:1.1em;width:100%%;margin:.3em 0 1em;padding:.4em}"
        "button{background:#ffb030;border:0;border-radius:6px}.n{color:#aaa}.m{background:#223;padding:.6em;border-radius:6px}</style>"
        "</head><body><h2>Nest Wi-Fi setup</h2><p class=n>Now: %s%s%s</p>",
        st.connected ? esc : "not connected", st.ip[0] ? ", " : "", st.ip);
    if (note && *note) k += snprintf(body + k, sizeof body - k, "<p class=m>%s</p>", note);
    if (!g_on) {
        k += snprintf(body + k, sizeof body - k,
            "<p>On the Nest, open <b>Settings &rsaquo; Wi-Fi</b> to enable this page. It shows the PIN to enter here.</p>");
    } else {
        k += snprintf(body + k, sizeof body - k,
            "<form method=post action=/wifi><label>PIN shown on the Nest</label>"
            "<input name=pin inputmode=numeric maxlength=4 autocomplete=off required>"
            "<label>Network</label><select name=ssid>");
        for (i = 0; i < n && k < (int)sizeof body - 400; i++) {
            html_escape(aps[i].ssid, esc, sizeof esc);
            snprintf(row, sizeof row, "<option value=\"%s\">%s (%d%%%s)</option>", esc, esc, aps[i].strength,
                     aps[i].secured ? "" : ", open");
            k += snprintf(body + k, sizeof body - k, "%s", row);
        }
        k += snprintf(body + k, sizeof body - k,
            "<option value=''>Other (type below)</option></select>"
            "<label>Other network name (hidden networks)</label><input name=other maxlength=32 autocomplete=off>"
            "<label>Password (leave empty for open networks)</label><input name=pass type=password maxlength=63 autocomplete=off>"
            "<button>Connect</button></form>");
    }
    k += snprintf(body + k, sizeof body - k, "</body></html>");
    snprintf(hdr, sizeof hdr, "HTTP/1.0 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
             "Cache-Control: no-store\r\nContent-Length: %d\r\nConnection: close\r\n\r\n", k);
    send_all(fd, hdr, strlen(hdr));
    send_all(fd, body, (size_t)k);
}

static void handle(int fd)
{
    static char req[MAX_REQ + 1];
    struct timeval tv = { 1, 0 };
    size_t n = 0;
    char *body;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    /* Read until the headers and (for POST) the body have arrived, or 1 s passes. */
    while (n < MAX_REQ) {
        ssize_t r = recv(fd, req + n, MAX_REQ - n, 0);
        int cl = 0;
        char *h;
        if (r <= 0) break;
        n += (size_t)r;
        req[n] = 0;
        if (!(h = strstr(req, "\r\n\r\n"))) continue;
        if ((body = strcasestr(req, "Content-Length:")) != NULL) sscanf(body + 15, "%d", &cl);
        if ((size_t)(h + 4 - req) + (size_t)cl <= n) break;
    }
    req[n] = 0;
    if (!strncmp(req, "POST /wifi", 10) && (body = strstr(req, "\r\n\r\n")) != NULL) {
        char pin[8], ssid[64], other[64], pass[96], esc[100];
        body += 4;
        form_get(body, "pin", pin, sizeof pin);
        form_get(body, "ssid", ssid, sizeof ssid);
        form_get(body, "other", other, sizeof other);
        form_get(body, "pass", pass, sizeof pass);
        if (other[0]) snprintf(ssid, sizeof ssid, "%s", other);
        if (!g_on) { page(fd, "Setup is closed. Open Settings &rsaquo; Wi-Fi on the Nest first."); return; }
        if (strcmp(pin, g_pin)) {
            if (++g_bad >= MAX_BAD_PINS) { new_pin(); page(fd, "Too many wrong PINs: the Nest shows a new one."); }
            else page(fd, "Wrong PIN.");
            return;
        }
        if (!net_valid_ssid(ssid) || !net_valid_passphrase(pass)) {
            page(fd, "Check the network name, and the password (8 to 63 characters, or empty for open networks).");
            return;
        }
        if (net_connect(ssid, pass) != 0) { page(fd, "The Nest could not save that network."); return; }
        snprintf(g_msg, sizeof g_msg, "Connecting to %s...", ssid);
        html_escape(ssid, esc, sizeof esc);
        {
            char note[320];
            snprintf(note, sizeof note, "Saved. The Nest is joining <b>%s</b>. If it moves to another network, "
                                        "this page will stop answering here.", esc);
            page(fd, note);
        }
        new_pin();   /* one change per PIN */
        return;
    }
    page(fd, NULL);
}

void websetup_service(void)
{
    int c;
    if (g_fd < 0) return;
    c = accept(g_fd, NULL, NULL);
    if (c < 0) return;
    handle(c);
    close(c);
}

void websetup_close(void)
{
    if (g_fd >= 0) close(g_fd);
    g_fd = -1;
    g_on = 0;
}
