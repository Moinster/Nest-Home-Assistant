/* Ring step accumulation in backend_nest: raw optical counts -> UI steps.
 * Feeds fake evdev events through a FIFO used as the "ring" input device. make test */
#define _GNU_SOURCE
#include "../src/sensors.h"

#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int g_verbose = 0;
extern backend backend_nest;
void backend_nest_config(const char *backplate_dev, int force);
void backend_nest_ring_counts(int counts);
void backend_nest_ring_reverse(int reverse);

static int g_fail, g_pass;
#define CHECK(cond, ...) do { \
    if (cond) g_pass++; \
    else { g_fail++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
           fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static int wfd;

static void rel(int v, int n)
{
    struct input_event e;
    int i;
    memset(&e, 0, sizeof e);
    e.type = EV_REL;
    e.value = v;
    for (i = 0; i < n; i++)
        if (write(wfd, &e, sizeof e) != (ssize_t)sizeof e) { perror("write"); exit(2); }
}

/* Sum of rotate steps the backend reports right now. */
static int drain(void)
{
    input_event ev;
    int sum = 0, guard = 0;
    do {
        backend_nest.next_event(&backend_nest, &ev);
        if (ev.type == EV_ROTATE) sum += ev.value;
    } while (ev.type != EV_NONE && ++guard < 1000);
    return sum;
}

int main(void)
{
    char path[] = "/tmp/nest_ring_fifoXXXXXX";
    int fd = mkstemp(path);
    if (fd < 0) { perror("mkstemp"); return 2; }
    close(fd);
    unlink(path);
    if (mkfifo(path, 0600)) { perror("mkfifo"); return 2; }
    {   /* open both ends without blocking */
        int rfd = open(path, O_RDONLY | O_NONBLOCK);
        wfd = open(path, O_WRONLY | O_NONBLOCK);
        if (rfd < 0 || wfd < 0) { perror("open fifo"); return 2; }
        backend_nest_config(NULL, 0);
        backend_nest_ring_counts(8);
        backend_nest_ring_reverse(1);       /* raw sensor direction for the arithmetic below */
        backend_nest.open(&backend_nest, path);
        close(rfd);
    }

    rel(1, 7);
    CHECK(drain() == 0, "7 counts: no step yet");
    rel(1, 1);
    CHECK(drain() == 1, "8th count: one step");
    rel(1, 20);
    CHECK(drain() == 2, "20 more: two steps (4 left over)");
    rel(-1, 12);
    CHECK(drain() == -1, "back 12: 4-12 = -8 -> one step back");
    rel(1, 5);
    CHECK(drain() == 0, "5 counts: no step");
    usleep(450 * 1000);                 /* stillness drops the partial step */
    rel(1, 5);
    CHECK(drain() == 0, "partial step forgotten after 0.4 s");
    rel(3, 6);                          /* bigger raw deltas */
    CHECK(drain() == 2, "18+5 counts in 3s: two steps");

    /* Default direction: the sensor's counts are negated so clockwise moves forward. */
    usleep(450 * 1000);
    backend_nest_ring_reverse(0);
    rel(1, 8);
    CHECK(drain() == -1, "default: raw +8 -> one step back");
    rel(-1, 16);
    CHECK(drain() == 2, "default: raw -16 -> two steps forward");

    backend_nest.close(&backend_nest);
    close(wfd);
    unlink(path);
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
