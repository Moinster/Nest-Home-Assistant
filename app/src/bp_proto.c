/* Nest Gen 2 backplate protocol: CRC, framing, parsing and decoding. See bp_proto.h. */
#include "bp_proto.h"

#include <math.h>
#include <string.h>

static const uint8_t PRE[3] = { 0xd5, 0xaa, 0x96 };

uint16_t bp_crc16(const uint8_t *d, size_t len)
{
    uint16_t crc = 0;
    size_t i;
    int b;
    for (i = 0; i < len; i++) {
        crc ^= (uint16_t)d[i] << 8;
        for (b = 0; b < 8; b++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

int bp_cmd_forbidden(uint16_t type)
{
    return type == BP_CMD_SET_SWITCH ||
           (type >= BP_CMD_FW_BEGIN && type <= BP_CMD_FW_END);
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

int bp_encode(uint16_t type, const uint8_t *payload, uint16_t len, uint8_t *out, size_t outsz)
{
    size_t total = 3 + 4 + (size_t)len + 2;
    if (bp_cmd_forbidden(type)) return -1;
    if (len > BP_MAX_PAYLOAD || outsz < total) return -1;
    memcpy(out, PRE, 3);
    wr16(out + 3, type);
    wr16(out + 5, len);
    if (len) memcpy(out + 7, payload, len);
    wr16(out + 7 + len, bp_crc16(out + 3, 4 + (size_t)len));
    return (int)total;
}

void bp_parser_init(bp_parser *p) { memset(p, 0, sizeof *p); }

int bp_parser_feed(bp_parser *p, const uint8_t *in, size_t len, size_t *used, bp_frame *f)
{
    size_t i = 0;
    while (i < len) {
        uint8_t c = in[i++];
        /* Hunt for d5 aa 96; "d5 d5 aa 96" (backplate's extra d5) also matches.
         * On any error we drop the partial frame and hunt again: at the ~1 frame/s
         * rate this loses at most one frame. */
        if (p->n < 3) {
            if (c == PRE[0])                    p->n = 1;          /* (re)start on any d5 */
            else if (p->n == 1 && c == PRE[1])  p->n = 2;
            else if (p->n == 2 && c == PRE[2])  p->n = 3;
            else                                p->n = 0;
            if (p->n) memcpy(p->buf, PRE, p->n);
            continue;
        }
        p->buf[p->n++] = c;
        if (p->n < 7) continue;
        {
            uint16_t type = rd16(p->buf + 3), flen = rd16(p->buf + 5);
            size_t total = 3 + 4 + (size_t)flen + 2;
            if (flen > BP_MAX_PAYLOAD) { p->crc_errors++; p->n = 0; continue; }
            if (p->n < total) continue;
            if (rd16(p->buf + 7 + flen) != bp_crc16(p->buf + 3, 4 + (size_t)flen)) {
                p->crc_errors++;
                p->n = 0;
                continue;
            }
            p->frames++;
            f->type = type;
            f->len = flen;
            f->payload = p->buf + 7;
            p->n = 0; /* payload stays readable until the next feed call */
            *used = i;
            return 1;
        }
    }
    *used = i;
    return 0;
}

void bp_state_init(bp_state *s)
{
    memset(s, 0, sizeof *s);
    s->temp_c = s->rh_pct = NAN;
    s->st_voc_v = s->st_vi_v = s->st_vo_v = s->st_vb_v = NAN;
}

static void copy_text(char *dst, size_t dstsz, const uint8_t *src, size_t n)
{
    size_t i, k = 0;
    for (i = 0; i < n && k + 1 < dstsz; i++) {
        if (src[i] == 0) break;
        dst[k++] = (src[i] >= 0x20 && src[i] < 0x7f) ? (char)src[i] : '.';
    }
    dst[k] = 0;
}

int bp_decode(bp_state *s, const bp_frame *f)
{
    const uint8_t *p = f->payload;
    unsigned n = f->len, i;

    switch (f->type) {
    case BP_MSG_TEMP:
    case BP_MSG_TEMP_BUF:
        if (n < 4) return 0;
        s->temp_c = (int16_t)rd16(p) / 100.0;
        s->rh_pct = rd16(p + 2) / 10.0;
        s->temp_seq++;
        return 1;
    case BP_MSG_ALS:
        if (n < 4) return 0;
        s->als_ir = rd16(p);
        s->als_vis = rd16(p + 2);
        s->als_seq++;
        return 1;
    case BP_MSG_NEAR_PIR:
        if (n < 2) return 0;
        s->near_pir = rd16(p);
        s->near_pir_seq++;
        return 1;
    case BP_MSG_PIR:
        if (n < 4) return 0;
        s->pir_a = rd16(p);
        s->pir_b = rd16(p + 2);
        s->pir_seq++;
        return 1;
    case BP_MSG_SENSOR:
        if (n < 14) return 0;
        s->s_pir = rd16(p);
        s->s_px1 = rd16(p + 2);
        s->s_px1_div = rd16(p + 4);
        s->s_px2 = rd16(p + 6);
        s->s_px2_div = rd16(p + 8);
        s->s_als_ir = rd16(p + 10);
        s->s_als_vis = rd16(p + 12);
        s->sensor_seq++;
        return 1;
    case BP_MSG_STATUS:
        if (n < 16) return 0;
        s->st_state = p[0];
        s->st_flags = p[1];
        s->st_px0 = p[2];
        s->st_sw_a = p[3];
        s->st_sw_b = p[4];
        s->st_p2 = p[5];
        s->st_voc_v = rd16(p + 6) / 100.0; /* unit assumed like vi; always 0 so far */
        s->st_vi_v = rd16(p + 8) / 100.0;
        s->st_vo_v = rd16(p + 10) / 1000.0;
        s->st_vb_v = rd16(p + 12) / 1000.0;
        s->st_pins = p[14];
        s->st_wires = p[15];
        s->status_seq++;
        return 1;
    case BP_MSG_WIRES:
    case BP_MSG_PINS: {
        uint8_t *dst = f->type == BP_MSG_WIRES ? s->wires : s->pins;
        unsigned m = n < 16 ? n : 16;
        for (i = 0; i < m; i++) dst[i] = p[i];
        if (f->type == BP_MSG_WIRES) { s->wires_n = m; s->wires_seq++; }
        else s->pins_n = m;
        return 1;
    }
    case BP_MSG_TEXT:
        copy_text(s->text, sizeof s->text, p, n);
        return 1;
    case BP_MSG_FW_VERSION:
        copy_text(s->fw_version, sizeof s->fw_version, p, n);
        return 1;
    case BP_MSG_HW_VERSION:
        copy_text(s->hw_version, sizeof s->hw_version, p, n);
        return 1;
    case BP_MSG_END_BUF:
        s->end_buf_seq++;
        return 1;
    default:
        return 0;
    }
}
