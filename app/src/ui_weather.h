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
/* Theme background (0xRRGGBB) the sky fades into; light = a light theme (paler sky). */
void ui_weather_set_theme(uint32_t bg, int light);
/* Small, brighter icon for lists (forecast). (cx, cy) = centre, size = width in px.
 * Uses only discs/rects/labels, so any number can be drawn. */
void ui_weather_icon(lv_obj_t *parent, int cx, int cy, int size, const char *cond, int night);
/* Short display name for an HA condition, e.g. "Partly cloudy". */
const char *ui_weather_name(const char *condition);

#endif
