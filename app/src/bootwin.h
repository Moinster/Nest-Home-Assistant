/* The boot window: a few seconds at boot in which clicking the ring a few times picks
 * the stock Nest app for this boot (run by nest-ha-boot via --boot-window, docs/boot.md).
 *
 * Quick clicks, not a long hold: the click is the PMIC's power button, and holding it
 * for several seconds powers the Nest off (2026-12-03 test). */
#ifndef NEST_HA_BOOTWIN_H
#define NEST_HA_BOOTWIN_H

#define BOOTWIN_MS     5000L   /* how long the window stays open */
#define BOOTWIN_CLICKS 3       /* clicks that pick the stock app */

/* Called when the click count changes, and about every 100 ms with the time left. */
typedef void (*bootwin_cb)(int clicks, long left_ms, void *ctx);

/* Count key presses (KEY_POWER, the ring click) on the evdev fd for ms milliseconds.
 * held: the key was already down when the window opened (counts as one click).
 * Returns 1 as soon as `need` clicks are seen (stock app), 0 when the time runs out. */
int bootwin_run(int fd, long ms, int need, int held, bootwin_cb cb, void *ctx);

#endif
