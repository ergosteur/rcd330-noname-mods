/* hb_input.h: menu navigation from USB keyboards and game controllers.
 *
 * Include after hb_ui.h. nav_open() starts looking for devices, nav_poll() returns one
 * NAV_* action per call, nav_close() releases everything. Devices are recognised by what
 * they can send, never by name or number, on /dev/event2 and up (0 and 1 are the unit's
 * keypad and touchscreen). They may come and go while open: nav_poll() looks for new ones
 * once a second.
 *
 * Every device is taken exclusively (EVIOCGRAB) while open, so typing does not also reach
 * the kernel's console or hmi. A program started from the menu can therefore only read
 * them after nav_close().
 *
 * Direction repeat is generated here, not taken from the kernel: controllers have none.
 */
#ifndef HB_INPUT_H
#define HB_INPUT_H
#include <poll.h>

enum { NAV_NONE, NAV_UP, NAV_DOWN, NAV_LEFT, NAV_RIGHT, NAV_PGUP, NAV_PGDN, NAV_OK, NAV_BACK, NAV_SETTINGS };
#define NAV_REPEATS(a) ((a) >= NAV_UP && (a) <= NAV_PGDN)

#define NAV_FIRST 2
#define NAV_LAST 15
#define NAV_SLOTS (NAV_LAST - NAV_FIRST + 1)
#define NAV_DELAY_MS 400
#define NAV_REPEAT_MS 110
#define NAV_SCAN_MS 1000

enum { NAV_SRC_KEY = 1, NAV_SRC_HAT = 2, NAV_SRC_STICK = 4 };
struct nav_dev {
    int fd, pad;
    unsigned char held[NAV_PGDN + 1];      /* per direction: the NAV_SRC_* holding it */
    struct input_absinfo ax[2];            /* left stick range, maximum 0: none */
};
static struct nav_dev g_nav[NAV_SLOTS];
static int g_nav_open;
static int g_nav_q[16], g_nav_qn;
static int g_nav_rep, g_nav_rep_dev;       /* direction being repeated and its slot */
static long g_nav_rep_at, g_nav_scan_at;

static int nav_bit(const unsigned char *b, int n) { return b[n / 8] >> (n % 8) & 1; }

static void nav_push(int a) {
    if (g_nav_qn < (int)(sizeof(g_nav_q) / sizeof(g_nav_q[0]))) g_nav_q[g_nav_qn++] = a;
}

static void nav_hold(int slot, int dir, int src, int on) {
    struct nav_dev *d = &g_nav[slot];
    int was = d->held[dir];
    if (on) d->held[dir] |= src; else d->held[dir] &= ~src;
    if (!was && d->held[dir]) {
        nav_push(dir);
        g_nav_rep = dir; g_nav_rep_dev = slot; g_nav_rep_at = now_ms() + NAV_DELAY_MS;
    } else if (was && !d->held[dir] && g_nav_rep == dir && g_nav_rep_dev == slot) g_nav_rep = NAV_NONE;
}

static void nav_release_all(int slot) {
    memset(g_nav[slot].held, 0, sizeof(g_nav[slot].held));
    if (g_nav_rep_dev == slot) g_nav_rep = NAV_NONE;
}

static void nav_drop(int slot) {
    if (g_nav[slot].fd < 0) return;
    ioctl(g_nav[slot].fd, EVIOCGRAB, 0);
    close(g_nav[slot].fd);
    g_nav[slot].fd = -1;
    nav_release_all(slot);
}

static void nav_scan(void) {
    static const char *const fmt[] = { "/dev/event%d", "/dev/input/event%d" };
    int s, k;
    g_nav_scan_at = now_ms() + NAV_SCAN_MS;
    for (s = 0; s < NAV_SLOTS; s++) {
        struct nav_dev *d = &g_nav[s];
        unsigned char key[KEY_MAX / 8 + 1] = { 0 };
        char path[32], name[64] = "";
        int fd = -1, kbd, pad;
        if (d->fd >= 0) continue;
        for (k = 0; k < 2 && fd < 0; k++) {
            snprintf(path, sizeof(path), fmt[k], s + NAV_FIRST);
            fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        }
        if (fd < 0) continue;
        if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(key)), key) < 0) { close(fd); continue; }
        kbd = nav_bit(key, KEY_UP) && nav_bit(key, KEY_DOWN) && nav_bit(key, KEY_ENTER);
        pad = nav_bit(key, BTN_SOUTH);
        if (!kbd && !pad) { close(fd); continue; }
        memset(d, 0, sizeof(*d));
        d->fd = fd; d->pad = pad;
        if (pad)
            for (k = 0; k < 2; k++)
                if (ioctl(fd, EVIOCGABS(k ? ABS_Y : ABS_X), &d->ax[k]) || d->ax[k].maximum <= d->ax[k].minimum)
                    memset(&d->ax[k], 0, sizeof(d->ax[k]));
        ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
        k = ioctl(fd, EVIOCGRAB, 1);
        logf_("nav: %s \"%s\": %s%s%s%s", path, name, kbd ? "keyboard" : "", kbd && pad ? "+" : "",
              pad ? "controller" : "", k ? ", not grabbed" : "");
    }
}

static void nav_open(void) {
    int s;
    for (s = 0; s < NAV_SLOTS; s++) g_nav[s].fd = -1;
    g_nav_qn = 0; g_nav_rep = NAV_NONE; g_nav_open = 1;
    nav_scan();
}

static void nav_close(void) {
    int s;
    if (!g_nav_open) return;
    for (s = 0; s < NAV_SLOTS; s++) nav_drop(s);
    g_nav_qn = 0; g_nav_open = 0;
}

static void nav_key(int slot, int code, int value) {
    int dir = NAV_NONE, act = NAV_NONE;
    if (value > 1) return;                 /* the kernel's own repeat */
    switch (code) {
    case KEY_UP: case BTN_DPAD_UP: dir = NAV_UP; break;
    case KEY_DOWN: case BTN_DPAD_DOWN: dir = NAV_DOWN; break;
    case KEY_LEFT: case BTN_DPAD_LEFT: dir = NAV_LEFT; break;
    case KEY_RIGHT: case BTN_DPAD_RIGHT: dir = NAV_RIGHT; break;
    case KEY_PAGEUP: case BTN_TL: dir = NAV_PGUP; break;
    case KEY_PAGEDOWN: case BTN_TR: dir = NAV_PGDN; break;
    case KEY_ENTER: case KEY_KPENTER: case BTN_SOUTH: act = NAV_OK; break;
    case KEY_ESC: case BTN_EAST: act = NAV_BACK; break;
    case KEY_TAB: case BTN_START: act = NAV_SETTINGS; break;
    }
    if (dir) nav_hold(slot, dir, NAV_SRC_KEY, value);
    else if (act && value) nav_push(act);
}

/* The stick counts as pushed beyond 60 % of its travel and as released below 40 %. */
static void nav_abs(int slot, int code, int value) {
    struct nav_dev *d = &g_nav[slot];
    int y = code == ABS_Y || code == ABS_HAT0Y;
    int neg = y ? NAV_UP : NAV_LEFT, pos = y ? NAV_DOWN : NAV_RIGHT;
    if (!d->pad) return;
    if (code == ABS_HAT0X || code == ABS_HAT0Y) {
        nav_hold(slot, neg, NAV_SRC_HAT, value < 0);
        nav_hold(slot, pos, NAV_SRC_HAT, value > 0);
    } else if ((code == ABS_X || code == ABS_Y) && d->ax[y].maximum > d->ax[y].minimum) {
        long long span = (long long)d->ax[y].maximum - d->ax[y].minimum;
        int pct = (int)((2LL * ((long long)value - d->ax[y].minimum) - span) * 100 / span);
        nav_hold(slot, neg, NAV_SRC_STICK, pct < (d->held[neg] & NAV_SRC_STICK ? -40 : -60));
        nav_hold(slot, pos, NAV_SRC_STICK, pct > (d->held[pos] & NAV_SRC_STICK ? 40 : 60));
    }
}

static void nav_read(void) {
    int s, i;
    for (s = 0; s < NAV_SLOTS; s++) {
        struct hb_ev ev[16];
        ssize_t got;
        if (g_nav[s].fd < 0) continue;
        while ((got = read(g_nav[s].fd, ev, sizeof(ev))) >= (ssize_t)sizeof(ev[0]))
            for (i = 0; i < (int)(got / (ssize_t)sizeof(ev[0])); i++) {
                if (ev[i].type == EV_KEY) nav_key(s, ev[i].code, ev[i].value);
                else if (ev[i].type == EV_ABS) nav_abs(s, ev[i].code, ev[i].value);
                /* events were lost, possibly a release: hold nothing rather than repeat forever */
                else if (ev[i].type == EV_SYN && ev[i].code == SYN_DROPPED) nav_release_all(s);
            }
        if (got == 0 || (got < 0 && errno != EAGAIN && errno != EINTR)) {
            logf_("nav: event%d gone", s + NAV_FIRST);
            nav_drop(s);
        }
    }
}

/* The next action, NAV_NONE when there is none. */
static int nav_poll(void) {
    int a;
    if (!g_nav_open) return NAV_NONE;
    if (now_ms() >= g_nav_scan_at) nav_scan();
    nav_read();
    if (!g_nav_qn && g_nav_rep && now_ms() >= g_nav_rep_at) {
        nav_push(g_nav_rep);
        g_nav_rep_at = now_ms() + NAV_REPEAT_MS;
    }
    if (!g_nav_qn) return NAV_NONE;
    a = g_nav_q[0];
    memmove(g_nav_q, g_nav_q + 1, --g_nav_qn * sizeof(g_nav_q[0]));
    return a;
}

/* Forget what was pressed while the program was busy; held directions are not repeated. */
static void nav_flush(void) {
    if (!g_nav_open) return;
    nav_read();
    g_nav_qn = 0; g_nav_rep = NAV_NONE;
}

/* Fill pfd with the open devices, for waiting. Returns how many (at most NAV_SLOTS). */
static int nav_pollfds(struct pollfd *pfd) {
    int s, n = 0;
    for (s = 0; g_nav_open && s < NAV_SLOTS; s++)
        if (g_nav[s].fd >= 0) { pfd[n].fd = g_nav[s].fd; pfd[n].events = POLLIN; pfd[n].revents = 0; n++; }
    return n;
}

#endif /* HB_INPUT_H */
