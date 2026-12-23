/* USB keyboards and game controllers for the DOOM port (see README.md, "Controls").
 *
 * Devices on /dev/event2 and up are recognised by what they can send, as in the launcher
 * (tools/homebrew/hb_input.h), taken exclusively, and may be plugged in or out while the
 * game runs. Everything becomes DOOM key events through push_key().
 *
 * What a button sends depends on the moment (game, menu, question, save name), so the keys
 * sent on a press are remembered and exactly those are released with it.
 *
 * S, A and D are bound to backward and strafing as plain letters (usb_bind_keys), and every
 * other source sends those letters too: a cheat such as "iddqd" is recognised only if
 * nothing else arrives between its letters. */
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* linux/input.h and doomkeys.h both define KEY_ENTER, KEY_TAB, KEY_F1, ... with different
 * values: keep the kernel's under other names, then switch to DOOM's. */
enum {
    LK_ESC = KEY_ESC, LK_1 = KEY_1, LK_0 = KEY_0, LK_ENTER = KEY_ENTER, LK_KPENTER = KEY_KPENTER, LK_TAB = KEY_TAB,
    LK_BACKSPACE = KEY_BACKSPACE, LK_SPACE = KEY_SPACE, LK_LCTRL = KEY_LEFTCTRL, LK_RCTRL = KEY_RIGHTCTRL,
    LK_LSHIFT = KEY_LEFTSHIFT, LK_RSHIFT = KEY_RIGHTSHIFT, LK_LALT = KEY_LEFTALT, LK_RALT = KEY_RIGHTALT,
    LK_UP = KEY_UP, LK_DOWN = KEY_DOWN, LK_LEFT = KEY_LEFT, LK_RIGHT = KEY_RIGHT, LK_F1 = KEY_F1, LK_F10 = KEY_F10,
    LK_F11 = KEY_F11, LK_F12 = KEY_F12, LK_PAUSE = KEY_PAUSE, LK_W = KEY_W, LK_MAX = KEY_MAX
};
#undef KEY_ENTER
#undef KEY_TAB
#undef KEY_F1
#undef KEY_F2
#undef KEY_F3
#undef KEY_F4
#undef KEY_F5
#undef KEY_F6
#undef KEY_F7
#undef KEY_F8
#undef KEY_F9
#undef KEY_F10
#undef KEY_F11
#undef KEY_F12
#undef KEY_BACKSPACE
#undef KEY_PAUSE
#undef KEY_MINUS
#undef KEY_CAPSLOCK
#undef KEY_NUMLOCK
#undef KEY_HOME
#undef KEY_END
#include "doomkeys.h"
#include "doomtype.h"
#include "m_controls.h"
#include "usb_input.h"

extern boolean menuactive, messageNeedsInput;           /* m_menu.c */
extern int messageToPrint, saveStringEnter, saveSlot;
extern char savegamestrings[10][24];

#define K_PREV 0xf1         /* free key values, bound to previous / next weapon */
#define K_NEXT 0xf2

void usb_bind_keys(void)
{
    key_down = 's'; key_strafeleft = 'a'; key_straferight = 'd';
    key_prevweapon = K_PREV; key_nextweapon = K_NEXT;
    key_menu_forward = KEY_ENTER;
}

/* ----- actions: used by the controller, the unit's keys and the touch buttons ----- */
static unsigned char g_sent[ACT_N][3];

static void send(unsigned char *sent, const unsigned char *keys)
{
    int i;
    for (i = 0; i < 3 && keys[i]; i++) { sent[i] = keys[i]; push_key(1, keys[i]); }
}

static void unsend(unsigned char *sent)
{
    int i;
    for (i = 0; i < 3 && sent[i]; i++) { push_key(0, sent[i]); sent[i] = 0; }
}

static void tap(int key) { push_key(1, (unsigned char)key); push_key(0, (unsigned char)key); }

void usb_action(int act, int down)
{
    unsigned char k[3] = { 0, 0, 0 };
    int ask = messageToPrint && messageNeedsInput, menu = menuactive || messageToPrint || saveStringEnter;
    unsend(g_sent[act]);
    if (!down) return;
    if (menu && (act == ACT_FIRE || act == ACT_ENTER)) {
        if (saveStringEnter && !savegamestrings[saveSlot][0]) {      /* no way to type a name: supply one */
            const char *p;
            for (p = "save"; *p; p++) tap(*p);
            tap('1' + saveSlot);
        }
        k[0] = ask ? 'y' : KEY_ENTER;
    } else if (menu && act == ACT_USE) k[0] = ask ? 'n' : saveStringEnter ? KEY_ESCAPE : KEY_BACKSPACE;
    else switch (act) {
        case ACT_UP:     k[0] = KEY_UPARROW; break;
        case ACT_DOWN:   k[0] = KEY_DOWNARROW; if (!menu) k[1] = 's'; break;
        case ACT_LEFT:   k[0] = KEY_LEFTARROW; break;
        case ACT_RIGHT:  k[0] = KEY_RIGHTARROW; break;
        case ACT_ENTER:  k[0] = KEY_ENTER; break;
        case ACT_MENU:   k[0] = KEY_ESCAPE; break;
        case ACT_FIRE:   k[0] = KEY_FIRE; break;
        case ACT_USE:    k[0] = KEY_USE; break;
        default:
            if (menu) return;                       /* the rest only mean something in the game */
            k[0] = act == ACT_STRAFE_L ? 'a' : act == ACT_STRAFE_R ? 'd' : act == ACT_RUN ? KEY_RSHIFT :
                   act == ACT_MAP ? KEY_TAB : act == ACT_PREV ? K_PREV : K_NEXT;
    }
    send(g_sent[act], k);
}

/* ----- devices ----- */
#define FIRST 2
#define SLOTS 14
enum { SRC_KEY = 1, SRC_HAT = 2, SRC_STICK = 4, SRC_KEY2 = 8 };
static struct dev {
    int open, fd, pad;
    unsigned char held[ACT_N];                      /* SRC_* holding each action */
    unsigned char sent[128][3];                     /* keyboard: DOOM keys sent per kernel code */
    struct input_absinfo ax[2];                     /* left stick */
} g_dev[SLOTS];
static long long g_scan_at;
static int g_usb;

static int bit(const unsigned char *b, int n) { return b[n / 8] >> (n % 8) & 1; }

static void hold(struct dev *d, int act, int src, int on)
{
    int was = d->held[act];
    if (on) d->held[act] |= src; else d->held[act] &= ~src;
    if (!was != !d->held[act]) usb_action(act, d->held[act] != 0);
}

static void release_all(struct dev *d)
{
    int i;
    for (i = 0; i < ACT_N; i++) if (d->held[i]) { d->held[i] = 0; usb_action(i, 0); }
    for (i = 0; i < 128; i++) unsend(d->sent[i]);
}

static void drop(struct dev *d)
{
    release_all(d);
    ioctl(d->fd, EVIOCGRAB, 0);
    close(d->fd);
    d->open = 0;
}

static void scan(void)
{
    int s, k;
    for (s = 0; s < SLOTS; s++) {
        struct dev *d = &g_dev[s];
        unsigned char key[LK_MAX / 8 + 1] = { 0 };
        char path[32], name[64] = "";
        int fd, kbd, pad;
        if (d->open) continue;
        snprintf(path, sizeof path, "/dev/event%d", s + FIRST);
        fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            snprintf(path, sizeof path, "/dev/input/event%d", s + FIRST);
            fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        }
        if (fd < 0) continue;
        if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof key), key) < 0) { close(fd); continue; }
        kbd = bit(key, LK_UP) && bit(key, LK_DOWN) && bit(key, LK_ENTER);
        pad = bit(key, BTN_SOUTH);
        if (!kbd && !pad) { close(fd); continue; }
        memset(d, 0, sizeof *d);
        d->open = 1; d->fd = fd; d->pad = pad;
        for (k = 0; k < 2 && pad; k++)
            if (ioctl(fd, EVIOCGABS(k ? ABS_Y : ABS_X), &d->ax[k])) memset(&d->ax[k], 0, sizeof d->ax[k]);
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        ioctl(fd, EVIOCGRAB, 1);
        fprintf(stderr, "doom: %s \"%s\": %s\n", path, name, pad ? "controller" : "keyboard");
    }
}

static void pad_key(struct dev *d, int code, int on)
{
    switch (code) {
    case BTN_SOUTH:      hold(d, ACT_FIRE, SRC_KEY, on); break;
    case BTN_TR2:        hold(d, ACT_FIRE, SRC_KEY2, on); break;
    case BTN_EAST:       hold(d, ACT_USE, SRC_KEY, on); break;
    case BTN_NORTH:      hold(d, ACT_RUN, SRC_KEY, on); break;
    case BTN_TL2:        hold(d, ACT_RUN, SRC_KEY2, on); break;
    case BTN_WEST:       hold(d, ACT_NEXT, SRC_KEY, on); break;
    case BTN_SELECT:     hold(d, ACT_PREV, SRC_KEY, on); break;
    case BTN_TL:         hold(d, ACT_STRAFE_L, SRC_KEY, on); break;
    case BTN_TR:         hold(d, ACT_STRAFE_R, SRC_KEY, on); break;
    case BTN_START:      hold(d, ACT_MENU, SRC_KEY, on); break;
    case BTN_THUMBR:     hold(d, ACT_MAP, SRC_KEY, on); break;
    case BTN_DPAD_UP:    hold(d, ACT_UP, SRC_KEY, on); break;
    case BTN_DPAD_DOWN:  hold(d, ACT_DOWN, SRC_KEY, on); break;
    case BTN_DPAD_LEFT:  hold(d, ACT_LEFT, SRC_KEY, on); break;
    case BTN_DPAD_RIGHT: hold(d, ACT_RIGHT, SRC_KEY, on); break;
    }
}

/* The stick counts as pushed beyond 45 % of its travel and as released below 30 %. */
static void pad_abs(struct dev *d, int code, int value)
{
    int y = code == ABS_Y || code == ABS_HAT0Y;
    int neg = y ? ACT_UP : ACT_LEFT, pos = y ? ACT_DOWN : ACT_RIGHT;
    if (code == ABS_HAT0X || code == ABS_HAT0Y) {
        hold(d, neg, SRC_HAT, value < 0);
        hold(d, pos, SRC_HAT, value > 0);
    } else if ((code == ABS_X || code == ABS_Y) && d->ax[y].maximum > d->ax[y].minimum) {
        long long span = (long long)d->ax[y].maximum - d->ax[y].minimum;
        int pct = (int)((2LL * ((long long)value - d->ax[y].minimum) - span) * 100 / span);
        hold(d, neg, SRC_STICK, pct < (d->held[neg] & SRC_STICK ? -30 : -45));
        hold(d, pos, SRC_STICK, pct > (d->held[pos] & SRC_STICK ? 30 : 45));
    }
}

static void kbd_key(struct dev *d, int code, int on)
{
    /* US layout, kernel codes 2-13, 16-27, 30-41, 43-53 */
    static const char row1[] = "1234567890-=", row2[] = "qwertyuiop[]", row3[] = "asdfg" "hjkl;'`", row4[] = "\\zxcvbnm,./";
    int typing = menuactive || messageToPrint || saveStringEnter;
    unsigned char k[3] = { 0, 0, 0 };
    if (code >= 128) return;
    unsend(d->sent[code]);
    if (!on) return;
    if (code >= 2 && code <= 13) k[0] = row1[code - 2];
    else if (code >= 16 && code <= 27) k[0] = row2[code - 16];
    else if (code >= 30 && code <= 41) k[0] = row3[code - 30];
    else if (code >= 43 && code <= 53) k[0] = row4[code - 43];
    else if (code >= LK_F1 && code <= LK_F10) k[0] = KEY_F1 + (code - LK_F1);
    if (code == LK_W && !typing) k[1] = KEY_UPARROW;
    switch (code) {
    case LK_ESC:       k[0] = KEY_ESCAPE; break;
    case LK_ENTER: case LK_KPENTER: k[0] = KEY_ENTER; break;
    case LK_TAB:       k[0] = KEY_TAB; break;
    case LK_BACKSPACE: k[0] = KEY_BACKSPACE; break;
    case LK_SPACE:     k[0] = typing ? ' ' : KEY_USE; break;
    case LK_LCTRL: case LK_RCTRL: k[0] = KEY_FIRE; break;
    case LK_LSHIFT: case LK_RSHIFT: k[0] = KEY_RSHIFT; break;
    case LK_LALT: case LK_RALT: k[0] = KEY_RALT; break;
    case LK_UP:        k[0] = KEY_UPARROW; break;
    case LK_DOWN:      k[0] = KEY_DOWNARROW; if (!typing) k[1] = 's'; break;
    case LK_LEFT:      k[0] = KEY_LEFTARROW; break;
    case LK_RIGHT:     k[0] = KEY_RIGHTARROW; break;
    case LK_F11:       k[0] = KEY_F11; break;
    case LK_F12:       k[0] = KEY_F12; break;
    case LK_PAUSE:     k[0] = KEY_PAUSE; break;
    }
    send(d->sent[code], k);
}

int usb_poll(long long now)
{
    int s;
    if (now >= g_scan_at) { scan(); g_scan_at = now + 1000; }
    g_usb = 0;
    for (s = 0; s < SLOTS; s++) {
        struct dev *d = &g_dev[s];
        struct input_event ev;
        ssize_t got;
        if (!d->open) continue;
        while ((got = read(d->fd, &ev, sizeof ev)) == (ssize_t)sizeof ev) {
            if (ev.type == EV_KEY && ev.value < 2) {
                if (ev.code >= BTN_MISC) { if (d->pad) pad_key(d, ev.code, ev.value); }
                else kbd_key(d, ev.code, ev.value);
            } else if (ev.type == EV_ABS && d->pad) pad_abs(d, ev.code, ev.value);
            else if (ev.type == EV_SYN && ev.code == SYN_DROPPED) release_all(d);
        }
        if (got == 0 || (got < 0 && errno != EAGAIN && errno != EINTR)) {
            fprintf(stderr, "doom: event%d gone\n", s + FIRST);
            drop(d);
        } else g_usb++;
    }
    return g_usb;
}

void usb_close(void)
{
    int s;
    for (s = 0; s < SLOTS; s++) if (g_dev[s].open) drop(&g_dev[s]);
}
