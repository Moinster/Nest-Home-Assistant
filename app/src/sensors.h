/* Hardware abstraction: sensor readings and input events.
 * Backends: "sim" (fake data, for PC testing) and "nest" (real device, WIP). */
#ifndef NEST_HA_SENSORS_H
#define NEST_HA_SENSORS_H

typedef struct {
    double temperature_c; /* NaN if unavailable */
    double humidity_pct;  /* NaN if unavailable */
    double light;         /* ambient light, raw visible count (no lux calibration); NaN if unavailable */
    int occupancy;        /* 1 = motion/presence, 0 = clear, -1 = unknown */
    int backplate;        /* 1 = backplate link up, 0 = down, -1 = no backplate (sim) */
} sensor_state;

typedef enum {
    EV_NONE = 0,
    EV_ROTATE,      /* value = signed detents, + = clockwise */
    EV_CLICK,
    EV_LONG_PRESS
} input_event_type;

typedef struct {
    input_event_type type;
    int value;
} input_event;

typedef struct backend backend;
struct backend {
    const char *name;
    int  (*open)(backend *b, const char *arg);
    /* Refresh readings; returns 0 on success. */
    int  (*poll_sensors)(backend *b, sensor_state *out);
    /* Return next pending input event (type EV_NONE when none). Non-blocking. */
    int  (*next_event)(backend *b, input_event *ev);
    void (*close)(backend *b);
    /* 1 if someone is close to the display right now (wakes the screen). May be NULL. */
    int  (*user_near)(backend *b);
    void *priv;
};

backend *backend_get(const char *name);

#endif
