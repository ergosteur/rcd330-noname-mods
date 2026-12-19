/* hb_inputtest: a homebrew app (run by the launcher's app loader) that shows what the
 * unit's input devices report. A diagnostic and the first app-loader test.
 *
 * It GRABS every input device exclusively (EVIOCGRAB), so hmi does not also act on the
 * events and input can be tested in isolation. The kernel releases every grab when these
 * fds close (on exit or a crash), so hmi always regains control afterwards. It draws to
 * the framebuffer and reads:
 *   - the touchscreen (/dev/event1, through hb_ui.h): a crosshair and trail at the touch
 *     point, with the raw and calibrated screen coordinates
 *   - the faceplate keypad (/dev/event0): boxes for event codes 1..6 that light while held,
 *     plus a line showing the last code and all codes currently down (the mapping to the
 *     RADIO/MEDIA/PHONE/APP/SETUP buttons is what this reveals; some units use higher codes)
 *   - the tuning dial (/dev/tuner_knob): the event count and the last record, since the
 *     device's format is not yet known (this app is partly how it gets learnt)
 *
 * A second screen (the "to Map mode" button, top) is a guided mapping view, like an
 * emulator gamepad mapper: a labelled diagram of the front panel; tap a control to arm it,
 * then operate the real one and the next event is recorded against that label (a
 * control->code table, not just raw events). Each knob is three separate controls -- Left,
 * Press, Right -- so a turn each way and a push are bound independently.
 *
 * Every event is also appended to a log on the drive it was launched from
 * (HB_APPDIR/inputtest-log.txt, set by the loader; the drive is mounted sync so the log
 * survives a power-off), so the button->code mapping and the dial's records are captured
 * without anyone having to watch the screen.
 *
 * Exit: tap the back button (top right), or hold any keypad button 1.5 s (so single
 * presses register for discovery). Because the keypad is grabbed, the launcher's
 * "hardware key stops the app" backstop is inactive here, which is why the on-screen back
 * button is the primary exit.
 *
 * Build: static, arm-linux soft-float (tools/homebrew/build.sh builds it next to the
 * launcher). Uses the built-in fallback font, so no stb_truetype is needed. Screen,
 * touch and drawing come from hb_ui.h.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "hb_ui.h"

static volatile sig_atomic_t g_quit;
static void on_quit(int sig) { (void)sig; g_quit = 1; }

/* Persistent log on the drive the app was launched from (HB_APPDIR, set by the loader),
 * so the results survive a power-off (unlike hb.log on tmpfs). The drive is mounted sync,
 * so each line is durable. Falls back to /dev/shm if there is no HB_APPDIR. */
static int g_log = -1;
static void applog_open(void) {
    const char *d = getenv("HB_APPDIR");
    char path[400];
    snprintf(path, sizeof(path), "%s/inputtest-log.txt", d && d[0] ? d : "/dev/shm");
    g_log = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (g_log < 0) logf_("inputtest: cannot open log %s: %s", path, strerror(errno));
    else logf_("inputtest: logging to %s", path);
}
static void applog(const char *fmt, ...) {
    char line[200];
    va_list ap;
    int n;
    struct timespec ts;
    if (g_log < 0) return;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    n = snprintf(line, sizeof(line), "[%ld.%03ld] ", (long)ts.tv_sec, ts.tv_nsec / 1000000);
    va_start(ap, fmt);
    n += vsnprintf(line + n, sizeof(line) - n - 1, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(line) - 2) n = sizeof(line) - 2;
    line[n++] = '\n';
    if (write(g_log, line, n) < 0) { /* drive full or gone */ }
}

#define TRAIL 64
static int tr_x[TRAIL], tr_y[TRAIL], tr_n, tr_head;

static void add_trail(int x, int y) {
    tr_x[tr_head] = x; tr_y[tr_head] = y;
    tr_head = (tr_head + 1) % TRAIL;
    if (tr_n < TRAIL) tr_n++;
}

/* ---- guided mapping screen ----
 * A labelled diagram of the front panel. Tap a control on the diagram to "arm" it, then
 * operate the real control; the next event is recorded against that label, turning the
 * log into a control->code table. Each knob is three controls: Left, Press, Right. */
enum { MODE_LIVE, MODE_MAP };
/* Each control is its own target (like an emulator gamepad mapper): the five buttons, and
 * each knob split into Left / Press / Right. tag is the compact label for the small knob
 * boxes (NULL = a button, drawn with its full label and result). res holds the one event
 * captured for it. */
struct maptgt { const char *label; const char *tag; int x, y, w, h; char res[28]; };
static struct maptgt g_tgt[] = {
    { "RADIO", NULL,  45, 100, 150, 48, "?" },
    { "MEDIA", NULL,  45, 152, 150, 48, "?" },
    { "PHONE", NULL, 605, 100, 150, 48, "?" },
    { "APP",   NULL, 605, 152, 150, 48, "?" },
    { "SETUP", NULL, 605, 204, 150, 48, "?" },
    { "VOL Left",   "L",  44, 300, 80, 48, "?" },
    { "VOL Press",  "P", 126, 300, 80, 48, "?" },
    { "VOL Right",  "R", 208, 300, 80, 48, "?" },
    { "TUNE Left",  "L", 516, 300, 80, 48, "?" },
    { "TUNE Press", "P", 598, 300, 80, 48, "?" },
    { "TUNE Right", "R", 680, 300, 80, 48, "?" },
};
#define NTGT (int)(sizeof(g_tgt) / sizeof(g_tgt[0]))
#define TOGGLE_X 560
#define TOGGLE_W 150
static int g_mode = MODE_LIVE, g_armed = -1;
static char g_lastmap[72] = "(none yet)";

/* record the next event against the armed target, then disarm (each control is bound
 * once, as in a gamepad mapper). src is "key" or "dial". */
static void map_capture(const char *src, const char *detail) {
    struct maptgt *t;
    if (g_armed < 0) return;
    t = &g_tgt[g_armed];
    snprintf(t->res, sizeof(t->res), "%s %s", src, detail);
    snprintf(g_lastmap, sizeof(g_lastmap), "%s = %s %s", t->label, src, detail);
    applog("MAP %s = %s %s", t->label, src, detail);
    logf_("inputtest: map %s = %s %s", t->label, src, detail);
    g_armed = -1;
}

static void draw_map_screen(void) {
    int i;
    box(40, 88, 720, 310, C_BOX);                 /* unit body */
    box(290, 100, 220, 110, RGB(60, 60, 60));     /* screen */
    text(355, 150, F_SMALL, C_GREY, "SCREEN");
    text(45, 225, F_SMALL, RGB(90, 90, 90), "mic (no button)");
    text(44, 278, F_SMALL, C_GREY, "VOL knob");
    text(516, 278, F_SMALL, C_GREY, "TUNE knob");
    for (i = 0; i < NTGT; i++) {
        struct maptgt *t = &g_tgt[i];
        int armed = i == g_armed, mapped = t->res[0] != '?';
        rect(t->x, t->y, t->w, t->h, armed ? RGB(150, 120, 0) : mapped ? RGB(30, 90, 30) : RGB(40, 40, 40));
        box(t->x, t->y, t->w, t->h, armed ? C_RULE : C_BOX);
        if (t->tag) {                              /* knob sub-control: compact */
            text(t->x + 32, t->y + 14, F_LIST, C_WHITE, t->tag);
        } else {                                   /* button: full label + result */
            text(t->x + 8, t->y + 6, F_SMALL, C_WHITE, t->label);
            text(t->x + 8, t->y + 28, F_SMALL, armed ? C_WHITE : C_GREY, armed ? "press it now" : t->res);
        }
    }
    if (g_armed >= 0) textf(300, 240, F_SMALL, C_RULE, "Armed: %s - operate it now", g_tgt[g_armed].label);
    else text(300, 240, F_SMALL, C_GREY, "Tap a control, then operate the real one.");
    textf(300, 300, F_SMALL, C_GREY, "last: %s", g_lastmap);
    text(300, 330, F_SMALL, RGB(90, 90, 90), "L/R = turn each way, P = press");
}

int main(void) {
    int kfd, dfd, i, kgrab = 0, dgrab = 0, tgrab, last_code = -1, last_val = 0;
    unsigned char keydown[32];
    long key_since[32];
    long dial_events = 0;
    char dial_last[64] = "(none yet)";
    long frames = 0;

    if (fb_open()) { logf_("inputtest: no framebuffer"); return 1; }
    tgrab = touch_open() == 0;        /* touch_open EVIOCGRABs the touchscreen */
    signal(SIGINT, on_quit);
    signal(SIGTERM, on_quit);

    /* This app GRABS every input device exclusively, so it (not hmi) sees the events and
     * input can be tested in isolation. EVIOCGRAB is released by the kernel when these fds
     * close (on exit or a crash), so hmi always regains the devices afterwards. Because the
     * keypad is grabbed, the launcher's "hardware key stops the app" backstop is inactive
     * here; the on-screen back button (touch, also grabbed) is the reliable exit, and a
     * keypad key exits too since this app is the one reading the grabbed device. */
    kfd = open("/dev/event0", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (kfd < 0) kfd = open("/dev/input/event0", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    dfd = open("/dev/tuner_knob", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (kfd >= 0) kgrab = ioctl(kfd, EVIOCGRAB, 1) == 0;
    if (dfd >= 0) dgrab = ioctl(dfd, EVIOCGRAB, 1) == 0;   /* tuner_knob may not be an evdev device */
    memset(keydown, 0, sizeof(keydown));
    memset(key_since, 0, sizeof(key_since));
    logf_("inputtest: keys fd %d (grab %d), dial fd %d (grab %d), touch grab %d", kfd, kgrab, dfd, dgrab, tgrab);
    applog_open();
    applog("=== input test start ===");
    applog("fb %dx%d %u bpp r%u@%u g%u@%u b%u@%u a%u@%u", W, H, V.bits_per_pixel, V.red.length, V.red.offset,
           V.green.length, V.green.offset, V.blue.length, V.blue.offset, V.transp.length, V.transp.offset);
    applog("grab: touch=%d keypad=%d(fd %d) dial=%d(fd %d); pointercal %s, raw x %d..%d y %d..%d",
           tgrab, kgrab, kfd, dgrab, dfd, g_have_cal ? "used" : "absent", g_absx.minimum, g_absx.maximum, g_absy.minimum, g_absy.maximum);
    applog("press each faceplate button once; turn and press the tuning knob; tap the corners.");

    while (!g_quit) {
        int sx, sy, t;
        struct hb_ev ev[16];
        ssize_t got;

        /* keypad: every event is logged so the button -> code mapping is captured */
        if (kfd >= 0) while ((got = read(kfd, ev, sizeof(ev))) >= (ssize_t)sizeof(ev[0])) {
            int n = got / sizeof(ev[0]);
            for (i = 0; i < n; i++) {
                applog("key type=%u code=%u value=%d", ev[i].type, ev[i].code, ev[i].value);
                if (ev[i].type != 1 || ev[i].code >= 32) continue;    /* EV_KEY, codes fit the table */
                last_code = ev[i].code; last_val = ev[i].value;
                keydown[ev[i].code] = ev[i].value ? 1 : 0;
                if (ev[i].value) key_since[ev[i].code] = now_ms();    /* for hold-to-exit */
                if (ev[i].value && g_armed >= 0) { char d[24]; snprintf(d, sizeof(d), "code %u", ev[i].code); map_capture("key", d); }
            }
        }
        /* a key held for 1.5 s exits (so single taps register for discovery; the back
         * button is the primary exit) */
        for (i = 0; i < 32; i++) if (keydown[i] && now_ms() - key_since[i] > 1500) g_quit = 1;
        /* tuning dial: show the event count and the last record, format unknown; log each */
        if (dfd >= 0) while ((got = read(dfd, ev, sizeof(ev))) > 0) {
            dial_events++;
            if (got >= (ssize_t)sizeof(ev[0])) {
                snprintf(dial_last, sizeof(dial_last), "type=%u code=0x%x value=%d", ev[0].type, ev[0].code, ev[0].value);
                applog("dial %ld bytes as event: type=%u code=0x%x value=%d", (long)got, ev[0].type, ev[0].code, ev[0].value);
            } else {
                unsigned char *b = (unsigned char *)ev;
                int k, o = snprintf(dial_last, sizeof(dial_last), "%ld bytes:", (long)got);
                char hx[80]; int ho = 0;
                for (k = 0; k < got && k < 8 && o < (int)sizeof(dial_last) - 4; k++) o += snprintf(dial_last + o, sizeof(dial_last) - o, " %02x", b[k]);
                for (k = 0; k < got && k < 16 && ho < (int)sizeof(hx) - 4; k++) ho += snprintf(hx + ho, sizeof(hx) - ho, " %02x", b[k]);
                applog("dial %ld bytes:%s", (long)got, hx);
            }
            if (g_armed >= 0) map_capture("dial", dial_last);
        }
        /* touch */
        t = (g_tfd >= 0) ? touch_poll(&sx, &sy) : 0;
        if (t & (TOUCH_TAP | TOUCH_DRAGEND)) {
            applog("touch tap screen=%d,%d raw=%d,%d", sx, sy, g_t_rawx, g_t_rawy);
            if (btn_hit(BTNC_X, BACK_Y, sx, sy)) break;                        /* back button: exit */
            else if (sx >= TOGGLE_X && sx < TOGGLE_X + TOGGLE_W && sy >= 6 && sy < 58) {
                g_mode ^= 1; g_armed = -1; applog("mode -> %s", g_mode == MODE_MAP ? "map" : "live");
            } else if (g_mode == MODE_MAP) {
                for (i = 0; i < NTGT; i++)
                    if (sx >= g_tgt[i].x && sx < g_tgt[i].x + g_tgt[i].w && sy >= g_tgt[i].y && sy < g_tgt[i].y + g_tgt[i].h) {
                        g_armed = i; applog("arm %s", g_tgt[i].label); break;
                    }
            }
        }
        if (g_mode == MODE_LIVE) {
            if (t & TOUCH_TAP) add_trail(sx, sy);
            if (t & TOUCH_MOVE) add_trail(g_t_sx, g_t_sy);
        }

        /* ---- draw ---- */
        draw_title(g_mode == MODE_MAP ? "Input test - mapping" : "Input test");
        draw_back_button();
        rect(TOGGLE_X, 6, TOGGLE_W, 52, RGB(40, 40, 40));      /* mode toggle */
        box(TOGGLE_X, 6, TOGGLE_W, 52, C_BOX);
        text(TOGGLE_X + 12, 22, F_SMALL, C_WHITE, g_mode == MODE_MAP ? "to Live view" : "to Map mode");

        if (g_mode == MODE_MAP) {
            draw_map_screen();
            text(25, 440, F_SMALL, C_GREY, "Back = exit. Events also logged to the drive.");
        } else {
        textf(25, 76, F_SMALL, C_GREY, "fb %dx%d %u bpp  r%u@%u g%u@%u b%u@%u a%u@%u",
              W, H, V.bits_per_pixel, V.red.length, V.red.offset, V.green.length, V.green.offset,
              V.blue.length, V.blue.offset, V.transp.length, V.transp.offset);
        textf(25, 100, F_SMALL, C_GREY, "grabbed (exclusive of hmi): touch %s  keypad %s  dial %s",
              tgrab ? "yes" : "no", kgrab ? "yes" : "no", dgrab ? "yes" : "no");

        /* keypad: boxes for event codes 1..6 light while held; the text line catches any
         * code (the mapping to the RADIO/MEDIA/PHONE/APP/SETUP buttons is what we test, and
         * some units use higher codes) */
        text(25, 120, F_LIST, C_WHITE, "Keypad");
        for (i = 1; i <= 6; i++) {
            int bx = 25 + (i - 1) * 70, by = 150, down = keydown[i];
            rect(bx, by, 60, 60, down ? RGB(40, 160, 40) : RGB(40, 40, 40));
            box(bx, by, 60, 60, C_BOX);
            textf(bx + 24, by + 20, F_LIST, down ? C_BLACK : C_GREY, "%d", i);
        }
        {
            char dl[80]; int o = snprintf(dl, sizeof(dl), "down:");
            for (i = 0; i < 32; i++) if (keydown[i] && o < (int)sizeof(dl) - 5) o += snprintf(dl + o, sizeof(dl) - o, " %d", i);
            if (last_code >= 0) textf(25, 222, F_SMALL, C_GREY, "last code %d %s    %s", last_code, last_val ? "down" : "up", dl);
            else text(25, 222, F_SMALL, C_GREY, "last code: (press a faceplate button)");
        }

        /* dial */
        textf(25, 250, F_LIST, C_WHITE, "Dial: %ld events", dial_events);
        text(25, 288, F_SMALL, C_GREY, dial_last);

        /* touch readout and trail */
        if (g_tfd >= 0) {
            textf(25, 330, F_LIST, C_WHITE, "Touch: screen %d,%d", g_t_sx, g_t_sy);
            textf(25, 366, F_SMALL, C_GREY, "raw %d,%d   calibration %s   %s",
                  g_t_rawx, g_t_rawy, g_have_cal ? "used" : "by range", g_t_down ? "DOWN" : "up");
        } else {
            text(25, 330, F_LIST, C_GREY, "Touch: no device");
        }
        for (i = 0; i < tr_n; i++) {
            int idx = (tr_head - 1 - i + TRAIL * 2) % TRAIL, a = 220 - i * 3;
            if (a < 30) a = 30;
            rect(tr_x[idx] - 3, tr_y[idx] - 3, 7, 7, RGB(a, a, 0));
        }
        if (g_t_down) {                       /* live crosshair */
            line(g_t_sx - 18, g_t_sy, g_t_sx + 18, g_t_sy, 2, C_RULE);
            line(g_t_sx, g_t_sy - 18, g_t_sx, g_t_sy + 18, 2, C_RULE);
        }

        text(25, 408, F_SMALL, C_GREY, "Every event is logged to the drive (inputtest-log.txt), so no need to watch.");
        text(25, 440, F_SMALL, C_GREY, "Exit: back button (top right), or hold any keypad button 1.5 s.");
        }

        present();
        frames++;
        usleep(33 * 1000);
    }

    logf_("inputtest: exit after %ld frames, %ld dial events", frames, dial_events);
    applog("=== input test end: %ld frames, %ld dial events ===", frames, dial_events);
    if (g_log >= 0) close(g_log);
    if (kfd >= 0) close(kfd);
    if (dfd >= 0) close(dfd);
    touch_close();
    fb_close(1);
    return 0;
}
