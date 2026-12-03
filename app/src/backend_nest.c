/* Real-device backend for the Nest Gen 2 display (see docs/device-inventory.md and
 * docs/backplate-protocol.md).
 *
 *  - Ring + click: Linux input devices. Ring = /dev/input/event1 (avago-adbs-a330, EV_REL),
 *    click = /dev/input/event2 (twl4030_pwrbutton, EV_KEY). --input takes a comma list.
 *  - Temperature, humidity, light, proximity/PIR: the backplate MCU over /dev/ttyO2,
 *    115200 8N1 (protocol in bp_proto.c). Off unless --backplate DEV is given.
 *
 * SAFETY
 *  - bp_encode() refuses relay (0x0082) and firmware-update (0x0091-0x0093) frames,
 *    so this driver can never switch HVAC or reflash the backplate.
 *  - Nest's own app (nlclient) also owns ttyO2. Two readers would steal each other's
 *    bytes, so we refuse to open the backplate while nlclient is running unless
 *    --backplate-force is given.
 */
#include "sensors.h"
#include "bp_proto.h"
#include "log.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <termios.h>
#include <unistd.h>

#define LONG_PRESS_MS      800
#define BEEPER_DEV         "/dev/input/event0" /* pwm-beeper, EV_SND/SND_TONE */
#define RING_IDLE_RESET_MS 400   /* forget a partial ring step after this much stillness */
#define MAX_INPUTS         4
#define DEFAULT_INPUTS     "/dev/input/event1,/dev/input/event2"

#define BP_POLL_MS         30000L  /* nlclient sends 0083 + 00a2 every 30 s */
#define BP_HANDSHAKE_MS    5000L   /* wait this long for the wire table after a reset */
#define BP_SILENCE_MS      90000L  /* no frames for this long -> reset the link */
#define OCCUPANCY_HOLD_MS  120000L /* report occupied this long after the last motion */
#define NEAR_PIR_THRESHOLD 15      /* same threshold nlclient uses */

typedef enum { BPS_OFF = 0, BPS_WAIT_WIRES, BPS_RUN } bp_link_state;

typedef struct {
    int input_fd[MAX_INPUTS];
    int n_inputs;
    int btn_down;
    int ring_acc;            /* raw ring counts not yet turned into a step */
    int beep_fd;             /* pwm-beeper, -1 if unavailable */
    long beep_until_ms;
    long ring_last_ms;
    long btn_down_ms;

    /* backplate link */
    const char *bp_dev;
    int bp_force;
    int bp_fd;
    bp_link_state bp_link;
    long bp_reset_ms, bp_last_rx_ms, bp_last_poll_ms, last_motion_ms, last_near_ms;
    unsigned n_near, n_pir, n_pir_on, near_min, near_max;   /* since the last status log */
    unsigned bp_resets, logged_status_seq;
    bp_parser parser;
    bp_state st;
} nest_priv;

static nest_priv g_nest;
static const char *g_cfg_bp_dev;
/* Raw optical-ring counts per UI step. The ring sensor (avago-adbs-a330) reports many
 * small counts for a slight touch; 1:1 made the UI far too jumpy (2026-12-01 test). */
static int g_ring_counts = 52;

void backend_nest_ring_counts(int counts) { if (counts > 0) g_ring_counts = counts; }

/* Short tick from the beeper on every ring step, like the Nest's own UI. */
static int g_click = 1;          /* 0 off, 1 classic, 2 soft, 3 sharp */
/* The ring sensor counts the opposite way to what users expect: clockwise must move
 * forward (2026-12-01 test), so its counts are negated unless --ring-reverse is given. */
static int g_ring_sign = -1;

void backend_nest_click(int style) { g_click = style < 0 ? 0 : style > 3 ? 3 : style; }
void backend_nest_ring_reverse(int reverse) { g_ring_sign = reverse ? 1 : -1; }
static int g_cfg_bp_force;

/* Called from main() before open(). */
void backend_nest_config(const char *backplate_dev, int force)
{
    g_cfg_bp_dev = backplate_dev;
    g_cfg_bp_force = force;
}

static long now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long)tv.tv_sec * 1000L + tv.tv_usec / 1000L;
}

/* ---- backplate link ---------------------------------------------------- */

static int nlclient_running(void)
{
    DIR *d = opendir("/proc");
    struct dirent *e;
    int found = 0;
    if (!d) return 0;
    while (!found && (e = readdir(d)) != NULL) {
        char path[300], cmd[256];
        FILE *f;
        size_t n;
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        snprintf(path, sizeof path, "/proc/%s/cmdline", e->d_name);
        if (!(f = fopen(path, "r"))) continue;
        n = fread(cmd, 1, sizeof cmd - 1, f);
        fclose(f);
        cmd[n] = 0;
        if (strstr(cmd, "nlclient")) found = 1;
    }
    closedir(d);
    return found;
}

static int bp_send(nest_priv *p, uint16_t type, const uint8_t *payload, uint16_t len)
{
    uint8_t frame[3 + 4 + BP_MAX_PAYLOAD + 2];
    int n = bp_encode(type, payload, len, frame, sizeof frame);
    if (n < 0) {
        LOGE("backplate: refusing to send type 0x%04x", type);
        return -1;
    }
    if (write(p->bp_fd, frame, (size_t)n) != n) {
        LOGE("backplate: write failed (%s)", strerror(errno));
        return -1;
    }
    return 0;
}

static int bp_open_tty(const char *dev)
{
    struct termios t;
    int fd = open(dev, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) return -1;
    if (tcgetattr(fd, &t) != 0) { close(fd); return -1; }
    cfmakeraw(&t);
    t.c_cflag &= ~(CSTOPB | PARENB | CRTSCTS);
    t.c_cflag |= CLOCAL | CREAD | CS8;
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 0;
    cfsetispeed(&t, B115200);
    cfsetospeed(&t, B115200);
    if (tcsetattr(fd, TCSANOW, &t) != 0) { close(fd); return -1; }
    tcflush(fd, TCIOFLUSH);
    return fd;
}

static void bp_reset(nest_priv *p)
{
    long now = now_ms();
    tcflush(p->bp_fd, TCIOFLUSH);
    tcsendbreak(p->bp_fd, 0);
    bp_parser_init(&p->parser);
    bp_send(p, BP_CMD_RESET, NULL, 0);
    p->bp_link = BPS_WAIT_WIRES;
    p->bp_reset_ms = now;
    p->bp_last_rx_ms = now;
    p->bp_resets++;
    LOGI("backplate: reset sent (#%u), waiting for wire table", p->bp_resets);
}

static void bp_on_frame(nest_priv *p, const bp_frame *f)
{
    long now = now_ms();
    p->bp_last_rx_ms = now;
    bp_decode(&p->st, f);

    switch (f->type) {
    case BP_MSG_WIRES:
        /* Handshake: echo the wire table back, start periodic reports, identify. */
        bp_send(p, BP_CMD_WIRES_ACK, f->payload, f->len);
        bp_send(p, BP_CMD_REQ_PERIODIC, NULL, 0);
        bp_send(p, BP_CMD_GET_FW_VER, NULL, 0);
        bp_send(p, BP_CMD_GET_HW_VER, NULL, 0);
        if (p->bp_link != BPS_RUN) LOGI("backplate: link up (%u wires reported)", (unsigned)f->len);
        p->bp_link = BPS_RUN;
        p->bp_last_poll_ms = now;
        break;
    case BP_MSG_END_BUF:
        bp_send(p, BP_CMD_END_BUF_ACK, NULL, 0);
        break;
    case BP_MSG_PIR:
        /* Far-field PIR: someone moving in the room / walking up. nlclient logs these as
         * "pir msg true (0x0180 0x0000)"; a zero pair is taken as "no motion". It wakes
         * the screen like the stock Nest does when you approach it. */
        p->n_pir++;
        LOGD("backplate: pir %04x %04x", p->st.pir_a, p->st.pir_b);
        if (p->st.pir_a || p->st.pir_b) { p->n_pir_on++; p->last_motion_ms = p->last_near_ms = now; }
        break;
    case BP_MSG_NEAR_PIR:
        if (!p->n_near || p->st.near_pir < p->near_min) p->near_min = p->st.near_pir;
        if (p->st.near_pir > p->near_max) p->near_max = p->st.near_pir;
        p->n_near++;
        if (p->st.near_pir >= NEAR_PIR_THRESHOLD) p->last_motion_ms = p->last_near_ms = now;
        break;
    case BP_MSG_TEXT:
        LOGI("backplate: \"%s\"", p->st.text);
        break;
    case BP_MSG_FW_VERSION:
        LOGI("backplate: firmware %s", p->st.fw_version);
        break;
    case BP_MSG_HW_VERSION:
        LOGI("backplate: model %s", p->st.hw_version);
        break;
    default:
        break;
    }
}

/* Read what is available, handle frames, run timers. Cheap; called often. */
static void bp_service(nest_priv *p)
{
    uint8_t buf[256];
    ssize_t r;
    long now;

    if (p->bp_fd < 0) return;
    while ((r = read(p->bp_fd, buf, sizeof buf)) > 0) {
        size_t off = 0, used;
        bp_frame f;
        while (off < (size_t)r && bp_parser_feed(&p->parser, buf + off, (size_t)r - off, &used, &f)) {
            off += used;
            bp_on_frame(p, &f);
        }
    }

    now = now_ms();
    if (p->bp_link == BPS_WAIT_WIRES && now - p->bp_reset_ms > BP_HANDSHAKE_MS) {
        LOGE("backplate: no wire table after reset, retrying");
        bp_reset(p);
    } else if (p->bp_link == BPS_RUN) {
        if (now - p->bp_last_rx_ms > BP_SILENCE_MS) {
            LOGE("backplate: silent for %lds, resetting", (now - p->bp_last_rx_ms) / 1000);
            bp_reset(p);
        } else if (now - p->bp_last_poll_ms >= BP_POLL_MS) {
            bp_send(p, BP_CMD_REQ_PERIODIC, NULL, 0);
            bp_send(p, BP_CMD_REQ_BUFFERS, NULL, 0);
            p->bp_last_poll_ms = now;
        }
    }
}

static void bp_start(nest_priv *p)
{
    p->bp_fd = -1;
    if (!p->bp_dev || !*p->bp_dev) {
        LOGI("nest: backplate disabled (use --backplate /dev/ttyO2)");
        return;
    }
    if (nlclient_running() && !p->bp_force) {
        LOGE("nest: nlclient is running and owns the backplate; not opening %s "
             "(stop it first, or --backplate-force)", p->bp_dev);
        return;
    }
    p->bp_fd = bp_open_tty(p->bp_dev);
    if (p->bp_fd < 0) {
        LOGE("nest: cannot open backplate %s (%s)", p->bp_dev, strerror(errno));
        return;
    }
    LOGI("nest: backplate on %s", p->bp_dev);
    bp_state_init(&p->st);
    bp_reset(p);
}

/* ---- beeper ---------------------------------------------------------- */

static void tone(nest_priv *p, int hz)
{
    struct input_event e;
    if (p->beep_fd < 0) return;
    memset(&e, 0, sizeof e);
    e.type = EV_SND;
    e.code = SND_TONE;
    e.value = hz;
    if (write(p->beep_fd, &e, sizeof e) != (ssize_t)sizeof e) { /* best effort */ }
}

static void tick(nest_priv *p)
{
    /* A click is a very short pulse; the tone is stopped after a precise sleep rather
     * than on the next loop pass (which made the first version a ~10 ms beep). */
    /* "Classic" copies the stock Nest click, measured on the device by tracing nlclient:
     * KIOCSOUND on /dev/tty0 with 1193180/596 = 2000 Hz for ~5-6 ms (its config:
     * clickfrequency=2000, clickduration=3), on this same pwm-beeper. */
    static const struct { int hz, us; } styles[4] = {
        { 0, 0 }, { 2000, 5500 }, { 1200, 1500 }, { 3500, 700 }
    };
    if (!g_click || p->beep_fd < 0) return;
    tone(p, styles[g_click].hz);
    usleep(styles[g_click].us);
    tone(p, 0);
}

static void beeper_service(nest_priv *p)
{
    if (p->beep_until_ms && now_ms() >= p->beep_until_ms) {
        tone(p, 0);
        p->beep_until_ms = 0;
    }
}

/* ---- inputs ---------------------------------------------------------- */

static void open_inputs(nest_priv *p, const char *list)
{
    char tmp[256], *tok, *save = NULL;
    snprintf(tmp, sizeof tmp, "%s", list);
    for (tok = strtok_r(tmp, ",", &save); tok && p->n_inputs < MAX_INPUTS; tok = strtok_r(NULL, ",", &save)) {
        int fd = open(tok, O_RDONLY | O_NONBLOCK);
        if (fd < 0) {
            LOGE("nest: cannot open input %s (%s)", tok, strerror(errno));
            continue;
        }
        LOGI("nest: reading input %s", tok);
        p->input_fd[p->n_inputs++] = fd;
    }
}

/* ---- backend interface ---------------------------------------------- */

static int nest_open(backend *b, const char *arg)
{
    memset(&g_nest, 0, sizeof g_nest);
    bp_state_init(&g_nest.st);
    open_inputs(&g_nest, arg && *arg ? arg : DEFAULT_INPUTS);
    g_nest.beep_fd = open(BEEPER_DEV, O_WRONLY | O_NONBLOCK);
    if (g_nest.beep_fd < 0) LOGI("nest: no beeper at %s; ring click off", BEEPER_DEV);
    g_nest.bp_dev = g_cfg_bp_dev;
    g_nest.bp_force = g_cfg_bp_force;
    bp_start(&g_nest);
    b->priv = &g_nest;
    return 0;
}

static int nest_poll(backend *b, sensor_state *out)
{
    nest_priv *p = (nest_priv *)b->priv;
    long now;
    bp_service(p);
    now = now_ms();

    out->temperature_c = p->st.temp_c;
    out->humidity_pct = p->st.rh_pct;
    /* ALS: raw visible counts (1/s from the backplate); not lux, there is no calibration. */
    out->light = p->bp_link == BPS_RUN && p->st.als_seq ? (double)p->st.als_vis : NAN;
    out->backplate = p->bp_link == BPS_RUN;
    if (p->bp_link != BPS_RUN) out->occupancy = -1;
    else out->occupancy = (p->last_motion_ms && now - p->last_motion_ms < OCCUPANCY_HOLD_MS) ? 1 : 0;

    if (p->st.status_seq && p->st.status_seq != p->logged_status_seq) {
        p->logged_status_seq = p->st.status_seq;
        LOGD("backplate: vi %.2fV vb %.3fV wires %02x | als %u/%u | near %u (%u msgs, %u..%u) pir %u msgs, %u motion | sensor pir %u",
             p->st.st_vi_v, p->st.st_vb_v, p->st.st_wires, p->st.als_ir, p->st.als_vis, p->st.near_pir,
             p->n_near, p->near_min, p->near_max, p->n_pir, p->n_pir_on, p->st.s_pir);
        p->n_near = p->n_pir = p->n_pir_on = p->near_min = p->near_max = 0;
    }
    return 0;
}

static int nest_next_event(backend *b, input_event *ev)
{
    nest_priv *p = (nest_priv *)b->priv;
    struct input_event ie;
    int i;

    bp_service(p); /* main loop calls us every ~10-50 ms */
    beeper_service(p);

    ev->type = EV_NONE;
    ev->value = 0;
    for (i = 0; i < p->n_inputs; i++) {
        while (read(p->input_fd[i], &ie, sizeof ie) == (ssize_t)sizeof ie) {
            if (ie.type == EV_REL && ie.value != 0) {
                long now = now_ms();
                int steps;
                if (now - p->ring_last_ms > RING_IDLE_RESET_MS) p->ring_acc = 0;
                p->ring_last_ms = now;
                p->ring_acc += g_ring_sign * ie.value;
                steps = p->ring_acc / g_ring_counts;  /* truncates toward zero, both directions */
                if (steps) {
                    p->ring_acc -= steps * g_ring_counts;
                    tick(p);
                    ev->type = EV_ROTATE;
                    ev->value = steps;
                    return 0;
                }
                continue;
            }
            if (ie.type == EV_KEY) {
                if (ie.value == 1) {
                    p->btn_down = 1;
                    p->btn_down_ms = now_ms();
                } else if (ie.value == 0 && p->btn_down) {
                    p->btn_down = 0;
                    ev->type = (now_ms() - p->btn_down_ms >= LONG_PRESS_MS) ? EV_LONG_PRESS : EV_CLICK;
                    return 0;
                }
            }
        }
    }
    return 0;
}

static void nest_close(backend *b)
{
    nest_priv *p = (nest_priv *)b->priv;
    int i;
    if (!p) return;
    for (i = 0; i < p->n_inputs; i++) close(p->input_fd[i]);
    if (p->bp_fd >= 0) close(p->bp_fd);
    if (p->beep_fd >= 0) { tone(p, 0); close(p->beep_fd); }  /* never leave a tone on */
}

static int nest_user_near(backend *b)
{
    nest_priv *p = (nest_priv *)b->priv;
    return p && p->last_near_ms && now_ms() - p->last_near_ms < 1500;
}

backend backend_nest = { "nest", nest_open, nest_poll, nest_next_event, nest_close, nest_user_near, NULL };
