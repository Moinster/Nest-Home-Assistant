/* On-screen UI (LVGL) for the round 320x320 Nest display.
 *
 * Views:
 *   HOME    clock, big room temperature, humidity (from the backplate)
 *   BROWSE  one HA entity at a time; ring turns select, click toggles/activates
 *   ADJUST  after toggling a light/media player: ring turns set brightness/volume
 * Long-press goes back one level (ADJUST -> BROWSE -> HOME). 30 s idle -> HOME.
 * Backlight: dims after 30 s idle, off after 2 min; proximity or the ring wakes it
 * (a ring turn or click while the screen is off only wakes it). */
#ifndef NEST_HA_UI_H
#define NEST_HA_UI_H

#include <stddef.h>
#include "sensors.h"
#include "ui_model.h"

typedef enum { UI_HOME = 0, UI_BROWSE, UI_ADJUST } ui_mode;

/* display: "fb", "fb:/dev/fb0" or "sim". fahrenheit: show °F. Returns 0 on success. */
int  ui_open(const char *display, int fahrenheit);
void ui_set_sensors(const sensor_state *s);
/* The UI keeps the pointer and redraws when m->version changes. */
void ui_set_model(const ui_model *m);
void ui_on_input(const input_event *ev);
/* Someone is near (proximity): wake the screen. */
void ui_on_presence(void);
/* Run LVGL and the UI timers; call every ~10 ms. */
void ui_service(void);
/* Next command for HA (JSON for <base>/ui/cmd). Returns length, 0 when none. */
int  ui_pop_cmd(char *out, size_t cap);
void ui_close(void);

/* For screenshots/tests. */
void ui_force(ui_mode mode, int sel);
int  ui_screenshot(const char *png_path);
ui_mode ui_get_mode(void);
int  ui_get_sel(void);

#endif
