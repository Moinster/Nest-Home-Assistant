/* Nest Gen 2 backplate serial protocol (display <-> backplate on /dev/ttyO2, 115200 8N1).
 * Pure protocol code: no I/O, so it is unit-tested on the PC (tests/test_bp_proto.c).
 * See docs/backplate-protocol.md for the format and the capture it was confirmed against.
 *
 * Frame: [d5] d5 aa 96 | type u16 LE | len u16 LE | payload | crc u16 LE
 *        CRC-16/XMODEM over type+len+payload. Backplate->display frames carry an extra d5.
 */
#ifndef NEST_HA_BP_PROTO_H
#define NEST_HA_BP_PROTO_H

#include <stddef.h>
#include <stdint.h>

#define BP_MAX_PAYLOAD 256

/* Backplate -> display */
enum {
    BP_MSG_TEXT        = 0x0001,
    BP_MSG_TEMP        = 0x0002,
    BP_MSG_WIRES       = 0x0004,
    BP_MSG_PIR         = 0x0005,
    BP_MSG_ACK_SWITCH  = 0x0006,
    BP_MSG_NEAR_PIR    = 0x0007,
    BP_MSG_PROX        = 0x0008,
    BP_MSG_PINS        = 0x0009,
    BP_MSG_ALS         = 0x000a,
    BP_MSG_STATUS      = 0x000b,
    BP_MSG_SENSOR      = 0x000c,
    BP_MSG_FW_VERSION  = 0x0018,
    BP_MSG_HW_VERSION  = 0x001e,
    BP_MSG_TEMP_BUF    = 0x0022,
    BP_MSG_PWR_BUF     = 0x002b,
    BP_MSG_END_BUF     = 0x002f
};

/* Display -> backplate */
enum {
    BP_CMD_SET_SWITCH   = 0x0082, /* FORBIDDEN: switches HVAC relays */
    BP_CMD_REQ_PERIODIC = 0x0083,
    BP_CMD_WIRES_ACK    = 0x008f,
    BP_CMD_FW_BEGIN     = 0x0091, /* FORBIDDEN: backplate firmware update */
    BP_CMD_FW_DATA      = 0x0092, /* FORBIDDEN */
    BP_CMD_FW_END       = 0x0093, /* FORBIDDEN */
    BP_CMD_GET_FW_VER   = 0x0098,
    BP_CMD_GET_HW_VER   = 0x009e,
    BP_CMD_REQ_BUFFERS  = 0x00a2,
    BP_CMD_END_BUF_ACK  = 0x00a3,
    BP_CMD_RESET        = 0x00ff
};

uint16_t bp_crc16(const uint8_t *data, size_t len);

/* 1 if this display->backplate type must never be sent (relays, firmware update). */
int bp_cmd_forbidden(uint16_t type);

/* Encode a display->backplate frame into out (needs 3+4+len+2 bytes).
 * Returns the frame length, or -1 if the type is forbidden or it does not fit. */
int bp_encode(uint16_t type, const uint8_t *payload, uint16_t len, uint8_t *out, size_t outsz);

/* Streaming frame parser: feed raw bytes, get complete frames. */
typedef struct {
    uint8_t buf[3 + 4 + BP_MAX_PAYLOAD + 2];
    size_t n;
    unsigned long crc_errors;
    unsigned long frames;
} bp_parser;

typedef struct {
    uint16_t type;
    uint16_t len;
    const uint8_t *payload; /* valid until the next bp_parser_feed call */
} bp_frame;

void bp_parser_init(bp_parser *p);
/* Consume bytes from in[0..len). Returns 1 and fills *f when a frame is complete
 * (*used = bytes consumed so far; call again with the rest), 0 when all input
 * was consumed without completing a frame. Bad CRCs are dropped and counted. */
int bp_parser_feed(bp_parser *p, const uint8_t *in, size_t len, size_t *used, bp_frame *f);

/* Decoded backplate state. Fields keep their last value; *_seq count updates. */
typedef struct {
    /* 0002 / 0022 */
    double temp_c, rh_pct;
    unsigned temp_seq;
    /* 000a, every ~1 s */
    unsigned als_ir, als_vis, als_seq;
    /* 0007, every ~1 s */
    unsigned near_pir, near_pir_seq;
    /* 0005 */
    unsigned pir_a, pir_b, pir_seq;
    /* 000c, every 30 s */
    unsigned s_pir, s_px1, s_px1_div, s_px2, s_px2_div, s_als_ir, s_als_vis, sensor_seq;
    /* 000b, every 30 s */
    unsigned st_state, st_flags, st_px0, st_sw_a, st_sw_b, st_p2, st_pins, st_wires;
    double st_voc_v, st_vi_v, st_vo_v, st_vb_v;
    unsigned status_seq;
    /* 0004 / 0009 (13 / 15 entries, 1 = present) */
    uint8_t wires[16], pins[16];
    unsigned wires_n, pins_n, wires_seq;
    /* 0001 / 0018 / 001e text */
    char text[64], fw_version[32], hw_version[32];
    unsigned end_buf_seq;
} bp_state;

void bp_state_init(bp_state *s);
/* Update state from one frame. Returns 1 if the type was understood, 0 otherwise. */
int bp_decode(bp_state *s, const bp_frame *f);

#endif
