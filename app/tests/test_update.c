/* Updates from HA (src/update.c): sha256, command checks, download + staging against a
 * tiny local HTTP server, confirm and rollback results. make test */
#define _GNU_SOURCE
#include "../src/update.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

int g_verbose = 0;
static int g_fail, g_pass;
#define CHECK(cond, ...) do { \
    if (cond) g_pass++; \
    else { g_fail++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
           fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static void hex_of(const char *s, size_t n, char out[65])
{
    sha256_ctx c;
    sha256_init(&c);
    sha256_update(&c, s, n);
    sha256_hex(&c, out);
}

static void test_sha256(void)
{
    char h[65];
    sha256_ctx c;
    int i;
    hex_of("", 0, h);
    CHECK(!strcmp(h, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"), "empty: %s", h);
    hex_of("abc", 3, h);
    CHECK(!strcmp(h, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"), "abc: %s", h);
    hex_of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, h);
    CHECK(!strcmp(h, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"), "two blocks: %s", h);
    sha256_init(&c);                       /* a million 'a', fed in odd-sized pieces */
    for (i = 0; i < 1000000; ) {
        static const char a[777] = { [0 ... 776] = 'a' };
        int n = 1000000 - i < 777 ? 1000000 - i : 777;
        sha256_update(&c, a, (size_t)n);
        i += n;
    }
    sha256_hex(&c, h);
    CHECK(!strcmp(h, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"), "1M a: %s", h);
}

static void test_parse(void)
{
    char host[64], p[128], err[96];
    int port;
    update_req r;
    const char *ok = "{\"cmd\":\"update\",\"version\":\"0.4.1\",\"url\":\"http://10.0.0.5:8123/api/nest_ha_hub/firmware/abc\","
                     "\"sha256\":\"BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD\",\"size\":653052}";
    CHECK(update_parse_url("http://10.0.0.5:8123/a/b", host, sizeof host, &port, p, sizeof p) == 0 &&
          !strcmp(host, "10.0.0.5") && port == 8123 && !strcmp(p, "/a/b"), "url with port");
    CHECK(update_parse_url("http://ha.lan", host, sizeof host, &port, p, sizeof p) == 0 &&
          !strcmp(host, "ha.lan") && port == 80 && !strcmp(p, "/"), "url without port/path");
    CHECK(update_parse_url("https://ha.lan/x", host, sizeof host, &port, p, sizeof p) != 0, "https refused");
    CHECK(update_parse_url("http://ha.lan:99999/x", host, sizeof host, &port, p, sizeof p) != 0, "bad port");
    CHECK(update_parse_url("http://:80/x", host, sizeof host, &port, p, sizeof p) != 0, "no host");

    CHECK(update_parse(ok, strlen(ok), &r, err, sizeof err) == 0 && !strcmp(r.version, "0.4.1") && r.size == 653052 &&
          !strcmp(r.sha256, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"), "good command: %s", err);
    {
        static const char *bad[] = {
            "{\"version\":\"0.4.1; reboot\",\"url\":\"http://h/x\",\"sha256\":\"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\",\"size\":5}",
            "{\"version\":\"0.4.1\",\"url\":\"https://h/x\",\"sha256\":\"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\",\"size\":5}",
            "{\"version\":\"0.4.1\",\"url\":\"http://h/x\",\"sha256\":\"zz7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\",\"size\":5}",
            "{\"version\":\"0.4.1\",\"url\":\"http://h/x\",\"sha256\":\"ba78\",\"size\":5}",
            "{\"version\":\"0.4.1\",\"url\":\"http://h/x\",\"sha256\":\"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\",\"size\":0}",
            "{\"version\":\"0.4.1\",\"url\":\"http://h/x\",\"sha256\":\"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\",\"size\":99999999}",
            "{\"url\":\"http://h/x\",\"sha256\":\"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\",\"size\":5}",
        };
        size_t i;
        for (i = 0; i < sizeof bad / sizeof bad[0]; i++)
            CHECK(update_parse(bad[i], strlen(bad[i]), &r, err, sizeof err) != 0, "bad command %d accepted", (int)i);
    }
}

/* ---- a one-shot HTTP server in a child process ---- */

static pid_t serve(const char *resp, size_t rlen, int *port)
{
    struct sockaddr_in a;
    socklen_t al = sizeof a;
    int one = 1, ls = socket(AF_INET, SOCK_STREAM, 0);
    pid_t pid;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(ls, (struct sockaddr *)&a, sizeof a) || listen(ls, 1) ||
        getsockname(ls, (struct sockaddr *)&a, &al)) { perror("server"); exit(1); }
    *port = ntohs(a.sin_port);
    pid = fork();
    if (pid == 0) {
        char req[1024];
        size_t off = 0;
        int c = accept(ls, NULL, NULL);
        ssize_t n = read(c, req, sizeof req - 1);
        (void)n;
        while (off < rlen) {                    /* in pieces, like a real network */
            size_t k = rlen - off > 3000 ? 3000 : rlen - off;
            if (write(c, resp + off, k) < 0) break;
            off += k;
            usleep(1000);
        }
        close(c);
        _exit(0);
    }
    close(ls);
    return pid;
}

static char g_dir[64], g_run[80];

static int run_update(const char *body, size_t blen, const char *status, const char *version,
                      const char *sha_override, long size_override)
{
    char resp[200000], url[128], js[600], sha[65], err[96];
    int port, n, guard = 0;
    pid_t pid;
    update_req r;
    n = snprintf(resp, sizeof resp, "HTTP/1.0 %s\r\nContent-Type: application/octet-stream\r\n\r\n", status);
    memcpy(resp + n, body, blen);
    pid = serve(resp, (size_t)n + blen, &port);
    hex_of(body, blen, sha);
    snprintf(url, sizeof url, "http://127.0.0.1:%d/api/nest_ha_hub/firmware/tok", port);
    snprintf(js, sizeof js, "{\"cmd\":\"update\",\"version\":\"%s\",\"url\":\"%s\",\"sha256\":\"%s\",\"size\":%ld}",
             version, url, sha_override ? sha_override : sha, size_override ? size_override : (long)blen);
    if (update_parse(js, strlen(js), &r, err, sizeof err)) { fprintf(stderr, "parse: %s\n", err); return -1; }
    if (update_begin(&r) == 0) {
        while ((update_get_state() == UPD_DOWNLOADING || update_get_state() == UPD_INSTALLING) && guard++ < 20000) {
            update_service();
            usleep(500);
        }
    }
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    return 0;
}

static int file_is(const char *dir, const char *name, const char *want)
{
    char p[200], buf[256];
    size_t n;
    FILE *f;
    snprintf(p, sizeof p, "%s/%s", dir, name);
    f = fopen(p, "r");
    if (!f) return 0;
    n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    return !strcmp(buf, want);
}

static int exists(const char *dir, const char *name)
{
    char p[200];
    struct stat st;
    snprintf(p, sizeof p, "%s/%s", dir, name);
    return stat(p, &st) == 0;
}

static void put(const char *dir, const char *name, const char *text)
{
    char p[200];
    FILE *f;
    snprintf(p, sizeof p, "%s/%s", dir, name);
    f = fopen(p, "w");
    fputs(text, f);
    fclose(f);
}

static void test_download(void)
{
    static const char good[] = "#!/bin/sh\necho \"nest-ha 0.9.0\"\n";
    static const char other[] = "#!/bin/sh\necho \"nest-ha 0.8.0\"\n";
    char big[150000], msg[96];
    size_t i;

    strcpy(g_dir, "/tmp/nest_ha_updXXXXXX");
    if (!mkdtemp(g_dir)) { perror("mkdtemp"); exit(1); }
    snprintf(g_run, sizeof g_run, "%s/run", g_dir);
    update_init(g_dir, g_run, "127.0.0.1");
    put(g_dir, "nest-ha", "old build\n");

    /* Good update: staged, old build kept, marker written. */
    run_update(good, strlen(good), "200 OK", "0.9.0", NULL, 0);
    CHECK(update_get_state() == UPD_RESTART, "good update not staged: %s (%s)",
          update_state_name(update_get_state()), update_error());
    CHECK(file_is(g_dir, "nest-ha", good), "new build not in place");
    CHECK(file_is(g_dir, "nest-ha.prev", "old build\n"), "old build not kept as nest-ha.prev");
    CHECK(file_is(g_dir, "update-pending", "0.9.0\n"), "no update-pending marker");
    CHECK(!exists(g_dir, "nest-ha.dl") && !exists(g_run, "nest-ha.check"), "leftovers after staging");
    CHECK(!strcmp(update_target(), "0.9.0"), "target");

    /* A second request while one is staged is refused. */
    run_update(good, strlen(good), "200 OK", "0.9.0", NULL, 0);
    CHECK(update_get_state() == UPD_RESTART, "busy update overwritten");

    /* The new build confirms itself once connected. */
    CHECK(update_confirm(msg, sizeof msg) == 1 && !strcmp(msg, "installed 0.9.0"), "confirm: %s", msg);
    CHECK(!exists(g_dir, "update-pending") && update_confirm(msg, sizeof msg) == 0, "confirm twice");

    /* Pretend we restarted: the module is idle again (as in a new process). */
    update_init(g_dir, g_run, "127.0.0.1");
    CHECK(update_get_state() == UPD_IDLE, "init doesn't reset");
    put(g_dir, "nest-ha", "old build\n");

    /* Corrupt download: sha256 mismatch, nothing changes. */
    run_update(good, strlen(good), "200 OK", "0.9.0",
               "0000000000000000000000000000000000000000000000000000000000000000", 0);
    CHECK(update_get_state() == UPD_FAILED && strstr(update_error(), "sha256"), "sha mismatch: %s", update_error());
    CHECK(file_is(g_dir, "nest-ha", "old build\n") && !exists(g_dir, "nest-ha.dl") && !exists(g_dir, "update-pending"),
          "a corrupt download touched the install");

    /* Short download. */
    run_update(good, strlen(good), "200 OK", "0.9.0", NULL, (long)strlen(good) + 10);
    CHECK(update_get_state() == UPD_FAILED && strstr(update_error(), "incomplete"), "short: %s", update_error());

    /* HTTP error. */
    run_update("nope", 4, "404 Not Found", "0.9.0", NULL, 0);
    CHECK(update_get_state() == UPD_FAILED && strstr(update_error(), "404"), "404: %s", update_error());

    /* Build that says another version (wrong file, or doesn't run here). */
    run_update(other, strlen(other), "200 OK", "0.9.0", NULL, 0);
    CHECK(update_get_state() == UPD_FAILED && strstr(update_error(), "doesn't run"), "version check: %s", update_error());
    CHECK(file_is(g_dir, "nest-ha", "old build\n"), "a wrong build was installed");

    /* A larger body in many pieces, with progress. */
    memcpy(big, good, strlen(good));
    for (i = strlen(good); i < sizeof big; i++) big[i] = (char)('#');
    big[sizeof big - 1] = '\n';
    run_update(big, sizeof big, "200 OK", "0.9.0", NULL, 0);
    CHECK(update_get_state() == UPD_RESTART, "big update: %s", update_error());

    /* Nothing listening. */
    update_init(g_dir, g_run, "127.0.0.1");
    {
        update_req r;
        char err[96];
        const char *js = "{\"version\":\"1.0.0\",\"url\":\"http://127.0.0.1:1/x\",\"sha256\":"
                         "\"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\",\"size\":5}";
        CHECK(update_parse(js, strlen(js), &r, err, sizeof err) == 0, "parse");
        CHECK(update_begin(&r) != 0 && update_get_state() == UPD_FAILED && strstr(update_error(), "connect"),
              "no server: %s", update_error());
    }

    /* A rollback left by nest-ha-boot is reported once. */
    put(g_dir, "update-result", "rolled back from 0.9.0: it didn't connect\n");
    CHECK(update_take_result(msg, sizeof msg) == 1 && !strcmp(msg, "rolled back from 0.9.0: it didn't connect"), "result");
    CHECK(update_take_result(msg, sizeof msg) == 0, "result read twice");
}

int main(void)
{
    char cmd[128];
    signal(SIGPIPE, SIG_IGN);
    test_sha256();
    test_parse();
    test_download();
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);
    if (system(cmd) != 0) { /* best effort */ }
    printf("test_update: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
