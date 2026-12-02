/* User settings file; see settings.h. Integers only (no strtod: see json.c). */
#include "settings.h"

#include <stdio.h>
#include <string.h>

void settings_defaults(settings *s)
{
    s->brightness = 100;
    s->click = 1;
    s->fahrenheit = 1;
    s->ring_step = 36;
    s->clock24 = 0;
    s->dim_s = 30;
    s->off_s = 120;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void settings_clamp(settings *s)
{
    s->brightness = clampi(s->brightness, 10, 100);
    s->click = clampi(s->click, 0, 3);
    s->clock24 = !!s->clock24;
    s->fahrenheit = !!s->fahrenheit;
    s->ring_step = clampi(s->ring_step, 2, 64);
    s->dim_s = clampi(s->dim_s, 5, 3600);
    s->off_s = clampi(s->off_s, s->dim_s, 24 * 3600);
}

int settings_load(settings *s, const char *path)
{
    char line[128], key[32];
    int v;
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, " %31[a-z_0-9] = %d", key, &v) != 2) continue;
        if (!strcmp(key, "brightness")) s->brightness = v;
        else if (!strcmp(key, "click")) s->click = v;
        else if (!strcmp(key, "fahrenheit")) s->fahrenheit = v;
        else if (!strcmp(key, "ring_step")) s->ring_step = v;
        else if (!strcmp(key, "clock24")) s->clock24 = v;
        else if (!strcmp(key, "dim_s")) s->dim_s = v;
        else if (!strcmp(key, "off_s")) s->off_s = v;
    }
    fclose(f);
    settings_clamp(s);
    return 0;
}

int settings_save(const settings *s, const char *path)
{
    char tmp[512];
    FILE *f;
    int ok;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (!(f = fopen(tmp, "w"))) return -1;
    ok = fprintf(f, "# nest-ha settings (written by the app)\n"
                    "brightness=%d\nclick=%d\nfahrenheit=%d\nring_step=%d\nclock24=%d\ndim_s=%d\noff_s=%d\n",
                 s->brightness, s->click, s->fahrenheit, s->ring_step, s->clock24, s->dim_s, s->off_s) > 0;
    ok = (fclose(f) == 0) && ok;
    return ok && rename(tmp, path) == 0 ? 0 : -1;
}
