/* End-to-end test of backend_nest's backplate link, on the PC, with no hardware.
 * A pseudo-terminal plays the backplate: we check the driver's reset/handshake, its
 * END_BUF acknowledgements, the decoded sensor values, and that it never writes a
 * forbidden frame (relay 0x0082, firmware 0x0091-0x0093). Uses the captured rx stream.
 * Build + run: make test */
#define _GNU_SOURCE
#include "../src/bp_proto.h"
#include "../src/sensors.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pty.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

int g_verbose = 0;
extern backend backend_nest;
void backend_nest_config(const char *backplate_dev, int force);

static int g_fail, g_pass;
#define CHECK(cond, ...) do { \
    if (cond) g_pass++; \
    else { g_fail++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
           fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static int master_fd;
static bp_parser tx_parser;            /* parses what the driver writes */
static unsigned tx_count[256], tx_total, tx_forbidden;
static uint8_t last_wires_ack[32];
static unsigned last_wires_ack_len;

static void pump(int ms)
{
    struct timeval t0, t;
    input_event ev;
    gettimeofday(&t0, NULL);
    do {
        uint8_t buf[512];
        ssize_t r;
        backend_nest.next_event(&backend_nest, &ev); /* services the backplate link */
        while ((r = read(master_fd, buf, sizeof buf)) > 0) {
            size_t off = 0, used;
            bp_frame f;
            while (off < (size_t)r && bp_parser_feed(&tx_parser, buf + off, (size_t)r - off, &used, &f)) {
                off += used;
                tx_total++;
                if (f.type < 256) tx_count[f.type]++;
                if (bp_cmd_forbidden(f.type)) tx_forbidden++;
                if (f.type == BP_CMD_WIRES_ACK && f.len <= sizeof last_wires_ack) {
                    memcpy(last_wires_ack, f.payload, f.len);
                    last_wires_ack_len = f.len;
                }
            }
        }
        usleep(2000);
        gettimeofday(&t, NULL);
    } while ((t.tv_sec - t0.tv_sec) * 1000L + (t.tv_usec - t0.tv_usec) / 1000L < ms);
}

/* Write a backplate->display frame (with the extra leading d5 the real backplate sends). */
static void bp_tx(uint16_t type, const uint8_t *payload, uint16_t len)
{
    uint8_t frame[300];
    int n = bp_encode(type, payload, len, frame + 1, sizeof frame - 1);
    frame[0] = 0xd5;
    if (n < 0 || write(master_fd, frame, (size_t)n + 1) != n + 1) { perror("bp_tx"); exit(2); }
}

static size_t load_hex(const char *path, uint8_t *out, size_t cap)
{
    FILE *f = fopen(path, "r");
    char line[256];
    size_t n = 0;
    if (!f) { fprintf(stderr, "cannot open %s\n", path); exit(2); }
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        unsigned v;
        if (*p == '#') continue;
        while (p[0] && p[1] && p[0] != '\n' && n < cap && sscanf(p, "%2x", &v) == 1) {
            out[n++] = (uint8_t)v;
            p += 2;
        }
    }
    fclose(f);
    return n;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "tests/fixtures";
    static const uint8_t wires[13] = { 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0 };
    static uint8_t rx[16384];
    char slave_name[128], path[512];
    int slave_fd;
    size_t n, off;
    sensor_state s;

    if (openpty(&master_fd, &slave_fd, slave_name, NULL, NULL) != 0) { perror("openpty"); return 2; }
    fcntl(master_fd, F_SETFL, O_NONBLOCK);
    bp_parser_init(&tx_parser);

    /* Bring the link up: the driver must send RESET and wait for the wire table. */
    backend_nest_config(slave_name, 0);
    backend_nest.open(&backend_nest, "/nonexistent-input");
    pump(100);
    CHECK(tx_count[0xff] == 1, "driver sent %u RESET frames", tx_count[0xff]);
    backend_nest.poll_sensors(&backend_nest, &s);
    CHECK(isnan(s.temperature_c) && isnan(s.light) && s.occupancy == -1, "no data before handshake");

    /* Backplate answers with a banner and its wire table. */
    bp_tx(0x0001, (const uint8_t *)"4.2.8 2019-04-03 17:36:54 K", 27);
    bp_tx(0x0004, wires, sizeof wires);
    pump(100);
    CHECK(tx_count[0x8f] == 1 && last_wires_ack_len == 13 && !memcmp(last_wires_ack, wires, 13),
          "wire table echoed (%u, len %u)", tx_count[0x8f], last_wires_ack_len);
    CHECK(tx_count[0x83] == 1, "periodic reports requested (%u)", tx_count[0x83]);
    CHECK(tx_count[0x98] == 1 && tx_count[0x9e] == 1, "identify requests sent");

    /* Replay 4 minutes of real backplate traffic in pieces. */
    snprintf(path, sizeof path, "%s/bp_rx_2026-12-01.hex", dir);
    n = load_hex(path, rx, sizeof rx);
    for (off = 0; off < n; off += 97) {
        size_t k = n - off < 97 ? n - off : 97;
        if (write(master_fd, rx + off, k) != (ssize_t)k) { perror("write"); return 2; }
        pump(3);
    }
    pump(200);
    CHECK(tx_count[0xa3] == 8, "END_BUF acknowledged %u times (expect 8)", tx_count[0xa3]);

    backend_nest.poll_sensors(&backend_nest, &s);
    /* Last TEMP in the capture (14:03:13, after a warm hand/breath): 23.41 C, 57.7 %. */
    CHECK(fabs(s.temperature_c - 23.41) < 1e-6 && fabs(s.humidity_pct - 57.7) < 1e-6,
          "sensors %.2f C %.1f %%", s.temperature_c, s.humidity_pct);
    CHECK(s.occupancy == 1, "occupancy from PIR/near-PIR (%d)", s.occupancy);
    /* Ambient light: the raw visible count from the last MSG_ALS (1/s). */
    CHECK(!isnan(s.light) && s.light >= 0 && s.light < 65536, "ambient light %.0f", s.light);

    /* Far-field PIR motion (someone walking up, out of near-PIR range) wakes the screen. */
    pump(1600);
    CHECK(!backend_nest.user_near(&backend_nest), "nobody near after 1.5 s of quiet");
    {
        static const uint8_t none[4] = { 0, 0, 0, 0 }, motion[4] = { 0x80, 0x01, 0, 0 };
        bp_tx(0x0005, none, 4);
        pump(20);
        CHECK(!backend_nest.user_near(&backend_nest), "PIR (0,0) is not motion");
        bp_tx(0x0005, motion, 4);
        pump(20);
        CHECK(backend_nest.user_near(&backend_nest), "PIR motion wakes the screen");
    }

    /* Safety: nothing forbidden was ever written. */
    CHECK(tx_forbidden == 0 && tx_count[0x82] == 0, "forbidden frames written: %u", tx_forbidden);
    CHECK(tx_parser.crc_errors == 0, "driver frames all valid (%lu crc errors)", tx_parser.crc_errors);

    backend_nest.close(&backend_nest);
    close(slave_fd);
    printf("%d passed, %d failed (driver wrote %u frames)\n", g_pass, g_fail, tx_total);
    return g_fail ? 1 : 0;
}
