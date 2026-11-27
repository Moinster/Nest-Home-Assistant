/* Real-device backend. WORK IN PROGRESS: paths and the backplate protocol are unknown
 * until we can explore a flashed unit (see docs/hardware.md, "Exploration checklist").
 *
 * Plan:
 *  - Ring + click: Linux input device(s) under /dev/input/eventN (EV_REL / EV_KEY).
 *    Implemented generically below; device path comes from --input.
 *  - Backplate temp/humidity: UART (/dev/ttyO?) protocol TBD -> backplate_read().
 *  - Ambient light / proximity: sysfs or input device TBD.
 */
#include "sensors.h"
#include "log.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

#define LONG_PRESS_MS 800

typedef struct {
    int input_fd;
    int btn_down;
    long btn_down_ms;
} nest_priv;

static nest_priv g_nest;

static long now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long)tv.tv_sec * 1000L + tv.tv_usec / 1000L;
}

static int nest_open(backend *b, const char *arg)
{
    const char *input = arg && *arg ? arg : "/dev/input/event0";
    memset(&g_nest, 0, sizeof g_nest);
    g_nest.input_fd = open(input, O_RDONLY | O_NONBLOCK);
    if (g_nest.input_fd < 0)
        LOGE("nest: cannot open input %s (%s); ring/click disabled", input, strerror(errno));
    else
        LOGI("nest: reading ring/click from %s", input);
    b->priv = &g_nest;
    return 0;
}

static int nest_poll(backend *b, sensor_state *out)
{
    (void)b;
    /* TODO: backplate UART temp/humidity, ALS, proximity. */
    out->temperature_c = NAN;
    out->humidity_pct = NAN;
    out->illuminance_lx = NAN;
    out->occupancy = -1;
    return 0;
}

static int nest_next_event(backend *b, input_event *ev)
{
    nest_priv *p = (nest_priv *)b->priv;
    struct input_event ie;
    ev->type = EV_NONE;
    ev->value = 0;
    if (p->input_fd < 0) return 0;
    while (read(p->input_fd, &ie, sizeof ie) == (ssize_t)sizeof ie) {
        if (ie.type == EV_REL && ie.value != 0) {
            /* Assumes the ring reports as a relative axis; verify on device. */
            ev->type = EV_ROTATE;
            ev->value = ie.value;
            return 0;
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
    return 0;
}

static void nest_close(backend *b)
{
    nest_priv *p = (nest_priv *)b->priv;
    if (p && p->input_fd >= 0) close(p->input_fd);
}

backend backend_nest = { "nest", nest_open, nest_poll, nest_next_event, nest_close, NULL };
