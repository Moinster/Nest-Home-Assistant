/* Simulated backend: random-walk sensors and occasional fake ring/click events.
 * Lets us test MQTT discovery and HA automations on a PC before flashing. */
#include "sensors.h"
#include "log.h"

#include <stdlib.h>
#include <time.h>

typedef struct {
    sensor_state s;
    long tick;
} sim_priv;

static sim_priv g_sim;

static double jitter(double scale)
{
    return ((double)rand() / RAND_MAX - 0.5) * scale;
}

static int sim_open(backend *b, const char *arg)
{
    (void)arg;
    srand((unsigned)time(NULL));
    g_sim.s.temperature_c = 21.0;
    g_sim.s.humidity_pct = 40.0;
    g_sim.s.illuminance_lx = 150.0;
    g_sim.s.occupancy = 0;
    g_sim.tick = 0;
    b->priv = &g_sim;
    LOGI("sim backend: fake sensors enabled");
    return 0;
}

static int sim_poll(backend *b, sensor_state *out)
{
    sim_priv *p = (sim_priv *)b->priv;
    p->s.temperature_c += jitter(0.2);
    p->s.humidity_pct += jitter(0.6);
    p->s.illuminance_lx += jitter(20.0);
    if (p->s.illuminance_lx < 0) p->s.illuminance_lx = 0;
    if (rand() % 10 == 0) p->s.occupancy = !p->s.occupancy;
    *out = p->s;
    return 0;
}

static int sim_next_event(backend *b, input_event *ev)
{
    sim_priv *p = (sim_priv *)b->priv;
    ev->type = EV_NONE;
    ev->value = 0;
    p->tick++;
    /* Called often; emit a rare fake event. */
    if (rand() % 400 == 0) {
        int k = rand() % 4;
        if (k == 0) { ev->type = EV_ROTATE; ev->value = 1; }
        else if (k == 1) { ev->type = EV_ROTATE; ev->value = -1; }
        else if (k == 2) { ev->type = EV_CLICK; }
        else { ev->type = EV_LONG_PRESS; }
    }
    return 0;
}

static void sim_close(backend *b) { (void)b; }

backend backend_sim = { "sim", sim_open, sim_poll, sim_next_event, sim_close, NULL, NULL };
