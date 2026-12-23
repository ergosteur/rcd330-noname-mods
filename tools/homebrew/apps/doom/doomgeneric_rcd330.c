/* doomgeneric platform layer for the RCD330 head unit.
 *
 * Framebuffer: the fb1 OVERLAY plane (DISP3 FG), set to 800x480 32bpp and made the opaque
 * top plane (MXCFB global alpha), exactly like the homebrew launcher's hb_ui overlay. This
 * keeps DOOM above hmi's fb0 output, so the volume popup / hmi coming forward no longer
 * covers the game. DOOM renders 640x400 (doomgeneric default), blitted centred with a black
 * border, no scaling (80px side margins, 40px top/bottom - where the touch buttons live).
 * Crash/exit handlers always blank fb1 and hand fb0 back to hmi, so a crash can never leave
 * the overlay stuck opaque over the screen.
 *
 * Input: the 6-key matrix keypad (/dev/event0) and the touchscreen (/dev/event1), both
 * grabbed exclusively (EVIOCGRAB) like hb_inputtest, so hmi gets nothing while DOOM runs.
 * The tuning-knob rotation is unavailable (hmi holds /dev/tuner_knob), so there is no
 * analog turn. Control scheme: left hand on a touch D-pad, right hand on the keypad; touch
 * action buttons in the right margin as a backup (the panel is single-touch, so they can't
 * be held together with the D-pad - they are mainly for menus).
 *
 *   touch, lower-left   = 8-way D-pad -> arrows (forward/back/turn; diagonals allowed)
 *   touch, right margin = Enter / Escape / Use / Fire buttons (backup, menu-friendly)
 *   keypad code 1 RADIO -> Enter (confirm)   4 APP   -> Use / open
 *               2 MEDIA -> Strafe right      5 SETUP -> Escape (menu)
 *               3 PHONE -> Fire              6 TUNE  -> Enter (confirm)
 *   USB keyboard or controller: usb_input.c; the touch controls are hidden while one is
 *   connected
 *   exit: hold PHONE+SETUP together (~0.7s) - the universal "home" chord. DOOM grabs the
 *   keypad, so this is handled here; the launcher enforces the same chord for apps that do
 *   not grab input. Exits cleanly back to the launcher (fb1 released, input ungrabbed).
 *
 * Built by tools/homebrew/apps/doom/build.sh against ozkl/doomgeneric; DOOM1.WAD ships beside the app on
 * the drive (not in git; shareware/owned WAD supplied by the user) and is found via cwd.
 */
#define _GNU_SOURCE
#include "doomkeys.h"
#include "doomgeneric.h"

#include <fcntl.h>
#include <signal.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "usb_input.h"

/* ----- framebuffer: the fb1 overlay plane (DISP3 FG), opaque top ----- */
/* i.MX MXCFB overlay ioctls, as used by hmi and the launcher (tools/homebrew/hb_ui.h). */
struct hb_gbl_alpha { int enable; int alpha; };
struct hb_loc_alpha { int enable; int alpha_in_pixel; unsigned long alpha_phy_addr0, alpha_phy_addr1; };
struct hb_fb_pos { uint16_t x, y; };
#define HB_MXCFB_SET_GBL_ALPHA   _IOW('F', 0x21, struct hb_gbl_alpha)
#define HB_MXCFB_SET_OVERLAY_POS _IOWR('F', 0x24, struct hb_fb_pos)
#define HB_MXCFB_SET_LOC_ALPHA   _IOWR('F', 0x26, struct hb_loc_alpha)
#define HB_MXCFB_GET_FB_BLANK    _IOR('F', 0x2A, uint32_t)

static int   g_fb = -1;                /* fb1 (overlay plane we draw to) */
static int   g_fb0 = -1;               /* fb0, only to hand local-alpha back to hmi on exit */
static uint8_t *g_map = NULL;
static size_t g_maplen = 0;
static struct fb_var_screeninfo V, V_saved;
static struct fb_fix_screeninfo F;
static int g_bpp = 4;                  /* overlay bytes/pixel */
static int g_on = 0;                   /* overlay currently the opaque top plane */
static int g_ox, g_oy;                 /* top-left of the 640x400 image within the panel */

/* XRGB (0x00RRGGBB) -> the overlay's pixel format, via its red/green/blue fields (works for
 * both 888 and 565). Global alpha governs opacity, so no per-pixel alpha term is needed. */
static inline uint32_t pack(uint32_t s)
{
    uint32_t r = (s >> 16) & 0xff, g = (s >> 8) & 0xff, b = s & 0xff;
    return ((r >> (8 - V.red.length))   << V.red.offset)
         | ((g >> (8 - V.green.length)) << V.green.offset)
         | ((b >> (8 - V.blue.length))  << V.blue.offset);
}

/* ioctl-only, so it is safe to call from a signal handler: blank fb1, restore hmi's fb0. */
static void overlay_off(void)
{
    struct hb_loc_alpha la = { 1, 1, 0, 0 };
    if (g_fb < 0 || !g_on) return;
    ioctl(g_fb, FBIOBLANK, FB_BLANK_POWERDOWN);
    if (g_fb0 >= 0) ioctl(g_fb0, HB_MXCFB_SET_LOC_ALPHA, &la);
    g_on = 0;
}

static void on_fatal(int sig) { overlay_off(); signal(sig, SIG_DFL); raise(sig); }

static int fb_open(void)
{
    struct hb_fb_pos pos = { 0, 0 };
    uint32_t blank = 0;
    static const int sigs[] = { SIGTERM, SIGINT, SIGHUP, SIGSEGV, SIGBUS, SIGABRT, SIGFPE, SIGILL };
    unsigned i;

    g_fb0 = open("/dev/fb0", O_RDWR | O_CLOEXEC);          /* for the loc-alpha restore only */
    g_fb = open("/dev/fb1", O_RDWR | O_CLOEXEC);
    if (g_fb < 0) return -1;
    if (ioctl(g_fb, FBIOGET_VSCREENINFO, &V_saved)) return -1;
    if (ioctl(g_fb, HB_MXCFB_GET_FB_BLANK, &blank) == 0 && blank == FB_BLANK_UNBLANK)
        return -1;                                         /* fb1 already in use, leave it */
    V = V_saved;
    V.xres = V.xres_virtual = 800; V.yres = V.yres_virtual = 480;
    V.xoffset = V.yoffset = 0;
    V.bits_per_pixel = 32;
    V.nonstd = 0;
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
    g_ox = ((int)V.xres - DOOMGENERIC_RESX) / 2; if (g_ox < 0) g_ox = 0;
    g_oy = ((int)V.yres - DOOMGENERIC_RESY) / 2; if (g_oy < 0) g_oy = 0;
    memset(g_map, 0, (size_t)F.line_length * V.yres);      /* black border once */
    return 0;
}

static void fb_close(void)
{
    overlay_off();
    if (g_map) { memset(g_map, 0, (size_t)F.line_length * V.yres); munmap(g_map, g_maplen); g_map = NULL; }
    if (g_fb >= 0) { ioctl(g_fb, FBIOPUT_VSCREENINFO, &V_saved); close(g_fb); g_fb = -1; }
    if (g_fb0 >= 0) { close(g_fb0); g_fb0 = -1; }
}

static void fb_blit(void)
{
    int y, x, w = DOOMGENERIC_RESX, h = DOOMGENERIC_RESY;
    if (!g_map) return;
    if (g_ox + w > (int)V.xres) w = (int)V.xres - g_ox;
    if (g_oy + h > (int)V.yres) h = (int)V.yres - g_oy;
    for (y = 0; y < h; y++) {
        uint8_t *drow = g_map + (size_t)(g_oy + y) * F.line_length + (size_t)g_ox * g_bpp;
        const uint32_t *src = DG_ScreenBuffer + (size_t)y * DOOMGENERIC_RESX;
        if (g_bpp == 4) { uint32_t *d = (uint32_t *)drow; for (x = 0; x < w; x++) d[x] = pack(src[x]); }
        else            { uint16_t *d = (uint16_t *)drow; for (x = 0; x < w; x++) d[x] = (uint16_t)pack(src[x]); }
    }
    if (!g_on) {                        /* switch the plane on once the first frame is in it */
        struct hb_gbl_alpha ga = { 1, 255 };
        ioctl(g_fb, HB_MXCFB_SET_GBL_ALPHA, &ga);
        ioctl(g_fb, FBIOBLANK, FB_BLANK_UNBLANK);
        g_on = 1;
    }
}

/* ----- key queue (doomgeneric contract) ----- */
#define KEYQUEUE_SIZE 128
static unsigned short s_q[KEYQUEUE_SIZE];
static unsigned int s_wr, s_rd;
void push_key(int pressed, unsigned char key)
{
    if (!key) return;
    s_q[s_wr] = (unsigned short)((pressed << 8) | key);
    s_wr = (s_wr + 1) % KEYQUEUE_SIZE;
}

/* ----- input ----- */
static int g_k = -1, g_t = -1;         /* keypad event0, touch event1 */
static int g_tx, g_ty;                 /* current touch position, SCREEN pixels */
static int g_touched;                  /* finger currently down */
static int g_rawx, g_rawy;             /* latest raw touch position (pre-calibration) */
static int g_abs_minx, g_abs_maxx, g_abs_miny, g_abs_maxy;   /* raw abs range (fallback) */
static long g_cal[7]; static int g_have_cal;                 /* /etc/pointercal affine */

/* keypad code (1..6) -> action. Index 0 unused. Edit here to re-map the buttons. */
static const unsigned char g_btn[7] = {
    0,
    ACT_ENTER,       /* 1 RADIO  -> confirm (2nd Enter; TUNE's press is unreliable) */
    ACT_STRAFE_R,    /* 2 MEDIA  -> strafe right */
    ACT_FIRE,        /* 3 PHONE  -> fire   (+SETUP = exit) */
    ACT_USE,         /* 4 APP    -> use / open */
    ACT_MENU,        /* 5 SETUP  -> menu   (+PHONE = exit) */
    ACT_ENTER,       /* 6 TUNE   -> confirm */
};

/* Touch D-pad: the left half of the screen is an 8-way pad centred in the lower-left and
 * drawn on screen (draw_dpad); the right half is a fire button. Coordinates are SCREEN
 * pixels (0..xres / 0..yres), mapped from the raw panel by /etc/pointercal. */
#define DP_UP    0x01
#define DP_DOWN  0x02
#define DP_LEFT  0x04
#define DP_RIGHT 0x08
#define DP_FIRE  0x10
#define DP_USE   0x20
#define DP_ENTER 0x40
#define DP_ESC   0x80
#define DP_LAST  DP_ESC
#define DPAD_CX  100       /* pad centre, screen pixels (lower-left, over the game) */
#define DPAD_CY  352
#define DPAD_AS  46        /* arrow size (square side), px */
#define DPAD_GAP 8         /* gap from hub to each arrow, px */
#define DPAD_TH  24        /* dead-zone / axis threshold, px from centre */

/* Touch action buttons in the RIGHT margin (x >= BTN_X0; the game image ends at x=720, so
 * these sit off the picture). Order top-to-bottom: Enter, Escape, Use, Fire. */
#define BTN_X0   724
#define BTN_W    72
#define BTN_H    104
#define BTN_GAP  8
#define BTN_Y0   24
static const struct { int bit; int idx; } g_btns[] = {
    { DP_ENTER, 0 }, { DP_ESC, 1 }, { DP_USE, 2 }, { DP_FIRE, 3 },
};
static int btn_y(int idx) { return BTN_Y0 + idx * (BTN_H + BTN_GAP); }
static int in_btn(int bit)          /* is the current touch inside button `bit`? */
{
    unsigned i;
    if (g_tx < BTN_X0 || g_tx >= BTN_X0 + BTN_W) return 0;
    for (i = 0; i < sizeof(g_btns) / sizeof(g_btns[0]); i++)
        if (g_btns[i].bit == bit) { int y = btn_y(g_btns[i].idx); return g_ty >= y && g_ty < y + BTN_H; }
    return 0;
}

static int g_held;         /* DP_* bits currently pressed from touch */

static int touch_mask(void)
{
    int m = 0, dx, dy;
    unsigned i;
    if (!g_touched) return 0;
    if (g_tx >= BTN_X0) {                          /* right margin: action buttons */
        for (i = 0; i < sizeof(g_btns) / sizeof(g_btns[0]); i++)
            if (in_btn(g_btns[i].bit)) return g_btns[i].bit;
        return 0;
    }
    dx = g_tx - DPAD_CX; dy = g_ty - DPAD_CY;      /* otherwise: 8-way pad */
    if (dy < -DPAD_TH) m |= DP_UP;
    if (dy >  DPAD_TH) m |= DP_DOWN;
    if (dx < -DPAD_TH) m |= DP_LEFT;
    if (dx >  DPAD_TH) m |= DP_RIGHT;
    return m;
}

static int dp_act(int bit)
{
    switch (bit) {
        case DP_UP:    return ACT_UP;
        case DP_DOWN:  return ACT_DOWN;
        case DP_LEFT:  return ACT_LEFT;
        case DP_RIGHT: return ACT_RIGHT;
        case DP_FIRE:  return ACT_FIRE;
        case DP_USE:   return ACT_USE;
        case DP_ENTER: return ACT_ENTER;
        default:       return ACT_MENU;       /* DP_ESC */
    }
}

static int g_usb;          /* USB keyboards and controllers connected: touch controls are off */

static void dpad_update(void)      /* diff desired vs held, emit press/release */
{
    int want = g_usb ? 0 : touch_mask(), b;
    for (b = 1; b <= DP_LAST; b <<= 1) {
        if ((want & b) && !(g_held & b)) usb_action(dp_act(b), 1);
        else if (!(want & b) && (g_held & b)) usb_action(dp_act(b), 0);
    }
    g_held = want;
}

static void read_pointercal(void)
{
    FILE *f = fopen("/etc/pointercal", "r");
    if (!f) return;
    if (fscanf(f, "%ld %ld %ld %ld %ld %ld %ld",
               &g_cal[0], &g_cal[1], &g_cal[2], &g_cal[3], &g_cal[4], &g_cal[5], &g_cal[6]) == 7
        && g_cal[6] != 0) g_have_cal = 1;
    fclose(f);
}

static void input_open(void)
{
    struct input_absinfo ai;
    g_k = open("/dev/event0", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (g_k < 0) g_k = open("/dev/input/event0", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    g_t = open("/dev/event1", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (g_t < 0) g_t = open("/dev/input/event1", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (g_k >= 0) ioctl(g_k, EVIOCGRAB, 1);
    if (g_t >= 0) ioctl(g_t, EVIOCGRAB, 1);
    if (g_k >= 0) {                /* drop key events left from before the game started */
        struct input_event ev;
        usleep(50000);
        while (read(g_k, &ev, sizeof ev) == (int)sizeof ev) { }
    }
    read_pointercal();
    /* raw abs range, fallback when /etc/pointercal is absent; prefer the multi-touch axes */
    g_abs_minx = g_abs_miny = 0; g_abs_maxx = g_abs_maxy = 1023;
    if (g_t >= 0 && ioctl(g_t, EVIOCGABS(ABS_MT_POSITION_X), &ai) == 0 && ai.maximum > ai.minimum) { g_abs_minx = ai.minimum; g_abs_maxx = ai.maximum; }
    else if (g_t >= 0 && ioctl(g_t, EVIOCGABS(ABS_X), &ai) == 0) { g_abs_minx = ai.minimum; g_abs_maxx = ai.maximum; }
    if (g_t >= 0 && ioctl(g_t, EVIOCGABS(ABS_MT_POSITION_Y), &ai) == 0 && ai.maximum > ai.minimum) { g_abs_miny = ai.minimum; g_abs_maxy = ai.maximum; }
    else if (g_t >= 0 && ioctl(g_t, EVIOCGABS(ABS_Y), &ai) == 0) { g_abs_miny = ai.minimum; g_abs_maxy = ai.maximum; }
}

static void t2s(int *sx, int *sy)       /* raw g_rawx/g_rawy -> screen pixels */
{
    if (g_have_cal) {
        long long X = g_rawx, Y = g_rawy;
        *sx = (int)((g_cal[0] * X + g_cal[1] * Y + g_cal[2]) / g_cal[6]);
        *sy = (int)((g_cal[3] * X + g_cal[4] * Y + g_cal[5]) / g_cal[6]);
    } else {
        int dx = g_abs_maxx - g_abs_minx, dy = g_abs_maxy - g_abs_miny;
        *sx = dx > 0 ? (g_rawx - g_abs_minx) * ((int)V.xres - 1) / dx : g_rawx;
        *sy = dy > 0 ? (g_rawy - g_abs_miny) * ((int)V.yres - 1) / dy : g_rawy;
    }
    if (*sx < 0) *sx = 0; else if (*sx >= (int)V.xres) *sx = (int)V.xres - 1;
    if (*sy < 0) *sy = 0; else if (*sy >= (int)V.yres) *sy = (int)V.yres - 1;
}

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void leave(void)            /* ungrab input and exit; atexit(fb_close) releases fb1 */
{
    if (g_k >= 0) ioctl(g_k, EVIOCGRAB, 0);
    if (g_t >= 0) ioctl(g_t, EVIOCGRAB, 0);
    usb_close();
    exit(0);
}

static void dp_box(int x, int y, int w, int h, uint32_t c);

static void input_poll(void)
{
    struct input_event ev;
    static unsigned char down[7];      /* current keypad button states (1..6) */
    static long long chord_t0;         /* when PHONE+SETUP first went down together */
    /* keypad */
    while (g_k >= 0 && read(g_k, &ev, sizeof ev) == (int)sizeof ev) {
        if (ev.type == EV_KEY && ev.code >= 1 && ev.code <= 6) {
            if (ev.value == 1) { down[ev.code] = 1; usb_action(g_btn[ev.code], 1); }
            else if (ev.value == 0) { down[ev.code] = 0; usb_action(g_btn[ev.code], 0); }
            /* value 2 (autorepeat) ignored: DOOM holds the key down itself */
        }
    }
    /* touch: the atmel_mxt_ts panel uses multi-touch protocol A (ABS_MT_POSITION_X/Y then
     * SYN_REPORT; an empty frame = release), slot 0 only, no BTN_TOUCH. A frame with a
     * position means "down"; an empty frame toggles. /etc/pointercal maps raw -> screen. */
    {
        static int slot, saw_pos, explicit_mode, was_down;
        while (g_t >= 0 && read(g_t, &ev, sizeof ev) == (int)sizeof ev) {
            if (ev.type == EV_ABS) {
                if (ev.code == ABS_MT_SLOT) slot = ev.value;
                else if (slot != 0) continue;
                else if (ev.code == ABS_MT_POSITION_X || ev.code == ABS_X) { g_rawx = ev.value; saw_pos = 1; }
                else if (ev.code == ABS_MT_POSITION_Y || ev.code == ABS_Y) { g_rawy = ev.value; saw_pos = 1; }
                else if (ev.code == ABS_MT_TRACKING_ID) { g_touched = ev.value >= 0; explicit_mode = 1; }
            } else if (ev.type == EV_KEY && ev.code == BTN_TOUCH) {
                g_touched = ev.value != 0; explicit_mode = 1;
            } else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
                if (!explicit_mode) g_touched = saw_pos ? 1 : !was_down;
                if (g_touched) t2s(&g_tx, &g_ty);
                was_down = g_touched;
                saw_pos = 0;
            }
        }
    }
    {
        int n = usb_poll(now_ms());
        if (!n != !g_usb && n) {        /* the game does not draw over the margins: clear them */
            dp_box(0, 0, (int)V.xres / 2 - 320, (int)V.yres, 0);
            dp_box((int)V.xres / 2 + 320, 0, (int)V.xres / 2 - 320, (int)V.yres, 0);
        }
        g_usb = n;
    }
    dpad_update();
    /* universal "home" chord: hold PHONE(3)+SETUP(5) together ~0.7s to exit cleanly to the
     * launcher. DOOM grabs the keypad, so the launcher cannot see this while DOOM runs - it
     * is handled here (the launcher enforces the same chord for apps that do not grab). */
    if (down[3] && down[5]) {
        long long t = now_ms();
        if (!chord_t0) chord_t0 = t;
        else if (t - chord_t0 >= 700) leave();
    } else chord_t0 = 0;
}

/* ----- on-screen controls, drawn over the overlay each frame ----- */
static void dp_box(int x, int y, int w, int h, uint32_t c)   /* fill a rect in overlay format */
{
    int yy, xx;
    uint32_t pc;
    if (!g_map) return;
    pc = pack(c);
    for (yy = 0; yy < h; yy++) {
        int py = y + yy; uint8_t *row;
        if (py < 0 || py >= (int)V.yres) continue;
        row = g_map + (size_t)py * F.line_length;
        if (g_bpp == 4) { uint32_t *d = (uint32_t *)row; for (xx = 0; xx < w; xx++) { int px = x + xx; if (px >= 0 && px < (int)V.xres) d[px] = pc; } }
        else            { uint16_t *d = (uint16_t *)row; for (xx = 0; xx < w; xx++) { int px = x + xx; if (px >= 0 && px < (int)V.xres) d[px] = (uint16_t)pc; } }
    }
}

static void draw_dpad(void)
{
    const int s = DPAD_AS, g = DPAD_GAP, hub = DPAD_AS / 2 - 2;
    const uint32_t on = 0x00ffc020, off = 0x00384040, hubc = 0x00202828, wh = 0x00f0f0f0;
    unsigned i;
    /* 8-way D-pad (lower-left) */
    dp_box(DPAD_CX - hub, DPAD_CY - hub, hub * 2, hub * 2, hubc);
    dp_box(DPAD_CX - g - s, DPAD_CY - s / 2, s, s, (g_held & DP_LEFT)  ? on : off);
    dp_box(DPAD_CX + g,     DPAD_CY - s / 2, s, s, (g_held & DP_RIGHT) ? on : off);
    dp_box(DPAD_CX - s / 2, DPAD_CY - g - s, s, s, (g_held & DP_UP)    ? on : off);
    dp_box(DPAD_CX - s / 2, DPAD_CY + g,     s, s, (g_held & DP_DOWN)  ? on : off);
    /* right-margin action buttons, with a simple rect glyph each so they are tellable apart:
     * Enter = green bar, Escape = slate cross, Use = amber ring, Fire = red dot. */
    for (i = 0; i < sizeof(g_btns) / sizeof(g_btns[0]); i++) {
        int bit = g_btns[i].bit, x = BTN_X0, y = btn_y(g_btns[i].idx);
        uint32_t base, hot;
        switch (bit) {
            case DP_ENTER: base = 0x002faf4f; hot = 0x005fe07f; break;
            case DP_ESC:   base = 0x004a6078; hot = 0x007fa0c0; break;
            case DP_USE:   base = 0x00c8922f; hot = 0x00f0c050; break;
            default:       base = 0x00c03030; hot = 0x00f06060; break;   /* DP_FIRE */
        }
        dp_box(x, y, BTN_W, BTN_H, (g_held & bit) ? hot : base);
        switch (bit) {
            case DP_ENTER: dp_box(x + 14, y + BTN_H / 2 - 5, BTN_W - 28, 10, wh); break;
            case DP_ESC:   dp_box(x + BTN_W / 2 - 5, y + 22, 10, BTN_H - 44, wh);
                           dp_box(x + 18, y + BTN_H / 2 - 5, BTN_W - 36, 10, wh); break;
            case DP_USE:   dp_box(x + 18, y + 28, BTN_W - 36, BTN_H - 56, wh);
                           dp_box(x + 26, y + 36, BTN_W - 52, BTN_H - 72, base); break;
            default:       dp_box(x + BTN_W / 2 - 12, y + BTN_H / 2 - 12, 24, 24, wh); break;
        }
    }
}

/* ----- doomgeneric platform hooks ----- */
void DG_Init(void)
{
    if (fb_open()) { fprintf(stderr, "doom: no framebuffer\n"); exit(1); }
    atexit(fb_close);          /* release fb1 (blank + hand fb0 back to hmi) on any exit */
    input_open();
}

void DG_DrawFrame(void)
{
    usb_bind_keys();           /* every frame: the engine sets its own while starting */
    input_poll();
    fb_blit();
    if (!g_usb) draw_dpad();
}

void DG_SleepMs(uint32_t ms) { usleep(ms * 1000); }

uint32_t DG_GetTicksMs(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

int DG_GetKey(int *pressed, unsigned char *key)
{
    unsigned short d;
    if (s_rd == s_wr) return 0;
    d = s_q[s_rd];
    s_rd = (s_rd + 1) % KEYQUEUE_SIZE;
    *pressed = d >> 8;
    *key = d & 0xff;
    return 1;
}

void DG_SetWindowTitle(const char *title) { (void)title; }

int main(int argc, char **argv)
{
    doomgeneric_Create(argc, argv);
    for (;;) doomgeneric_Tick();
    return 0;
}
