/* hb_ui.h: screen, touch and stock-look drawing for RCD330 homebrew programs.
 *
 * One header, everything static: include it in the program's single C file.
 *   - framebuffer: fb_open() saves the visible screen, pages are drawn into an RGB canvas
 *     with px/rect/box/line/text, present() shows the canvas, fb_close(1) puts the stock
 *     screen back (including what hmi drew underneath meanwhile)
 *   - touch: touch_open() takes the touchscreen exclusively (EVIOCGRAB), touch_poll()
 *     returns taps in screen coordinates (using the unit's /etc/pointercal)
 *   - text: the unit's own UI font, loaded at run time from /opt/gresfiles/ (nothing of
 *     it is compiled in); needs stb_truetype.h and -DHB_HAVE_STBTT, else a built-in
 *     fallback font is used
 *   - widgets copied from the stock UI: draw_title, draw_back_button, draw_row,
 *     draw_list, draw_scroll, with hit tests
 * Used by hb_launcher.c. See docs/homebrew-launcher.md.
 */
#ifndef HB_UI_H
#define HB_UI_H
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* Log file: /dev/shm/hb.log where /dev/shm exists (the unit: tmpfs, 216 MB), else
 * /tmp/hb.log (the emulator). Not /tmp on the unit: that is a 5 MB tmpfs which was 100 %
 * full in the first car test. */
static const char *hb_log_path(void) {
    static const char *p;
    struct stat st;
    if (!p) p = (stat("/dev/shm", &st) == 0 && S_ISDIR(st.st_mode)) ? "/dev/shm/hb.log" : "/tmp/hb.log";
    return p;
}

struct hb_ev {                  /* 32-bit ARM struct input_event */
    uint32_t sec, usec;
    uint16_t type, code;
    int32_t value;
};

static void logf_(const char *fmt, ...) {
    char line[256];
    va_list ap;
    struct timespec ts;
    int n, fd;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    n = snprintf(line, sizeof(line), "hb[%ld.%03ld]: ", (long)ts.tv_sec, ts.tv_nsec / 1000000);
    va_start(ap, fmt);
    n += vsnprintf(line + n, sizeof(line) - n - 1, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(line) - 2) n = sizeof(line) - 2;
    line[n++] = '\n';
    if (write(2, line, n) < 0) { /* no console */ }
    fd = open(hb_log_path(), O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        if (write(fd, line, n) < 0) { /* full */ }
        close(fd);
    }
}

static long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000;
}

/* ================= framebuffer =================
 * Pages are drawn into g_cv, an RGB888 canvas; present() converts it to the
 * framebuffer's own pixel format (read from the driver) and copies it out. */

static struct fb_var_screeninfo V;
static struct fb_fix_screeninfo F;
static int g_fbfd = -1, W, H;
static uint8_t *g_map, *g_vis, *g_cv, *g_row, *g_saved;
static size_t g_maplen, g_rowbytes;
static int g_bpp;                /* bytes per framebuffer pixel */

typedef struct { uint8_t r, g, b; } rgb;
#define RGB(r, g, b) ((rgb){ (r), (g), (b) })
#define C_BLACK  RGB(0, 0, 0)
#define C_WHITE  RGB(255, 255, 255)
#define C_GREY   RGB(150, 150, 150)
#define C_BOX    RGB(132, 132, 132)     /* stock button box outline */
#define C_RULE   RGB(216, 128, 0)       /* stock title rule */
#define C_ROWTXT RGB(16, 16, 16)

static void px(int x, int y, rgb c) {
    uint8_t *d;
    if (x < 0 || y < 0 || x >= W || y >= H) return;
    d = g_cv + ((size_t)y * W + x) * 3;
    d[0] = c.r; d[1] = c.g; d[2] = c.b;
}

static void blend(int x, int y, rgb c, int a) {
    uint8_t *d;
    if (x < 0 || y < 0 || x >= W || y >= H || a <= 0) return;
    d = g_cv + ((size_t)y * W + x) * 3;
    d[0] = (d[0] * (255 - a) + c.r * a) / 255;
    d[1] = (d[1] * (255 - a) + c.g * a) / 255;
    d[2] = (d[2] * (255 - a) + c.b * a) / 255;
}

static void rect(int x, int y, int w, int h, rgb c) {
    int i, j;
    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++) px(i, j, c);
}

static void box(int x, int y, int w, int h, rgb c) {     /* 1 px outline */
    rect(x, y, w, 1, c); rect(x, y + h - 1, w, 1, c);
    rect(x, y, 1, h, c); rect(x + w - 1, y, 1, h, c);
}

static void line(int x0, int y0, int x1, int y1, int t, rgb c) {   /* t px thick */
    int dx = abs(x1 - x0), dy = abs(y1 - y0), n = dx > dy ? dx : dy, i;
    for (i = 0; i <= n; i++) {
        int x = n ? x0 + (x1 - x0) * i / n : x0, y = n ? y0 + (y1 - y0) * i / n : y0;
        rect(x - t / 2, y - t / 2, t, t, c);
    }
}

/* ---- text ----
 * The font is loaded at run time from the unit: /opt/gresfiles/"VWThesis MQB Regular.ttf"
 * (the stock UI font), with /opt/gresfiles/FZHT_GB18030.ttf as a second font for
 * characters the first lacks (CJK). HB_FONT / HB_FONT2 override the paths. Nothing of
 * the unit's fonts is compiled in. If no font file can be loaded (or the build has no
 * stb_truetype.h), a small built-in free font is scaled instead (hb_fallback_font.h).
 * Sizes are em sizes in pixels; measured on stock screenshots, page titles are 36 and
 * list rows 31. A size of F_LIGHT + n is n in the light cut of the font, which the stock
 * media page uses for its texts. Strings are UTF-8. */
#ifdef HB_HAVE_STBTT
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"
static stbtt_fontinfo g_ttf[2], g_ttf_light;
static int g_light;                      /* 1 loaded, -1 not there */
#endif
#include "hb_fallback_font.h"

enum { F_SMALL = 20, F_LIST = 31, F_TITLE = 36, F_LIGHT = 1000 };

struct hb_gl { int cp, size, w, h, xoff, yoff, used; float adv; unsigned char *bm; };
#define HB_GL_N 1024
static struct hb_gl g_gl[HB_GL_N];
static int g_gl_count, g_ttf_n, g_font_tried;

static void font_init(void) {
    g_font_tried = 1;
#ifdef HB_HAVE_STBTT
    {
        const char *paths[2];
        int i;
        paths[0] = getenv("HB_FONT") ? getenv("HB_FONT") : "/opt/gresfiles/VWThesis MQB Regular.ttf";
        paths[1] = getenv("HB_FONT2") ? getenv("HB_FONT2") : "/opt/gresfiles/FZHT_GB18030.ttf";
        for (i = 0; i < 2; i++) {
            struct stat st;
            unsigned char *data;
            int fd = open(paths[i], O_RDONLY | O_CLOEXEC);
            if (fd < 0) { logf_("font %s: %s", paths[i], strerror(errno)); continue; }
            if (fstat(fd, &st) || st.st_size < 1024) { close(fd); continue; }
            data = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
            close(fd);
            if (data == MAP_FAILED) continue;
            if (!stbtt_InitFont(&g_ttf[g_ttf_n], data, stbtt_GetFontOffsetForIndex(data, 0))) {
                logf_("font %s: not a usable font file", paths[i]);
                munmap(data, st.st_size);
                continue;
            }
            logf_("font %d: %s", g_ttf_n, paths[i]);
            g_ttf_n++;
        }
    }
#endif
    if (!g_ttf_n) logf_("no font file loaded: using the built-in fallback font");
}

#ifdef HB_HAVE_STBTT
static int light_font(void) {
    if (!g_light) {
        const char *p = getenv("HB_FONT_LIGHT") ? getenv("HB_FONT_LIGHT") : "/opt/gresfiles/VWThesis MQB Light.ttf";
        struct stat st;
        unsigned char *d = MAP_FAILED;
        const int fd = open(p, O_RDONLY | O_CLOEXEC);
        if (fd >= 0 && !fstat(fd, &st) && st.st_size >= 1024) d = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (fd >= 0) close(fd);
        g_light = d != MAP_FAILED && stbtt_InitFont(&g_ttf_light, d, stbtt_GetFontOffsetForIndex(d, 0)) ? 1 : -1;
    }
    return g_light > 0;
}
#endif

static const struct hb_gl *glyph(int cp, int size) {
    unsigned h = ((unsigned)cp * 31u + (unsigned)size * 1009u) % HB_GL_N;
    struct hb_gl *g;
    int i;
    if (!g_font_tried) font_init();
    for (;; h = (h + 1) % HB_GL_N) {
        g = &g_gl[h];
        if (!g->used) break;
        if (g->cp == cp && g->size == size) return g;
    }
    if (g_gl_count > HB_GL_N * 3 / 4) {          /* cache full: start over */
        for (i = 0; i < HB_GL_N; i++) free(g_gl[i].bm);
        memset(g_gl, 0, sizeof(g_gl));
        g_gl_count = 0;
        return glyph(cp, size);
    }
    g->used = 1; g->cp = cp; g->size = size; g->bm = NULL; g->w = g->h = 0;
    g_gl_count++;
#ifdef HB_HAVE_STBTT
    if (g_ttf_n) {
        const stbtt_fontinfo *f = &g_ttf[0];
        int gi = stbtt_FindGlyphIndex(f, cp), aw, lsb, x0, y0, x1, y1;
        float sc;
        for (i = 1; !gi && i < g_ttf_n; i++) {
            gi = stbtt_FindGlyphIndex(&g_ttf[i], cp);
            if (gi) f = &g_ttf[i];
        }
        if (!gi) gi = stbtt_FindGlyphIndex(f, '?');
        if (size >= F_LIGHT) {
            size -= F_LIGHT;
            if (f == &g_ttf[0] && light_font() && stbtt_FindGlyphIndex(&g_ttf_light, cp)) { f = &g_ttf_light; gi = stbtt_FindGlyphIndex(f, cp); }
        }
        sc = stbtt_ScaleForMappingEmToPixels(f, (float)size);
        stbtt_GetGlyphHMetrics(f, gi, &aw, &lsb);
        g->adv = aw * sc;
        stbtt_GetGlyphBitmapBox(f, gi, sc, sc, &x0, &y0, &x1, &y1);
        g->xoff = x0; g->yoff = y0;
        if (x1 > x0 && y1 > y0 && (g->bm = malloc((size_t)(x1 - x0) * (y1 - y0)))) {
            g->w = x1 - x0; g->h = y1 - y0;
            stbtt_MakeGlyphBitmap(f, g->bm, g->w, g->h, g->w, sc, sc, gi);
        }
        return g;
    }
#endif
    if (size >= F_LIGHT) size -= F_LIGHT;
    {   /* built-in fallback: nearest-neighbour scale of the one baked size */
        const struct hb_fb_glyph *s = &hb_fb_g[(cp < 32 || cp > 126 ? '?' : cp) - 32];
        int x, y;
        g->adv = (float)s->adv * size / HB_FB_SIZE;
        g->xoff = s->xoff * size / HB_FB_SIZE;
        g->yoff = (s->yoff - HB_FB_ASCENT) * size / HB_FB_SIZE;
        g->w = (s->w * size + HB_FB_SIZE - 1) / HB_FB_SIZE;
        g->h = (s->h * size + HB_FB_SIZE - 1) / HB_FB_SIZE;
        if (g->w && g->h && (g->bm = malloc((size_t)g->w * g->h))) {
            for (y = 0; y < g->h; y++)
                for (x = 0; x < g->w; x++)
                    g->bm[y * g->w + x] = hb_fb_data[s->off + (y * HB_FB_SIZE / size) * s->w + x * HB_FB_SIZE / size];
        } else {
            g->w = g->h = 0;
        }
        return g;
    }
}

/* Next code point of a UTF-8 string; malformed bytes come out as '?'. */
static int utf8_next(const char **ps) {
    const unsigned char *s = (const unsigned char *)*ps;
    int c = *s++, n = 0, i;
    if (c >= 0xf0 && c < 0xf8) { c &= 7; n = 3; }
    else if (c >= 0xe0) { c &= 15; n = 2; }
    else if (c >= 0xc0) { c &= 31; n = 1; }
    else if (c >= 0x80) c = '?';
    for (i = 0; i < n; i++) {
        if ((*s & 0xc0) != 0x80) { c = '?'; break; }
        c = c << 6 | (*s++ & 0x3f);
    }
    *ps = (const char *)s;
    return c < 32 ? '?' : c;
}

static float glyph_adv(int cp, int size) { return glyph(cp, size)->adv; }

/* Draw s with the top of its capital letters at y_cap. Returns the x after it. */
static int text(int x, int y_cap, int size, rgb col, const char *s) {
    int base = y_cap - glyph('H', size)->yoff, i, j;
    float pen = (float)x;
    while (*s) {
        const struct hb_gl *g = glyph(utf8_next(&s), size);
        int gx = (int)(pen + 0.5f) + g->xoff, gy = base + g->yoff;
        for (j = 0; j < g->h; j++)
            for (i = 0; i < g->w; i++)
                blend(gx + i, gy + j, col, g->bm[j * g->w + i]);
        pen += g->adv;
    }
    return (int)(pen + 0.5f);
}

/* Width of s in pixels at this size. */
static int text_width(int size, const char *s) {
    float w = 0;
    while (*s) w += glyph_adv(utf8_next(&s), size);
    return (int)(w + 0.999f);
}

static void textf(int x, int y_cap, int size, rgb col, const char *fmt, ...) {
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    text(x, y_cap, size, col, buf);
}

/* Stale-screen fix. hmi keeps drawing to the framebuffer while a session is open (for
 * example it changes page when the chord keys are released). Restoring the snapshot
 * taken at session start would then show a page hmi is no longer on. In 32-bit formats
 * with an alpha field, every pixel this program writes carries the alpha value
 * g_marker, chosen as a value hmi's own pixels do not use. Before each repaint, a pixel
 * whose alpha is not the marker was written by hmi since the last repaint: it is copied
 * into the saved screen. On exit the saved screen is therefore hmi's current picture.
 * In formats without alpha the plain snapshot is restored (may be stale). */
static int g_marker = -1;        /* alpha value marking our pixels, -1: not available */
static unsigned long g_merged;   /* pixels taken over from hmi this session */

static void merge_hmi_pixels(void) {
    int x, y, ab;
    if (g_marker < 0) return;
    ab = V.transp.offset / 8;
    for (y = 0; y < H; y++) {
        const uint8_t *v = g_vis + (size_t)y * F.line_length;
        uint8_t *s = g_saved + y * g_rowbytes;
        for (x = 0; x < W; x++, v += 4, s += 4)
            if (v[ab] != g_marker) { memcpy(s, v, 4); g_merged++; }
    }
}

/* one canvas row (RGB888) to a framebuffer row in the format v describes */
static void conv_row(const uint8_t *s, uint8_t *d, int n, const struct fb_var_screeninfo *v, int bpp, uint32_t alpha) {
    int x;
    for (x = 0; x < n; x++, s += 3, d += bpp) {
        uint32_t p = ((uint32_t)(s[0] >> (8 - v->red.length)) << v->red.offset) |
                     ((uint32_t)(s[1] >> (8 - v->green.length)) << v->green.offset) |
                     ((uint32_t)(s[2] >> (8 - v->blue.length)) << v->blue.offset) | alpha;
        d[0] = p; d[1] = p >> 8;
        if (bpp > 2) d[2] = p >> 16;
        if (bpp > 3) d[3] = p >> 24;
    }
}

static void overlay_present(void);

static void present(void) {
    int y;
    uint32_t alpha = V.transp.length ? (((1u << V.transp.length) - 1) << V.transp.offset) : 0;
    if (g_marker >= 0) alpha = (uint32_t)g_marker << V.transp.offset;
    merge_hmi_pixels();
    for (y = 0; y < H; y++) {
        conv_row(g_cv + (size_t)y * W * 3, g_row, W, &V, g_bpp, alpha);
        memcpy(g_vis + (size_t)y * F.line_length, g_row, g_rowbytes);
    }
    overlay_present();
}

/* ================= overlay plane =================
 * The i.MX6 display has two planes: /dev/fb0 ("DISP3 BG"), where hmi draws, and /dev/fb1
 * ("DISP3 FG"), a second plane the hardware blends with it. hmi sets fb0 up at start
 * with MXCFB_SET_LOC_ALPHA {enable 1, alpha_in_pixel 1} (hmi 0x5f978 -> 0x5f504), which
 * makes fb0 the plane on top with its own per-pixel alpha: where hmi draws transparent
 * pixels, fb1 (CarPlay / CarLife video, drawn by carplay_App) shows through.
 *
 * Painting into fb0 alongside hmi cannot be made clean: hmi repaints and page-flips about
 * once a second while a track plays, and each of its frames shows until this program
 * paints again (second car test, video: its page was visible a good part of the time).
 * So the session also puts its picture on fb1 and makes fb1 the opaque top plane with
 * MXCFB_SET_GBL_ALPHA {enable 1, alpha 255} issued on fb1 (the plane an alpha ioctl is
 * issued on becomes the "graphics window", the one on top). hmi keeps drawing fb0
 * underneath, unseen. On close fb1 is blanked again and hmi's own setting is issued on
 * fb0 again.
 *
 * Painting fb0 goes on as before, so if fb1 cannot be set up, or turns out not to show,
 * the session still works the old way. fb1 is left alone when it is not blanked
 * (something else, i.e. phone projection, is using it) and when a file
 * homebrew/no_overlay exists on a drive (switch for testing).
 *
 * Not testable in the emulator beyond "the ioctls are accepted": its display shows fb0. */
#include <signal.h>
struct hb_gbl_alpha { int enable; int alpha; };
struct hb_loc_alpha { int enable; int alpha_in_pixel; unsigned long alpha_phy_addr0, alpha_phy_addr1; };
struct hb_fb_pos { uint16_t x, y; };
#define HB_MXCFB_SET_GBL_ALPHA  _IOW('F', 0x21, struct hb_gbl_alpha)     /* 0x40084621, as in hmi */
#define HB_MXCFB_SET_OVERLAY_POS _IOWR('F', 0x24, struct hb_fb_pos)
#define HB_MXCFB_SET_LOC_ALPHA  _IOWR('F', 0x26, struct hb_loc_alpha)    /* 0xc0104626, as in hmi */
#define HB_MXCFB_GET_FB_BLANK   _IOR('F', 0x2B, uint32_t)     /* 0x2A is GET_DIFMT, the pixel format */

static int g_ofd = -1, g_o_on, g_o_bpp, g_o_disabled;
static uint8_t *g_omap, *g_orow;
static size_t g_omaplen;
static struct fb_var_screeninfo OV, OV_saved;
static struct fb_fix_screeninfo OF;

/* give the screen back to fb0: only ioctls, so it can run from a signal handler */
static void overlay_release(void) {
    struct hb_loc_alpha la = { 1, 1, 0, 0 };
    if (g_ofd < 0) return;
    if (g_o_on) {
        ioctl(g_ofd, FBIOBLANK, FB_BLANK_POWERDOWN);
        if (g_fbfd >= 0) ioctl(g_fbfd, HB_MXCFB_SET_LOC_ALPHA, &la);     /* hmi's own setting */
        g_o_on = 0;
    }
}

static void overlay_on_signal(int sig) {
    overlay_release();
    signal(sig, SIG_DFL);
    raise(sig);
}

static void overlay_close(void) {
    if (g_ofd < 0) return;
    if (g_o_on) logf_("overlay: off, fb0 on top again");
    overlay_release();
    if (g_omap) {
        memset(g_omap, 0, (size_t)OF.line_length * H);     /* leave nothing of ours in the plane */
        munmap(g_omap, g_omaplen);
    }
    ioctl(g_ofd, FBIOPUT_VSCREENINFO, &OV_saved);
    free(g_orow);
    close(g_ofd);
    g_ofd = -1; g_omap = NULL; g_orow = NULL;
}

static void overlay_open(void) {
    static int handlers;
    struct hb_fb_pos pos = { 0, 0 };
    uint32_t blank = 0;
    if (g_o_disabled) { logf_("overlay: switched off"); return; }
    g_ofd = open("/dev/fb1", O_RDWR | O_CLOEXEC);
    if (g_ofd < 0) { logf_("overlay: open /dev/fb1: %s", strerror(errno)); return; }
    if (ioctl(g_ofd, FBIOGET_VSCREENINFO, &OV_saved)) { logf_("overlay: get var: %s", strerror(errno)); goto fail; }
    if (ioctl(g_ofd, HB_MXCFB_GET_FB_BLANK, &blank) == 0) {
        /* only noted: whether the stock software ever leaves it on when idle is not known */
        if (blank == FB_BLANK_UNBLANK) logf_("overlay: fb1 was already on, taken over");
    } else logf_("overlay: blank state not readable (%s), assuming unused", strerror(errno));
    OV = OV_saved;
    OV.xres = OV.xres_virtual = W; OV.yres = OV.yres_virtual = H;
    OV.xoffset = OV.yoffset = 0;
    OV.bits_per_pixel = 32;
    OV.nonstd = 0;
    OV.activate = FB_ACTIVATE_NOW | FB_ACTIVATE_FORCE;
    if (ioctl(g_ofd, FBIOPUT_VSCREENINFO, &OV)) { logf_("overlay: set %dx%d 32 bpp: %s", W, H, strerror(errno)); goto fail; }
    if (ioctl(g_ofd, FBIOGET_VSCREENINFO, &OV) || ioctl(g_ofd, FBIOGET_FSCREENINFO, &OF)) { logf_("overlay: reread: %s", strerror(errno)); goto fail; }
    g_o_bpp = (OV.bits_per_pixel + 7) / 8;
    if ((int)OV.xres != W || (int)OV.yres != H || g_o_bpp < 2 || g_o_bpp > 4 || !OV.red.length || !OV.green.length || !OV.blue.length) {
        logf_("overlay: got %ux%u %u bpp, not usable", OV.xres, OV.yres, OV.bits_per_pixel); goto fail;
    }
    g_omaplen = OF.smem_len ? OF.smem_len : (size_t)OF.line_length * OV.yres_virtual;
    g_omap = mmap(NULL, g_omaplen, PROT_READ | PROT_WRITE, MAP_SHARED, g_ofd, 0);
    if (g_omap == MAP_FAILED) { g_omap = NULL; logf_("overlay: mmap: %s", strerror(errno)); goto fail; }
    if ((size_t)OF.line_length * H > g_omaplen) { logf_("overlay: mapping too small"); goto fail; }
    g_orow = malloc((size_t)W * g_o_bpp);
    if (!g_orow) goto fail;
    if (ioctl(g_ofd, HB_MXCFB_SET_OVERLAY_POS, &pos)) logf_("overlay: position: %s", strerror(errno));
    if (!handlers) {              /* never leave fb1 on top if this program dies */
        static const int sigs[] = { SIGTERM, SIGINT, SIGHUP, SIGSEGV, SIGBUS, SIGABRT, SIGFPE, SIGILL };
        unsigned i;
        for (i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++) signal(sigs[i], overlay_on_signal);
        handlers = 1;
    }
    logf_("overlay: fb1 \"%.16s\" %ux%u %u bpp line %u r%u@%u g%u@%u b%u@%u a%u@%u, ready", OF.id, OV.xres, OV.yres,
          OV.bits_per_pixel, OF.line_length, OV.red.length, OV.red.offset, OV.green.length, OV.green.offset,
          OV.blue.length, OV.blue.offset, OV.transp.length, OV.transp.offset);
    return;
fail:
    if (g_omap) { munmap(g_omap, g_omaplen); g_omap = NULL; }
    ioctl(g_ofd, FBIOPUT_VSCREENINFO, &OV_saved);
    close(g_ofd);
    g_ofd = -1;
}

/* copy the canvas to fb1; the first time, switch it on (after it holds the picture) */
static void overlay_present(void) {
    uint32_t alpha;
    int y;
    if (g_ofd < 0 || !g_omap) return;
    alpha = OV.transp.length ? (((1u << OV.transp.length) - 1) << OV.transp.offset) : 0;
    for (y = 0; y < H; y++) {
        conv_row(g_cv + (size_t)y * W * 3, g_orow, W, &OV, g_o_bpp, alpha);
        memcpy(g_omap + (size_t)y * OF.line_length, g_orow, (size_t)W * g_o_bpp);
    }
    if (!g_o_on) {
        struct hb_gbl_alpha ga = { 1, 255 };
        int r1 = ioctl(g_ofd, HB_MXCFB_SET_GBL_ALPHA, &ga), e1 = errno;
        int r2 = ioctl(g_ofd, FBIOBLANK, FB_BLANK_UNBLANK), e2 = errno;
        g_o_on = 1;
        logf_("overlay: on (global alpha %s, unblank %s)", r1 ? strerror(e1) : "ok", r2 ? strerror(e2) : "ok");
    }
}

/* Hand fb1 to another program for a while (the video sink of the media test, which draws
 * through /dev/video17 = "DISP3 FG" and sets the plane's format itself), and take it back.
 * release 0: fb1 stays the opaque top plane, so what the other program draws is on top.
 * release 1: fb1 is blanked and fb0 is on top again with hmi's own alpha setting (for a
 * program that draws through /dev/video16 = "DISP3 BG"). The file descriptor stays open
 * so the signal handler can still give the screen back. */
static void overlay_pause(int release) {
    if (g_ofd < 0) return;
    if (g_omap) { munmap(g_omap, g_omaplen); g_omap = NULL; }
    if (release) overlay_release();
    logf_("overlay: paused (%s)", release ? "fb1 blanked, fb0 on top" : "fb1 left on top for the video sink");
}

static void overlay_resume(void) {
    struct hb_fb_pos pos = { 0, 0 };
    if (g_ofd < 0) return;
    OV.xres = OV.xres_virtual = W; OV.yres = OV.yres_virtual = H;
    OV.xoffset = OV.yoffset = 0;
    OV.bits_per_pixel = 32;
    OV.nonstd = 0;
    OV.activate = FB_ACTIVATE_NOW | FB_ACTIVATE_FORCE;
    if (ioctl(g_ofd, FBIOPUT_VSCREENINFO, &OV) || ioctl(g_ofd, FBIOGET_VSCREENINFO, &OV) || ioctl(g_ofd, FBIOGET_FSCREENINFO, &OF)) {
        logf_("overlay: resume, set %dx%d 32 bpp: %s", W, H, strerror(errno)); goto fail;
    }
    g_o_bpp = (OV.bits_per_pixel + 7) / 8;
    g_omaplen = OF.smem_len ? OF.smem_len : (size_t)OF.line_length * OV.yres_virtual;
    if ((int)OV.xres != W || (int)OV.yres != H || g_o_bpp < 2 || g_o_bpp > 4 || (size_t)OF.line_length * H > g_omaplen) {
        logf_("overlay: resume, got %ux%u %u bpp, not usable", OV.xres, OV.yres, OV.bits_per_pixel); goto fail;
    }
    g_omap = mmap(NULL, g_omaplen, PROT_READ | PROT_WRITE, MAP_SHARED, g_ofd, 0);
    if (g_omap == MAP_FAILED) { g_omap = NULL; logf_("overlay: resume, mmap: %s", strerror(errno)); goto fail; }
    if (ioctl(g_ofd, HB_MXCFB_SET_OVERLAY_POS, &pos)) logf_("overlay: resume, position: %s", strerror(errno));
    g_o_on = 0;                       /* the next overlay_present() sets the alpha and unblanks again */
    logf_("overlay: resumed, %ux%u %u bpp line %u", OV.xres, OV.yres, OV.bits_per_pixel, OF.line_length);
    return;
fail:                                 /* keep the session on fb0 alone */
    g_o_on = 1;
    overlay_release();
}

/* hmi keeps drawing while a session is open. On the unit it can also page-flip
 * (launch.sh sets FB_MULTI_BUFFER=2, the framebuffer is two screens high): after a flip
 * the visible buffer is the other half and holds hmi's frame, so a picture painted into
 * the half that was visible when the session opened is no longer on screen. fb_track()
 * follows the pan offset; fb_overdrawn() samples a grid of pixels for ones that do not
 * carry our alpha marker. The session loop calls both every 40 ms and repaints at once
 * when either reports a change, so an hmi frame shows for at most about that long. */
static unsigned long g_pans, g_overdraws;

static int fb_track(void) {
    struct fb_var_screeninfo v;
    size_t off;
    if (g_fbfd < 0 || ioctl(g_fbfd, FBIOGET_VSCREENINFO, &v)) return 0;
    if (v.yoffset == V.yoffset && v.xoffset == V.xoffset) return 0;
    off = (size_t)v.yoffset * F.line_length + (size_t)v.xoffset * g_bpp;
    if (off + (size_t)(H - 1) * F.line_length + g_rowbytes > g_maplen) return 0;
    V.yoffset = v.yoffset; V.xoffset = v.xoffset;
    g_vis = g_map + off;
    if (g_pans++ < 6) logf_("hmi panned the framebuffer to offset %u,%u", v.xoffset, v.yoffset);
    return 1;
}

static int fb_overdrawn(void) {
    int i, j, ab;
    if (g_marker < 0 || g_fbfd < 0) return 0;
    ab = V.transp.offset / 8;
    for (j = 0; j < 8; j++)
        for (i = 0; i < 8; i++) {
            const uint8_t *v = g_vis + (size_t)(H * (2 * j + 1) / 16) * F.line_length + (size_t)(W * (2 * i + 1) / 16) * 4;
            if (v[ab] != g_marker) { g_overdraws++; return 1; }
        }
    return 0;
}

static void fb_close(int restore) {
    int y;
    if (g_fbfd < 0) return;
    if (restore && g_saved) {
        fb_track();
        merge_hmi_pixels();
        if (g_marker >= 0) logf_("%lu pixels drawn by hmi during the session were kept", g_merged);
        logf_("during the session: %lu framebuffer pans, %lu repaints because hmi drew over the picture", g_pans, g_overdraws);
    }
    if (restore && g_saved)
        for (y = 0; y < H; y++)
            memcpy(g_vis + (size_t)y * F.line_length, g_saved + y * g_rowbytes, g_rowbytes);
    overlay_close();                 /* after fb0 holds hmi's picture again */
    free(g_cv); free(g_row); free(g_saved); g_cv = g_row = g_saved = NULL;
    munmap(g_map, g_maplen);
    close(g_fbfd);
    g_fbfd = -1;
}

static int fb_open(void) {
    size_t vis_off;
    int y;
    g_fbfd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (g_fbfd < 0) { logf_("open /dev/fb0: %s", strerror(errno)); return -1; }
    if (ioctl(g_fbfd, FBIOGET_VSCREENINFO, &V) || ioctl(g_fbfd, FBIOGET_FSCREENINFO, &F)) {
        logf_("fb ioctl: %s", strerror(errno)); close(g_fbfd); g_fbfd = -1; return -1;
    }
    g_bpp = (V.bits_per_pixel + 7) / 8;
    W = V.xres; H = V.yres;
    logf_("fb %ux%u virt %ux%u bpp %u line %u off %u,%u r%u@%u g%u@%u b%u@%u a%u@%u smem %u",
          V.xres, V.yres, V.xres_virtual, V.yres_virtual, V.bits_per_pixel, F.line_length,
          V.xoffset, V.yoffset, V.red.length, V.red.offset, V.green.length, V.green.offset,
          V.blue.length, V.blue.offset, V.transp.length, V.transp.offset, F.smem_len);
    if (g_bpp < 2 || g_bpp > 4 || W < 320 || H < 240) {
        logf_("unsupported framebuffer format"); close(g_fbfd); g_fbfd = -1; return -1;
    }
    g_maplen = F.smem_len ? F.smem_len : (size_t)F.line_length * V.yres_virtual;
    g_map = mmap(NULL, g_maplen, PROT_READ | PROT_WRITE, MAP_SHARED, g_fbfd, 0);
    if (g_map == MAP_FAILED) { logf_("mmap fb: %s", strerror(errno)); close(g_fbfd); g_fbfd = -1; return -1; }
    vis_off = (size_t)V.yoffset * F.line_length + (size_t)V.xoffset * g_bpp;
    g_rowbytes = (size_t)W * g_bpp;
    if (vis_off + (size_t)(H - 1) * F.line_length + g_rowbytes > g_maplen) {
        logf_("visible area outside the mapping");
        munmap(g_map, g_maplen); close(g_fbfd); g_fbfd = -1; return -1;
    }
    g_vis = g_map + vis_off;
    g_cv = calloc((size_t)W * H, 3);
    g_row = malloc(g_rowbytes);
    g_saved = malloc(g_rowbytes * H);
    if (!g_cv || !g_row || !g_saved) { logf_("out of memory"); fb_close(0); return -1; }
    for (y = 0; y < H; y++)
        memcpy(g_saved + y * g_rowbytes, g_vis + (size_t)y * F.line_length, g_rowbytes);
    /* pick the alpha marker: the highest value below 255 that the saved screen never uses */
    g_marker = -1; g_merged = 0; g_pans = 0; g_overdraws = 0;
    if (g_bpp == 4 && V.transp.length == 8 && !(V.transp.offset % 8)) {
        static unsigned char seen[256];
        size_t n = (size_t)W * H, k;
        int ab = V.transp.offset / 8, m;
        memset(seen, 0, sizeof(seen));
        for (k = 0; k < n; k++) seen[g_saved[k * 4 + ab]] = 1;
        for (m = 254; m >= 128 && seen[m]; m--) ;
        if (m >= 128) g_marker = m;
        logf_("alpha marker %d (hmi alpha values in use:%s%s%s)", g_marker,
              seen[255] ? " 255" : "", seen[0] ? " 0" : "", (!seen[255] && !seen[0]) ? " other" : "");
    }
    overlay_open();
    return 0;
}

/* ================= touch ================= */

static int g_tfd = -1;
static long g_cal[7];            /* tslib pointercal: sx=(a0*X+a1*Y+a2)/a6, sy=(a3*X+a4*Y+a5)/a6 */
static int g_have_cal;
static int g_t_rawx, g_t_rawy, g_t_down, g_t_was_down, g_t_slot, g_t_lograw;
static struct input_absinfo g_absx, g_absy;

static void touch_close(void) {
    if (g_tfd < 0) return;
    ioctl(g_tfd, EVIOCGRAB, 0);
    close(g_tfd);
    g_tfd = -1;
}

static int touch_open(void) {
    static const char *devs[] = { "/dev/event1", "/dev/input/event1" };
    const char *cf = getenv("TSLIB_CALIBFILE");
    FILE *fp;
    int i;
    for (i = 0; i < 2 && g_tfd < 0; i++) g_tfd = open(devs[i], O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (g_tfd < 0) { logf_("open touchscreen: %s", strerror(errno)); return -1; }
    if (ioctl(g_tfd, EVIOCGRAB, 1)) logf_("EVIOCGRAB: %s (hmi will also see touches)", strerror(errno));
    else logf_("touchscreen grabbed");
    g_have_cal = 0;
    fp = fopen(cf ? cf : "/etc/pointercal", "r");
    if (fp) {
        if (fscanf(fp, "%ld %ld %ld %ld %ld %ld %ld", &g_cal[0], &g_cal[1], &g_cal[2],
                   &g_cal[3], &g_cal[4], &g_cal[5], &g_cal[6]) == 7 && g_cal[6])
            g_have_cal = 1;
        fclose(fp);
    }
    memset(&g_absx, 0, sizeof(g_absx)); memset(&g_absy, 0, sizeof(g_absy));
    if (ioctl(g_tfd, EVIOCGABS(ABS_MT_POSITION_X), &g_absx) || g_absx.maximum <= g_absx.minimum) {
        ioctl(g_tfd, EVIOCGABS(ABS_X), &g_absx);
        ioctl(g_tfd, EVIOCGABS(ABS_Y), &g_absy);
    } else {
        ioctl(g_tfd, EVIOCGABS(ABS_MT_POSITION_Y), &g_absy);
    }
    logf_("touch: raw x %d..%d y %d..%d, pointercal %s", g_absx.minimum, g_absx.maximum,
          g_absy.minimum, g_absy.maximum, g_have_cal ? "used" : "absent (scaling by range)");
    g_t_down = g_t_was_down = g_t_slot = 0;
    g_t_lograw = 12;
    return 0;
}

static void touch_to_screen(int *sx, int *sy) {
    if (g_have_cal) {
        long long X = g_t_rawx, Y = g_t_rawy;
        *sx = (int)((g_cal[0] * X + g_cal[1] * Y + g_cal[2]) / g_cal[6]);
        *sy = (int)((g_cal[3] * X + g_cal[4] * Y + g_cal[5]) / g_cal[6]);
    } else {
        int rx = g_absx.maximum - g_absx.minimum, ry = g_absy.maximum - g_absy.minimum;
        *sx = rx > 0 ? (g_t_rawx - g_absx.minimum) * (W - 1) / rx : g_t_rawx;
        *sy = ry > 0 ? (g_t_rawy - g_absy.minimum) * (H - 1) / ry : g_t_rawy;
    }
}

/* Read pending touch events. Returns a set of TOUCH_* bits:
 *   TOUCH_TAP      a touch ended close to where it started; *sx,*sy = that position
 *   TOUCH_MOVE     the finger is down and moved; g_t_sx,g_t_sy = current position,
 *                  g_t_dx,g_t_dy = movement since the last call that reported a move
 *   TOUCH_DRAGEND  a touch ended more than TOUCH_SLOP pixels from where it started
 *
 * The unit's driver (atmel_mxt_ts, seen in the emulator running the stock kernel) uses
 * multi-touch protocol A without tracking ids or BTN_TOUCH:
 *     press / move:  ABS_MT_POSITION_X, ABS_MT_POSITION_Y, SYN_MT_REPORT, SYN_REPORT
 *     release:       SYN_MT_REPORT, SYN_REPORT            (a frame with no position)
 * and the input core drops a position value equal to the previous one. A press at
 * exactly the last position is therefore also an empty frame. So: a frame with a
 * position means "down"; an empty frame toggles (down -> up = end of touch, up -> down =
 * press at the last position). A "down" with no frame for 1.5 s is dropped, so one
 * misread frame cannot leave the state stuck. Devices that do send tracking ids
 * (protocol B, slot 0 only) or BTN_TOUCH are followed by those instead. */
enum { TOUCH_TAP = 1, TOUCH_MOVE = 2, TOUCH_DRAGEND = 4 };
#define TOUCH_SLOP 14
static int g_t_sx, g_t_sy, g_t_dx, g_t_dy;      /* current position, movement */
static int g_t_x0, g_t_y0, g_t_far;             /* press position, moved beyond the slop */

static int touch_poll(int *sx, int *sy) {
    static int saw_pos, explicit_mode;
    static long last_frame;
    struct hb_ev ev[16];
    int res = 0;
    g_t_dx = g_t_dy = 0;
    if (g_t_down && now_ms() - last_frame > 1500) g_t_down = g_t_was_down = 0;
    for (;;) {
        ssize_t got = read(g_tfd, ev, sizeof(ev));
        int n, i;
        if (got < (ssize_t)sizeof(ev[0])) break;
        n = got / sizeof(ev[0]);
        for (i = 0; i < n; i++) {
            const struct hb_ev *e = &ev[i];
            if (g_t_lograw > 0) {
                g_t_lograw--;
                logf_("touch raw type=%u code=0x%x value=%d", e->type, e->code, e->value);
            }
            if (e->type == EV_ABS) {
                if (e->code == ABS_MT_SLOT) g_t_slot = e->value;
                else if (g_t_slot != 0) continue;
                else if (e->code == ABS_MT_POSITION_X || e->code == ABS_X) { g_t_rawx = e->value; saw_pos = 1; }
                else if (e->code == ABS_MT_POSITION_Y || e->code == ABS_Y) { g_t_rawy = e->value; saw_pos = 1; }
                else if (e->code == ABS_MT_TRACKING_ID) { g_t_down = e->value >= 0; explicit_mode = 1; }
            } else if (e->type == EV_KEY && e->code == BTN_TOUCH) {
                g_t_down = e->value != 0; explicit_mode = 1;
            } else if (e->type == EV_SYN && e->code == SYN_REPORT) {
                int x, y;
                if (!explicit_mode) g_t_down = saw_pos ? 1 : !g_t_was_down;
                touch_to_screen(&x, &y);
                if (g_t_down && !g_t_was_down) {            /* press */
                    g_t_x0 = g_t_sx = x; g_t_y0 = g_t_sy = y; g_t_far = 0;
                } else if (g_t_down) {                      /* move */
                    g_t_dx += x - g_t_sx; g_t_dy += y - g_t_sy;
                    g_t_sx = x; g_t_sy = y;
                    if (abs(x - g_t_x0) > TOUCH_SLOP || abs(y - g_t_y0) > TOUCH_SLOP) g_t_far = 1;
                    res |= TOUCH_MOVE;
                } else if (g_t_was_down) {                  /* release */
                    *sx = g_t_sx; *sy = g_t_sy;
                    if (g_t_far) { logf_("drag ended at %d,%d", *sx, *sy); res |= TOUCH_DRAGEND; }
                    else { logf_("tap at %d,%d (raw %d,%d)", *sx, *sy, g_t_rawx, g_t_rawy); res |= TOUCH_TAP; }
                }
                g_t_was_down = g_t_down;
                saw_pos = 0;
                last_frame = now_ms();
            }
        }
    }
    return res;
}

/* ================= stock-look widgets =================
 * Geometry and colours measured on a stock "System settings" screenshot (800x480):
 *   title: 36 px, x 25, capitals top at y 20; 1 px rule (216,128,0) at y 62
 *   back button: 51x51 box at (724,6), 1 px outline (132,132,132)
 *   list rows: x 26..702, first at y 69, 60 px tall, pitch 68; outline (136), inner
 *     outline (170), vertical gradient 137 -> 169; text 31 px, x 48, capitals top
 *     18 px below the row top, colour near black
 *   scroll column: boxes at x 724..774, up from y 72, down to y 466 */

#define ROW_X 26
#define ROW_W 677
#define ROW_Y0 69
#define ROW_H 60
#define ROW_PITCH 68
#define ROWS_PER_PAGE 6
#define BTNC_X 724
#define BTNC_W 51
#define BACK_Y 6
#define SCR_UP_Y 72
#define SCR_DN_Y 420
#define SCR_H 47
/* settings button: same row as the back button, well clear of it (a 20px gap past
 * its own width) and far clear of the title text, which never reaches past ~250px
 * at F_TITLE size for this launcher's titles. */
#define SETTINGS_X (BTNC_X - BTNC_W - 20)

/* set by the includer (e.g. hb_launcher.c's --app/dev-launcher mode) to mark every
 * page title, so a dev build run from the drive is never mistaken for the real one. */
static int g_ui_dev_tag = 0;

/* set to 1 by a program that has a settings page: only then is the settings button drawn
 * and reported as HIT_SETTINGS. */
static int g_ui_settings = 0;

static void draw_title(const char *title) {
    char tagged[80];
    rect(0, 0, W, H, C_BLACK);
    if (g_ui_dev_tag) { snprintf(tagged, sizeof(tagged), "%s (dev)", title); title = tagged; }
    text(25, 20, F_TITLE, C_WHITE, title);
    rect(0, 62, W, 1, C_RULE);
}

/* Settings button: a sliders/equalizer glyph (three tracks, each with a knob at a
 * different position) rather than a gear, since there is no circle primitive to draw
 * one cleanly at this size. Drawn by draw_back_button() below when g_ui_settings is set. */
static void draw_settings_button(void) {
    static const int knob_x[3] = { 16, 28, 20 };   /* offset within the box, per track */
    int i;
    rect(SETTINGS_X, BACK_Y, BTNC_W, BTNC_W, C_BLACK);
    box(SETTINGS_X, BACK_Y, BTNC_W, BTNC_W, C_BOX);
    for (i = 0; i < 3; i++) {
        int ty = BACK_Y + 12 + i * 13;
        line(SETTINGS_X + 8, ty, SETTINGS_X + 43, ty, 2, C_WHITE);
        rect(SETTINGS_X + knob_x[i] - 3, ty - 4, 6, 9, C_WHITE);
    }
}

static void draw_back_button(void) {
    rect(BTNC_X, BACK_Y, BTNC_W, BTNC_W, C_BLACK);
    box(BTNC_X, BACK_Y, BTNC_W, BTNC_W, C_BOX);
    /* return arrow: base line, right riser, shaft with an arrow head pointing left */
    line(BTNC_X + 12, BACK_Y + 38, BTNC_X + 39, BACK_Y + 38, 2, C_WHITE);
    line(BTNC_X + 39, BACK_Y + 38, BTNC_X + 39, BACK_Y + 22, 2, C_WHITE);
    line(BTNC_X + 39, BACK_Y + 22, BTNC_X + 14, BACK_Y + 22, 2, C_WHITE);
    line(BTNC_X + 14, BACK_Y + 22, BTNC_X + 22, BACK_Y + 14, 2, C_WHITE);
    line(BTNC_X + 14, BACK_Y + 22, BTNC_X + 22, BACK_Y + 30, 2, C_WHITE);
    if (g_ui_settings) draw_settings_button();
}

/* scroll column; up/down are drawn dim when there is nothing in that direction */
static void draw_scroll(int can_up, int can_down, int pos, int total) {
    int cx = BTNC_X + BTNC_W / 2, track0 = SCR_UP_Y + SCR_H, track1 = SCR_DN_Y, ty;
    box(BTNC_X, SCR_UP_Y, BTNC_W, SCR_DN_Y + SCR_H - SCR_UP_Y, C_BOX);
    rect(BTNC_X, SCR_UP_Y + SCR_H - 1, BTNC_W, 1, C_BOX);
    rect(BTNC_X, SCR_DN_Y, BTNC_W, 1, C_BOX);
    line(cx - 10, SCR_UP_Y + 29, cx, SCR_UP_Y + 17, 2, can_up ? C_WHITE : RGB(70, 70, 70));
    line(cx, SCR_UP_Y + 17, cx + 10, SCR_UP_Y + 29, 2, can_up ? C_WHITE : RGB(70, 70, 70));
    line(cx - 10, SCR_DN_Y + 17, cx, SCR_DN_Y + 29, 2, can_down ? C_WHITE : RGB(70, 70, 70));
    line(cx, SCR_DN_Y + 29, cx + 10, SCR_DN_Y + 17, 2, can_down ? C_WHITE : RGB(70, 70, 70));
    /* thumb: a box with rules, placed along the track by position */
    ty = track0 + 3 + (total > 1 ? (track1 - track0 - 6 - 44) * pos / (total - 1) : 0);
    box(BTNC_X + 3, ty, BTNC_W - 6, 44, C_BOX);
    rect(BTNC_X + 11, ty + 14, BTNC_W - 22, 1, C_WHITE);
    rect(BTNC_X + 11, ty + 19, BTNC_W - 22, 1, C_WHITE);
    rect(BTNC_X + 11, ty + 24, BTNC_W - 22, 1, C_WHITE);
    rect(BTNC_X + 11, ty + 29, BTNC_W - 22, 1, C_WHITE);
}

static void draw_row(int i, const char *label) {
    int y = ROW_Y0 + i * ROW_PITCH, j;
    for (j = 2; j < ROW_H - 2; j++) {
        int v = 137 + (169 - 137) * (j - 2) / (ROW_H - 5);
        rect(ROW_X + 2, y + j, ROW_W - 4, 1, RGB(v, v, v));
    }
    box(ROW_X, y, ROW_W, ROW_H, RGB(136, 136, 136));
    box(ROW_X + 1, y + 1, ROW_W - 2, ROW_H - 2, RGB(170, 170, 170));
    text(ROW_X + 22, y + 18, F_LIST, C_ROWTXT, label);
}

struct list { const char *title; int n, top; const char *const *items; };

static void draw_list(const struct list *l) {
    int i;
    draw_title(l->title);
    draw_back_button();
    for (i = 0; i < ROWS_PER_PAGE && l->top + i < l->n; i++) draw_row(i, l->items[l->top + i]);
    if (l->n > ROWS_PER_PAGE)
        draw_scroll(l->top > 0, l->top + ROWS_PER_PAGE < l->n,
                    l->top / ROWS_PER_PAGE, (l->n + ROWS_PER_PAGE - 1) / ROWS_PER_PAGE);
}

enum { HIT_NONE = -1, HIT_BACK = -2, HIT_UP = -3, HIT_DOWN = -4, HIT_SETTINGS = -5 };

static int hit_buttons(int x, int y) {
    if (g_ui_settings && x >= SETTINGS_X - 12 && x < SETTINGS_X + BTNC_W + 12 && y < BACK_Y + BTNC_W + 6) return HIT_SETTINGS;
    if (x < BTNC_X - 12) return HIT_NONE;
    if (y < BACK_Y + BTNC_W + 6) return HIT_BACK;
    if (y >= SCR_UP_Y && y < SCR_UP_Y + SCR_H + 60) return HIT_UP;
    if (y >= SCR_DN_Y - 60) return HIT_DOWN;
    return HIT_NONE;
}

static int list_hit(struct list *l, int x, int y) {
    int hit = hit_buttons(x, y), i;
    if (hit == HIT_UP) { if (l->top >= ROWS_PER_PAGE) l->top -= ROWS_PER_PAGE; return hit; }
    if (hit == HIT_DOWN) { if (l->top + ROWS_PER_PAGE < l->n) l->top += ROWS_PER_PAGE; return hit; }
    if (hit != HIT_NONE) return hit;
    if (x < ROW_X || x >= ROW_X + ROW_W || y < ROW_Y0) return HIT_NONE;
    i = (y - ROW_Y0) / ROW_PITCH;
    if ((y - ROW_Y0) % ROW_PITCH >= ROW_H || l->top + i >= l->n) return HIT_NONE;
    return l->top + i;
}

/* A stock-style 51x51 button box (black fill, grey outline) at x,y; the caller draws the
 * symbol. btn_hit tests a point against it with a margin for fingers. */
static void draw_btn_box(int x, int y) {
    rect(x, y, BTNC_W, BTNC_W, C_BLACK);
    box(x, y, BTNC_W, BTNC_W, C_BOX);
}
static int btn_hit(int bx, int by, int x, int y) {
    return x >= bx - 12 && x < bx + BTNC_W + 12 && y >= by - 12 && y < by + BTNC_W + 12;
}

#endif /* HB_UI_H */
