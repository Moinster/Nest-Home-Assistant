/* Weather backdrop; see ui_weather.h. */
#include "ui_weather.h"
#include "disp.h"

#include <string.h>

typedef enum { SKY_CLEAR, SKY_PARTLY, SKY_CLOUDY, SKY_RAIN, SKY_POUR, SKY_SNOW, SKY_SLEET,
               SKY_HAIL, SKY_STORM, SKY_FOG, SKY_WIND, SKY_OTHER } sky_t;

static sky_t sky_of(const char *c)
{
    if (!strcmp(c, "sunny") || !strcmp(c, "clear-night")) return SKY_CLEAR;
    if (!strcmp(c, "partlycloudy")) return SKY_PARTLY;
    if (!strcmp(c, "cloudy")) return SKY_CLOUDY;
    if (!strcmp(c, "rainy")) return SKY_RAIN;
    if (!strcmp(c, "pouring")) return SKY_POUR;
    if (!strcmp(c, "snowy")) return SKY_SNOW;
    if (!strcmp(c, "snowy-rainy")) return SKY_SLEET;
    if (!strcmp(c, "hail")) return SKY_HAIL;
    if (!strcmp(c, "lightning") || !strcmp(c, "lightning-rainy")) return SKY_STORM;
    if (!strcmp(c, "fog")) return SKY_FOG;
    if (!strcmp(c, "windy") || !strcmp(c, "windy-variant")) return SKY_WIND;
    return SKY_OTHER;
}

const char *ui_weather_name(const char *c)
{
    static const struct { const char *k, *v; } names[] = {
        { "sunny", "Sunny" }, { "clear-night", "Clear" }, { "partlycloudy", "Partly cloudy" },
        { "cloudy", "Cloudy" }, { "rainy", "Rain" }, { "pouring", "Heavy rain" },
        { "snowy", "Snow" }, { "snowy-rainy", "Sleet" }, { "hail", "Hail" },
        { "lightning", "Thunder" }, { "lightning-rainy", "Thunderstorm" }, { "fog", "Fog" },
        { "windy", "Windy" }, { "windy-variant", "Windy" }, { "exceptional", "Alert" },
    };
    size_t i;
    for (i = 0; i < sizeof names / sizeof names[0]; i++)
        if (!strcmp(c, names[i].k)) return names[i].v;
    return c;
}

/* lv_line keeps a pointer to its points, so they live in a static pool that is
 * reset on every redraw (the old lines are deleted first). */
#define MAX_PTS 160
static lv_point_t g_pts[MAX_PTS];
static int g_npts;

static lv_obj_t *line(lv_obj_t *p, int x1, int y1, int x2, int y2, int w, uint32_t col)
{
    lv_obj_t *l;
    if (g_npts + 2 > MAX_PTS) return NULL;
    g_pts[g_npts].x = x1; g_pts[g_npts].y = y1;
    g_pts[g_npts + 1].x = x2; g_pts[g_npts + 1].y = y2;
    l = lv_line_create(p);
    lv_line_set_points(l, &g_pts[g_npts], 2);
    g_npts += 2;
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(col), 0);
    lv_obj_set_style_line_rounded(l, 1, 0);
    return l;
}

static void disc(lv_obj_t *p, int cx, int cy, int r, uint32_t col)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, 2 * r, 2 * r);
    lv_obj_set_pos(o, cx - r, cy - r);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
}

static void sun(lv_obj_t *p, int cx, int cy, int r)
{
    static const signed char dir[8][2] = { {10,0},{7,7},{0,10},{-7,7},{-10,0},{-7,-7},{0,-10},{7,-7} };
    int i;
    disc(p, cx, cy, r + 8, 0x2a2616);           /* soft glow */
    disc(p, cx, cy, r, 0x6b5520);
    for (i = 0; i < 8; i++)
        line(p, cx + dir[i][0] * (r + 13) / 10, cy + dir[i][1] * (r + 13) / 10,
             cx + dir[i][0] * (r + 22) / 10, cy + dir[i][1] * (r + 22) / 10, 4, 0x4f4119);
}

static uint32_t g_sky; /* sky colour behind the art, for the crescent cut-out */

static void moon(lv_obj_t *p, int cx, int cy, int r)
{
    /* Crescent: a pale disc with a sky-coloured disc over its upper right. */
    disc(p, cx, cy, r, 0x4b5263);
    disc(p, cx + r * 5 / 10, cy - r * 3 / 10, r * 9 / 10, g_sky);
}

static void stars(lv_obj_t *p)
{
    static const short s[][2] = { {78,70},{104,38},{236,48},{252,96},{214,24},{62,108},{120,92},{272,124} };
    size_t i;
    for (i = 0; i < sizeof s / sizeof s[0]; i++) disc(p, s[i][0], s[i][1], i % 3 ? 1 : 2, 0x3f4558);
}

static void rect(lv_obj_t *p, int x, int y, int w, int h, int radius, uint32_t col)
{
    lv_obj_t *b = lv_obj_create(p);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_radius(b, radius, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
}

/* A wide, low cumulus, about 2:1: flat, round-ended base and three bumps on top, the
 * largest centre-left. (cx, cy) = centre of its bounding box, w = width in pixels. */
static void cloud(lv_obj_t *p, int cx, int cy, int w, uint32_t col)
{
    int h = w / 2, bottom = cy + h / 2, left = cx - w / 2;
    int bh = h * 46 / 100;                          /* base height */
    int r1 = w * 17 / 100, r2 = w * 25 / 100, r3 = w * 19 / 100;
    rect(p, left, bottom - bh, w, bh, bh / 2, col);
    disc(p, left + w * 27 / 100, bottom - bh / 2 - r1 * 6 / 10, r1, col); /* left */
    disc(p, left + w * 48 / 100, bottom - h + r2, r2, col);              /* big, centre-left */
    disc(p, left + w * 71 / 100, bottom - bh / 2 - r3 * 7 / 10, r3, col); /* right */
}

static void rain(lv_obj_t *p, int x0, int y0, int n, int len, uint32_t col)
{
    int i;
    for (i = 0; i < n; i++) {
        int x = x0 + i * 22 + (i % 2) * 6, y = y0 + (i % 3) * 14;
        line(p, x, y, x - 6, y + len, 4, col);
    }
}

static void flakes(lv_obj_t *p, int x0, int y0, int n, uint32_t col)
{
    int i;
    for (i = 0; i < n; i++) disc(p, x0 + i * 22 + (i % 2) * 8, y0 + (i % 3) * 16, 4, col);
}

/* The theme's background: the sky fades into it. Light themes get a paler sky. */
static uint32_t g_bg = 0x000000;
static int g_light;

void ui_weather_set_theme(uint32_t bg, int light)
{
    g_bg = bg;
    g_light = light;
}

/* a*(1-f) + b*f per channel, f in 0..100 */
static uint32_t blend(uint32_t a, uint32_t b, unsigned f)
{
    uint32_t out = 0;
    int sh;
    for (sh = 0; sh <= 16; sh += 8) {
        uint32_t ca = (a >> sh) & 0xff, cb = (b >> sh) & 0xff;
        out |= ((ca * (100 - f) + cb * f) / 100) << sh;
    }
    return out;
}

void ui_weather_draw(lv_obj_t *layer, const ui_weather *w)
{
    uint32_t top = 0x000000;
    sky_t sky;
    int night;

    lv_obj_clean(layer);
    g_npts = 0;
    lv_obj_set_style_bg_opa(layer, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(layer, lv_color_hex(g_bg), 0);
    lv_obj_set_style_bg_grad_dir(layer, LV_GRAD_DIR_NONE, 0);
    if (!w || !w->known) return;

    sky = sky_of(w->condition);
    night = w->night;
    switch (sky) {
    case SKY_CLEAR:  top = night ? 0x0b1530 : 0x1d3c5e; break;
    case SKY_PARTLY: top = night ? 0x0c1426 : 0x1a3350; break;
    case SKY_CLOUDY: top = night ? 0x15181e : 0x262b33; break;
    case SKY_RAIN: case SKY_POUR: case SKY_SLEET:
                     top = night ? 0x0e131a : 0x18202b; break;
    case SKY_SNOW: case SKY_HAIL:
                     top = night ? 0x141922 : 0x232a35; break;
    case SKY_STORM:  top = 0x1b1a2a; break;
    case SKY_FOG:    top = night ? 0x16181b : 0x24272c; break;
    case SKY_WIND:   top = night ? 0x111820 : 0x1f2a36; break;
    default:         top = 0x2a1f1f; break;
    }
    if (g_light) top = blend(top, g_bg, 55);   /* a pale sky on a light background */
    g_sky = top;
    /* Sky at the top fading to black by ~70 % height, behind the temperature. */
    lv_obj_set_style_bg_color(layer, lv_color_hex(top), 0);
    lv_obj_set_style_bg_grad_color(layer, lv_color_hex(g_bg), 0);
    lv_obj_set_style_bg_grad_dir(layer, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_stop(layer, 70, 0);
    lv_obj_set_style_bg_grad_stop(layer, 180, 0);

    /* Art sits at the top centre of the circle, like a large, faded icon. */
    switch (sky) {
    case SKY_CLEAR:
        if (night) { stars(layer); moon(layer, 160, 62, 24); }
        else sun(layer, 160, 62, 20);
        break;
    case SKY_PARTLY:
        if (night) { stars(layer); moon(layer, 176, 52, 18); }
        else sun(layer, 174, 54, 15);
        cloud(layer, 148, 84, 100, night ? 0x232833 : 0x343c48);
        break;
    case SKY_CLOUDY:
        cloud(layer, 128, 56, 84, night ? 0x1c2027 : 0x2c3139);
        cloud(layer, 186, 82, 104, night ? 0x242830 : 0x353a43);
        break;
    case SKY_RAIN:
    case SKY_POUR:
        cloud(layer, 160, 58, 116, night ? 0x232830 : 0x323843);
        rain(layer, sky == SKY_POUR ? 110 : 122, 94, sky == SKY_POUR ? 6 : 4, sky == SKY_POUR ? 20 : 13, 0x284460);
        break;
    case SKY_SNOW:
    case SKY_HAIL:
        cloud(layer, 160, 58, 116, night ? 0x262b33 : 0x363c46);
        flakes(layer, 114, 96, 5, sky == SKY_HAIL ? 0x5c6570 : 0x4e5662);
        break;
    case SKY_SLEET:
        cloud(layer, 160, 58, 116, 0x323843);
        rain(layer, 118, 94, 3, 13, 0x284460);
        flakes(layer, 130, 100, 3, 0x4e5662);
        break;
    case SKY_STORM:
        cloud(layer, 160, 56, 116, 0x2b2a3a);
        {
            /* zigzag bolt */
            lv_obj_t *l;
            if (g_npts + 4 <= MAX_PTS) {
                lv_point_t *pt = &g_pts[g_npts];
                pt[0].x = 166; pt[0].y = 88;  pt[1].x = 154; pt[1].y = 104;
                pt[2].x = 166; pt[2].y = 104; pt[3].x = 152; pt[3].y = 122;
                l = lv_line_create(layer);
                lv_line_set_points(l, pt, 4);
                g_npts += 4;
                lv_obj_set_style_line_width(l, 4, 0);
                lv_obj_set_style_line_color(l, lv_color_hex(0x6a571d), 0);
                lv_obj_set_style_line_rounded(l, 1, 0);
            }
        }
        break;
    case SKY_FOG:
        line(layer, 100, 46, 220, 46, 7, 0x303338);
        line(layer, 88, 66, 206, 66, 7, 0x2b2e33);
        line(layer, 114, 86, 232, 86, 7, 0x272a2e);
        break;
    case SKY_WIND:
        line(layer, 96, 46, 214, 46, 4, 0x36424f);
        line(layer, 112, 66, 236, 66, 4, 0x303b47);
        line(layer, 92, 86, 196, 86, 4, 0x2a343f);
        break;
    default:
        break;
    }
}

void ui_weather_icon(lv_obj_t *p, int cx, int cy, int size, const char *cond, int night)
{
    const uint32_t SUN = 0xe0a83a, MOON = 0xc9cfdc, CLOUD = 0xaab2bd, DARK = 0x7d8590,
                   RAIN = 0x5aa0e0, SNOW = 0xe8eef5, BOLT = 0xf0c040;
    sky_t sky = sky_of(cond);
    int w = size, i;
    if (!strcmp(cond, "clear-night")) night = 1;
    switch (sky) {
    case SKY_CLEAR:
        if (night) { disc(p, cx, cy, w * 32 / 100, MOON); disc(p, cx + w * 17 / 100, cy - w * 10 / 100, w * 28 / 100, 0x000000); }
        else disc(p, cx, cy, w * 32 / 100, SUN);
        break;
    case SKY_PARTLY:
        if (night) { disc(p, cx + w * 18 / 100, cy - w * 16 / 100, w * 24 / 100, MOON);
                     disc(p, cx + w * 30 / 100, cy - w * 24 / 100, w * 20 / 100, 0x000000); }
        else disc(p, cx + w * 18 / 100, cy - w * 16 / 100, w * 26 / 100, SUN);
        cloud(p, cx - w * 6 / 100, cy + w * 10 / 100, w * 85 / 100, CLOUD);
        break;
    case SKY_CLOUDY:
        cloud(p, cx - w * 12 / 100, cy - w * 10 / 100, w * 70 / 100, DARK);
        cloud(p, cx + w * 6 / 100, cy + w * 8 / 100, w * 90 / 100, CLOUD);
        break;
    case SKY_RAIN: case SKY_POUR: case SKY_SLEET: case SKY_SNOW: case SKY_HAIL: case SKY_STORM:
        cloud(p, cx, cy - w * 14 / 100, w, sky == SKY_STORM ? DARK : CLOUD);
        for (i = 0; i < 3; i++) {
            int x = cx - w * 28 / 100 + i * w * 28 / 100, y = cy + w * 18 / 100;
            if (sky == SKY_STORM) break;
            if (sky == SKY_SNOW || sky == SKY_HAIL || (sky == SKY_SLEET && i == 1))
                disc(p, x, y + 3, w / 12 + 1, SNOW);
            else
                rect(p, x - 1, y, 3, w * 22 / 100, 1, RAIN);
        }
        if (sky == SKY_STORM) {
            lv_obj_t *l = lv_label_create(p);
            lv_label_set_text(l, LV_SYMBOL_CHARGE);
            lv_obj_set_style_text_color(l, lv_color_hex(BOLT), 0);
            lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
            lv_obj_set_pos(l, cx - 6, cy + w * 4 / 100);
        }
        break;
    case SKY_FOG: case SKY_WIND:
        for (i = 0; i < 3; i++)
            rect(p, cx - w * 40 / 100 + (i % 2) * w / 8, cy - w * 22 / 100 + i * w * 22 / 100,
                 w * 70 / 100, 3, 1, sky == SKY_FOG ? DARK : CLOUD);
        break;
    default:
        disc(p, cx, cy, w / 6, DARK);
        break;
    }
}
