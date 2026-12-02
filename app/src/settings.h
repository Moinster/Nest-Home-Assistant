/* User settings, changed on the Settings screen and kept in a small key=value file
 * (on the Nest: /media/data/nest-ha.conf; /media/scratch is wiped at boot). */
#ifndef NEST_HA_SETTINGS_H
#define NEST_HA_SETTINGS_H

typedef struct {
    int brightness;   /* backlight when active, 10..100 % */
    int click;        /* ring click: 0 off, 1 classic (stock Nest), 2 soft, 3 sharp */
    int fahrenheit;   /* 1 = °F, 0 = °C */
    int ring_step;    /* raw ring counts per step: 11 fast, 18 normal, 26 slow */
    int clock24;      /* 1 = 17:38, 0 = 5:38 PM */
    int dim_s;        /* seconds idle before dimming */
    int off_s;        /* seconds idle before the backlight turns off */
} settings;

void settings_defaults(settings *s);
/* Load from path; missing file or keys keep the current values. Returns 0 if read. */
int  settings_load(settings *s, const char *path);
/* Write atomically (tmp + rename). Returns 0 on success. */
int  settings_save(const settings *s, const char *path);
/* Clamp every field to its valid range. */
void settings_clamp(settings *s);

#endif
