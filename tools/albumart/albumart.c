/* libalbumart.so: album art on the media page (re-notes/album-art.md).
 *
 * One library, loaded through a DT_NEEDED entry by two stock programs
 * (rcd330_patcher.py --album-art); what it does depends on the process it is in.
 *
 * In usr/bin/media_player (one process per track): "data half"
 *   - gst_tag_list_foreach() is wrapped as well and takes an "image" / "preview-image"
 *     buffer tag if one ever arrives before a picture was found (none did in the
 *     emulator)
 *   - g_filename_to_uri() is wrapped to learn the track's path (media_player calls it for
 *     every track); gst_discoverer_discover_uri(), used for some formats, also gives the
 *     track and tells when tag discovery is over
 *   - a worker thread reads the picture embedded in the file (ID3v2 APIC / PIC, FLAC
 *     PICTURE, MP4 covr), or else a folder.jpg / cover.jpg / album.jpg / front.jpg
 *     (.jpeg, .png) next to the track, decodes it, draws it into a copy of the stock
 *     242x282 placeholder tile, and writes
 *         <dir>/tile.rgba           the finished tile, RGBA, 242x282, top row first
 *         <dir>/now                 "1 <pid>\n" (tile.rgba is for this player) or
 *                                   "0 <pid>\n" (this track has no picture)
 *     both through a temporary file and rename(). <dir> is /dev/shm/albumart, or
 *     /tmp/albumart where there is no /dev/shm (see af())
 *
 * In opt/hmi: "display half"
 *   - fopen() and glTexImage2D() are wrapped to notice when hmi loads the placeholder
 *     tile gresfiles/im_media_main_overview_source_bt_ovg.bin (one GL texture, shared by
 *     the SD, USB, Bluetooth and iPod states of the media page) and to remember that
 *     texture and its stock pixels
 *   - eglSwapBuffers() is wrapped to poll <dir>/now a few times a second and to
 *     put the cover (or the stock pixels again) into that texture with
 *     glTexSubImage2D(). The cover is shown only while the player process named in
 *     "now" is alive, so Bluetooth audio and the like get the stock tile back.
 *   - hmi only redraws regions it considers changed, so after a texture change the
 *     tile's state node is nudged through hmi's own setter to have it repainted. That
 *     call uses fixed addresses and is made only when the code there matches the hmi
 *     this was written against (see hmi_nudge()).
 *
 * Rules kept from the earlier shims: no constructor, lazy dlsym(RTLD_NEXT), small stack
 * frames in the wrappers, nothing but a pass-through in any other process.
 *
 * Log: <dir>/log (first 400 lines per process). More is logged while the file
 * <dir>/debug exists (tag names in the player; frame rate, the repaint nudge and
 * the scissor rectangles after it in hmi).
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_GIF
#define STBI_NO_PSD
#define STBI_NO_PIC
#define STBI_NO_PNM
#define STBI_NO_TGA
#define STBI_NO_STDIO
#define STB_IMAGE_STATIC
#include "stb_image.h"

/* Where the two halves meet. On the unit /tmp is a 5 MB tmpfs that the stock system
 * fills (it was 100 % full in the first car test, and the 273 KB tile could then be
 * written once and never replaced), so /dev/shm (tmpfs, 216 MB there) is used when it
 * exists; the emulator has no /dev/shm and gets /tmp. Both processes apply the same
 * rule. ART_DIR, when defined at build time, overrides it (host tests). */
enum { AF_DIR, AF_LOG, AF_NOW, AF_TILE, AF_DEBUG, AF_N };
static const char *af(int which) {
    static char paths[AF_N][48];
    static int ready;
    if (!ready) {
        static const char *const leaf[AF_N] = { "", "/log", "/now", "/tile.rgba", "/debug" };
        struct stat st;
#ifdef ART_DIR
        const char *dir = ART_DIR;
        (void)st;
#else
        const char *dir = (stat("/dev/shm", &st) == 0 && S_ISDIR(st.st_mode)) ? "/dev/shm/albumart" : "/tmp/albumart";
#endif
        int i;
        for (i = 0; i < AF_N; i++) snprintf(paths[i], sizeof(paths[i]), "%s%s", dir, leaf[i]);
        ready = 1;                      /* two threads filling it write the same bytes */
    }
    return paths[which];
}
#define TILE_W 242
#define TILE_H 282
#define TILE_BYTES (TILE_W * TILE_H * 4)
#define TILE_NAME "im_media_main_overview_source_bt_ovg.bin"
#ifndef TILE_FILE
#define TILE_FILE "/opt/gresfiles/" TILE_NAME      /* host tests override both */
#endif
#define MAX_ART_BYTES (8u * 1024 * 1024)       /* encoded picture */
#define MAX_ART_PIXELS (8u * 1000 * 1000)      /* decoded picture */

/* ================= common ================= */

enum { ROLE_UNKNOWN, ROLE_OTHER, ROLE_PLAYER, ROLE_HMI };
static int g_role;

__attribute__((noinline)) static int role_detect(void) {
    char comm[32];
    int fd = open("/proc/self/comm", O_RDONLY | O_CLOEXEC), n;
    int role = ROLE_OTHER;
    if (fd >= 0) {
        n = read(fd, comm, sizeof(comm) - 1);
        close(fd);
        if (n > 0) {
            comm[n] = 0;
            if (comm[n - 1] == '\n') comm[n - 1] = 0;
            if (!strcmp(comm, "media_player")) role = ROLE_PLAYER;
            else if (!strcmp(comm, "hmi")) role = ROLE_HMI;
        }
    }
    g_role = role;
    return role;
}
static inline int role(void) { return g_role ? g_role : role_detect(); }

__attribute__((noinline, format(printf, 1, 2))) static void alog(const char *fmt, ...) {
    static int lines;
    char buf[320];
    struct timespec ts;
    va_list ap;
    int n, fd;
    if (lines >= 400) return;
    lines++;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    n = snprintf(buf, sizeof(buf), "[%ld.%03ld %s %d] ", (long)ts.tv_sec, ts.tv_nsec / 1000000,
                 g_role == ROLE_HMI ? "hmi" : "player", (int)getpid());
    va_start(ap, fmt);
    n += vsnprintf(buf + n, sizeof(buf) - n - 1, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(buf) - 2) n = sizeof(buf) - 2;
    buf[n++] = '\n';
    mkdir(af(AF_DIR), 0777);
    fd = open(af(AF_LOG), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0666);
    if (fd >= 0) { if (write(fd, buf, n) < 0) { /* nothing to do */ } close(fd); }
}

static long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000;
}

/* Read a whole file (at most max bytes). Returns malloc'd data or NULL. */
static uint8_t *read_file(const char *path, size_t max, size_t *len) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    struct stat st;
    uint8_t *buf;
    size_t got = 0;
    if (fd < 0) return NULL;
    if (fstat(fd, &st) || st.st_size <= 0 || (size_t)st.st_size > max || !(buf = malloc(st.st_size))) {
        close(fd); return NULL;
    }
    while (got < (size_t)st.st_size) {
        ssize_t n = read(fd, buf + got, st.st_size - got);
        if (n <= 0) break;
        got += n;
    }
    close(fd);
    if (got != (size_t)st.st_size) { free(buf); return NULL; }
    *len = got;
    return buf;
}

static int write_file_atomic(const char *path, const void *data, size_t len) {
    char tmp[96];
    int fd;
    snprintf(tmp, sizeof(tmp), "%s.%d.tmp", path, (int)getpid());
    unlink(tmp);
    fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) return -1;
    if (write(fd, data, len) != (ssize_t)len) { close(fd); unlink(tmp); return -1; }
    close(fd);
    if (rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}

/* ================= data half (media_player) ================= */

/* The stock tile: headerless PackBits RLE, RGBA8888, 242x282 (hmi 0x325728). */
static int load_stock_tile(uint8_t *out) {
    size_t len = 0, i = 0, o = 0;
    uint8_t *src = read_file(TILE_FILE, 1 << 20, &len);
    if (!src) return -1;
    while (o < TILE_BYTES && i < len) {
        unsigned c = src[i++];
        if (c & 0x80) {
            unsigned k, cnt = (c & 0x7f) + 1;
            if (i + 4 > len) break;
            for (k = 0; k < cnt && o + 4 <= TILE_BYTES; k++, o += 4) memcpy(out + o, src + i, 4);
            i += 4;
        } else {
            size_t n = (size_t)(c + 1) * 4;
            if (i + n > len) break;
            if (o + n > TILE_BYTES) n = TILE_BYTES - o;
            memcpy(out + o, src + i, n);
            i += n; o += n;
        }
    }
    free(src);
    if (o < TILE_BYTES) memset(out + o, 0, TILE_BYTES - o);
    return 0;
}

/* Average of the source block for destination pixel (dx,dy) of a dw x dh "cover" crop. */
static void sample_cover(const uint8_t *rgb, int w, int h, int dw, int dh, int dx, int dy, uint8_t *o) {
    /* crop the picture to the destination's aspect, centred */
    int cw = w, ch = h, cx, cy, x0, x1, y0, y1, x, y;
    unsigned r = 0, g = 0, b = 0, cnt = 0;
    if ((long)w * dh > (long)h * dw) cw = (int)((long)h * dw / dh); else ch = (int)((long)w * dh / dw);
    if (cw < 1) cw = 1;
    if (ch < 1) ch = 1;
    cx = (w - cw) / 2; cy = (h - ch) / 2;
    x0 = cx + (int)((long)dx * cw / dw); x1 = cx + (int)((long)(dx + 1) * cw / dw);
    y0 = cy + (int)((long)dy * ch / dh); y1 = cy + (int)((long)(dy + 1) * ch / dh);
    if (x1 <= x0) x1 = x0 + 1;
    if (y1 <= y0) y1 = y0 + 1;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    for (y = y0; y < y1; y++) {
        const uint8_t *s = rgb + ((size_t)y * w + x0) * 3;
        for (x = x0; x < x1; x++, s += 3) { r += s[0]; g += s[1]; b += s[2]; cnt++; }
    }
    if (!cnt) cnt = 1;
    o[0] = r / cnt; o[1] = g / cnt; o[2] = b / cnt;
}

/* Draw the picture into the tile: the face is the block of fully opaque pixels, filled
 * edge to edge (the stock tile's one-pixel grey frame is not kept: owner's choice,
 * 2026-12-16); the rows below it are the stock reflection, redrawn as the mirrored
 * bottom of the picture with the stock alpha. */
static void compose_tile(uint8_t *tile, const uint8_t *rgb, int w, int h) {
    int x0 = TILE_W, y0 = TILE_H, x1 = -1, y1 = -1, x, y, fw, fh;
    uint8_t *face;
    for (y = 0; y < TILE_H; y++)
        for (x = 0; x < TILE_W; x++)
            if (tile[(y * TILE_W + x) * 4 + 3] == 255) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
    if (x1 - x0 < 16 || y1 - y0 < 16) { x0 = 0; y0 = 0; x1 = TILE_W - 1; y1 = TILE_H - 1; }
    fw = x1 - x0 + 1; fh = y1 - y0 + 1;
    face = malloc((size_t)fw * fh * 3);
    if (!face) return;
    for (y = 0; y < fh; y++)
        for (x = 0; x < fw; x++) sample_cover(rgb, w, h, fw, fh, x, y, face + (y * fw + x) * 3);
    for (y = 0; y < fh; y++)
        for (x = 0; x < fw; x++) {
            uint8_t *d = tile + ((y0 + y) * TILE_W + x0 + x) * 4;
            memcpy(d, face + (y * fw + x) * 3, 3);
            d[3] = 255;
        }
    for (y = y1 + 1; y < TILE_H; y++) {               /* reflection: mirror about the face's bottom */
        int sy = fh - 1 - (y - (y1 + 1));
        if (sy < 0) break;
        for (x = 0; x < fw; x++) {
            uint8_t *d = tile + (y * TILE_W + x0 + x) * 4;
            if (d[3] == 0 || d[3] == 255) continue;   /* stock alpha decides where and how strong */
            memcpy(d, face + (sy * fw + x) * 3, 3);
        }
    }
    free(face);
}

/* gst 0.10, 32-bit: GstMiniObject is 16 bytes, then guint8 *data, guint size. */
struct gst_buffer_010 { void *g_class; int refcount; unsigned flags; void *reserved; uint8_t *data; unsigned size; };

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
static char *g_uri;                  /* this player's track */
static uint8_t *g_img;               /* copy of the embedded picture, not yet used */
static size_t g_img_len;
static int g_disc_done, g_worker, g_decided;   /* decided: 0 nothing, 1 "none" written, 2 picture written */
static long g_track_since;           /* when the track became known (ms) */
#define TAG_WAIT_MS 0                /* no wait for a tag picture: the file is read directly, see find_embedded() */

static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }

/* file:///a%20b/c.mp3 -> /a b/c.mp3; returns 0 if it is not a file URI */
static int uri_to_path(const char *uri, char *out, size_t outsz) {
    size_t o = 0;
    if (strncmp(uri, "file://", 7)) return 0;
    uri += 7;
    while (*uri && o + 1 < outsz) {
        if (uri[0] == '%' && hexv(uri[1]) >= 0 && hexv(uri[2]) >= 0) { out[o++] = hexv(uri[1]) * 16 + hexv(uri[2]); uri += 3; }
        else out[o++] = *uri++;
    }
    out[o] = 0;
    return o > 0;
}

/* ---- picture embedded in the file ----
 * Read straight from the file: in this firmware's playback pipeline the tag lists that
 * reach media_player carry no "image" tag (emulator, MP3 / M4A / FLAC with embedded
 * covers: only bitrate, codec, title and the like arrive), so the GStreamer route alone
 * finds nothing. Containers handled: ID3v2.2 / 2.3 / 2.4 (PIC / APIC), FLAC (PICTURE
 * block, also behind an ID3 tag), MP4 / M4A (moov.udta.meta.ilst.covr). Not handled:
 * Ogg (base64 METADATA_BLOCK_PICTURE comment), ASF / WMA (WM/Picture). */

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint32_t syncsafe(const uint8_t *p) { return (p[0] & 0x7fu) << 21 | (p[1] & 0x7fu) << 14 | (p[2] & 0x7fu) << 7 | (p[3] & 0x7fu); }

/* start of a JPEG or PNG inside buf, or NULL */
static const uint8_t *find_image_magic(const uint8_t *buf, size_t len) {
    size_t i;
    for (i = 0; i + 8 <= len; i++) {
        if (buf[i] == 0xff && buf[i + 1] == 0xd8 && buf[i + 2] == 0xff) return buf + i;
        if (buf[i] == 0x89 && !memcmp(buf + i + 1, "PNG\r\n\x1a\n", 7)) return buf + i;
    }
    return NULL;
}

static uint8_t *dup_bytes(const uint8_t *p, size_t n, size_t *len) {
    uint8_t *d = (n > 16 && n <= MAX_ART_BYTES) ? malloc(n) : NULL;
    if (d) { memcpy(d, p, n); *len = n; }
    return d;
}

/* remove ID3 unsynchronisation (FF 00 -> FF) in place; returns the new length */
static size_t id3_unsync(uint8_t *p, size_t n) {
    size_t i, o = 0;
    for (i = 0; i < n; i++) {
        p[o++] = p[i];
        if (p[i] == 0xff && i + 1 < n && p[i + 1] == 0) i++;
    }
    return o;
}

/* tag: the ID3v2 tag body (after the 10-byte header) */
static uint8_t *id3_picture(uint8_t *tag, size_t n, int ver, int flags, size_t *len) {
    size_t pos = 0;
    if (ver < 2 || ver > 4) return NULL;
    if ((flags & 0x80) && ver < 4) n = id3_unsync(tag, n);          /* whole tag unsynchronised */
    if ((flags & 0x40) && ver >= 3) {                               /* extended header */
        size_t ext = ver == 4 ? syncsafe(tag) : be32(tag) + 4;
        if (ext >= n) return NULL;
        pos = ext;
    }
    while (pos + (ver == 2 ? 6 : 10) <= n) {
        const uint8_t *h = tag + pos;
        size_t fsz, hdr = ver == 2 ? 6 : 10;
        int fflags = 0, pic;
        if (!h[0]) break;                                           /* padding */
        if (ver == 2) fsz = (size_t)h[3] << 16 | h[4] << 8 | h[5];
        else { fsz = ver == 4 ? syncsafe(h + 4) : be32(h + 4); fflags = h[9]; }
        if (fsz == 0 || pos + hdr + fsz > n) break;
        pic = ver == 2 ? !memcmp(h, "PIC", 3) : !memcmp(h, "APIC", 4);
        if (pic) {
            uint8_t *body = tag + pos + hdr;
            size_t bl = fsz;
            const uint8_t *img;
            if (ver == 4 && (fflags & 0x02)) bl = id3_unsync(body, bl);   /* frame unsynchronised */
            if (ver == 4 && (fflags & 0x01) && bl > 4) { body += 4; bl -= 4; }   /* data length indicator */
            img = find_image_magic(body, bl);                       /* skips encoding, MIME, type, description */
            if (img) return dup_bytes(img, bl - (img - body), len);
        }
        pos += hdr + fsz;
    }
    return NULL;
}

/* FLAC metadata blocks starting at file offset off (just after "fLaC") */
static uint8_t *flac_picture(int fd, off_t off, size_t *len) {
    uint8_t h[4];
    for (;;) {
        size_t bl;
        if (pread(fd, h, 4, off) != 4) return NULL;
        bl = (size_t)h[1] << 16 | h[2] << 8 | h[3];
        if ((h[0] & 0x7f) == 6 && bl > 32 && bl <= MAX_ART_BYTES + 4096) {
            uint8_t *b = malloc(bl), *out = NULL;
            if (b && pread(fd, b, bl, off + 4) == (ssize_t)bl) {
                size_t p = 4, ml, dl, il;
                ml = be32(b + p); p += 4 + ml;                      /* MIME type */
                if (p + 4 <= bl) {
                    dl = be32(b + p); p += 4 + dl + 16;             /* description, width, height, depth, colours */
                    if (p + 4 <= bl) {
                        il = be32(b + p); p += 4;
                        if (p + il <= bl) out = dup_bytes(b + p, il, len);
                    }
                }
            }
            free(b);
            if (out) return out;
        }
        if (h[0] & 0x80) return NULL;                               /* last block */
        off += 4 + bl;
    }
}

/* first child atom `name` inside buf; sets *alen to its payload length */
static const uint8_t *mp4_child(const uint8_t *buf, size_t len, const char *name, size_t *alen) {
    size_t pos = 0;
    while (pos + 8 <= len) {
        size_t sz = be32(buf + pos);
        if (sz < 8 || pos + sz > len) return NULL;
        if (!memcmp(buf + pos + 4, name, 4)) { *alen = sz - 8; return buf + pos + 8; }
        pos += sz;
    }
    return NULL;
}

static uint8_t *mp4_picture(int fd, off_t fsize, size_t *len) {
    off_t off = 0;
    uint8_t h[16];
    while (off + 8 <= fsize && pread(fd, h, 16, off) >= 8) {
        uint64_t sz = be32(h);
        size_t hdr = 8;
        if (sz == 1) { sz = (uint64_t)be32(h + 8) << 32 | be32(h + 12); hdr = 16; }
        else if (sz == 0) sz = fsize - off;
        if (sz < hdr) return NULL;
        if (!memcmp(h + 4, "moov", 4)) {
            size_t ml = sz - hdr, l;
            uint8_t *moov, *out = NULL;
            const uint8_t *p;
            if (ml > MAX_ART_BYTES + (4u << 20) || !(moov = malloc(ml))) return NULL;
            if (pread(fd, moov, ml, off + hdr) == (ssize_t)ml &&
                (p = mp4_child(moov, ml, "udta", &l)) && (p = mp4_child(p, l, "meta", &l)) && l > 4 &&
                (p = mp4_child(p + 4, l - 4, "ilst", &l)) && (p = mp4_child(p, l, "covr", &l)) &&
                (p = mp4_child(p, l, "data", &l)) && l > 8)
                out = dup_bytes(p + 8, l - 8, len);                 /* after type and locale */
            free(moov);
            return out;
        }
        off += sz;
    }
    return NULL;
}

/* The picture embedded in the track: malloc'd JPEG / PNG bytes, or NULL. */
static uint8_t *find_embedded(const char *path, size_t *len) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    uint8_t h[12], *out = NULL;
    struct stat st;
    off_t off = 0;
    if (fd < 0) return NULL;
    if (fstat(fd, &st) || pread(fd, h, 12, 0) != 12) { close(fd); return NULL; }
    if (!memcmp(h, "ID3", 3)) {
        size_t n = syncsafe(h + 6);
        if (n > 16 && n <= MAX_ART_BYTES + (1u << 20)) {
            uint8_t *tag = malloc(n);
            if (tag && pread(fd, tag, n, 10) == (ssize_t)n) out = id3_picture(tag, n, h[3], h[5], len);
            free(tag);
        }
        off = 10 + (off_t)n + ((h[5] & 0x10) ? 10 : 0);              /* footer */
        if (!out && pread(fd, h, 12, off) != 12) { close(fd); return NULL; }
    }
    if (!out && !memcmp(h, "fLaC", 4)) out = flac_picture(fd, off + 4, len);
    if (!out && !memcmp(h + 4, "ftyp", 4)) out = mp4_picture(fd, st.st_size, len);
    close(fd);
    return out;
}

/* A picture file next to the track: malloc'd contents, or NULL. */
static uint8_t *find_sidecar(const char *track, size_t *len, char *which, size_t whichsz) {
    static const char *const base[] = { "folder", "cover", "album", "front", "Folder", "Cover", "Album", "Front",
                                        "FOLDER", "COVER", "ALBUM", "FRONT" };
    static const char *const ext[] = { ".jpg", ".jpeg", ".png", ".JPG", ".JPEG", ".PNG" };
    char path[600];
    const char *slash = strrchr(track, '/');
    size_t dl, i, j;
    if (!slash) return NULL;
    dl = slash - track + 1;
    if (dl + 16 >= sizeof(path)) return NULL;
    memcpy(path, track, dl);
    for (i = 0; i < sizeof(base) / sizeof(base[0]); i++)
        for (j = 0; j < sizeof(ext) / sizeof(ext[0]); j++) {
            uint8_t *d;
            snprintf(path + dl, sizeof(path) - dl, "%s%s", base[i], ext[j]);
            d = read_file(path, MAX_ART_BYTES, len);
            if (d) { snprintf(which, whichsz, "%s", path + dl); return d; }
        }
    return NULL;
}

static void publish(int have) {
    char line[32];
    int n = snprintf(line, sizeof(line), "%d %d\n", have, (int)getpid());
    mkdir(af(AF_DIR), 0777);
    if (write_file_atomic(af(AF_NOW), line, n)) alog("cannot write %s: %s", af(AF_NOW), strerror(errno));
}

/* Decode data and write the tile. 0 on success. */
static int make_tile(const uint8_t *data, size_t len, const char *what) {
    int w = 0, h = 0, n = 0;
    uint8_t *rgb, *tile;
    long t0 = now_ms();
    if (!stbi_info_from_memory(data, (int)len, &w, &h, &n)) { alog("%s: not a picture (%s)", what, stbi_failure_reason()); return -1; }
    if (w < 8 || h < 8 || (unsigned long long)w * h > MAX_ART_PIXELS) { alog("%s: %dx%d not usable", what, w, h); return -1; }
    rgb = stbi_load_from_memory(data, (int)len, &w, &h, &n, 3);
    if (!rgb) { alog("%s: decode failed (%s)", what, stbi_failure_reason()); return -1; }
    tile = malloc(TILE_BYTES);
    if (!tile) { stbi_image_free(rgb); return -1; }
    if (load_stock_tile(tile)) {           /* no stock tile to draw into: a plain opaque one */
        int i;
        for (i = 0; i < TILE_W * TILE_H; i++) { tile[i * 4] = tile[i * 4 + 1] = tile[i * 4 + 2] = 40; tile[i * 4 + 3] = 255; }
    }
    compose_tile(tile, rgb, w, h);
    stbi_image_free(rgb);
    mkdir(af(AF_DIR), 0777);
    n = write_file_atomic(af(AF_TILE), tile, TILE_BYTES);
    free(tile);
    if (n) { alog("cannot write tile.rgba: %s", strerror(errno)); return -1; }
    alog("%s: %dx%d, %u bytes, tile written in %ld ms", what, w, h, (unsigned)len, now_ms() - t0);
    return 0;
}

static void *art_worker(void *arg) {
    (void)arg;
    for (;;) {
        uint8_t *img = NULL;
        size_t len = 0;
        char path[512], which[24];
        int disc, decided;
        pthread_mutex_lock(&g_lock);
        for (;;) {
            struct timespec ts;
            long left;
            if (g_img || (g_disc_done && !g_decided)) break;
            if (!g_track_since || g_decided) { pthread_cond_wait(&g_cond, &g_lock); continue; }
            left = g_track_since + TAG_WAIT_MS - now_ms();
            if (left <= 0) break;                     /* waited long enough for a tag picture */
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += left / 1000; ts.tv_nsec += (left % 1000) * 1000000L;
            if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
            pthread_cond_timedwait(&g_cond, &g_lock, &ts);
        }
        img = g_img; len = g_img_len; g_img = NULL;
        disc = g_disc_done || (g_track_since && now_ms() - g_track_since >= TAG_WAIT_MS);
        decided = g_decided;
        path[0] = 0;
        if (g_uri && !uri_to_path(g_uri, path, sizeof(path))) snprintf(path, sizeof(path), "%s", g_uri);
        pthread_mutex_unlock(&g_lock);

        if (img) {                                    /* embedded picture */
            if (decided != 2 && make_tile(img, len, "embedded picture") == 0) { publish(1); decided = 2; }
            free(img);
        }
        if (decided == 0 && path[0]) {                /* the track is known: look in the file itself */
            uint8_t *em = find_embedded(path, &len);
            if (em) {
                if (make_tile(em, len, "picture in the file") == 0) { publish(1); decided = 2; }
                free(em);
            }
        }
        if (decided == 0 && disc) {                   /* nothing embedded: look next to the track */
            decided = 1;
            if (path[0]) {
                uint8_t *sc = find_sidecar(path, &len, which, sizeof(which));
                if (sc) {
                    if (make_tile(sc, len, which) == 0) decided = 2;
                    free(sc);
                }
            }
            publish(decided == 2);
            if (decided == 1) alog("no picture for %s", path[0] ? path : "(unknown track)");
        }
        pthread_mutex_lock(&g_lock);
        if (decided > g_decided) g_decided = decided;
        pthread_mutex_unlock(&g_lock);
    }
    return NULL;
}

/* caller holds g_lock */
static void worker_start_locked(void) {
    pthread_t th;
    pthread_attr_t at;
    if (g_worker) return;
    g_worker = 1;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 256 * 1024);
    if (pthread_create(&th, &at, art_worker, NULL)) { g_worker = 0; alog("pthread_create: %s", strerror(errno)); }
    pthread_attr_destroy(&at);
}

__attribute__((noinline)) static void player_tags(const void *list) {
    static int (*get_buf)(const void *, const char *, unsigned, void **);
    static void (*unref)(void *);
    struct gst_buffer_010 *b = NULL;
    const char *tag = "image";
    if (!get_buf) get_buf = dlsym(RTLD_DEFAULT, "gst_tag_list_get_buffer_index");
    if (!unref) unref = dlsym(RTLD_DEFAULT, "gst_mini_object_unref");
    if (!get_buf || !unref || !list) return;
    {   /* debug: which tags came (a tag list is a GstStructure in gst 0.10); first few lists only */
        static int logged;
        static int (*n_fields)(const void *);
        static const char *(*nth)(const void *, unsigned);
        if (logged < 6 && access(af(AF_DEBUG), F_OK) == 0) {
            char names[200] = "";
            int i, n;
            if (!n_fields) n_fields = dlsym(RTLD_DEFAULT, "gst_structure_n_fields");
            if (!nth) nth = dlsym(RTLD_DEFAULT, "gst_structure_nth_field_name");
            n = n_fields && nth ? n_fields(list) : 0;
            for (i = 0; i < n && strlen(names) < sizeof(names) - 40; i++) {
                const char *nm = nth(list, i);
                snprintf(names + strlen(names), sizeof(names) - strlen(names), "%s%.30s", i ? " " : "", nm ? nm : "?");
            }
            logged++;
            alog("tags (%d): %s", n, names);
        }
    }
    if (!get_buf(list, tag, 0, (void **)&b) || !b) {
        tag = "preview-image"; b = NULL;
        if (!get_buf(list, tag, 0, (void **)&b) || !b) return;
    }
    if (b->data && b->size > 16 && b->size <= MAX_ART_BYTES) {
        pthread_mutex_lock(&g_lock);
        if (!g_img && g_decided == 0) {
            g_img = malloc(b->size);
            if (g_img) { memcpy(g_img, b->data, b->size); g_img_len = b->size; }
            worker_start_locked();
            pthread_cond_signal(&g_cond);
            alog("tag \"%s\": %u bytes", tag, b->size);
        }
        pthread_mutex_unlock(&g_lock);
    } else {
        alog("tag \"%s\": %u bytes, ignored", tag, b->size);
    }
    unref(b);
}

void gst_tag_list_foreach(const void *list, void *func, void *user_data) {
    static void (*real)(const void *, void *, void *);
    if (!real) real = dlsym(RTLD_NEXT, "gst_tag_list_foreach");
    if (real) real(list, func, user_data);
    if (role() == ROLE_PLAYER) player_tags(list);
}

/* The track: a file:// URI (from the discoverer) or a plain path (from g_filename_to_uri). */
__attribute__((noinline)) static void player_uri(const char *uri) {
    pthread_mutex_lock(&g_lock);
    if (!g_uri && uri && uri[0]) {
        g_uri = strdup(uri);
        g_track_since = now_ms();
        worker_start_locked();
        pthread_cond_signal(&g_cond);
        alog("track %s", uri);
    }
    pthread_mutex_unlock(&g_lock);
}

/* media_player turns the track's path into a URI with this for every format; the
 * discoverer (below) is only used for some. */
char *g_filename_to_uri(const char *filename, const char *hostname, void **error) {
    static char *(*real)(const char *, const char *, void **);
    if (!real) real = dlsym(RTLD_NEXT, "g_filename_to_uri");
    if (role() == ROLE_PLAYER && filename && filename[0] == '/') player_uri(filename);
    return real ? real(filename, hostname, error) : NULL;
}

__attribute__((noinline)) static void player_discovered(void) {
    pthread_mutex_lock(&g_lock);
    g_disc_done = 1;
    worker_start_locked();
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_lock);
}

void *gst_discoverer_discover_uri(void *disc, const char *uri, void **err) {
    static void *(*real)(void *, const char *, void **);
    void *info;
    if (!real) real = dlsym(RTLD_NEXT, "gst_discoverer_discover_uri");
    if (role() == ROLE_PLAYER) player_uri(uri);
    info = real ? real(disc, uri, err) : NULL;
    if (role() == ROLE_PLAYER) player_discovered();
    return info;
}

/* ================= display half (hmi) ================= */

#define GL_TEXTURE_2D 0x0DE1
#define GL_RGBA 0x1908
#define GL_UNSIGNED_BYTE 0x1401
#define GL_TEXTURE_BINDING_2D 0x8069
#define GL_UNPACK_ALIGNMENT 0x0CF5

static int g_debug;                  /* /tmp/albumart/debug exists: log more (checked in hmi_poll) */
static int dbg(void) { return g_debug; }
static unsigned g_tex;               /* the placeholder's GL texture, 0: not loaded */
static int g_expect;                 /* the placeholder file was just opened */
static uint8_t *g_orig, *g_art;      /* stock pixels, current cover tile */
static int g_art_on, g_art_pid, g_tex_dirty, g_shows_art;
static long g_dead_since;

static void (*real_glGetIntegerv)(unsigned, int *);
static void (*real_glBindTexture)(unsigned, unsigned);
static void (*real_glTexSubImage2D)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
static void (*real_glPixelStorei)(unsigned, int);

static int hmi_gl_ready(void) {
    if (!real_glGetIntegerv) real_glGetIntegerv = dlsym(RTLD_NEXT, "glGetIntegerv");
    if (!real_glBindTexture) real_glBindTexture = dlsym(RTLD_NEXT, "glBindTexture");
    if (!real_glTexSubImage2D) real_glTexSubImage2D = dlsym(RTLD_NEXT, "glTexSubImage2D");
    if (!real_glPixelStorei) real_glPixelStorei = dlsym(RTLD_NEXT, "glPixelStorei");
    return real_glGetIntegerv && real_glBindTexture && real_glTexSubImage2D && real_glPixelStorei;
}

FILE *fopen(const char *path, const char *mode) {
    static FILE *(*real)(const char *, const char *);
    if (!real) real = dlsym(RTLD_NEXT, "fopen");
    if (g_role == ROLE_HMI || (!g_role && role() == ROLE_HMI)) {
        size_t n = path ? strlen(path) : 0;
        g_expect = n >= sizeof(TILE_NAME) - 1 && !strcmp(path + n - (sizeof(TILE_NAME) - 1), TILE_NAME);
    }
    return real(path, mode);
}

/* The placeholder is being uploaded: remember its texture and stock pixels. Returns the
 * pixels to upload instead (the cover), or NULL to upload what hmi passed. */
__attribute__((noinline)) static const void *hmi_tile_upload(const void *pixels) {
    int bound = 0;
    g_expect = 0;
    if (!hmi_gl_ready()) return NULL;
    real_glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    if (bound <= 0) return NULL;
    if (!g_orig) g_orig = malloc(TILE_BYTES);
    if (!g_orig) return NULL;
    memcpy(g_orig, pixels, TILE_BYTES);
    g_tex = (unsigned)bound;
    g_shows_art = g_art_on && g_art;
    alog("placeholder texture %u loaded%s", g_tex, g_shows_art ? ", cover put in" : "");
    return g_shows_art ? g_art : NULL;
}

void glTexImage2D(unsigned target, int level, int ifmt, int w, int h, int border, unsigned fmt, unsigned type, const void *pixels) {
    static void (*real)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
    if (!real) real = dlsym(RTLD_NEXT, "glTexImage2D");
    if (g_expect && g_role == ROLE_HMI && target == GL_TEXTURE_2D && level == 0 && w == TILE_W && h == TILE_H &&
        fmt == GL_RGBA && type == GL_UNSIGNED_BYTE && pixels) {
        const void *alt = hmi_tile_upload(pixels);
        if (alt) pixels = alt;
    } else if (g_tex && g_role == ROLE_HMI && target == GL_TEXTURE_2D && hmi_gl_ready()) {
        /* hmi's texture cache may give the placeholder's texture name to another picture */
        int bound = 0;
        real_glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
        if ((unsigned)bound == g_tex) { alog("texture %u reused for a %dx%d picture", g_tex, w, h); g_tex = 0; g_shows_art = 0; }
    }
    real(target, level, ifmt, w, h, border, fmt, type, pixels);
}

void glDeleteTextures(int n, const unsigned *names) {
    static void (*real)(int, const unsigned *);
    int i;
    if (!real) real = dlsym(RTLD_NEXT, "glDeleteTextures");
    if (g_tex && names)
        for (i = 0; i < n; i++)
            if (names[i] == g_tex) { g_tex = 0; g_shows_art = 0; alog("placeholder texture deleted"); }
    real(n, names);
}

/* hmi redraws only what it thinks changed, so new texture pixels alone do not show until
 * something else repaints the tile. The tile is the state node 0x3000c5e of the media
 * page (state slot 3166): SD is child 6, USB child 7, Bluetooth 0, iPod 4, all the same
 * placeholder file; child 2 also uses that file and no source selects it. Selecting
 * child 2 makes hmi repaint the tile (hmi draws into a frame-sized FBO that it keeps
 * between frames and only repaints changed rectangles of); one frame later the child
 * that was selected before is selected again. Doing both in the same frame does not
 * work: the dirty bit is set, but the tile is not repainted (emulator, run art3), so
 * hmi evidently looks at what the selection is, not only at the bit. The setter is hmi's
 * own:
 *     hmi_wrapper_igdt_set_state(tag, child)   0x616a8
 *       locks the IGDT mutex 0xa0fa40 (recursive, so this is safe on the render thread),
 *       calls 0x320f5c -> 0x322900, unlocks
 *     selected child per state slot: u16 table at 0xc524b8
 * These are fixed addresses of one hmi build (stock 5532 and 5624 opt/hmi are the same
 * file, sha256 44ccad42...), so nothing is called unless the first instructions at
 * 0x616a8 and 0x322900 are the expected ones. Without the nudge the cover appears at the
 * next repaint of the tile (page change, source change). */
#define HMI_SET_STATE_WRAPPER 0x616a8u
#define HMI_SET_STATE 0x322900u
#define HMI_STATE_TABLE 0xc524b8u
#define HMI_TILE_TAG 0x03000c5eu
#define HMI_TILE_SLOT 3166
static int g_nudge_ok = -1;          /* -1 not checked */
static int g_nudge_due;              /* 1: select child 2 now; 2: select g_nudge_child again */
static unsigned g_nudge_child;

static int addr_readable(uintptr_t a, size_t n) {
    /* write() fails with EFAULT on an unmapped address instead of faulting */
    int fd = open("/dev/null", O_WRONLY | O_CLOEXEC), ok;
    if (fd < 0) return 0;
    ok = write(fd, (const void *)a, n) == (ssize_t)n;
    close(fd);
    return ok;
}

__attribute__((noinline)) static void hmi_nudge(void) {
    static const uint32_t sig_wrapper[4] = { 0xe92d4038, 0xe1a05000, 0xe1a04001, 0xeb0afef9 };
    static const uint32_t sig_set[4] = { 0xe200340f, 0xe3530403, 0xe92d0030, 0x159f0078 };
    int (*set_state)(uint32_t, unsigned) = (int (*)(uint32_t, unsigned))(uintptr_t)HMI_SET_STATE_WRAPPER;
    volatile uint16_t *sel = (volatile uint16_t *)(uintptr_t)(HMI_STATE_TABLE + HMI_TILE_SLOT * 2);
    unsigned cur;
    int phase = g_nudge_due;
    g_nudge_due = 0;
    if (g_nudge_ok < 0) {
        g_nudge_ok = addr_readable(HMI_SET_STATE_WRAPPER, 16) && addr_readable(HMI_SET_STATE, 16) &&
                     !memcmp((const void *)(uintptr_t)HMI_SET_STATE_WRAPPER, sig_wrapper, 16) &&
                     !memcmp((const void *)(uintptr_t)HMI_SET_STATE, sig_set, 16) &&
                     addr_readable((uintptr_t)sel, 2);
        alog("repaint nudge %s", g_nudge_ok ? "available" : "not available for this hmi build");
    }
    if (!g_nudge_ok) return;
    cur = *sel;
    if (phase == 2) {                                           /* a frame later: back to the real child */
        if (cur == 2) {                                         /* unless hmi selected something itself meanwhile */
            int r = set_state(HMI_TILE_TAG, g_nudge_child);
            if (dbg()) alog("nudge: tile state back to %u (%d)", g_nudge_child, r);
        }
        return;
    }
    if (cur != 0 && cur != 4 && cur != 6 && cur != 7) {         /* the tile is not showing the placeholder */
        if (dbg()) alog("nudge skipped: tile state %u", cur);
        return;
    }
    g_nudge_child = cur;
    {
        int r = set_state(HMI_TILE_TAG, 2);
        if (dbg()) alog("nudge: tile state %u -> 2 (%d)", cur, r);
    }
    g_nudge_due = 2;
}

/* Is the player process still running? A player that has exited can stay in the process
 * table as a zombie until its parent collects it (seen in the emulator after playback
 * stopped), and kill(pid, 0) still succeeds on a zombie, so read its state instead. */
static int player_alive(int pid) {
    char path[32], buf[128], *p;
    int fd, n;
    snprintf(path, sizeof(path), "/proc/%d/stat", pid);
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return 0;
    buf[n] = 0;
    p = strrchr(buf, ')');                    /* "pid (comm) S ..." */
    return p && p[1] == ' ' && p[2] != 'Z' && p[2] != 'X';
}

/* every ~300 ms: follow <dir>/now */
__attribute__((noinline)) static void hmi_poll(void) {
    static time_t last_mtime;
    static long last_nsec;
    static ino_t last_ino;
    struct stat st;
    g_debug = access(af(AF_DEBUG), F_OK) == 0;
    if (stat(af(AF_NOW), &st) == 0 &&
        (st.st_mtime != last_mtime || st.st_mtim.tv_nsec != last_nsec || st.st_ino != last_ino)) {
        char line[32];
        int fd = open(af(AF_NOW), O_RDONLY | O_CLOEXEC), n = 0, have = 0, pid = 0;
        last_mtime = st.st_mtime; last_nsec = st.st_mtim.tv_nsec; last_ino = st.st_ino;
        if (fd >= 0) { n = read(fd, line, sizeof(line) - 1); close(fd); }
        if (n > 0) { line[n] = 0; sscanf(line, "%d %d", &have, &pid); }
        if (have && pid > 0) {
            size_t len = 0;
            uint8_t *t = read_file(af(AF_TILE), TILE_BYTES, &len);
            if (t && len == TILE_BYTES) {
                free(g_art);
                g_art = t; g_art_on = 1; g_art_pid = pid; g_dead_since = 0; g_tex_dirty = 1;
                alog("cover from player %d", pid);
            } else {
                free(t);
                alog("tile.rgba unreadable");
            }
        } else if (g_art_on) {
            g_art_on = 0; g_tex_dirty = 1;
            alog("player %d: no picture", pid);
        }
    }
    /* the cover belongs to a player process: when that is gone (stop, other source),
     * wait a little for the next track's player, then go back to the stock tile */
    if (g_art_on && g_art_pid > 0 && !player_alive(g_art_pid)) {
        long t = now_ms();
        if (!g_dead_since) g_dead_since = t;
        else if (t - g_dead_since > 4000) { g_art_on = 0; g_tex_dirty = 1; alog("player %d gone: stock tile", g_art_pid); }
    } else {
        g_dead_since = 0;
    }
}

static int g_dbg_scissor;            /* log this many glScissor calls */

void glScissor(int x, int y, int w, int h) {
    static void (*real)(int, int, int, int);
    if (!real) real = dlsym(RTLD_NEXT, "glScissor");
    if (g_dbg_scissor > 0 && g_role == ROLE_HMI) { g_dbg_scissor--; alog("glScissor %d,%d %dx%d", x, y, w, h); }
    real(x, y, w, h);
}

__attribute__((noinline)) static void hmi_frame(void) {
    static long last_poll, frames, last_report;
    long t = now_ms();
    frames++;
    if (dbg() && t - last_report >= 5000) { alog("%ld frames in the last %ld ms", frames, t - last_report); frames = 0; last_report = t; }
    if (t - last_poll >= 300) { last_poll = t; hmi_poll(); }
    if (g_tex_dirty && g_tex && g_orig && hmi_gl_ready()) {
        int want = g_art_on && g_art;
        if (want || g_shows_art) {
            int prev = 0, align = 4;
            real_glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev);
            real_glGetIntegerv(GL_UNPACK_ALIGNMENT, &align);
            real_glBindTexture(GL_TEXTURE_2D, g_tex);
            real_glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            real_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, TILE_W, TILE_H, GL_RGBA, GL_UNSIGNED_BYTE, want ? g_art : g_orig);
            real_glPixelStorei(GL_UNPACK_ALIGNMENT, align);
            real_glBindTexture(GL_TEXTURE_2D, (unsigned)prev);
            g_shows_art = want;
            g_nudge_due = 1;
            if (dbg()) g_dbg_scissor = 40;
            alog("texture %u: %s", g_tex, want ? "cover" : "stock tile");
        }
        g_tex_dirty = 0;
    }
    if (g_nudge_due) hmi_nudge();
}

unsigned eglSwapBuffers(void *dpy, void *surface) {
    static unsigned (*real)(void *, void *);
    if (!real) real = dlsym(RTLD_NEXT, "eglSwapBuffers");
    if (g_role == ROLE_HMI) hmi_frame();
    return real(dpy, surface);
}
