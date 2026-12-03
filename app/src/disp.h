/* Display + backlight for LVGL.
 *   "fb" / "fb:/dev/fb0"  the Nest's 320x320 XRGB8888 framebuffer (docs/device-inventory.md)
 *   "sim"                 headless 320x320 in-memory display for the PC; use disp_screenshot()
 * The panel is round: only the inscribed circle (r = 160) is visible. */
#ifndef NEST_HA_DISP_H
#define NEST_HA_DISP_H

#include <stdint.h>

#define DISP_W 320
#define DISP_H 320

/* Registers an LVGL display. Call after lv_init(). Returns 0 on success. */
int  disp_open(const char *spec);
/* Backlight 0..100 % (fb: /sys/class/backlight/3-0036, max 120). No-op for sim. */
void disp_backlight(int pct);
int  disp_backlight_pct(void);
/* The screen is coming back on: make sure the panel is unblanked and redraw all of it
 * on the next refresh (whatever else wrote to the framebuffer meanwhile is replaced). */
void disp_wake(void);
/* The full 320x320 XRGB copy of what was drawn (screenshots, tests). */
uint32_t *disp_pixels(void);
/* Write the current screen to a PNG (outside the round panel drawn dark grey). */
int  disp_screenshot(const char *png_path);
void disp_close(void);

#endif
