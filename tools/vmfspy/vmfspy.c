/* vmfspy.c - homebrew app: shows the values the car sends, live, by listening to the
 * unit's own VMF message broker via opt/lib/libvmf_client.so's real client API.
 * A native-UI homebrew app (hb_ui.h), following the app-template pattern: it draws
 * with the framebuffer and exits on the home chord / on-screen back button, same as
 * every other app in homebrew/apps/ on the drive.
 *
 * Confirmed call sequence and envelope layout: re-notes/vmf-wire-protocol.md, reverse
 * engineered from the firmware's own unstripped opt/tools/vmf_rcv, libvmf_client.so
 * and the broker, opt/vmf.
 *
 * Unlike every other homebrew app, this one is dynamically linked against the unit's
 * own (old) glibc and against libvmf_client.so directly -- that library only exists
 * for the real glibc, so the project's usual static-musl toolchain cannot be used
 * here. See build.sh and re-notes/vmf-wire-protocol.md's "Build note" section. The
 * loader only requires an ARM ELF named `app`; docs/running-homebrew-apps.md already
 * documents a dynamically-linked app as a supported, if unusual, case.
 *
 * Optional app.ini `args=`: group IDs (0-255) to subscribe to. The default:
 *   112, 162, 123  vehicle data (hmi's VBAPProxy)    52   climate
 *   198            telemetry meant for opt/exlap     116  steering-wheel keys
 *   12, 16         power state, clock, battery       110  clock changes
 *   143            what the unit sends toward the car
 * Do not subscribe to every ID: the broker's routing table holds 250 groups, and filling
 * it makes later registrations by stock processes fail. nw_vmf_register_spy() is avoided
 * too: the broker has one spy slot, and a new spy evicts the old one.
 *
 * When the power mode (group 12, event 1) says the unit is no longer running, the app
 * hides its overlay so the stock clock or blank screen shows, and comes back when the
 * unit runs again. It keeps logging meanwhile.
 *
 * The bus carries tens of messages a second, most of them repeats. The first page shows
 * the decoded values; a touch switches to a list of the raw messages. Only a message that
 * differs from the previous one of its kind is listed and logged ("args=all": every one).
 *
 * Every line is written three places: the on-screen ring buffer, a fresh
 * `vmfspy.log` truncated in $HB_APPDIR each run (the app's own directory on
 * whichever drive it was launched from -- data stays on the drive, only the
 * binary itself runs from tmpfs), and stdout. The last one does nothing useful
 * when launched from the Apps menu (hb_launcher's own app loader does not
 * redirect an app's stdout/stderr anywhere readable), but is real output when
 * this binary is instead run directly from the net-shell SSH session.
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "hb_ui.h"   /* fb_open/close, touch_open/close/poll, text(f), draw_title,
                        draw_back_button, btn_hit, W, H, C_*, F_*, g_tfd */

/* Real prototypes confirmed from libvmf_client.so's decompiled bodies and from
 * opt/tools/vmf_rcv/vmf_send's own dynamic-symbol usage (see vmf-wire-protocol.md).
 * No header ships with the firmware; libvmf_client.so is linked against directly. */
extern int nw_vmf_connect(const char *name, int unused1, int unused2, int queue_depth,
                           int max_msg_size);
extern int nw_vmf_register_msg_group(int handle, uint16_t count, uint8_t *groups);
extern int nw_vmf_receive(int handle, void *buf, int buf_size);
extern int nw_vmf_disconnect(int handle);

/* Offsets confirmed twice: vmf_rcv's disassembly, and nw_vmf_receive's own size check
 * (u16 at 0x18, plus 0x1a). type 2 is a basic message; type 1 (MOST) differs. */
struct vmf_recv_buf {
    uint8_t  type;
    uint8_t  reserved[19];
    uint8_t  group_id;       /* 0x14 */
    uint8_t  message_id;     /* 0x15 */
    uint8_t  reserved2[2];
    uint16_t length;         /* 0x18 */
    uint8_t  data[4096 - 0x1a];
};
_Static_assert(offsetof(struct vmf_recv_buf, group_id) == 0x14, "group_id");
_Static_assert(offsetof(struct vmf_recv_buf, length) == 0x18, "length");
_Static_assert(offsetof(struct vmf_recv_buf, data) == 0x1a, "data");
#define HDR_LEN ((int)offsetof(struct vmf_recv_buf, data))

#define LINE_W 96
#define LINE_N 400                         /* ring buffer: well past what one screen shows */
static char g_line[LINE_N][LINE_W];
static long g_next_seq;                    /* next sequence number to assign */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile sig_atomic_t g_quit;
static volatile int g_connect_failed;      /* set if connect/register never succeeded */
static volatile int g_mode = 3;            /* last power mode seen; 3 = PWR_STATE_RUN */
static FILE *g_logf;                       /* vmfspy.log on $HB_APPDIR (the launching drive) */

static void on_quit(int sig) { (void)sig; g_quit = 1; }

/* Opens truncated: each run starts a fresh log rather than growing one forever across
 * runs. $HB_APPDIR is the app's own directory on whichever drive it was launched from
 * (docs/running-homebrew-apps.md) -- the launcher only copies the binary to tmpfs, so
 * writing here lands on the drive, not on tmpfs. */
static void log_open(void) {
    char path[300];
    const char *appdir = getenv("HB_APPDIR");
    snprintf(path, sizeof(path), "%s/vmfspy.log", appdir ? appdir : ".");
    g_logf = fopen(path, "w");
    if (!g_logf) logf_("vmfspy: could not open %s: %s", path, strerror(errno));
}

/* Every line goes to the on-screen ring buffer, the log file on the drive, and stdout --
 * the last one is a no-op when launched from the Apps menu (hb_launcher does not
 * redirect an app's stdout anywhere readable), but is real and useful when vmfspy is
 * run directly from the net-shell SSH session instead, same as the original
 * console-only version of this tool. */
static void push_line(const char *s) {
    pthread_mutex_lock(&g_lock);
    snprintf(g_line[g_next_seq % LINE_N], LINE_W, "%s", s);
    g_next_seq++;
    pthread_mutex_unlock(&g_lock);
    puts(s);
    if (g_logf) { fprintf(g_logf, "%s\n", s); fflush(g_logf); }
}

/* The unit loses power soon after ignition off, and the drive is written back lazily:
 * without this the last lines, the interesting ones, never reach it. */
static void log_sync(int now) {
    static long last;
    long t = now_ms();
    if (!g_logf || (!now && t - last < 1000)) return;
    fsync(fileno(g_logf));
    last = t;
}

struct recv_args { int argc; char **argv; };
#define MAX_GROUPS 40
static volatile int g_handle = -1;

/* Names from pwr_agent's own table (re-notes/power-state-messages.md). */
static const char *mode_name(int m) {
    static const char *const n[] = { "NONE", "OFF", "STANDBY", "RUN", "SLEEP", "ABNORMAL", "TEMP_ON",
                                     "OFF_USER", "PARTIALRUN", "TRANSPORT", "DEV_ACTIVE", "ONE_MINUTE" };
    return m >= 0 && m < (int)(sizeof(n) / sizeof(n[0])) ? n[m] : "?";
}
/* the modes in which hmi treats the unit as on (its own mask 0x1048) */
static int mode_running(int m) { return m == 3 || m == 6 || m == 12; }

/* Messages from the power agent; returns 1 for those worth forcing to the drive. */
static int describe_power(const struct vmf_recv_buf *m, int len, char *out, size_t n) {
    const uint8_t *d = m->data;
    if (m->group_id == 12 && m->message_id == 1 && len >= 3)
        snprintf(out, n, "POWER %s reason %u acc %u ", mode_name(d[0]), d[1], d[2]);
    else if (m->group_id == 16 && m->message_id == 1 && len >= 4 && d[0] == 3)
        snprintf(out, n, "power(car) %s reason %u acc %u ", mode_name(d[1]), d[2], d[3]);
    else if (m->group_id == 16 && m->message_id == 1 && len >= 1 && (d[0] == 2 || d[0] == 4))
        snprintf(out, n, "power(car) %s ", d[0] == 2 ? "EMERGENCY OFF" : "SYSTEM OFF");
    else if (m->group_id == 12 && m->message_id == 4 && len >= 4)
        snprintf(out, n, "DEVICE ign %u acc %u ", d[0] >> 2 & 3, d[0] & 3);
    else if (m->group_id == 143 && m->message_id == 0x27 && len >= 1)
        snprintf(out, n, "clock display ");
    else return 0;
    return 1;
}

/* The last message of each kind. A kind is group + message, plus the leading selector
 * byte(s) of the messages that multiplex several signals. */
#define ENT_N 400
static struct ent { uint32_t key; int len; long n; uint8_t d[64]; } g_ent[ENT_N];
static int g_nent;
static long g_total;

static uint32_t key_of(int g, int m, int sel) { return (uint32_t)g << 24 | (uint32_t)m << 16 | (uint32_t)sel; }

static int selector(const struct vmf_recv_buf *m, int len) {
    const uint8_t *d = m->data;
    int g = m->group_id, e = m->message_id;
    if (len < 1) return 0;
    if (g == 198) return len >= 3 ? (d[0] << 8 | d[2]) + 1 : 0;
    if ((g == 112 && e == 1) || (g == 116 && e == 1) || (g == 162 && e == 9) ||
        (g == 16 && (e == 1 || e == 3)) || (g == 143 && e >= 0x1f)) return d[0] + 1;
    return 0;
}

/* Counters that change every second and say nothing about the car. */
static int heartbeat(const struct vmf_recv_buf *m) {
    return (m->group_id == 143 && (m->message_id == 254 || m->message_id == 3)) ||
           (m->group_id == 110 && m->message_id == 217) ||
           (m->group_id == 198 && m->data[0] == 2);         /* per-signal status, alternates */
}

/* Store it; 1 when it is new or differs from the previous one. Call with g_lock held. */
static int remember(const struct vmf_recv_buf *m, int len) {
    uint32_t key = key_of(m->group_id, m->message_id, selector(m, len));
    int i, n = len < (int)sizeof(g_ent[0].d) ? len : (int)sizeof(g_ent[0].d), changed;
    for (i = 0; i < g_nent && g_ent[i].key != key; i++) { }
    if (i == ENT_N) return 1;
    if (i == g_nent) { g_nent++; g_ent[i].key = key; g_ent[i].len = -1; }
    changed = g_ent[i].len != len || memcmp(g_ent[i].d, m->data, (size_t)n);
    g_ent[i].len = len;
    g_ent[i].n++;
    memcpy(g_ent[i].d, m->data, (size_t)n);
    return changed;
}

/* Payload of the last message of a kind if it has at least min bytes, else NULL. sel: the
 * selector byte, -1 for kinds without one. Call with g_lock held. */
static const uint8_t *last(int g, int m, int sel, int min) {
    uint32_t key = key_of(g, m, sel + 1);
    for (int i = 0; i < g_nent; i++) if (g_ent[i].key == key) return g_ent[i].len >= min ? g_ent[i].d : NULL;
    return NULL;
}

/* One value for the dashboard; "-" until the car has sent it. Payload formats:
 * re-notes/vehicle-data-bap-vgw.md, "Payload formats on a PQ car". */
enum { V_POWER, V_CLAMPS, V_SPEED, V_RPM, V_OUTSIDE, V_BATTERY, V_CLOCK, V_ODO, V_DOORS, V_REVERSE, V_LIGHT, V_NIGHT,
       V_HANDBRAKE, V_WHEEL, V_PARK1, V_PARK3, V_N };
static const char *const value_label[V_N] = {
    "Power mode", "Ignition", "Speed", "Engine speed", "Outside", "Battery", "Car clock", "Odometer", "Open", "Reverse",
    "Light sensor", "Night mode", "Handbrake", "Wheel button", "Parking 1", "Parking 3" };

static void value_text(int v, char *out, size_t n) {
    const uint8_t *d;
    size_t w = 0;
    int i;
    snprintf(out, n, "-");
    switch (v) {
    case V_POWER: snprintf(out, n, "no change yet"); if ((d = last(12, 1, -1, 1))) snprintf(out, n, "%s", mode_name(d[0])); break;
    case V_CLAMPS: if ((d = last(162, 3, -1, 3))) snprintf(out, n, "%s%s", d[1] ? "on" : d[0] ? "accessory" : "off", d[2] ? ", lights" : ""); break;
    case V_SPEED: if ((d = last(162, 0, -1, 4))) snprintf(out, n, "%.1f km/h", (d[0] << 8 | d[1]) / 100.0); break;
    case V_RPM: if ((d = last(162, 0, -1, 4))) snprintf(out, n, "%d rpm", (d[2] << 8 | d[3]) / 4); break;
    case V_OUTSIDE:
        if ((d = last(162, 5, -1, 4))) { if (!d[3]) snprintf(out, n, "%.1f C", d[1] * 0.5 - 50.0); else snprintf(out, n, "not valid"); }
        break;
    case V_BATTERY: if ((d = last(12, 5, -1, 3))) snprintf(out, n, "%.2f V", (d[1] << 8 | d[2]) / 100.0); break;
    case V_CLOCK: if ((d = last(16, 6, -1, 7))) snprintf(out, n, "20%02u-%02u-%02u %02u:%02u", d[0], d[1], d[2], d[3], d[4]); break;
    case V_ODO: if ((d = last(162, 9, 3, 4))) snprintf(out, n, "%d km", d[1] << 16 | d[2] << 8 | d[3]); break;
    case V_DOORS:
        if ((d = last(162, 9, 4, 7))) {
            static const char *const nm[] = { "rear L", "rear R", "passenger", "driver", "trunk", "hood" };   /* order on PQ: re-notes/vehicle-data-bap-vgw.md */
            out[0] = 0;
            for (i = 0; i < 6; i++) {
                if (d[1 + i] == 1) w += (size_t)snprintf(out + w, n - w, "%s%s", w ? " " : "", nm[i]);
            }
            if (d[5] != 1 && (d = last(162, 6, -1, 6)) && d[5] == 1) w += (size_t)snprintf(out + w, n - w, "%strunk", w ? " " : "");
            if (!w) snprintf(out, n, "all closed");
        }
        break;
    case V_REVERSE: if ((d = last(162, 6, -1, 7))) snprintf(out, n, "%s", d[6] ? "engaged" : "no"); break;
    case V_LIGHT: if ((d = last(162, 5, -1, 1))) snprintf(out, n, d[0] == 255 ? "fault" : "%u", d[0]); break;
    case V_NIGHT: if ((d = last(162, 5, -1, 6))) snprintf(out, n, "%s", d[5] ? "on" : "off"); break;
    case V_HANDBRAKE: if ((d = last(162, 2, -1, 1))) snprintf(out, n, "%s", d[0] ? "on" : "off"); break;
    case V_PARK1: case V_PARK3:
        if ((d = last(112, 1, v == V_PARK1 ? 1 : 3, 5))) snprintf(out, n, "%u %u %u %u", d[1], d[2], d[3], d[4]);
        break;
    case V_WHEEL: if ((d = last(116, 1, 0x83, 2))) snprintf(out, n, "0x%02x", d[1]); break;
    }
}

/* Short decoded text for a log line; empty when the message is not one of these. */
static void describe(const struct vmf_recv_buf *m, int len, char *out, size_t n) {
    const uint8_t *d = m->data;
    out[0] = 0;
    if (m->group_id == 112 && m->message_id == 1 && len >= 5 && d[0] == 0x55) {
        if (d[4]) snprintf(out, n, "outside %.1f %c ", (int16_t)(d[1] << 8 | d[2]) / 10.0, d[3] ? 'F' : 'C');
        else snprintf(out, n, "outside n/a ");
    } else if (m->group_id == 162 && m->message_id == 5 && len >= 6) {
        snprintf(out, n, "light %u outside %.1f C%s night %u ", d[0], d[1] * 0.5 - 50.0, d[3] ? " (not valid)" : "", d[5]);
    } else if (m->group_id == 162 && m->message_id == 0 && len >= 4) {
        snprintf(out, n, "speed %.2f km/h %d rpm ", (d[0] << 8 | d[1]) / 100.0, (d[2] << 8 | d[3]) / 4);
    } else if (m->group_id == 162 && m->message_id == 3 && len >= 3) {
        snprintf(out, n, "acc %u ign %u lights %u ", d[0], d[1], d[2]);
    } else if (m->group_id == 162 && m->message_id == 2 && len >= 1) {
        snprintf(out, n, "handbrake %u ", d[0]);
    } else if (m->group_id == 112 && m->message_id == 1 && len >= 5 && (d[0] == 1 || d[0] == 3)) {
        snprintf(out, n, "parking %u: %u %u %u %u ", d[0], d[1], d[2], d[3], d[4]);
    } else if (m->group_id == 12 && m->message_id == 5 && len >= 3) {
        snprintf(out, n, "battery %.2f V ", (d[1] << 8 | d[2]) / 100.0);
    } else if (m->group_id == 162 && m->message_id == 9 && len >= 7 && d[0] == 4) {
        snprintf(out, n, "doors ");
    } else if (m->group_id == 162 && m->message_id == 9 && len >= 4 && d[0] == 3) {
        snprintf(out, n, "odometer %d ", d[1] << 16 | d[2] << 8 | d[3]);
    } else if (m->group_id == 162 && m->message_id == 6 && len >= 7) {
        snprintf(out, n, "trunk %u reverse %u ", d[5], d[6]);
    } else if (m->group_id == 116 && m->message_id == 1 && len >= 2 && d[0] == 0x83) {
        snprintf(out, n, "wheel button ");
    } else if (m->group_id == 16 && m->message_id == 6 && len == 7) {
        snprintf(out, n, "clock 20%02u-%02u-%02u %02u:%02u:%02u ", d[0], d[1], d[2], d[3], d[4], d[5]);
    }
}

static void *receiver(void *arg) {
    struct recv_args *a = arg;
    int handle = -1;
    while (handle < 1 && !g_quit) {
        handle = nw_vmf_connect("vmfspy", 0, 0, 100, 0x400);
        if (handle < 1) { push_line("connect retry..."); usleep(1000000); }
    }
    g_handle = handle;
    if (g_quit) return NULL;

    uint8_t groups[MAX_GROUPS] = { 12, 16, 52, 110, 112, 116, 123, 143, 162, 198 };
    int n = 10, all = 0;
    for (int i = 1, given = 0; i < a->argc; i++) {
        if (!strcmp(a->argv[i], "all")) { all = 1; continue; }
        if (given < MAX_GROUPS) groups[given++] = (uint8_t)atoi(a->argv[i]);
        n = given;
    }
    if (nw_vmf_register_msg_group(handle, (uint16_t)n, groups) != 0) {
        push_line("register_msg_group failed");
        g_connect_failed = 1;
        return NULL;
    }
    char line[64 + 3 * sizeof(((struct vmf_recv_buf *)0)->data)];
    snprintf(line, sizeof(line), "subscribed to %d group(s)", n);
    push_line(line);

    static struct vmf_recv_buf buf;
    while (!g_quit) {
        int got = nw_vmf_receive(handle, &buf, sizeof(buf));
        if (got <= 0) { push_line("receive error"); usleep(200000); continue; }
        if (buf.type != 2 || got < HDR_LEN) {
            snprintf(line, sizeof(line), "skipped: type=%u, %d bytes", buf.type, got);
            push_line(line);
            continue;
        }
        int len = buf.length;
        if (len > got - HDR_LEN) len = got - HDR_LEN;
        if (buf.group_id == 12 && buf.message_id == 1 && len >= 1) g_mode = buf.data[0];
        pthread_mutex_lock(&g_lock);
        int changed = remember(&buf, len);
        g_total++;
        pthread_mutex_unlock(&g_lock);
        if (!all && (!changed || heartbeat(&buf))) { log_sync(0); continue; }
        int w = snprintf(line, sizeof(line), "%ld g=%3u m=%3u len=%3u ", now_ms(),
                         buf.group_id, buf.message_id, buf.length);
        int power = describe_power(&buf, len, line + w, sizeof(line) - w);
        if (!power) describe(&buf, len, line + w, sizeof(line) - w);
        w += (int)strlen(line + w);
        for (int i = 0; i < len; i++) w += snprintf(line + w, sizeof(line) - w, "%02x ", buf.data[i]);
        push_line(line);
        log_sync(power);
    }
    return NULL;
}

#define LOGROW_X 16
#define LOGROW_Y0 76
#define LOGROW_H 18

/* Two columns of values, then the newest raw changes. */
static void draw_values(void) {
    char v[80];
    for (int i = 0; i < V_N; i++) {
        int x = i % 2 ? W / 2 + 8 : 16, y = LOGROW_Y0 + i / 2 * 34;
        value_text(i, v, sizeof(v));
        text(x, y + 3, F_SMALL, C_GREY, value_label[i]);
        text(x + 160, y, F_SMALL + 2, C_WHITE, v);
    }
}

int main(int argc, char **argv)
{
    if (fb_open()) { logf_("vmfspy: no framebuffer"); return 1; }
    touch_open();                                   /* for the on-screen back button */
    signal(SIGINT, on_quit);
    signal(SIGTERM, on_quit);
    log_open();
    setvbuf(stdout, NULL, _IOLBF, 0);

    struct recv_args ra = { argc, argv };
    pthread_t th;
    pthread_create(&th, NULL, receiver, &ra);

    int sx, sy;
    long shown = 0;                                 /* how many messages seen so far */
    int hidden = 0, raw = 0;
    while (!g_quit) {
        int hide = !mode_running(g_mode);
        if (hide != hidden) {
            char s[80];
            hidden = hide;
            if (hide) overlay_pause(1); else overlay_resume();
            snprintf(s, sizeof(s), "%ld overlay %s", now_ms(), hide ? "hidden" : "shown again");
            push_line(s);
        }
        if (hidden) { usleep(50000); continue; }    /* the stock screen has the display */

        if (g_tfd >= 0 && touch_poll(&sx, &sy)) {
            if (btn_hit(BTNC_X, BACK_Y, sx, sy)) break;
            raw = !raw;
        }

        draw_title("VMF spy");
        draw_back_button();

        pthread_mutex_lock(&g_lock);
        long total = g_next_seq;
        int y = raw ? LOGROW_Y0 : LOGROW_Y0 + V_N / 2 * 34 + 8;
        int rows = (H - y - 36) / LOGROW_H;
        long first = total > rows ? total - rows : 0;
        if (!raw) draw_values();
        for (long s = first; s < total; s++) {
            text(LOGROW_X, y, F_SMALL, raw ? C_WHITE : C_GREY, g_line[s % LINE_N]);
            y += LOGROW_H;
        }
        shown = g_total;
        pthread_mutex_unlock(&g_lock);

        if (g_connect_failed)
            text(LOGROW_X, H - 28, F_SMALL, RGB(255, 80, 80), "connect/register failed - see vmfspy.log");
        else
            textf(LOGROW_X, H - 28, F_SMALL, C_GREY, "%ld messages, changes logged to vmfspy.log. Touch: %s", shown, raw ? "values" : "raw messages");

        present();
        usleep(33000);                               /* ~30 fps is plenty for a log view */
    }

    g_quit = 1;
    if (g_handle > 0) nw_vmf_disconnect(g_handle);
    touch_close();
    fb_close(1);
    if (g_logf) fclose(g_logf);
    return 0;
}
