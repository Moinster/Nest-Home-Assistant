/* Weather backdrop for the home screen: a dark sky gradient plus simple shapes
 * (sun, moon, clouds, rain, snow, fog, wind, lightning) drawn with LVGL primitives.
 * Deliberately low contrast so the room temperature stays the main thing, and static
 * (no animation), so it costs nothing once drawn. */
#ifndef NEST_HA_UI_WEATHER_H
#define NEST_HA_UI_WEATHER_H

#include "lvgl/lvgl.h"
#include "ui_model.h"

/* Redraw the backdrop into `layer` (a full-screen object behind the home text).
 * w == NULL or !w->known: plain black, nothing drawn. */
void ui_weather_draw(lv_obj_t *layer, const ui_weather *w);
/* Short display name for an HA condition, e.g. "Partly cloudy". */
const char *ui_weather_name(const char *condition);

#endif
