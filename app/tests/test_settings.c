/* Settings file + Wi-Fi setup page (with the "sim" network). make test */
#define _GNU_SOURCE
#include "../src/settings.h"
#include "../src/net.h"
#include "../src/websetup.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int g_verbose = 0;
static int g_fail, g_pass;
#define CHECK(cond, ...) do { \
    if (cond) g_pass++; \
    else { g_fail++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
           fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static void test_settings_file(void)
{
    char path[] = "/tmp/nest_ha_confXXXXXX";
    settings a, b;
    FILE *f;
    int fd = mkstemp(path);
    close(fd);

    settings_defaults(&a);
    CHECK(a.brightness == 100 && a.click == 1 && a.fahrenheit && a.ring_step == 18 && !a.clock24, "defaults");
    a.brightness = 40; a.click = 0; a.fahrenheit = 0; a.ring_step = 12; a.off_s = 300; a.clock24 = 1;
    CHECK(settings_save(&a, path) == 0, "save");
    settings_defaults(&b);
    CHECK(settings_load(&b, path) == 0 && b.brightness == 40 && !b.click && !b.fahrenheit &&
          b.ring_step == 12 && b.off_s == 300 && b.clock24, "round trip");

    f = fopen(path, "w");
    fprintf(f, "brightness=5\nring_step=999\nbogus line\nclick = 9\nunknown=3\n");
    fclose(f);
    settings_defaults(&b);
    CHECK(settings_load(&b, path) == 0 && b.brightness == 10 && b.ring_step == 32 && b.click == 3, "clamped, junk ignored");
    unlink(path);
    settings_defaults(&b);
    CHECK(settings_load(&b, "/nonexistent/x.conf") == -1 && b.brightness == 100, "missing file keeps defaults");
}

/* One HTTP request to the setup page (served from this process). */
static void http(int port, const char *req, char *resp, size_t cap)
{
    struct sockaddr_in a;
    int fd = socket(AF_INET, SOCK_STREAM, 0), i;
    size_t n = 0;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    resp[0] = 0;
    if (connect(fd, (struct sockaddr *)&a, sizeof a)) { perror("connect"); close(fd); return; }
    if (send(fd, req, strlen(req), 0) < 0) { close(fd); return; }
    for (i = 0; i < 50 && n == 0; i++) { websetup_service(); usleep(10000); }  /* server side */
    while (n + 1 < cap) {
        ssize_t r = recv(fd, resp + n, cap - 1 - n, 0);
        if (r <= 0) break;
        n += (size_t)r;
    }
    resp[n] = 0;
    close(fd);
}

static void post(int port, const char *body, char *resp, size_t cap)
{
    char req[1024];
    snprintf(req, sizeof req, "POST /wifi HTTP/1.1\r\nHost: x\r\nContent-Type: application/x-www-form-urlencoded\r\n"
                              "Content-Length: %zu\r\n\r\n%s", strlen(body), body);
    http(port, req, resp, cap);
}

static void test_websetup(void)
{
    static char resp[16384];
    char body[256];
    net_status st;
    int port = 18000 + (getpid() % 1000), pin, i;

    net_init("sim");
    CHECK(net_valid_passphrase("") && !net_valid_passphrase("short") && net_valid_passphrase("longenough"), "passphrase rules");
    CHECK(net_valid_ssid("Home") && !net_valid_ssid("") && !net_valid_ssid("0123456789012345678901234567890123"), "ssid rules");
    CHECK(websetup_open(port) == 0, "listen");

    http(port, "GET / HTTP/1.1\r\nHost: x\r\n\r\n", resp, sizeof resp);
    CHECK(strstr(resp, "200 OK") && strstr(resp, "Settings &rsaquo; Wi-Fi") && !strstr(resp, "<form"), "closed until enabled");
    post(port, "pin=0000&ssid=Evil&pass=password123", resp, sizeof resp);
    CHECK(strstr(resp, "Setup is closed"), "post refused while closed");

    pin = websetup_enable(1);
    CHECK(pin >= 0 && pin <= 9999, "enabled with pin %d", pin);
    http(port, "GET / HTTP/1.1\r\nHost: x\r\n\r\n", resp, sizeof resp);
    CHECK(strstr(resp, "<form") && strstr(resp, "HomeNet-Guest") && strstr(resp, "CoffeeShop (18%, open)"), "form lists scanned networks");

    snprintf(body, sizeof body, "pin=%04d&ssid=HomeNet-Guest&pass=short", pin);
    post(port, body, resp, sizeof resp);
    CHECK(strstr(resp, "8 to 63 characters"), "short password rejected");

    snprintf(body, sizeof body, "pin=%04d&ssid=HomeNet-Guest&other=My+Hidden%%26Net&pass=s3cret%%21pass", pin);
    post(port, body, resp, sizeof resp);
    net_get_status(&st);
    CHECK(strstr(resp, "Saved.") && !strcmp(st.ssid, "My Hidden&Net"), "url-decoded hidden network joined (%s)", st.ssid);
    CHECK(strstr(resp, "My Hidden&amp;Net") != NULL, "escaped in the page");
    CHECK(strstr(websetup_message(), "Connecting to My Hidden&Net") != NULL, "message for the screen");

    /* The PIN is single-use; wrong PINs are limited. */
    snprintf(body, sizeof body, "pin=%04d&ssid=HomeNet&pass=password123", pin);
    post(port, body, resp, sizeof resp);
    net_get_status(&st);
    CHECK((strstr(resp, "Wrong PIN") || strstr(resp, "Too many")) && strcmp(st.ssid, "HomeNet"), "old PIN no longer works");
    for (i = 0; i < 6; i++) post(port, "pin=abcd&ssid=HomeNet&pass=password123", resp, sizeof resp);
    CHECK(strstr(resp, "Wrong PIN") || strstr(resp, "Too many"), "still refusing");

    websetup_enable(0);
    http(port, "GET / HTTP/1.1\r\nHost: x\r\n\r\n", resp, sizeof resp);
    CHECK(!strstr(resp, "<form"), "closed again");
    websetup_close();
}

int main(void)
{
    test_settings_file();
    test_websetup();
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
