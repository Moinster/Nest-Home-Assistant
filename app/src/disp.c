/* Display drivers for LVGL; see disp.h. */
#include "disp.h"
#include "log.h"
#include "lvgl/lvgl.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define BACKLIGHT_DIR "/sys/class/backlight/3-0036"
#define DRAW_ROWS 64

static lv_disp_draw_buf_t g_draw_buf;
static lv_color_t g_buf1[DISP_W * DRAW_ROWS];
static lv_disp_drv_t g_drv;

static int g_fb_fd = -1;
static uint8_t *g_fb;            /* mapped framebuffer (fb) */
static size_t g_fb_len;
static unsigned g_line_len;      /* bytes per line (fb) */
static uint32_t *g_shadow;       /* full-screen copy: sim display, and source for screenshots */
static int g_bl_pct = 100, g_bl_max = 120, g_is_fb;
static int g_tty_fd = -1;        /* the Linux console on the same framebuffer (fb) */

/* Take the framebuffer away from the Linux text console (fbcon), as the stock app
 * nlclient does. Left in text mode, the console blanks the panel after 10 minutes
 * without a key press (consoleblank=600) -- the backlight then comes on over a blank
 * panel, so motion seemed not to wake the screen -- and when a click unblanks it, it
 * repaints its own (black) text screen over ours: the home screen came back without
 * the weather, only the redrawn labels showing as boxes (2026-12-03 overnight test). */
static void console_graphics(void)
{
    static const char *ttys[] = { "/dev/tty0", "/dev/tty1" };
    static const char no_blank[] = "\033[9;0]\033[?25l";   /* setterm -blank 0, cursor off */
    size_t i;
    for (i = 0; i < sizeof ttys / sizeof ttys[0] && g_tty_fd < 0; i++)
        g_tty_fd = open(ttys[i], O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (g_tty_fd < 0) { LOGE("disp: no console tty (%s); it may blank the screen", strerror(errno)); return; }
    if (write(g_tty_fd, no_blank, sizeof no_blank - 1) < 0) LOGE("disp: console blank off: %s", strerror(errno));
    if (ioctl(g_tty_fd, KDSETMODE, KD_GRAPHICS)) LOGE("disp: KDSETMODE: %s", strerror(errno));
    else LOGI("disp: console in graphics mode");
}

static void flush_cb(lv_disp_drv_t *drv, const lv_area_t *a, lv_color_t *px)
{
    int y, w = a->x2 - a->x1 + 1;
    for (y = a->y1; y <= a->y2; y++) {
        const lv_color_t *src = px + (size_t)(y - a->y1) * w;
        memcpy(g_shadow + (size_t)y * DISP_W + a->x1, src, (size_t)w * 4);
        if (g_fb)
            memcpy(g_fb + (size_t)y * g_line_len + (size_t)a->x1 * 4, src, (size_t)w * 4);
    }
    lv_disp_flush_ready(drv);
}

static int fb_open(const char *dev)
{
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    g_fb_fd = open(dev, O_RDWR);
    if (g_fb_fd < 0) { LOGE("disp: open %s: %s", dev, strerror(errno)); return -1; }
    if (ioctl(g_fb_fd, FBIOGET_VSCREENINFO, &v) || ioctl(g_fb_fd, FBIOGET_FSCREENINFO, &f)) {
        LOGE("disp: fb ioctl failed: %s", strerror(errno));
        return -1;
    }
    if (v.xres != DISP_W || v.yres != DISP_H || v.bits_per_pixel != 32) {
        LOGE("disp: unexpected fb mode %ux%u@%u", v.xres, v.yres, v.bits_per_pixel);
        return -1;
    }
    g_line_len = f.line_length;
    g_fb_len = f.smem_len;
    g_fb = mmap(NULL, g_fb_len, PROT_READ | PROT_WRITE, MAP_SHARED, g_fb_fd, 0);
    if (g_fb == MAP_FAILED) { g_fb = NULL; LOGE("disp: mmap: %s", strerror(errno)); return -1; }
    /* Show the first page (nlclient double-buffers and may have left yoffset at 320). */
    if (v.yoffset != 0) {
        v.yoffset = 0;
        if (ioctl(g_fb_fd, FBIOPAN_DISPLAY, &v)) LOGE("disp: pan: %s", strerror(errno));
    }
    console_graphics();
    ioctl(g_fb_fd, FBIOBLANK, FB_BLANK_UNBLANK);
    {
        FILE *fm = fopen(BACKLIGHT_DIR "/max_brightness", "r");
        if (fm) { if (fscanf(fm, "%d", &g_bl_max) != 1 || g_bl_max <= 0) g_bl_max = 120; fclose(fm); }
    }
    g_is_fb = 1;
    LOGI("disp: %s %ux%u, line %u bytes", dev, v.xres, v.yres, g_line_len);
    return 0;
}

int disp_open(const char *spec)
{
    g_shadow = calloc((size_t)DISP_W * DISP_H, 4);
    if (!g_shadow) return -1;
    if (!strncmp(spec, "fb", 2)) {
        const char *dev = spec[2] == ':' ? spec + 3 : "/dev/fb0";
        if (fb_open(dev)) return -1;
    } else if (strcmp(spec, "sim")) {
        LOGE("disp: unknown display '%s' (fb[:DEV] or sim)", spec);
        return -1;
    }
    lv_disp_draw_buf_init(&g_draw_buf, g_buf1, NULL, DISP_W * DRAW_ROWS);
    lv_disp_drv_init(&g_drv);
    g_drv.hor_res = DISP_W;
    g_drv.ver_res = DISP_H;
    g_drv.flush_cb = flush_cb;
    g_drv.draw_buf = &g_draw_buf;
    return lv_disp_drv_register(&g_drv) ? 0 : -1;
}

void disp_backlight(int pct)
{
    FILE *f;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    if (pct == g_bl_pct) return;
    g_bl_pct = pct;
    if (!g_is_fb) return;
    if ((f = fopen(BACKLIGHT_DIR "/brightness", "w"))) {
        fprintf(f, "%d\n", pct * g_bl_max / 100);
        fclose(f);
    }
}

int disp_backlight_pct(void) { return g_bl_pct; }

void disp_wake(void)
{
    if (g_fb_fd >= 0) ioctl(g_fb_fd, FBIOBLANK, FB_BLANK_UNBLANK);
    lv_obj_invalidate(lv_scr_act());
}

uint32_t *disp_pixels(void) { return g_shadow; }

/* --- PNG writer (stored deflate blocks, so no zlib needed) --- */

static uint32_t crc_table[256];

static uint32_t crc32_update(uint32_t c, const uint8_t *p, size_t n)
{
    size_t i;
    if (!crc_table[1]) {
        uint32_t k, j, x;
        for (k = 0; k < 256; k++) {
            for (x = k, j = 0; j < 8; j++) x = (x & 1) ? 0xedb88320u ^ (x >> 1) : x >> 1;
            crc_table[k] = x;
        }
    }
    for (i = 0; i < n; i++) c = crc_table[(c ^ p[i]) & 0xff] ^ (c >> 8);
    return c;
}

static void put32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

static int write_chunk(FILE *f, const char *type, const uint8_t *data, uint32_t len)
{
    uint8_t hdr[8], tail[4];
    uint32_t c;
    put32(hdr, len);
    memcpy(hdr + 4, type, 4);
    c = crc32_update(0xffffffffu, hdr + 4, 4);
    c = crc32_update(c, data, len) ^ 0xffffffffu;
    put32(tail, c);
    return fwrite(hdr, 1, 8, f) == 8 && (!len || fwrite(data, 1, len, f) == len) &&
           fwrite(tail, 1, 4, f) == 4 ? 0 : -1;
}

int disp_screenshot(const char *path)
{
    const size_t raw_len = (size_t)DISP_H * (1 + DISP_W * 3);
    const size_t nblk = (raw_len + 65534) / 65535;
    uint8_t *raw = malloc(raw_len), *z = malloc(raw_len + nblk * 5 + 6), ihdr[13];
    uint32_t a = 1, b = 0;
    size_t i, zl = 0, off;
    int x, y, rc = -1;
    FILE *f;
    if (!raw || !z || !g_shadow) goto out;
    for (y = 0, i = 0; y < DISP_H; y++) {
        raw[i++] = 0; /* filter: none */
        for (x = 0; x < DISP_W; x++) {
            int dx = 2 * x + 1 - DISP_W, dy = 2 * y + 1 - DISP_H;
            uint32_t p = g_shadow[(size_t)y * DISP_W + x];
            if (dx * dx + dy * dy > DISP_W * DISP_W) p = 0x303030; /* outside the round panel */
            raw[i++] = (p >> 16) & 0xff; raw[i++] = (p >> 8) & 0xff; raw[i++] = p & 0xff;
        }
    }
    z[zl++] = 0x78; z[zl++] = 0x01;
    for (off = 0; off < raw_len; off += 65535) {
        size_t n = raw_len - off < 65535 ? raw_len - off : 65535;
        z[zl++] = off + n == raw_len ? 1 : 0;
        z[zl++] = n & 0xff; z[zl++] = n >> 8; z[zl++] = ~n & 0xff; z[zl++] = (~n >> 8) & 0xff;
        memcpy(z + zl, raw + off, n);
        zl += n;
    }
    for (i = 0; i < raw_len; i++) { a = (a + raw[i]) % 65521; b = (b + a) % 65521; }
    put32(z + zl, (b << 16) | a);
    zl += 4;
    put32(ihdr, DISP_W); put32(ihdr + 4, DISP_H);
    ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = ihdr[11] = ihdr[12] = 0;
    if (!(f = fopen(path, "wb"))) goto out;
    rc = fwrite("\x89PNG\r\n\x1a\n", 1, 8, f) == 8 && !write_chunk(f, "IHDR", ihdr, 13) &&
         !write_chunk(f, "IDAT", z, (uint32_t)zl) && !write_chunk(f, "IEND", NULL, 0) ? 0 : -1;
    fclose(f);
out:
    free(raw);
    free(z);
    return rc;
}

void disp_close(void)
{
    if (g_fb) munmap(g_fb, g_fb_len);
    if (g_fb_fd >= 0) close(g_fb_fd);
    if (g_tty_fd >= 0) close(g_tty_fd);
    g_fb = NULL;
    g_fb_fd = g_tty_fd = -1;
}
