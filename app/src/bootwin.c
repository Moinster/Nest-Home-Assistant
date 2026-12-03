/* The boot window; see bootwin.h. */
#define _GNU_SOURCE
#include "bootwin.h"

#include <linux/input.h>
#include <poll.h>
#include <time.h>
#include <unistd.h>

static long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

int bootwin_run(int fd, long ms, int need, int held, bootwin_cb cb, void *ctx)
{
    long end = mono_ms() + ms, left;
    int clicks = held ? 1 : 0;

    if (cb) cb(clicks, ms, ctx);
    if (clicks >= need) return 1;
    while ((left = end - mono_ms()) > 0) {
        struct pollfd p;
        struct input_event e;
        int changed = 0;
        p.fd = fd;
        p.events = POLLIN;
        p.revents = 0;
        if (poll(&p, 1, left < 100 ? (int)left : 100) > 0) {
            while (read(fd, &e, sizeof e) == (ssize_t)sizeof e)
                if (e.type == EV_KEY && e.code == KEY_POWER && e.value == 1) { clicks++; changed = 1; }
            if (!changed) usleep(20000);   /* hang-up or other events: don't spin */
        }
        left = end - mono_ms();
        if (cb) cb(clicks, left > 0 ? left : 0, ctx);
        if (changed && clicks >= need) return 1;
    }
    return 0;
}
