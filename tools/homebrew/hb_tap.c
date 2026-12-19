/* hb_tap: forward the faceplate key events that opt/hmi reads to the homebrew launcher.
 *
 * Loaded into opt/hmi only, through a DT_NEEDED entry (patchelf --add-needed), like
 * libmedia_fixes.so. It interposes read(): hmi's VKeyDriver reads 16-byte struct
 * input_event records from /dev/event0 (EV_KEY, codes 1..10). When a read returns
 * such records, a copy is sent as one datagram to the unix socket /tmp/hb_keys.sock,
 * where hb_launcher listens. Nothing hmi sees is changed, and nothing happens when no
 * launcher is listening (the send just fails).
 *
 * Why inside hmi: in the emulator /dev/event0 is a pipe that rcd330-fw's HAL shim
 * creates inside the hmi process, so no second process can read the keys there. A tap
 * on hmi's own read() works the same in the emulator and on the unit.
 *
 * Rules learned from the HAL shim crash (re-notes/emulator-harness.md): tiny stack frames (hmi
 * threads may have small stacks), no constructor, lazy dlsym on first use.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

#define HB_SOCK "/tmp/hb_keys.sock"

struct hb_ev {              /* 32-bit ARM struct input_event */
    uint32_t sec, usec;
    uint16_t type, code;
    int32_t value;
};

static ssize_t (*g_real_read)(int, void *, size_t);
static int g_keyfd = -1;    /* fd confirmed to be the key device */
static int g_sock = -1;

/* Is fd the key device? /dev/event0 on the unit; a pipe under the emulator's shim. */
static __attribute__((noinline)) int hb_fd_is_keys(int fd) {
    char link[24] = "/proc/self/fd/", dst[40];
    int i = 14, n;
    if (fd >= 1000) { link[i++] = '0' + fd / 1000 % 10; }
    if (fd >= 100) { link[i++] = '0' + fd / 100 % 10; }
    if (fd >= 10) { link[i++] = '0' + fd / 10 % 10; }
    link[i++] = '0' + fd % 10;
    link[i] = 0;
    n = readlink(link, dst, sizeof(dst) - 1);
    if (n <= 0) return 0;
    dst[n] = 0;
    return !strcmp(dst, "/dev/event0") || !strcmp(dst, "/dev/input/event0") ||
           !strncmp(dst, "pipe:", 5);
}

static __attribute__((noinline)) void hb_forward(int fd, const void *buf, size_t n) {
    int saved = errno;
    struct sockaddr_un sa;
    if (fd != g_keyfd) {
        if (!hb_fd_is_keys(fd)) { errno = saved; return; }
        g_keyfd = fd;
    }
    if (g_sock < 0) g_sock = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (g_sock >= 0) {
        memset(&sa, 0, sizeof(sa));
        sa.sun_family = AF_UNIX;
        memcpy(sa.sun_path, HB_SOCK, sizeof(HB_SOCK));
        sendto(g_sock, buf, n, MSG_DONTWAIT | MSG_NOSIGNAL, (struct sockaddr *)&sa, sizeof(sa));
    }
    errno = saved;
}

ssize_t read(int fd, void *buf, size_t count) {
    ssize_t (*real)(int, void *, size_t) = g_real_read;
    ssize_t n;
    if (!real) real = g_real_read = dlsym(RTLD_NEXT, "read");
    n = real(fd, buf, count);
    if (n >= 16 && n <= 64 && !(n & 15)) {
        const struct hb_ev *e = buf;
        if (e->type == 1 && e->code >= 1 && e->code <= 10)
            hb_forward(fd, buf, (size_t)n);
    }
    return n;
}
