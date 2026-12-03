/* App updates from Home Assistant; see update.h and docs/updates.md. */
#define _GNU_SOURCE
#include "update.h"
#include "json.h"
#include "log.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define STALL_MS   30000L   /* no data for this long: give up */
#define CONNECT_MS 5000

static struct {
    char dir[160], run_dir[160], fallback_host[128];
    update_state state;
    update_req req;
    char error[160];
    int progress;
    int fd;
    FILE *out;
    sha256_ctx sha;
    long got;
    int in_body;
    char hdr[2048];
    size_t hlen;
    long last_rx_ms;
} U = { "/media/data/nest-ha", "/media/scratch/nest-ha", "", UPD_IDLE, { "", "", "", 0 }, "", 0, -1,
        NULL, { { 0 }, 0, { 0 }, 0 }, 0, 0, "", 0, 0 };

static long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void path(char *out, size_t cap, const char *dir, const char *name)
{
    snprintf(out, cap, "%s/%s", dir, name);
}

void update_init(const char *dir, const char *run_dir, const char *fallback_host)
{
    if (dir) snprintf(U.dir, sizeof U.dir, "%s", dir);
    if (run_dir) snprintf(U.run_dir, sizeof U.run_dir, "%s", run_dir);
    snprintf(U.fallback_host, sizeof U.fallback_host, "%s", fallback_host ? fallback_host : "");
    if (U.fd >= 0) close(U.fd);
    if (U.out) fclose(U.out);
    U.fd = -1;
    U.out = NULL;
    U.state = UPD_IDLE;
    U.error[0] = 0;
    U.req.version[0] = 0;
}

/* ---- SHA-256 ---- */

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha256_block(sha256_ctx *c, const unsigned char *p)
{
    uint32_t w[64], a, b, d, e, f, g, h, cc, t1, t2;
    int i;
    for (i = 0; i < 16; i++)
        w[i] = ((uint32_t)p[4 * i] << 24) | ((uint32_t)p[4 * i + 1] << 16) | ((uint32_t)p[4 * i + 2] << 8) | p[4 * i + 3];
    for (i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = c->h[0]; b = c->h[1]; cc = c->h[2]; d = c->h[3];
    e = c->h[4]; f = c->h[5]; g = c->h[6]; h = c->h[7];
    for (i = 0; i < 64; i++) {
        t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & cc) ^ (b & cc));
        h = g; g = f; f = e; e = d + t1;
        d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d;
    c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}

void sha256_init(sha256_ctx *c)
{
    static const uint32_t iv[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    memcpy(c->h, iv, sizeof iv);
    c->len = 0;
    c->n = 0;
}

void sha256_update(sha256_ctx *c, const void *data, size_t len)
{
    const unsigned char *p = (const unsigned char *)data;
    c->len += len;
    while (len > 0) {
        size_t k = 64 - c->n;
        if (k > len) k = len;
        memcpy(c->buf + c->n, p, k);
        c->n += k; p += k; len -= k;
        if (c->n == 64) { sha256_block(c, c->buf); c->n = 0; }
    }
}

void sha256_hex(sha256_ctx *c, char out[65])
{
    uint64_t bits = c->len * 8;
    unsigned char pad = 0x80, zero = 0, lenb[8];
    int i;
    sha256_update(c, &pad, 1);
    while (c->n != 56) sha256_update(c, &zero, 1);
    for (i = 0; i < 8; i++) lenb[i] = (unsigned char)(bits >> (56 - 8 * i));
    sha256_update(c, lenb, 8);
    for (i = 0; i < 8; i++) sprintf(out + 8 * i, "%08x", (unsigned)c->h[i]);
    out[64] = 0;
}

/* ---- command ---- */

int update_parse_url(const char *url, char *host, size_t hcap, int *port, char *p, size_t pcap)
{
    const char *h, *slash, *colon;
    size_t hl;
    if (strncmp(url, "http://", 7)) return -1;
    h = url + 7;
    slash = strchr(h, '/');
    if (!slash) slash = h + strlen(h);
    colon = memchr(h, ':', (size_t)(slash - h));
    hl = (size_t)((colon ? colon : slash) - h);
    if (hl == 0 || hl >= hcap) return -1;
    memcpy(host, h, hl);
    host[hl] = 0;
    *port = 80;
    if (colon) {
        char *end;
        long v = strtol(colon + 1, &end, 10);
        if (end != slash || v < 1 || v > 65535) return -1;
        *port = (int)v;
    }
    if (strlen(*slash ? slash : "/") >= pcap) return -1;
    snprintf(p, pcap, "%s", *slash ? slash : "/");
    return 0;
}

static int valid_version(const char *v)
{
    size_t i, n = strlen(v);
    if (n == 0 || n >= 32) return 0;
    for (i = 0; i < n; i++)
        if (!isalnum((unsigned char)v[i]) && !strchr(".-+_", v[i])) return 0;
    return 1;
}

int update_parse(const char *js, size_t len, update_req *r, char *err, size_t errcap)
{
    char host[128], p[256];
    double size;
    int port, i;
    memset(r, 0, sizeof *r);
    if (json_get_str(js, len, "version", r->version, sizeof r->version) || !valid_version(r->version)) {
        snprintf(err, errcap, "bad or missing version");
        return -1;
    }
    if (json_get_str(js, len, "url", r->url, sizeof r->url) ||
        update_parse_url(r->url, host, sizeof host, &port, p, sizeof p)) {
        snprintf(err, errcap, "bad or missing url (http:// only)");
        return -1;
    }
    if (json_get_str(js, len, "sha256", r->sha256, sizeof r->sha256) || strlen(r->sha256) != 64) {
        snprintf(err, errcap, "bad or missing sha256");
        return -1;
    }
    for (i = 0; i < 64; i++) {
        if (!isxdigit((unsigned char)r->sha256[i])) { snprintf(err, errcap, "bad sha256"); return -1; }
        r->sha256[i] = (char)tolower((unsigned char)r->sha256[i]);
    }
    if (json_get_num(js, len, "size", &size) || size < 1 || size > UPDATE_MAX_SIZE) {
        snprintf(err, errcap, "bad or missing size");
        return -1;
    }
    r->size = (long)size;
    return 0;
}

/* ---- download ---- */

static void fail(const char *fmt, const char *arg)
{
    char dl[200];
    snprintf(U.error, sizeof U.error, fmt, arg ? arg : "");
    LOGE("update: %s", U.error);
    if (U.fd >= 0) { close(U.fd); U.fd = -1; }
    if (U.out) { fclose(U.out); U.out = NULL; }
    path(dl, sizeof dl, U.dir, "nest-ha.dl");
    unlink(dl);
    U.state = UPD_FAILED;
}

static int tcp_open(const char *host, int port)
{
    struct addrinfo hints, *res, *ai;
    char ps[8];
    int fd = -1;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(ps, sizeof ps, "%d", port);
    if (getaddrinfo(host, ps, &hints, &res) != 0) return -2;
    for (ai = res; ai; ai = ai->ai_next) {
        struct pollfd pfd;
        int soerr = 0;
        socklen_t sl = sizeof soerr;
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
        pfd.fd = fd; pfd.events = POLLOUT; pfd.revents = 0;
        if (errno == EINPROGRESS && poll(&pfd, 1, CONNECT_MS) == 1 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl) == 0 && soerr == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

static int send_all(int fd, const char *s, size_t n)
{
    long end = now_ms() + CONNECT_MS;
    while (n > 0) {
        ssize_t w = write(fd, s, n);
        if (w > 0) { s += w; n -= (size_t)w; continue; }
        if (w < 0 && errno != EAGAIN && errno != EINTR) return -1;
        if (now_ms() > end) return -1;
        usleep(10000);
    }
    return 0;
}

static int enough_space(long need)
{
    struct statvfs v;
    if (statvfs(U.dir, &v) != 0) return 1;   /* can't tell: let the write fail if it must */
    return (unsigned long long)v.f_bavail * v.f_bsize >= (unsigned long long)need + 512 * 1024;
}

void update_fail(const char *version, const char *why)
{
    if (U.state == UPD_DOWNLOADING || U.state == UPD_INSTALLING || U.state == UPD_RESTART) return;
    snprintf(U.req.version, sizeof U.req.version, "%s", version ? version : "");
    snprintf(U.error, sizeof U.error, "%s", why);
    LOGE("update: %s", U.error);
    U.state = UPD_FAILED;
}

int update_begin(const update_req *r)
{
    char host[128], p[256], req[512], dl[200];
    int port;
    if (U.state == UPD_DOWNLOADING || U.state == UPD_INSTALLING || U.state == UPD_RESTART) {
        LOGI("update: already busy, ignoring the request for %s", r->version);
        return -1;
    }
    U.req = *r;
    U.error[0] = 0;
    U.progress = 0;
    U.got = 0;
    U.in_body = 0;
    U.hlen = 0;
    U.state = UPD_DOWNLOADING;
    LOGI("update: %s from %s", r->version, r->url);
    if (update_parse_url(r->url, host, sizeof host, &port, p, sizeof p)) { fail("bad url", NULL); return -1; }
    mkdir(U.dir, 0755);
    if (!enough_space(r->size)) { fail("not enough free space in %s", U.dir); return -1; }
    U.fd = tcp_open(host, port);
    if (U.fd == -2 && U.fallback_host[0]) {
        LOGI("update: can't resolve %s, trying %s", host, U.fallback_host);
        U.fd = tcp_open(U.fallback_host, port);
    }
    if (U.fd < 0) { U.fd = -1; fail("can't connect to %s", host); return -1; }
    snprintf(req, sizeof req, "GET %s HTTP/1.0\r\nHost: %s:%d\r\nUser-Agent: nest-ha\r\n"
             "Connection: close\r\n\r\n", p, host, port);
    if (send_all(U.fd, req, strlen(req))) { fail("sending the request failed", NULL); return -1; }
    path(dl, sizeof dl, U.dir, "nest-ha.dl");
    U.out = fopen(dl, "wb");
    if (!U.out) { fail("can't write %s", dl); return -1; }
    sha256_init(&U.sha);
    U.last_rx_ms = now_ms();
    return 0;
}

/* Body bytes: to the file and the hash. Returns -1 on failure (already reported). */
static int body(const char *b, size_t n)
{
    if (U.got + (long)n > U.req.size) { fail("the download is larger than announced", NULL); return -1; }
    if (fwrite(b, 1, n, U.out) != n) { fail("writing the download failed (disk full?)", NULL); return -1; }
    sha256_update(&U.sha, b, n);
    U.got += (long)n;
    return 0;
}

static int headers(void)
{
    char *end, *sp;
    size_t used;
    U.hdr[U.hlen] = 0;
    end = strstr(U.hdr, "\r\n\r\n");
    if (!end) {
        if (U.hlen >= sizeof U.hdr - 1) { fail("bad HTTP response", NULL); return -1; }
        return 0;
    }
    sp = strchr(U.hdr, ' ');
    if (strncmp(U.hdr, "HTTP/1.", 7) || !sp || strncmp(sp + 1, "200", 3)) {
        char st[48];
        char *eol = strstr(U.hdr, "\r\n");
        size_t l = eol ? (size_t)(eol - U.hdr) : 0;
        if (l >= sizeof st) l = sizeof st - 1;
        memcpy(st, U.hdr, l);
        st[l] = 0;
        fail("HA answered: %s", st);
        return -1;
    }
    U.in_body = 1;
    used = (size_t)(end + 4 - U.hdr);
    if (U.hlen > used && body(U.hdr + used, U.hlen - used)) return -1;
    return 0;
}

static int finish_download(void)
{
    char hex[65];
    fclose(U.out);
    U.out = NULL;
    close(U.fd);
    U.fd = -1;
    if (!U.in_body) { fail("the connection closed before any data", NULL); return -1; }
    if (U.got != U.req.size) {
        char m[64];
        snprintf(m, sizeof m, "%ld of %ld bytes", U.got, U.req.size);
        fail("download incomplete (%s)", m);
        return -1;
    }
    sha256_hex(&U.sha, hex);
    if (strcmp(hex, U.req.sha256)) { fail("sha256 mismatch: the download is corrupt", NULL); return -1; }
    LOGI("update: downloaded %ld bytes, sha256 ok", U.got);
    U.state = UPD_INSTALLING;
    return 0;
}

static int copy_file(const char *from, const char *to)
{
    char buf[8192];
    size_t n;
    int ok = 1;
    FILE *a = fopen(from, "rb"), *b;
    if (!a) return -1;
    b = fopen(to, "wb");
    if (!b) { fclose(a); return -1; }
    while ((n = fread(buf, 1, sizeof buf, a)) > 0)
        if (fwrite(buf, 1, n, b) != n) { ok = 0; break; }
    if (ferror(a)) ok = 0;
    fclose(a);
    if (fclose(b) != 0) ok = 0;
    return ok ? 0 : -1;
}

static int write_text(const char *p, const char *text)
{
    FILE *f = fopen(p, "w");
    if (!f) return -1;
    fputs(text, f);
    return fclose(f);
}

/* Check the download runs and is the version HA said, then put it in place. */
static void install(void)
{
    char dl[200], cur[200], prev[200], chk[200], cmd[300], line[96], want[64];
    FILE *pp;
    path(dl, sizeof dl, U.dir, "nest-ha.dl");
    path(cur, sizeof cur, U.dir, "nest-ha");
    path(prev, sizeof prev, U.dir, "nest-ha.prev");
    path(chk, sizeof chk, U.run_dir, "nest-ha.check");

    /* /media/data is noexec: run the check from the run dir. */
    mkdir(U.run_dir, 0755);
    if (copy_file(dl, chk) || chmod(chk, 0755)) { unlink(chk); fail("can't copy the build to %s", U.run_dir); return; }
    snprintf(cmd, sizeof cmd, "'%s' --version 2>/dev/null", chk);
    line[0] = 0;
    pp = popen(cmd, "r");
    if (pp) {
        if (!fgets(line, sizeof line, pp)) line[0] = 0;
        pclose(pp);
    }
    unlink(chk);
    line[strcspn(line, "\r\n")] = 0;
    snprintf(want, sizeof want, "nest-ha %s", U.req.version);
    if (strcmp(line, want)) {
        fail("the new build doesn't run here (it said \"%s\")", line);
        return;
    }

    if (rename(cur, prev) != 0 && errno != ENOENT) { fail("can't keep the current build", NULL); return; }
    if (rename(dl, cur) != 0) {
        rename(prev, cur);
        fail("can't put the new build in place", NULL);
        return;
    }
    chmod(cur, 0755);
    path(cmd, sizeof cmd, U.dir, "update-trying");
    unlink(cmd);
    path(cmd, sizeof cmd, U.dir, "update-result");
    unlink(cmd);
    path(cmd, sizeof cmd, U.dir, "update-pending");
    snprintf(line, sizeof line, "%s\n", U.req.version);
    if (write_text(cmd, line) != 0) {
        /* No pending marker = no automatic rollback: undo rather than risk it. */
        rename(cur, dl);
        rename(prev, cur);
        unlink(dl);
        fail("can't write the update marker", NULL);
        return;
    }
    sync();
    LOGI("update: %s staged, restarting into it", U.req.version);
    U.state = UPD_RESTART;
}

int update_service(void)
{
    int i, old_pct = U.progress;
    update_state old = U.state;
    if (U.state == UPD_INSTALLING) {
        install();
        return 1;
    }
    if (U.state != UPD_DOWNLOADING) return 0;
    for (i = 0; i < 16 && U.state == UPD_DOWNLOADING; i++) {
        char buf[4096];
        ssize_t n = read(U.fd, buf, sizeof buf);
        if (n < 0) {
            if (errno == EAGAIN || errno == EINTR) {
                if (now_ms() - U.last_rx_ms > STALL_MS) fail("the download stalled", NULL);
                break;
            }
            fail("download failed: %s", strerror(errno));
            break;
        }
        U.last_rx_ms = now_ms();
        if (n == 0) { finish_download(); break; }
        if (U.in_body) { body(buf, (size_t)n); continue; }
        {
            /* Headers: as much as fits in hdr; whatever didn't fit is body data. */
            size_t room = sizeof U.hdr - 1 - U.hlen, k = (size_t)n < room ? (size_t)n : room;
            memcpy(U.hdr + U.hlen, buf, k);
            U.hlen += k;
            if (headers() == 0 && U.in_body && k < (size_t)n) body(buf + k, (size_t)n - k);
        }
    }
    if (U.state == UPD_DOWNLOADING && U.req.size > 0)
        U.progress = (int)((U.got * 100LL) / U.req.size);
    return U.state != old || U.progress / 10 != old_pct / 10;
}

update_state update_get_state(void) { return U.state; }
int update_progress(void) { return U.state == UPD_DOWNLOADING ? U.progress : 0; }
const char *update_error(void) { return U.error; }
const char *update_target(void)
{
    return U.state == UPD_IDLE ? "" : U.req.version;
}

const char *update_state_name(update_state s)
{
    switch (s) {
    case UPD_DOWNLOADING: return "downloading";
    case UPD_INSTALLING: return "installing";
    case UPD_RESTART: return "restarting";
    case UPD_FAILED: return "failed";
    default: return "idle";
    }
}

int update_restart(void)
{
    char cmd[400];
    snprintf(cmd, sizeof cmd, "nohup sh '%s/nest-ha-boot' restart >/dev/null 2>&1 </dev/null &", U.dir);
    LOGI("update: %s", cmd);
    return system(cmd) == 0 ? 0 : -1;
}

static int read_first_line(const char *p, char *out, size_t cap)
{
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    if (!fgets(out, (int)cap, f)) out[0] = 0;
    fclose(f);
    out[strcspn(out, "\r\n")] = 0;
    return 0;
}

int update_confirm(char *msg, size_t cap)
{
    char p[200], v[64];
    path(p, sizeof p, U.dir, "update-pending");
    if (read_first_line(p, v, sizeof v) != 0) return 0;
    unlink(p);
    path(p, sizeof p, U.dir, "update-trying");
    unlink(p);
    sync();
    snprintf(msg, cap, "installed %s", v);
    LOGI("update: %s confirmed", v);
    return 1;
}

int update_take_result(char *out, size_t cap)
{
    char p[200];
    path(p, sizeof p, U.dir, "update-result");
    if (read_first_line(p, out, cap) != 0) return 0;
    unlink(p);
    return 1;
}
