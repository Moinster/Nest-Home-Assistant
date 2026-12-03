#define _GNU_SOURCE
#include "mqtt.h"
#include "log.h"

#include <errno.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define BUF_MAX 4096

long mqtt_now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long)tv.tv_sec * 1000L + tv.tv_usec / 1000L;
}

static int write_all(int fd, const unsigned char *p, size_t n)
{
    while (n > 0) {
        ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static int read_all(int fd, unsigned char *p, size_t n)
{
    while (n > 0) {
        ssize_t r = recv(fd, p, n, 0);
        if (r == 0) return -1;
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static size_t enc_len(unsigned char *out, size_t len)
{
    size_t i = 0;
    do {
        unsigned char b = len % 128;
        len /= 128;
        if (len > 0) b |= 0x80;
        out[i++] = b;
    } while (len > 0);
    return i;
}

static size_t put_str(unsigned char *out, const char *s)
{
    size_t n = strlen(s);
    out[0] = (unsigned char)(n >> 8);
    out[1] = (unsigned char)(n & 0xff);
    memcpy(out + 2, s, n);
    return n + 2;
}

/* Send fixed header + body. */
static int send_packet(mqtt_client *c, unsigned char type, const unsigned char *body, size_t len)
{
    unsigned char hdr[5];
    size_t h;
    hdr[0] = type;
    h = 1 + enc_len(hdr + 1, len);
    if (write_all(c->fd, hdr, h) < 0) return -1;
    if (len && write_all(c->fd, body, len) < 0) return -1;
    c->last_tx_ms = mqtt_now_ms();
    return 0;
}

/* Read one packet. Returns packet type byte, fills body (NUL-terminated) and len. */
static int read_packet(mqtt_client *c, unsigned char *body, size_t cap, size_t *len)
{
    unsigned char type, b;
    size_t mult = 1, rem = 0;
    int i;
    if (read_all(c->fd, &type, 1) < 0) return -1;
    for (i = 0; i < 4; i++) {
        if (read_all(c->fd, &b, 1) < 0) return -1;
        rem += (b & 0x7f) * mult;
        mult *= 128;
        if (!(b & 0x80)) break;
    }
    if (rem >= cap) {
        /* Too big: drain it. */
        unsigned char tmp[256];
        while (rem > 0) {
            size_t chunk = rem > sizeof tmp ? sizeof tmp : rem;
            if (read_all(c->fd, tmp, chunk) < 0) return -1;
            rem -= chunk;
        }
        *len = 0;
        body[0] = 0;
        c->last_rx_ms = mqtt_now_ms();
        return 0; /* ignored */
    }
    if (rem && read_all(c->fd, body, rem) < 0) return -1;
    body[rem] = 0;
    *len = rem;
    c->last_rx_ms = mqtt_now_ms();
    return type;
}

static int tcp_connect(const char *host, int port)
{
    struct addrinfo hints, *res, *ai;
    char portstr[8];
    int fd = -1;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(portstr, sizeof portstr, "%d", port);
    if (getaddrinfo(host, portstr, &hints, &res) != 0) return -1;
    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
            struct timeval tv;
            tv.tv_sec = 10;
            tv.tv_usec = 0;
            /* Bound blocking reads (CONNACK, partial packets) so a dead broker can't hang us. */
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

int mqtt_connect(mqtt_client *c, const mqtt_opts *o)
{
    unsigned char buf[BUF_MAX];
    size_t n = 0, len;
    unsigned char flags = 0x02; /* clean session */
    int type;

    c->fd = tcp_connect(o->host, o->port);
    if (c->fd < 0) {
        LOGE("mqtt: cannot connect to %s:%d", o->host, o->port);
        return -1;
    }
    c->keepalive_s = o->keepalive_s > 0 ? o->keepalive_s : 30;
    c->ping_outstanding = 0;
    c->next_id = 1;

    n += put_str(buf + n, "MQTT");
    buf[n++] = 4; /* protocol level 3.1.1 */
    if (o->will_topic) {
        flags |= 0x04;
        if (o->will_retain) flags |= 0x20;
    }
    if (o->username) flags |= 0x80;
    if (o->password) flags |= 0x40;
    buf[n++] = flags;
    buf[n++] = (unsigned char)(c->keepalive_s >> 8);
    buf[n++] = (unsigned char)(c->keepalive_s & 0xff);
    n += put_str(buf + n, o->client_id);
    if (o->will_topic) {
        n += put_str(buf + n, o->will_topic);
        n += put_str(buf + n, o->will_msg ? o->will_msg : "");
    }
    if (o->username) n += put_str(buf + n, o->username);
    if (o->password) n += put_str(buf + n, o->password);

    if (send_packet(c, 0x10, buf, n) < 0) goto fail;
    type = read_packet(c, buf, sizeof buf, &len);
    if (type != 0x20 || len < 2 || buf[1] != 0) {
        LOGE("mqtt: CONNACK refused (type=0x%02x rc=%d)", type, len >= 2 ? buf[1] : -1);
        goto fail;
    }
    LOGI("mqtt: connected to %s:%d", o->host, o->port);
    return 0;
fail:
    close(c->fd);
    c->fd = -1;
    return -1;
}

int mqtt_publish(mqtt_client *c, const char *topic, const char *payload, int retain)
{
    unsigned char buf[BUF_MAX];
    size_t tl = strlen(topic), pl = strlen(payload), n;
    if (c->fd < 0) return -1;
    if (tl + pl + 2 > sizeof buf) {
        LOGE("mqtt: payload too large for %s", topic);
        return -1;
    }
    n = put_str(buf, topic);
    memcpy(buf + n, payload, pl);
    n += pl;
    return send_packet(c, (unsigned char)(0x30 | (retain ? 1 : 0)), buf, n);
}

int mqtt_subscribe(mqtt_client *c, const char *topic)
{
    unsigned char buf[512];
    size_t n = 0;
    if (c->fd < 0 || strlen(topic) + 5 > sizeof buf) return -1;
    buf[n++] = (unsigned char)(c->next_id >> 8);
    buf[n++] = (unsigned char)(c->next_id & 0xff);
    c->next_id++;
    if (c->next_id == 0) c->next_id = 1;
    n += put_str(buf + n, topic);
    buf[n++] = 0; /* QoS 0 */
    return send_packet(c, 0x82, buf, n);
}

static void handle_publish(mqtt_client *c, unsigned char type, unsigned char *body, size_t len)
{
    size_t tl, off;
    char topic[256];
    if (len < 2) return;
    tl = ((size_t)body[0] << 8) | body[1];
    if (tl + 2 > len || tl >= sizeof topic) return;
    memcpy(topic, body + 2, tl);
    topic[tl] = 0;
    off = 2 + tl;
    if ((type >> 1) & 0x03) off += 2; /* QoS>0 packet id; we only subscribe at QoS 0 */
    if (off > len) return;
    c->last_retain = type & 1;   /* a retained message (sent on subscribe) */
    if (c->on_msg) c->on_msg(topic, (const char *)body + off, len - off, c->cb_ctx);
}

int mqtt_loop(mqtt_client *c, int timeout_ms)
{
    unsigned char buf[BUF_MAX];
    struct pollfd pfd;
    long now;
    int r;

    if (c->fd < 0) return -1;
    pfd.fd = c->fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    r = poll(&pfd, 1, timeout_ms);
    if (r < 0 && errno != EINTR) return -1;
    if (r > 0) {
        size_t len;
        int type;
        if (pfd.revents & (POLLERR | POLLHUP)) return -1;
        type = read_packet(c, buf, sizeof buf, &len);
        if (type < 0) return -1;
        switch (type & 0xf0) {
        case 0x30: handle_publish(c, (unsigned char)type, buf, len); break;
        case 0xd0: c->ping_outstanding = 0; break; /* PINGRESP */
        default: break; /* SUBACK etc. */
        }
    }
    now = mqtt_now_ms();
    if (c->ping_outstanding && now - c->last_rx_ms > c->keepalive_s * 1500L) {
        LOGE("mqtt: keepalive timeout");
        return -1;
    }
    if (!c->ping_outstanding && now - c->last_tx_ms > c->keepalive_s * 1000L / 2) {
        if (send_packet(c, 0xc0, NULL, 0) < 0) return -1;
        c->ping_outstanding = 1;
    }
    return 0;
}

void mqtt_disconnect(mqtt_client *c)
{
    if (c->fd >= 0) {
        send_packet(c, 0xe0, NULL, 0);
        close(c->fd);
        c->fd = -1;
    }
}
