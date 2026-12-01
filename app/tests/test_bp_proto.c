/* Unit tests for bp_proto.c against the 2026-12-01 ttyO2 capture.
 * Build + run on the PC: make test   (see app/Makefile)
 * Expected numbers come from docs/backplate-protocol.md and nlclient's own log. */
#include "../src/bp_proto.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail, g_pass;

#define CHECK(cond, ...) do { \
    if (cond) g_pass++; \
    else { g_fail++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
           fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

#define NEAR(a, b) (fabs((a) - (b)) < 1e-6)

static size_t load_hex(const char *path, uint8_t *out, size_t cap)
{
    FILE *f = fopen(path, "r");
    char line[256];
    size_t n = 0;
    if (!f) { fprintf(stderr, "cannot open %s\n", path); exit(2); }
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        if (*p == '#') continue;
        while (p[0] && p[1] && p[0] != '\n' && n < cap) {
            unsigned v;
            if (sscanf(p, "%2x", &v) != 1) break;
            out[n++] = (uint8_t)v;
            p += 2;
        }
    }
    fclose(f);
    return n;
}

typedef struct { unsigned count[256]; unsigned total; } type_counts;

/* Feed data in chunks of varying size (1..chunk_max) to exercise reassembly. */
static void run_stream(const uint8_t *d, size_t n, size_t chunk_max, bp_parser *ps,
                       bp_state *st, type_counts *tc, unsigned *seen_temp_first,
                       double *first_t, double *first_rh)
{
    size_t off = 0, k = 1;
    bp_parser_init(ps);
    bp_state_init(st);
    memset(tc, 0, sizeof *tc);
    while (off < n) {
        size_t len = k < n - off ? k : n - off, pos = 0, used;
        bp_frame f;
        while (pos < len && bp_parser_feed(ps, d + off + pos, len - pos, &used, &f)) {
            pos += used;
            if (f.type < 256) tc->count[f.type]++;
            tc->total++;
            bp_decode(st, &f);
            if ((f.type == BP_MSG_TEMP) && seen_temp_first && !*seen_temp_first) {
                *seen_temp_first = 1;
                *first_t = st->temp_c;
                *first_rh = st->rh_pct;
            }
        }
        off += len;
        k = k % chunk_max + 1;
    }
}

static void test_crc_and_encode(void)
{
    /* Published example: "relay W1 off" = d5aa96 8200 0200 0000 08b2. */
    static const uint8_t w1off[] = { 0x82, 0x00, 0x02, 0x00, 0x00, 0x00 };
    uint8_t out[64];
    int n;
    CHECK(bp_crc16(w1off, sizeof w1off) == 0xb208, "crc of published frame = %04x", bp_crc16(w1off, sizeof w1off));

    /* Frames nlclient sent in the capture. */
    n = bp_encode(BP_CMD_REQ_PERIODIC, NULL, 0, out, sizeof out);
    CHECK(n == 9 && !memcmp(out, "\xd5\xaa\x96\x83\x00\x00\x00\xe4\x46", 9), "encode 0083");
    n = bp_encode(BP_CMD_REQ_BUFFERS, NULL, 0, out, sizeof out);
    CHECK(n == 9 && !memcmp(out, "\xd5\xaa\x96\xa2\x00\x00\x00\x1e\x07", 9), "encode 00a2");

    /* Safety: relay and firmware-update frames can never be built. */
    CHECK(bp_encode(BP_CMD_SET_SWITCH, w1off + 4, 2, out, sizeof out) == -1, "0082 refused");
    CHECK(bp_encode(0x0091, NULL, 0, out, sizeof out) == -1, "0091 refused");
    CHECK(bp_encode(0x0092, NULL, 0, out, sizeof out) == -1, "0092 refused");
    CHECK(bp_encode(0x0093, NULL, 0, out, sizeof out) == -1, "0093 refused");
    CHECK(bp_encode(0x0090, NULL, 0, out, sizeof out) == 9, "0090 allowed");
    CHECK(bp_encode(0x0094, NULL, 0, out, sizeof out) == 9, "0094 allowed");
    CHECK(bp_encode(BP_CMD_RESET, NULL, 0, out, 8) == -1, "too small buffer refused");
}

static void test_rx_capture(const char *dir)
{
    static uint8_t data[16384];
    char path[512];
    size_t n, chunk;
    bp_parser ps;
    bp_state st;
    type_counts tc;
    unsigned seen = 0;
    double t0 = 0, rh0 = 0;

    snprintf(path, sizeof path, "%s/bp_rx_2026-12-01.hex", dir);
    n = load_hex(path, data, sizeof data);
    CHECK(n == 7896, "rx fixture length %zu", n);

    for (chunk = 1; chunk <= 64; chunk = chunk * 2 + 1) {
        seen = 0;
        run_stream(data, n, chunk, &ps, &st, &tc, &seen, &t0, &rh0);
        CHECK(ps.crc_errors == 0, "chunk %zu: crc errors %lu", chunk, ps.crc_errors);
        CHECK(tc.total == 567, "chunk %zu: rx frames %u", chunk, tc.total); /* 567 rx + 66 tx = 633 */
        CHECK(tc.count[BP_MSG_ALS] == 239, "ALS %u", tc.count[BP_MSG_ALS]);
        CHECK(tc.count[BP_MSG_NEAR_PIR] == 239, "NEAR_PIR %u", tc.count[BP_MSG_NEAR_PIR]);
        CHECK(tc.count[BP_MSG_PIR] == 30, "PIR %u", tc.count[BP_MSG_PIR]);
        CHECK(tc.count[BP_MSG_TEMP] == 8, "TEMP %u", tc.count[BP_MSG_TEMP]);
        CHECK(tc.count[BP_MSG_STATUS] == 8, "STATUS %u", tc.count[BP_MSG_STATUS]);
        CHECK(tc.count[BP_MSG_SENSOR] == 8, "SENSOR %u", tc.count[BP_MSG_SENSOR]);
        CHECK(tc.count[BP_MSG_END_BUF] == 8, "END_BUF %u", tc.count[BP_MSG_END_BUF]);
        CHECK(tc.count[0x38] == 8, "0038 %u", tc.count[0x38]);
    }

    /* First TEMP at 13:59:43: nlclient logged "temp message 2276 434". */
    CHECK(NEAR(t0, 22.76) && NEAR(rh0, 43.4), "first temp %.2f / %.1f", t0, rh0);
    /* Last STATUS at 14:03:16: 01 56 0f 00 00 00 00 00 fe 0b 97 12 e2 0e 14 14 */
    CHECK(st.st_state == 1 && st.st_flags == 0x56 && st.st_px0 == 0x0f, "status bytes");
    CHECK(NEAR(st.st_vi_v, 30.70) && NEAR(st.st_vo_v, 4.759) && NEAR(st.st_vb_v, 3.810),
          "status volts vi %.2f vo %.3f vb %.3f", st.st_vi_v, st.st_vo_v, st.st_vb_v);
    CHECK(st.st_pins == 0x14 && st.st_wires == 0x14 && st.st_sw_a == 0 && st.st_sw_b == 0, "pins/wires/switches");
    /* Last SENSOR at 14:03:13: 3f 20 18 1f 08 00 00 00 00 00 34 01 27 00 */
    CHECK(st.s_pir == 0x203f && st.s_px1 == 0x1f18 && st.s_px1_div == 8 && st.s_px2 == 0 &&
          st.s_als_ir == 0x134 && st.s_als_vis == 0x27, "sensor block");
    CHECK(st.status_seq == 8 && st.sensor_seq == 8 && st.als_seq == 239, "seq counters");
}

static void test_tx_capture(const char *dir)
{
    static uint8_t data[4096];
    char path[512];
    size_t n;
    bp_parser ps;
    bp_state st;
    type_counts tc;

    snprintf(path, sizeof path, "%s/bp_tx_2026-12-01.hex", dir);
    n = load_hex(path, data, sizeof data);
    CHECK(n == 620, "tx fixture length %zu", n);
    run_stream(data, n, 7, &ps, &st, &tc, NULL, NULL, NULL);
    CHECK(ps.crc_errors == 0 && tc.total == 66, "tx frames %u, crc errors %lu", tc.total, ps.crc_errors);
    CHECK(tc.count[0x83] == 8 && tc.count[0xa2] == 8 && tc.count[0xa3] == 8 && tc.count[0xb1] == 35, "tx types");
    CHECK(tc.count[0x82] == 0, "no relay frames in capture");
}

static void test_resync(void)
{
    /* Garbage, a truncated frame, a corrupted frame, then a good TEMP frame. */
    static const uint8_t good[] = { 0xd5, 0xd5, 0xaa, 0x96, 0x02, 0x00, 0x04, 0x00, 0xe4, 0x08, 0xb2, 0x01, 0xf3, 0x06 };
    uint8_t buf[128];
    size_t n = 0, pos = 0, used;
    bp_parser ps;
    bp_frame f;
    int got = 0;
    const uint8_t junk[] = { 0x00, 0xd5, 0x13, 0xaa, 0x96, 0xd5, 0xaa };
    memcpy(buf + n, junk, sizeof junk); n += sizeof junk;
    memcpy(buf + n, good, 10); n += 10;               /* truncated: next d5 restarts */
    memcpy(buf + n, good, sizeof good); buf[n + 9] ^= 0xff; n += sizeof good; /* bad crc */
    memcpy(buf + n, good, sizeof good); n += sizeof good;
    bp_parser_init(&ps);
    while (pos < n && bp_parser_feed(&ps, buf + pos, n - pos, &used, &f)) {
        pos += used;
        if (f.type == BP_MSG_TEMP && f.len == 4) got++;
    }
    CHECK(got == 1, "resync: got %d good frames", got);
    CHECK(ps.crc_errors >= 1, "resync: crc errors counted (%lu)", ps.crc_errors);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "tests/fixtures";
    test_crc_and_encode();
    test_rx_capture(dir);
    test_tx_capture(dir);
    test_resync();
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
