/* RCD330 libretro host: runs a statically-linked libretro core (Game Boy / Game Boy Color
 * via Gambatte, NES via FCEUmm) on the Visteon head unit. One source, linked once per core
 * by tools/homebrew/apps/libretro/build.sh into a separate homebrew app (apps/gb, apps/nes). It reuses the
 * DOOM platform approach:
 *   - video on the fb1 OVERLAY plane (DISP3 FG), 800x480 32bpp, the opaque top plane, so hmi
 *     cannot surface over it; the core frame is integer-scaled and centred, pixel format
 *     converted (XRGB8888 / RGB565 / 0RGB1555) to the plane.
 *   - audio piped to `aplay` (S16 stereo at the core's sample rate); blocking writes with a
 *     small buffer pace the emulator to real time.
 *   - input: touch D-pad (lower-left, drawn on screen) -> D-pad; the 6-key matrix keypad ->
 *     A / B / Start / Select; both event devices grabbed exclusively (EVIOCGRAB).
 *   - exit: hold PHONE+SETUP together (~0.7s), the universal "home" chord.
 *   - battery saves: RETRO_MEMORY_SAVE_RAM is loaded from <rom>.srm beside the ROM at start
 *     and written back on exit (so Pokemon etc. keep progress).
 *
 * ROM path is argv[1]; the launcher's app loader passes it via app.ini args. ROMs and saves
 * live on the drive, never in git. Crash/exit handlers release the overlay like DOOM.
 */
#define _GNU_SOURCE
#include "libretro.h"

#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>

#ifndef F_SETPIPE_SZ
#define F_SETPIPE_SZ 1031
#endif

/* ============ fb1 overlay plane (as in tools/homebrew/apps/doom/doomgeneric_rcd330.c) ==== */
struct hb_gbl_alpha { int enable; int alpha; };
struct hb_loc_alpha { int enable; int alpha_in_pixel; unsigned long a0, a1; };
struct hb_fb_pos { uint16_t x, y; };
#define HB_MXCFB_SET_GBL_ALPHA   _IOW('F', 0x21, struct hb_gbl_alpha)
#define HB_MXCFB_SET_OVERLAY_POS _IOWR('F', 0x24, struct hb_fb_pos)
#define HB_MXCFB_SET_LOC_ALPHA   _IOWR('F', 0x26, struct hb_loc_alpha)
#define HB_MXCFB_GET_FB_BLANK    _IOR('F', 0x2A, uint32_t)

static int   g_fb = -1, g_fb0 = -1;
static uint8_t *g_map;
static size_t g_maplen;
static struct fb_var_screeninfo V, V_saved;
static struct fb_fix_screeninfo F;
static int g_bpp = 4, g_on;

static inline uint32_t pack(uint32_t r, uint32_t g, uint32_t b)
{
    return ((r >> (8 - V.red.length))   << V.red.offset)
         | ((g >> (8 - V.green.length)) << V.green.offset)
         | ((b >> (8 - V.blue.length))  << V.blue.offset);
}

static void overlay_off(void)
{
    struct hb_loc_alpha la = { 1, 1, 0, 0 };
    if (g_fb < 0 || !g_on) return;
    ioctl(g_fb, FBIOBLANK, FB_BLANK_POWERDOWN);
    if (g_fb0 >= 0) ioctl(g_fb0, HB_MXCFB_SET_LOC_ALPHA, &la);
    g_on = 0;
}

static void save_ram(void);
static void on_fatal(int sig) { overlay_off(); save_ram(); signal(sig, SIG_DFL); raise(sig); }

static int fb_open(void)
{
    struct hb_fb_pos pos = { 0, 0 };
    uint32_t blank = 0;
    static const int sigs[] = { SIGTERM, SIGINT, SIGHUP, SIGSEGV, SIGBUS, SIGABRT, SIGFPE, SIGILL };
    unsigned i;
    g_fb0 = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    g_fb = open("/dev/fb1", O_RDWR | O_CLOEXEC);
    if (g_fb < 0) return -1;
    if (ioctl(g_fb, FBIOGET_VSCREENINFO, &V_saved)) return -1;
    if (ioctl(g_fb, HB_MXCFB_GET_FB_BLANK, &blank) == 0 && blank == FB_BLANK_UNBLANK) return -1;
    V = V_saved;
    V.xres = V.xres_virtual = 800; V.yres = V.yres_virtual = 480;
    V.xoffset = V.yoffset = 0; V.bits_per_pixel = 32; V.nonstd = 0;
    V.activate = FB_ACTIVATE_NOW | FB_ACTIVATE_FORCE;
    if (ioctl(g_fb, FBIOPUT_VSCREENINFO, &V)) return -1;
    if (ioctl(g_fb, FBIOGET_VSCREENINFO, &V) || ioctl(g_fb, FBIOGET_FSCREENINFO, &F)) return -1;
    g_bpp = (V.bits_per_pixel + 7) / 8;
    if ((int)V.xres != 800 || (int)V.yres != 480 || g_bpp < 2 || g_bpp > 4
        || !V.red.length || !V.green.length || !V.blue.length) return -1;
    g_maplen = F.smem_len ? F.smem_len : (size_t)F.line_length * V.yres_virtual;
    g_map = mmap(NULL, g_maplen, PROT_READ | PROT_WRITE, MAP_SHARED, g_fb, 0);
    if (g_map == MAP_FAILED) { g_map = NULL; return -1; }
    ioctl(g_fb, HB_MXCFB_SET_OVERLAY_POS, &pos);
    for (i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++) signal(sigs[i], on_fatal);
    memset(g_map, 0, (size_t)F.line_length * V.yres);
    return 0;
}

static void fb_on(void)
{
    struct hb_gbl_alpha ga = { 1, 255 };
    if (g_on) return;
    ioctl(g_fb, HB_MXCFB_SET_GBL_ALPHA, &ga);
    ioctl(g_fb, FBIOBLANK, FB_BLANK_UNBLANK);
    g_on = 1;
}

static void fb_close(void)
{
    overlay_off();
    if (g_map) { memset(g_map, 0, (size_t)F.line_length * V.yres); munmap(g_map, g_maplen); g_map = NULL; }
    if (g_fb >= 0) { ioctl(g_fb, FBIOPUT_VSCREENINFO, &V_saved); close(g_fb); g_fb = -1; }
    if (g_fb0 >= 0) { close(g_fb0); g_fb0 = -1; }
}

static void box(int x, int y, int w, int h, uint32_t r, uint32_t g, uint32_t b)
{
    int yy, xx; uint32_t pc = pack(r, g, b);
    if (!g_map) return;
    for (yy = 0; yy < h; yy++) {
        int py = y + yy; uint8_t *row;
        if (py < 0 || py >= (int)V.yres) continue;
        row = g_map + (size_t)py * F.line_length;
        if (g_bpp == 4) { uint32_t *d = (uint32_t *)row; for (xx = 0; xx < w; xx++) { int px = x + xx; if (px >= 0 && px < (int)V.xres) d[px] = pc; } }
        else            { uint16_t *d = (uint16_t *)row; for (xx = 0; xx < w; xx++) { int px = x + xx; if (px >= 0 && px < (int)V.xres) d[px] = (uint16_t)pc; } }
    }
}

/* ===================== timing ===================== */
static long long now_ms(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ===================== input ===================== */
static int g_k = -1, g_t = -1;
static int g_tx, g_ty, g_touched, g_rawx, g_rawy;
static int g_abs_minx, g_abs_maxx, g_abs_miny, g_abs_maxy;
static long g_cal[7]; static int g_have_cal;
static unsigned g_pad;                   /* current joypad bitmask, indexed by RETRO_DEVICE_ID_JOYPAD_* */
static unsigned char g_down[8];          /* keypad button states 1..6 */

/* on-screen D-pad */
#define DP_UP 0x01u
#define DP_DOWN 0x02u
#define DP_LEFT 0x04u
#define DP_RIGHT 0x08u
#define DPAD_CX 110
#define DPAD_CY 352
#define DPAD_AS 46
#define DPAD_GAP 8
#define DPAD_TH 24
static unsigned g_dpad;

static void read_pointercal(void)
{
    FILE *f = fopen("/etc/pointercal", "r");
    if (!f) return;
    if (fscanf(f, "%ld %ld %ld %ld %ld %ld %ld", &g_cal[0],&g_cal[1],&g_cal[2],&g_cal[3],&g_cal[4],&g_cal[5],&g_cal[6]) == 7 && g_cal[6] != 0) g_have_cal = 1;
    fclose(f);
}

static void input_open(void)
{
    struct input_absinfo ai;
    g_k = open("/dev/event0", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    g_t = open("/dev/event1", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (g_k >= 0) ioctl(g_k, EVIOCGRAB, 1);
    if (g_t >= 0) ioctl(g_t, EVIOCGRAB, 1);
    read_pointercal();
    g_abs_minx = g_abs_miny = 0; g_abs_maxx = g_abs_maxy = 1023;
    if (g_t >= 0 && ioctl(g_t, EVIOCGABS(ABS_MT_POSITION_X), &ai) == 0 && ai.maximum > ai.minimum) { g_abs_minx = ai.minimum; g_abs_maxx = ai.maximum; }
    if (g_t >= 0 && ioctl(g_t, EVIOCGABS(ABS_MT_POSITION_Y), &ai) == 0 && ai.maximum > ai.minimum) { g_abs_miny = ai.minimum; g_abs_maxy = ai.maximum; }
}

static void t2s(int *sx, int *sy)
{
    if (g_have_cal) {
        long long X = g_rawx, Y = g_rawy;
        *sx = (int)((g_cal[0]*X + g_cal[1]*Y + g_cal[2]) / g_cal[6]);
        *sy = (int)((g_cal[3]*X + g_cal[4]*Y + g_cal[5]) / g_cal[6]);
    } else {
        int dx = g_abs_maxx - g_abs_minx, dy = g_abs_maxy - g_abs_miny;
        *sx = dx > 0 ? (g_rawx - g_abs_minx) * ((int)V.xres - 1) / dx : g_rawx;
        *sy = dy > 0 ? (g_rawy - g_abs_miny) * ((int)V.yres - 1) / dy : g_rawy;
    }
    if (*sx < 0) *sx = 0; else if (*sx >= (int)V.xres) *sx = (int)V.xres - 1;
    if (*sy < 0) *sy = 0; else if (*sy >= (int)V.yres) *sy = (int)V.yres - 1;
}

/* Touch action buttons in the right margin (the game doesn't fill 800x480). The
 * hold-while-moving buttons (A/B/Y) are on the keypad; these cover the rest - mainly for
 * SNES (B/Y/A/X/L/R) and GBA (L/R). No font here, so they are colour-coded:
 *   X purple, Y green, L blue, R orange. */
#define TB_X0  724
#define TB_W   72
#define TB_H   100
#define TB_GAP 6
#define TB_Y0  30
static const struct { unsigned id; uint8_t r, g, b; } g_tb[] = {
    { RETRO_DEVICE_ID_JOYPAD_X, 0x80, 0x50, 0xb0 },
    { RETRO_DEVICE_ID_JOYPAD_Y, 0x30, 0x90, 0x50 },
    { RETRO_DEVICE_ID_JOYPAD_L, 0x30, 0x70, 0xc0 },
    { RETRO_DEVICE_ID_JOYPAD_R, 0xc0, 0x70, 0x20 },
};
#define TB_N ((int)(sizeof(g_tb) / sizeof(g_tb[0])))
static int tb_y(int i) { return TB_Y0 + i * (TB_H + TB_GAP); }
static unsigned touch_buttons(void)      /* joypad bits from a touch in the right margin */
{
    int i;
    if (!g_touched || g_tx < TB_X0 || g_tx >= TB_X0 + TB_W) return 0;
    for (i = 0; i < TB_N; i++) { int y = tb_y(i); if (g_ty >= y && g_ty < y + TB_H) return 1u << g_tb[i].id; }
    return 0;
}

static unsigned touch_dpad(void)
{
    int dx, dy; unsigned m = 0;
    if (!g_touched) return 0;
    if (g_tx >= 400) return 0;               /* left area is the d-pad; right margin = action buttons */
    dx = g_tx - DPAD_CX; dy = g_ty - DPAD_CY;
    if (dy < -DPAD_TH) m |= DP_UP;
    if (dy >  DPAD_TH) m |= DP_DOWN;
    if (dx < -DPAD_TH) m |= DP_LEFT;
    if (dx >  DPAD_TH) m |= DP_RIGHT;
    return m;
}

static int g_want_quit;
static void leave(void);

/* called by the core each frame (RETRO_ENVIRONMENT input_poll) */
static void input_poll_cb(void)
{
    struct input_event ev;
    static long long chord_t0;
    while (g_k >= 0 && read(g_k, &ev, sizeof ev) == (int)sizeof ev) {
        if (ev.type == EV_KEY && ev.code >= 1 && ev.code <= 6 && ev.value < 2) g_down[ev.code] = (unsigned char)ev.value;
    }
    {
        static int slot, saw_pos, explicit_mode, was_down;
        while (g_t >= 0 && read(g_t, &ev, sizeof ev) == (int)sizeof ev) {
            if (ev.type == EV_ABS) {
                if (ev.code == ABS_MT_SLOT) slot = ev.value;
                else if (slot != 0) continue;
                else if (ev.code == ABS_MT_POSITION_X || ev.code == ABS_X) { g_rawx = ev.value; saw_pos = 1; }
                else if (ev.code == ABS_MT_POSITION_Y || ev.code == ABS_Y) { g_rawy = ev.value; saw_pos = 1; }
                else if (ev.code == ABS_MT_TRACKING_ID) { g_touched = ev.value >= 0; explicit_mode = 1; }
            } else if (ev.type == EV_KEY && ev.code == BTN_TOUCH) { g_touched = ev.value != 0; explicit_mode = 1; }
            else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
                if (!explicit_mode) g_touched = saw_pos ? 1 : !was_down;
                if (g_touched) t2s(&g_tx, &g_ty);
                was_down = g_touched; saw_pos = 0;
            }
        }
    }
    g_dpad = touch_dpad();
    /* build the joypad bitmask. Keypad (holdable while the touch d-pad moves):
     *   1 RADIO = Select   2 MEDIA = Start   3 PHONE = B   4 APP = A   6 TUNE = Y
     *   5 SETUP reserved for the exit chord. Right-margin touch buttons add X / L / R (and a
     *   second Y), for SNES/GBA which have more buttons than the keypad can hold. */
    g_pad = 0;
    if (g_dpad & DP_UP)    g_pad |= 1u << RETRO_DEVICE_ID_JOYPAD_UP;
    if (g_dpad & DP_DOWN)  g_pad |= 1u << RETRO_DEVICE_ID_JOYPAD_DOWN;
    if (g_dpad & DP_LEFT)  g_pad |= 1u << RETRO_DEVICE_ID_JOYPAD_LEFT;
    if (g_dpad & DP_RIGHT) g_pad |= 1u << RETRO_DEVICE_ID_JOYPAD_RIGHT;
    if (g_down[1]) g_pad |= 1u << RETRO_DEVICE_ID_JOYPAD_SELECT;
    if (g_down[2]) g_pad |= 1u << RETRO_DEVICE_ID_JOYPAD_START;
    if (g_down[3]) g_pad |= 1u << RETRO_DEVICE_ID_JOYPAD_B;
    if (g_down[4]) g_pad |= 1u << RETRO_DEVICE_ID_JOYPAD_A;
    if (g_down[6]) g_pad |= 1u << RETRO_DEVICE_ID_JOYPAD_Y;
    g_pad |= touch_buttons();
    /* exit: PHONE(3)+SETUP(5) held ~0.7s */
    if (g_down[3] && g_down[5]) { long long t = now_ms(); if (!chord_t0) chord_t0 = t; else if (t - chord_t0 >= 700) g_want_quit = 1; }
    else chord_t0 = 0;
}

static int16_t input_state_cb(unsigned port, unsigned device, unsigned index, unsigned id)
{
    (void)index;
    if (port != 0 || device != RETRO_DEVICE_JOYPAD || id > 15) return 0;
    return (g_pad >> id) & 1;
}

static void draw_dpad(void)
{
    const int s = DPAD_AS, g = DPAD_GAP, hub = DPAD_AS / 2 - 2;
    box(DPAD_CX - hub, DPAD_CY - hub, hub*2, hub*2, 0x20,0x28,0x28);
    box(DPAD_CX - g - s, DPAD_CY - s/2, s, s, (g_dpad&DP_LEFT)?0xff:0x38, (g_dpad&DP_LEFT)?0xc0:0x40, (g_dpad&DP_LEFT)?0x20:0x40);
    box(DPAD_CX + g,     DPAD_CY - s/2, s, s, (g_dpad&DP_RIGHT)?0xff:0x38, (g_dpad&DP_RIGHT)?0xc0:0x40, (g_dpad&DP_RIGHT)?0x20:0x40);
    box(DPAD_CX - s/2, DPAD_CY - g - s, s, s, (g_dpad&DP_UP)?0xff:0x38, (g_dpad&DP_UP)?0xc0:0x40, (g_dpad&DP_UP)?0x20:0x40);
    box(DPAD_CX - s/2, DPAD_CY + g,     s, s, (g_dpad&DP_DOWN)?0xff:0x38, (g_dpad&DP_DOWN)?0xc0:0x40, (g_dpad&DP_DOWN)?0x20:0x40);
    {   /* right-margin touch buttons (X/Y/L/R), dim when up, full colour when pressed */
        int i;
        for (i = 0; i < TB_N; i++) {
            int on = (g_pad >> g_tb[i].id) & 1, y = tb_y(i);
            uint8_t r = g_tb[i].r, gg = g_tb[i].g, b = g_tb[i].b;
            if (!on) { r = (uint8_t)(r * 2 / 5); gg = (uint8_t)(gg * 2 / 5); b = (uint8_t)(b * 2 / 5); }
            box(TB_X0, y, TB_W, TB_H, r, gg, b);
        }
    }
}

/* ===================== audio (aplay pipe, as in DOOM) ===================== */
static int g_apipe = -1;
static pid_t g_aplay = -1;
static unsigned g_arate;             /* core sample rate */
static long long g_acap, g_awritten, g_astart;   /* buffer capacity + frames written + t0, for occupancy */
static retro_audio_buffer_status_callback_t g_abuf_cb;   /* core's auto-frameskip signal (snes9x2005) */
static void audio_open(unsigned rate)
{
    int pfd[2];
    char r[16];
    g_arate = rate ? rate : 44100;
    g_acap = 8192 / 4 + (long long)g_arate * 120 / 1000;   /* pipe (2048 frames) + aplay -B 120ms */
    if (pipe(pfd) != 0) return;
    fcntl(pfd[1], F_SETPIPE_SZ, 8192);
    g_aplay = fork();
    if (g_aplay == 0) {
        const char *dev = getenv("HB_RETRO_ADEV");
        if (!dev || !dev[0]) dev = "plughw:0,2";
        dup2(pfd[0], 0); close(pfd[0]); close(pfd[1]);
        snprintf(r, sizeof r, "%u", rate ? rate : 44100);
        execlp("aplay", "aplay", "-q", "-t", "raw", "-f", "S16_LE", "-c", "2", "-r", r,
               "-B", "120000", "-F", "30000", "-D", dev, (char *)NULL);
        _exit(127);
    }
    close(pfd[0]);
    if (g_aplay > 0) { g_apipe = pfd[1]; signal(SIGPIPE, SIG_IGN); }
    else { close(pfd[1]); }
}
static size_t audio_batch_cb(const int16_t *data, size_t frames)
{
    const char *p = (const char *)data; size_t left = frames * 4;   /* S16 stereo */
    while (g_apipe >= 0 && left) {
        ssize_t n = write(g_apipe, p, left);
        if (n <= 0) break;
        p += n; left -= (size_t)n;
    }
    if (!g_astart) g_astart = now_ms();
    g_awritten += (long long)frames;
    return frames;
}
static void audio_sample_cb(int16_t l, int16_t r) { int16_t s[2] = { l, r }; audio_batch_cb(s, 1); }

/* audio buffer occupancy 0..100: frames written minus frames real time has consumed, over the
 * pipe+aplay capacity. Drops when the core falls behind -> the signal cores use to auto-skip. */
static unsigned audio_occupancy(void)
{
    long long consumed, buf;
    if (!g_astart || g_arate == 0 || g_acap <= 0) return 100;
    consumed = (now_ms() - g_astart) * (long long)g_arate / 1000;
    buf = g_awritten - consumed;
    if (buf < 0) buf = 0;
    buf = buf * 100 / g_acap;
    return buf > 100 ? 100 : (unsigned)buf;
}

/* ===================== video ===================== */
static int g_pixfmt = RETRO_PIXEL_FORMAT_0RGB1555;
static int g_ox, g_oy, g_scale = 1, g_dw, g_dh;

static void video_geom(unsigned w, unsigned h)
{
    int sx = 800 / (int)w, sy = 480 / (int)h, s = sx < sy ? sx : sy;
    if (s < 1) s = 1;
    g_scale = s; g_dw = (int)w * s; g_dh = (int)h * s;
    g_ox = (800 - g_dw) / 2; g_oy = (480 - g_dh) / 2;
}

static void video_refresh_cb(const void *data, unsigned w, unsigned h, size_t pitch)
{
    unsigned y, x; int sy_, sx_;
    if (!data || !g_map) return;
    if ((int)w * g_scale != g_dw || (int)h * g_scale != g_dh) video_geom(w, h);
    for (y = 0; y < h; y++) {
        const uint8_t *srow = (const uint8_t *)data + (size_t)y * pitch;
        for (sy_ = 0; sy_ < g_scale; sy_++) {
            int py = g_oy + (int)y * g_scale + sy_;
            uint8_t *drow;
            if (py < 0 || py >= (int)V.yres) continue;
            drow = g_map + (size_t)py * F.line_length + (size_t)g_ox * g_bpp;
            for (x = 0; x < w; x++) {
                uint32_t r, gg, b, pc;
                if (g_pixfmt == RETRO_PIXEL_FORMAT_XRGB8888) {
                    uint32_t v = ((const uint32_t *)srow)[x]; r = (v>>16)&0xff; gg = (v>>8)&0xff; b = v&0xff;
                } else if (g_pixfmt == RETRO_PIXEL_FORMAT_RGB565) {
                    uint16_t v = ((const uint16_t *)srow)[x]; r = ((v>>11)&0x1f)<<3; gg = ((v>>5)&0x3f)<<2; b = (v&0x1f)<<3;
                } else { /* 0RGB1555 */
                    uint16_t v = ((const uint16_t *)srow)[x]; r = ((v>>10)&0x1f)<<3; gg = ((v>>5)&0x1f)<<3; b = (v&0x1f)<<3;
                }
                pc = pack(r, gg, b);
                for (sx_ = 0; sx_ < g_scale; sx_++) {
                    int px = (int)x * g_scale + sx_;
                    if (g_bpp == 4) ((uint32_t *)drow)[px] = pc; else ((uint16_t *)drow)[px] = (uint16_t)pc;
                }
            }
        }
    }
    draw_dpad();
    fb_on();
}

/* ===================== environment ===================== */
static void log_cb(enum retro_log_level level, const char *fmt, ...) { (void)level; (void)fmt; }
static bool environ_cb(unsigned cmd, void *data)
{
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_CAN_DUPE: if (data) *(bool *)data = true; return 1;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        if (data) { g_pixfmt = *(const enum retro_pixel_format *)data; return 1; }
        return 0;
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        if (data) { const char *d = getenv("HB_APPDIR"); *(const char **)data = d && d[0] ? d : "."; return 1; }
        return 0;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        if (data) { ((struct retro_log_callback *)data)->log = log_cb; return 1; }
        return 0;
    case RETRO_ENVIRONMENT_GET_VARIABLE:
        /* back core options with env vars (set per game in app.ini env=): a core option
         * "<key>" is overridden by the env var "HB_RV_<key>", e.g. HB_RV_vbanext_frameskip=2
         * or HB_RV_snes9x_2005_frameskip=auto. Unset -> NULL -> the core uses its default. */
        if (data) {
            struct retro_variable *v = data;
            static char nm[128];
            snprintf(nm, sizeof nm, "HB_RV_%s", v->key ? v->key : "");
            v->value = getenv(nm);
        }
        return 1;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        if (data) { static int first = 1; *(bool *)data = first; first = 0; }   /* read once at start */
        return 1;
    case RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK:
        g_abuf_cb = data ? ((const struct retro_audio_buffer_status_callback *)data)->callback : NULL;
        return 1;
    case RETRO_ENVIRONMENT_SET_VARIABLES:
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS:
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
    case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_GEOMETRY:
    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
        return 1;                                   /* accepted, nothing to store for v1 */
    default:
        return 0;
    }
}

/* ===================== ROM + save ===================== */
static char g_srm[1024];
static void *g_rom_data;

static void save_ram(void)
{
    void *d = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    size_t n = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
    int fd;
    if (!d || !n || !g_srm[0]) return;
    fd = open(g_srm, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    { const char *p = d; size_t left = n; ssize_t w; while (left && (w = write(fd, p, left)) > 0) { p += w; left -= (size_t)w; } }
    fsync(fd); close(fd);
}
static void load_ram(void)
{
    void *d = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    size_t n = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
    int fd;
    if (!d || !n || !g_srm[0]) return;
    fd = open(g_srm, O_RDONLY);
    if (fd < 0) return;
    { char *p = d; size_t left = n; ssize_t r; while (left && (r = read(fd, p, left)) > 0) { p += r; left -= (size_t)r; } }
    close(fd);
}

static void leave(void)
{
    save_ram();
    if (g_k >= 0) ioctl(g_k, EVIOCGRAB, 0);
    if (g_t >= 0) ioctl(g_t, EVIOCGRAB, 0);
    exit(0);
}

int main(int argc, char **argv)
{
    struct retro_system_av_info av;
    struct retro_game_info info;
    FILE *fp;
    long sz;
    long long period_ms, next;
    size_t dot;

    if (argc < 2) { fprintf(stderr, "usage: %s <rom>\n", argv[0]); return 2; }
    fp = fopen(argv[1], "rb");
    if (!fp) { fprintf(stderr, "cannot open rom %s\n", argv[1]); return 1; }
    fseek(fp, 0, SEEK_END); sz = ftell(fp); fseek(fp, 0, SEEK_SET);
    if (sz <= 0) { fclose(fp); fprintf(stderr, "empty rom\n"); return 1; }
    g_rom_data = malloc((size_t)sz);
    if (!g_rom_data || fread(g_rom_data, 1, (size_t)sz, fp) != (size_t)sz) { fclose(fp); fprintf(stderr, "read error\n"); return 1; }
    fclose(fp);
    /* <rom>.srm beside the rom for battery saves */
    snprintf(g_srm, sizeof g_srm, "%s", argv[1]);
    dot = strlen(g_srm);
    { char *slash = strrchr(g_srm, '/'); char *d = strrchr(g_srm, '.'); if (d && (!slash || d > slash)) dot = (size_t)(d - g_srm); }
    snprintf(g_srm + dot, sizeof(g_srm) - dot, ".srm");

    retro_set_environment(environ_cb);
    retro_set_video_refresh(video_refresh_cb);
    retro_set_audio_sample(audio_sample_cb);
    retro_set_audio_sample_batch(audio_batch_cb);
    retro_set_input_poll(input_poll_cb);
    retro_set_input_state(input_state_cb);
    retro_init();

    memset(&info, 0, sizeof info);
    info.path = argv[1]; info.data = g_rom_data; info.size = (size_t)sz;
    if (!retro_load_game(&info)) { fprintf(stderr, "core rejected the rom\n"); return 1; }
    load_ram();

    memset(&av, 0, sizeof av);
    retro_get_system_av_info(&av);
    if (fb_open()) { fprintf(stderr, "no overlay framebuffer\n"); return 1; }
    atexit(fb_close);
    input_open();
    video_geom(av.geometry.base_width ? av.geometry.base_width : 256, av.geometry.base_height ? av.geometry.base_height : 240);
    audio_open((unsigned)(av.timing.sample_rate > 0 ? av.timing.sample_rate : 44100));

    period_ms = av.timing.fps > 0 ? (long long)(1000.0 / av.timing.fps) : 16;
    next = now_ms();
    for (;;) {
        if (g_abuf_cb) { unsigned occ = audio_occupancy(); g_abuf_cb(true, occ, occ < 25); }
        retro_run();
        if (g_want_quit) leave();
        next += period_ms;                           /* frame cap backup (audio paces primarily) */
        { long long d = next - now_ms(); if (d > 0 && d < 100) usleep((useconds_t)d * 1000); else if (d <= -100) next = now_ms(); }
    }
    return 0;
}
