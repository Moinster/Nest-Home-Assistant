/* The boot window (bootwin.c): ring clicks at boot pick the stock app. Key events are
 * fed through a pipe standing in for /dev/input/event2. make test */
#define _GNU_SOURCE
#include "../src/bootwin.h"

#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int g_fail, g_pass;
#define CHECK(cond, ...) do { \
    if (cond) g_pass++; \
    else { g_fail++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
           fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static void key(int fd, int code, int value)
{
    struct input_event e;
    memset(&e, 0, sizeof e);
    e.type = EV_KEY;
    e.code = code;
    e.value = value;
    if (write(fd, &e, sizeof e) != (ssize_t)sizeof e) { perror("write"); exit(2); }
}

static void click(int fd) { key(fd, KEY_POWER, 1); key(fd, KEY_POWER, 0); }

static long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static int g_last_clicks, g_calls;
static void cb(int clicks, long left, void *ctx) { (void)left; (void)ctx; g_last_clicks = clicks; g_calls++; }

/* A fresh non-blocking pipe: p[0] is the "input device", p[1] our fingers. */
static void pipe_nb(int p[2])
{
    if (pipe(p)) { perror("pipe"); exit(2); }
    fcntl(p[0], F_SETFL, O_NONBLOCK);
}

int main(void)
{
    int p[2], r;
    long t0, dt;

    /* Three quick clicks: stock app, as soon as the third one lands. */
    pipe_nb(p);
    click(p[1]); click(p[1]); click(p[1]);
    t0 = mono_ms();
    r = bootwin_run(p[0], 3000, 3, 0, cb, NULL);
    dt = mono_ms() - t0;
    CHECK(r == 1, "3 clicks -> stock");
    CHECK(dt < 1000, "decided right away, not at the end of the window (%ld ms)", dt);
    CHECK(g_last_clicks == 3, "the screen saw 3 clicks (%d)", g_last_clicks);
    close(p[0]); close(p[1]);

    /* Two clicks, and releases / other keys / ring motion don't count: nest-ha. */
    pipe_nb(p);
    click(p[1]); click(p[1]);
    key(p[1], KEY_A, 1);
    {
        struct input_event e;
        memset(&e, 0, sizeof e);
        e.type = EV_REL; e.value = 40;
        if (write(p[1], &e, sizeof e) != (ssize_t)sizeof e) return 2;
    }
    g_calls = 0;
    t0 = mono_ms();
    r = bootwin_run(p[0], 600, 3, 0, cb, NULL);
    dt = mono_ms() - t0;
    CHECK(r == 0, "2 clicks -> nest-ha");
    CHECK(dt >= 590 && dt < 1500, "the window lasts its time (%ld ms)", dt);
    CHECK(g_last_clicks == 2, "2 clicks counted (%d)", g_last_clicks);
    CHECK(g_calls >= 4, "the countdown is redrawn while waiting (%d calls)", g_calls);
    close(p[0]); close(p[1]);

    /* Nothing pressed: nest-ha. */
    pipe_nb(p);
    CHECK(bootwin_run(p[0], 300, 3, 0, NULL, NULL) == 0, "no clicks -> nest-ha");
    close(p[0]); close(p[1]);

    /* Already held when the window opens counts as one: two more clicks finish it. */
    pipe_nb(p);
    key(p[1], KEY_POWER, 0);              /* the hold is released... */
    click(p[1]); click(p[1]);             /* ...then two clicks */
    CHECK(bootwin_run(p[0], 1000, 3, 1, NULL, NULL) == 1, "held + 2 clicks -> stock");
    close(p[0]); close(p[1]);

    /* The device goes away (writer closed): no busy loop, still times out cleanly. */
    pipe_nb(p);
    close(p[1]);
    t0 = mono_ms();
    CHECK(bootwin_run(p[0], 300, 3, 0, NULL, NULL) == 0, "closed device -> nest-ha");
    CHECK(mono_ms() - t0 < 1000, "and on time");
    close(p[0]);

    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
