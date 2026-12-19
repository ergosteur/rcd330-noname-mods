/* hb_launcher: homebrew launcher prototype (key chord -> touch menu on the framebuffer).
 *
 *   hb_launcher [--keys A,B] [--hold MS] [--idle S] [--close-keys LIST|none]
 *               [--ctl-hide MS] [--no-overlay] [--app] [--once] [--no-memcheck] [--dump DIR] [--probe]
 *   hb_launcher --annexb FILE.mp4      (H.264 track as a byte stream to stdout, hb_mp4.h)
 *   hb_launcher --avi FILE.mp4         (the same track as a video-only AVI stream, one chunk per frame)
 *
 * A separate process (static, not registered with pwr_agent, so it is not health
 * monitored). It listens on the unix datagram socket /tmp/hb_keys.sock for the key
 * records hb_tap forwards from opt/hmi. When both chord keys (default 3 and 5: PHONE
 * and SETUP on a PQ unit; the codes differ per platform, see docs/homebrew-launcher.md)
 * have been down together for --hold ms (default 2000), it opens a session:
 *
 *   - saves the visible screen and draws its own pages straight to /dev/fb0
 *   - takes the touchscreen exclusively (EVIOCGRAB on /dev/event1), so opt/hmi gets no
 *     touches while the session is open; the kernel drops the grab if this process dies
 *   - menu (top to bottom): Files (browse the drives and the system, open pictures and
 *     text files; pictures open in the image viewer from here — previous/next, rotate,
 *     zoom and drag to pan, controls hide after --ctl-hide ms), Apps (run an executable
 *     from a drive under homebrew/apps/<name>/, see launch_app and
 *     docs/running-homebrew-apps.md), Network, Media test, System info (reports shown on
 *     screen and saved to homebrew/reports/ on the card), Environment dump to USB
 *     (runs /opt/hb_envdump.sh --now), Display test card. (No standalone Image viewer
 *     entry: pictures are opened from Files.)
 *
 * --app runs the session straight away (no chord wait) with keys read from /dev/event0
 *   directly: this is how a copy of the launcher on a drive is run by another launcher's
 *   app loader, so launcher changes can be tried without reflashing.
 *   - ends on the back button of the menu, on the chord again, when a function key
 *     (--close-keys, default 1,2,3,4,5,10) pressed during the session is released, or
 *     after --idle seconds without a touch (default 0 = never; the menu stays up until
 *     Back or a close key), then puts the saved screen back and releases the touchscreen.
 *     The tuning dial
 *     (press = code 6) and the volume knob never close it.
 *
 * Screen, touch, text and the stock-look widgets are in hb_ui.h (shared with other
 * homebrew programs). The pages copy the stock UI's look and use the unit's own font,
 * loaded at run time from /opt/gresfiles/.
 *
 * --once draws the test card for 6 s and exits (no keys or touch needed).
 * --dump DIR renders the pages to PPM files without a framebuffer (layout preview).
 * --probe prints what the framebuffers and input devices report (read only; used by
 *   hb_envdump.sh).
 * Image formats: BMP (24/32 bit, uncompressed) built in; JPEG and PNG when built with
 * -DHB_HAVE_STB and stb_image.h (tools/homebrew/fetch_stb.sh).
 *
 * Log: stderr and /dev/shm/hb.log (/tmp/hb.log where there is no /dev/shm).
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <math.h>
#include <poll.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>

#ifdef HB_HAVE_STB
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_GIF
#define STBI_NO_PSD
#define STBI_NO_PIC
#define STBI_NO_PNM
#define STBI_NO_TGA
#include "stb_image.h"
#endif

#ifdef HB_HAVE_JPEGTURBO
#include <setjmp.h>
#include <jpeglib.h>
#endif

#define HB_SOCK "/tmp/hb_keys.sock"
#define SD_ROOT "/tmp/race/mount/base/0_0"   /* where the unit mounts the SD card */
#define MAX_PIXELS (40u * 1000 * 1000)   /* hard cap on decoded image size */
#define MAX_IMAGES 256
#define ZPIX_MAX 3456000u                 /* viewer's kept copy: 2400x1440 pixels */

#include "hb_ui.h"
#include "hb_probe.h"
#include "hb_mp4.h"

/* ================= images ================= */

struct image { int w, h; uint8_t *rgb; };   /* 3 bytes per pixel, top-down */

/* Is there room to decode a w x h picture? bpp10 is the decoder's peak memory in tenths
 * of a byte per pixel: 30 for BMP (the RGB result only), 45 for JPEG (stb_image keeps
 * the Y/Cb/Cr planes next to the RGB result), 80 for PNG (inflated data plus result).
 * Allowed when that fits in half of MemFree. Cached is not counted (in the emulator the
 * root filesystem lives in RAM and shows up there without being reclaimable), and not
 * all of MemFree is usable: with 148 MB free the kernel's OOM killer fired when a 24 MP
 * JPEG decode reached 116 MB (run photos4). --no-memcheck skips this check; the decode
 * runs in a child process either way (see viewer_load). */
static int g_no_memcheck;
static int image_fits(int w, int h, int bpp10, char *err, size_t errsz) {
    unsigned long long px_ = (unsigned long long)w * h, avail = 0;
    unsigned long long need = px_ * bpp10 / 10 + (px_ < ZPIX_MAX ? px_ : ZPIX_MAX) * 3;   /* decoder + kept copy */
    char ln[96];
    FILE *fp;
    if (w <= 0 || h <= 0 || (unsigned long long)w * h > MAX_PIXELS) {
        snprintf(err, errsz, "too large (%dx%d)", w, h); return 0;
    }
    fp = fopen("/proc/meminfo", "r");
    if (!fp) return 1;
    while (fgets(ln, sizeof(ln), fp)) {
        unsigned long kb;
        if (sscanf(ln, "MemFree: %lu", &kb) == 1) avail = (unsigned long long)kb * 1024;
    }
    fclose(fp);
    if (!g_no_memcheck && need > avail / 2) {
        snprintf(err, errsz, "too large for free memory: %dx%d needs %llu MB, %llu MB free",
                 w, h, need >> 20, avail >> 20);
        return 0;
    }
    return 1;
}

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static int load_bmp(const char *path, struct image *im, char *err, size_t errsz) {
    uint8_t hdr[54], *row;
    FILE *fp = fopen(path, "rb");
    int w, h, bpp, comp, topdown = 0, y, x;
    size_t stride;
    uint32_t off;
    if (!fp) { snprintf(err, errsz, "%s", strerror(errno)); return -1; }
    if (fread(hdr, 1, 54, fp) != 54 || hdr[0] != 'B' || hdr[1] != 'M') {
        snprintf(err, errsz, "not a BMP file"); fclose(fp); return -1;
    }
    off = rd32(hdr + 10); w = (int32_t)rd32(hdr + 18); h = (int32_t)rd32(hdr + 22);
    bpp = hdr[28] | hdr[29] << 8; comp = rd32(hdr + 30);
    if (h < 0) { h = -h; topdown = 1; }
    if ((bpp != 24 && bpp != 32) || (comp != 0 && comp != 3) || w <= 0 || h <= 0) {
        snprintf(err, errsz, "unsupported BMP (%d bit, compression %d)", bpp, comp);
        fclose(fp); return -1;
    }
    if (!image_fits(w, h, 30, err, errsz)) { fclose(fp); return -1; }
    stride = ((size_t)w * bpp + 31) / 32 * 4;
    im->rgb = malloc((size_t)w * h * 3);
    row = malloc(stride);
    if (!im->rgb || !row) { snprintf(err, errsz, "out of memory"); free(im->rgb); free(row); fclose(fp); return -1; }
    fseek(fp, off, SEEK_SET);
    for (y = 0; y < h; y++) {
        uint8_t *d = im->rgb + (size_t)(topdown ? y : h - 1 - y) * w * 3;
        if (fread(row, 1, stride, fp) != stride) {
            snprintf(err, errsz, "truncated file"); free(im->rgb); free(row); fclose(fp); return -1;
        }
        for (x = 0; x < w; x++) {
            const uint8_t *s = row + (size_t)x * (bpp / 8);
            d[x * 3] = s[2]; d[x * 3 + 1] = s[1]; d[x * 3 + 2] = s[0];
        }
    }
    free(row); fclose(fp);
    im->w = w; im->h = h;
    return 0;
}

static int has_ext(const char *name, const char *ext) {
    size_t n = strlen(name), e = strlen(ext);
    return n > e && !strcasecmp(name + n - e, ext);
}

static int image_supported(const char *name) {
    if (has_ext(name, ".bmp")) return 1;
#if defined(HB_HAVE_JPEGTURBO)
    if (has_ext(name, ".jpg") || has_ext(name, ".jpeg")) return 1;
#endif
#ifdef HB_HAVE_STB
    if (has_ext(name, ".jpg") || has_ext(name, ".jpeg") || has_ext(name, ".png")) return 1;
#endif
    return 0;
}

#ifdef HB_HAVE_JPEGTURBO
/* JPEG via libjpeg-turbo, decoding at a reduced scale (1/2, 1/4, 1/8) so a big camera
 * photo is never decoded at full resolution: the IDCT work drops with the scale, and the
 * result is already near the 800x480 screen size, so scale_image has little left to do.
 * Handles baseline and progressive, any chroma subsampling (unlike the i.MX6 VPU, which
 * is 4:2:0/4:2:2 only and cannot allocate framebuffers for a 12 MP image). */
struct hb_jpg_err { struct jpeg_error_mgr pub; jmp_buf jb; };
static void hb_jpg_exit(j_common_ptr c) { longjmp(((struct hb_jpg_err *)c->err)->jb, 1); }
static int load_jpeg_turbo(const char *path, struct image *im, char *err, size_t errsz) {
    FILE *fp = fopen(path, "rb");
    struct jpeg_decompress_struct cinfo;
    struct hb_jpg_err jerr;
    unsigned num = 8;                            /* libjpeg-turbo scales by num/8 */
    im->rgb = NULL;
    if (!fp) { snprintf(err, errsz, "%s", strerror(errno)); return -1; }
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = hb_jpg_exit;
    if (setjmp(jerr.jb)) {                       /* libjpeg fatal error lands here */
        char m[JMSG_LENGTH_MAX];
        (*cinfo.err->format_message)((j_common_ptr)&cinfo, m);
        snprintf(err, errsz, "%s", m);
        jpeg_destroy_decompress(&cinfo); fclose(fp);
        free(im->rgb); im->rgb = NULL; return -1;
    }
    jpeg_create_decompress(&cinfo);
    jpeg_stdio_src(&cinfo, fp);
    jpeg_read_header(&cinfo, TRUE);
    if ((unsigned long long)cinfo.image_width * cinfo.image_height > MAX_PIXELS) {
        snprintf(err, errsz, "too large (%ux%u)", cinfo.image_width, cinfo.image_height);
        jpeg_destroy_decompress(&cinfo); fclose(fp); return -1;
    }
    /* Downscale big photos to about 1024 px on the long edge (libjpeg-turbo scales by any
     * M/8, so this lands close, not just at powers of two): enough for the 800x480 screen
     * and for the viewer's zoom/pan, without decoding full resolution. Small pictures
     * (long edge <= 1024) are decoded 1:1 (num = 8). */
    {
        unsigned long md = cinfo.image_width > cinfo.image_height ? cinfo.image_width : cinfo.image_height;
        if (md > 1024) { num = (unsigned)((1024UL * 8 + md / 2) / md); if (num < 1) num = 1; if (num > 8) num = 8; }
    }
    cinfo.scale_num = num; cinfo.scale_denom = 8;
    cinfo.out_color_space = JCS_RGB;             /* 3 bytes/pixel, matches struct image */
    cinfo.dct_method = JDCT_ISLOW;               /* has the scaled IDCTs for every M/8 (IFAST only 1/2/4/8) */
    jpeg_start_decompress(&cinfo);
    if (cinfo.output_components != 3) { snprintf(err, errsz, "unexpected %d components", cinfo.output_components);
        jpeg_destroy_decompress(&cinfo); fclose(fp); return -1; }
    if (!image_fits((int)cinfo.output_width, (int)cinfo.output_height, 30, err, errsz)) {
        jpeg_destroy_decompress(&cinfo); fclose(fp); return -1;
    }
    im->w = (int)cinfo.output_width; im->h = (int)cinfo.output_height;
    im->rgb = malloc((size_t)im->w * im->h * 3);
    if (!im->rgb) { snprintf(err, errsz, "out of memory"); jpeg_destroy_decompress(&cinfo); fclose(fp); return -1; }
    while (cinfo.output_scanline < cinfo.output_height) {
        unsigned char *row = im->rgb + (size_t)cinfo.output_scanline * im->w * 3;
        jpeg_read_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    fclose(fp);
    return 0;
}
#endif

static int load_image(const char *path, struct image *im, char *err, size_t errsz) {
#ifdef HB_HAVE_JPEGTURBO
    if (has_ext(path, ".jpg") || has_ext(path, ".jpeg")) return load_jpeg_turbo(path, im, err, errsz);
#endif
#ifdef HB_HAVE_STB
    if (!has_ext(path, ".bmp")) {
        int w, h, n;
        if (!stbi_info(path, &w, &h, &n)) { snprintf(err, errsz, "%s", stbi_failure_reason()); return -1; }
        if (!image_fits(w, h, has_ext(path, ".png") ? 80 : 45, err, errsz)) return -1;
        im->rgb = stbi_load(path, &w, &h, &n, 3);
        if (!im->rgb) { snprintf(err, errsz, "%s", stbi_failure_reason()); return -1; }
        im->w = w; im->h = h;
        return 0;
    }
#endif
    if (has_ext(path, ".bmp")) return load_bmp(path, im, err, errsz);
    snprintf(err, errsz, "format not built in");
    return -1;
}

/* Scale im to dw x dh into dst (3 bytes per pixel), averaging source blocks. */
static void scale_image(uint8_t *dst, int dw, int dh, const struct image *im) {
    int dx, dy;
    for (dy = 0; dy < dh; dy++) {
        int y0 = (int)((long long)dy * im->h / dh), y1 = (int)((long long)(dy + 1) * im->h / dh);
        uint8_t *d = dst + (size_t)dy * dw * 3;
        if (y1 <= y0) y1 = y0 + 1;
        for (dx = 0; dx < dw; dx++, d += 3) {
            int x0 = (int)((long long)dx * im->w / dw), x1 = (int)((long long)(dx + 1) * im->w / dw);
            unsigned r = 0, g = 0, b = 0, cnt;
            int x, y;
            if (x1 <= x0) x1 = x0 + 1;
            for (y = y0; y < y1; y++) {
                const uint8_t *s = im->rgb + ((size_t)y * im->w + x0) * 3;
                for (x = x0; x < x1; x++, s += 3) { r += s[0]; g += s[1]; b += s[2]; }
            }
            cnt = (unsigned)(x1 - x0) * (y1 - y0);
            d[0] = r / cnt; d[1] = g / cnt; d[2] = b / cnt;
        }
    }
}

/* Quarter turns clockwise needed to show a JPEG upright, from the Exif orientation tag
 * (0x0112) in the first 64 KiB: 6 -> 1, 3 -> 2, 8 -> 3, anything else (including the
 * mirrored values 2, 4, 5, 7) -> 0. */
static int exif_rotation(const char *path) {
    static uint8_t b[65536];
    FILE *fp = fopen(path, "rb");
    size_t n, i = 2;
    if (!fp) return 0;
    n = fread(b, 1, sizeof(b), fp);
    fclose(fp);
    if (n < 4 || b[0] != 0xff || b[1] != 0xd8) return 0;
    while (i + 4 <= n && b[i] == 0xff) {
        unsigned m = b[i + 1], len = b[i + 2] << 8 | b[i + 3];
        if (m == 0xda || m == 0xd9 || len < 2) break;
        if (m == 0xe1 && i + 18 <= n && !memcmp(b + i + 4, "Exif\0\0", 6)) {
            const uint8_t *t = b + i + 10;
            size_t tl = n - (i + 10), k;
            int le = t[0] == 'I';
            unsigned off, cnt;
#define X16(q) (le ? (unsigned)((q)[0] | (q)[1] << 8) : (unsigned)((q)[0] << 8 | (q)[1]))
#define X32(q) (le ? X16(q) | X16((q) + 2) << 16 : X16(q) << 16 | X16((q) + 2))
            if (len - 8 < tl) tl = len - 8;
            if (tl < 8) return 0;
            off = X32(t + 4);
            if (off > tl || off + 2 > tl) return 0;
            cnt = X16(t + off);
            for (k = 0; k < cnt && off + 2 + (k + 1) * 12 <= tl; k++) {
                const uint8_t *e = t + off + 2 + k * 12;
                if (X16(e) == 0x0112) {
                    unsigned v = X16(e + 8);
                    return v == 6 ? 1 : v == 3 ? 2 : v == 8 ? 3 : 0;
                }
            }
#undef X16
#undef X32
            return 0;
        }
        i += 2 + len;
    }
    return 0;
}

/* ================= drives =================
 * The homebrew/ folder may be on a USB drive, on the SD card, or on both. Drives are
 * the mounted file systems whose device is /dev/sd* (USB, listed first) or /dev/mmcblk*
 * (SD), read from /proc/mounts; SD_ROOT is added if it is a directory that list missed. */
struct drive { char mnt[96]; char label[8]; };
#define MAX_DRIVES 8
static struct drive g_drv[MAX_DRIVES];
static int g_ndrv;

static void drives_scan(void) {
    FILE *fp = fopen("/proc/mounts", "r");
    char ln[400], dev[128], mnt[160];
    struct stat st;
    int pass, i, nusb = 0, nsd = 0;
    g_ndrv = 0;
    for (pass = 0; pass < 2 && fp; pass++) {          /* pass 0: USB, pass 1: SD */
        rewind(fp);
        while (fgets(ln, sizeof(ln), fp) && g_ndrv < MAX_DRIVES) {
            int usb;
            if (sscanf(ln, "%127s %159s", dev, mnt) != 2) continue;
            usb = !strncmp(dev, "/dev/sd", 7);
            if (!usb && strncmp(dev, "/dev/mmcblk", 11)) continue;
            if (usb != (pass == 0) || strlen(mnt) >= sizeof(g_drv[0].mnt)) continue;
            for (i = 0; i < g_ndrv && strcmp(g_drv[i].mnt, mnt); i++) ;
            if (i < g_ndrv) continue;
            strcpy(g_drv[g_ndrv].mnt, mnt);
            if (usb) { nusb++; if (nusb > 1) snprintf(g_drv[g_ndrv].label, sizeof(g_drv[0].label), "USB%d", nusb); else strcpy(g_drv[g_ndrv].label, "USB"); }
            else { nsd++; if (nsd > 1) snprintf(g_drv[g_ndrv].label, sizeof(g_drv[0].label), "SD%d", nsd); else strcpy(g_drv[g_ndrv].label, "SD"); }
            g_ndrv++;
        }
    }
    if (fp) fclose(fp);
    for (i = 0; i < g_ndrv && strcmp(g_drv[i].mnt, SD_ROOT); i++) ;
    if (i == g_ndrv && g_ndrv < MAX_DRIVES && !stat(SD_ROOT, &st) && S_ISDIR(st.st_mode)) {
        strcpy(g_drv[g_ndrv].mnt, SD_ROOT);
        strcpy(g_drv[g_ndrv].label, "SD");
        g_ndrv++;
    }
}

/* ================= pages ================= */

enum { PAGE_MENU, PAGE_VIEWER, PAGE_CARD, PAGE_REPORTS, PAGE_TEXT, PAGE_EXIT, PAGE_FILES, PAGE_MEDIA, PAGE_VPLAY, PAGE_APPS };

static const char *const main_items[] = { "Files", "Apps", "Network (USB Ethernet, SSH)", "Media test",
    "System info", "Environment dump to USB", "Display test card" };   /* later items go on the menu's second page */
static char g_main_title[48] = "Homebrew";    /* plus the firmware label and build, set when a session opens */
static struct list main_list = { g_main_title, 7, 0, main_items };

/* ---- app loader ----
 * Programs on a drive under homebrew/apps/<name>/: an executable "app" plus an optional
 * "app.ini" (name=, args=, env=) and the app's own data. Selecting one copies the
 * executable to tmpfs (media_tmp()/hbapp), runs it as its own process group with the
 * screen and touchscreen handed over (as media_run hands the overlay to the video sink),
 * and restores the session when it ends. See docs/running-homebrew-apps.md. */
#define APP_MAX 64
static char g_app_name[APP_MAX][48];
static char g_app_dir[APP_MAX][320];
static const char *g_app_items[APP_MAX];
static int g_napp;
static char g_apps_status[160];
static struct list app_list = { "Apps", 0, 0, g_app_items };
static void apps_scan(void);
static int launch_app(int i);

/* Media test (diagnostic, see the section before session()): a video file opened in the
 * file browser gets the list of ways to run it. */
enum { MV_BOTH_FG, MV_VIDEO_FG, MV_AUDIO, MV_SW_FG, MV_DEC_HW, MV_DEC_SW, MV_BOTH_BG, MV_N, MV_TONE, MV_TONE_APLAY, MV_TONE_DEFAULT, MV_TONE_ALL };
static const char *const mv_items[MV_N] = {
    "Video and sound, overlay plane", "Video only, overlay plane", "Sound only",
    "Software decode, video and sound",
    "Decode speed, hardware, no picture", "Decode speed, software, no picture",
    "Video and sound, main plane" };
static char g_mv_path[640], g_mv_title[40] = "Video";
static int g_mv_back = PAGE_FILES;            /* page the variants list's back button returns to */
static char g_mv_adev[48];                    /* sound device of the last run */
static struct list mv_list = { g_mv_title, MV_N, 0, mv_items };
/* Sound output for the media test, chosen in its menu (the fourth row; each tap takes
 * the next one; it replaces the former "Tone, default output, aplay" row, which is now
 * the choice "default" followed by a tone row). "automatic" = the first line of homebrew/audio_device on a drive, else
 * plughw:0,2 (see media_run). The choice lasts until the launcher process
 * ends; nothing is written to the unit. The streams are the playback streams of the
 * unit's two sound cards, as in "Tone on each output in turn". */
static const char *const adev_choices[] = { "", "plughw:1,1", "plughw:0,1", "plughw:0,2", "plughw:0,0", "plughw:0,3", "plughw:0,4", "plughw:1,2", "default" };
static int g_adev_choice;
static char g_adev_row[64] = "Sound output: automatic";
/* Play mode for a video opened in the file browser, chosen in the Media test menu (the
 * third row; each tap takes the next one; it replaces the former "Tone, media output,
 * aplay" row). The folder modes run over the video files of the folder the opened file
 * is in, in the file list's order (see video_play_from). Like the sound output, the
 * choice lasts until the launcher process ends. */
enum { PM_ONE, PM_REP1, PM_ALL, PM_REPALL, PM_SHUFFLE, PM_N };
static const char *const pm_names[PM_N] = { "one file", "repeat one file", "folder", "repeat folder", "shuffle folder" };
static int g_pm;
static char g_pm_row[48] = "Play mode: one file";
static char g_mv_seq[120];                    /* "File 3 of 12, ..." line for the screen before a file starts */
static int g_mv_end;                          /* how the last media_run ended: 0 by itself, 1 stopped (touch, key, time), 2 killed, 3 not started */
static long g_mv_ms;                          /* and how long it ran */
static int g_mv_eos, g_mv_err;                /* its output had gst-launch's "Got EOS" line / a line starting "ERROR: " */
static int g_mv_noreport;                     /* media_run: do not save a report file */
static const char *const media_items[] = { "Audio and video info", "Tone, media output, GStreamer", g_pm_row,
    g_adev_row, "Tone on each output in turn", "Test variants for the last video" };
static struct list media_list = { "Media test", 6, 0, media_items };
static int media_run(int variant);
static void media_info(void);
static int video_supported(const char *name) {
    return has_ext(name, ".mp4") || has_ext(name, ".m4v") || has_ext(name, ".mov") || has_ext(name, ".avi") ||
           has_ext(name, ".h264") || has_ext(name, ".264");
}

static char g_imgs[MAX_IMAGES][128];
static unsigned char g_img_drv[MAX_IMAGES];   /* index into g_drv */
/* The viewer's list is either every homebrew/images/ folder (g_img_dir empty: each
 * picture knows its drive), or the pictures of one folder opened from the file browser. */
static char g_img_dir[400], g_img_dirlabel[8];
static int g_v_back = PAGE_MENU;              /* page the viewer's back button returns to */

static void img_path(int i, char *out, size_t sz) {
    if (g_img_dir[0]) snprintf(out, sz, "%s/%s", strcmp(g_img_dir, "/") ? g_img_dir : "", g_imgs[i]);
    else snprintf(out, sz, "%s/homebrew/images/%s", g_drv[g_img_drv[i]].mnt, g_imgs[i]);
}
static const char *img_label(int i) { return g_img_dir[0] ? g_img_dirlabel : g_drv[g_img_drv[i]].label; }
static int g_nimgs, g_img_idx;
static char g_why[48] = "--once";

static void ini_value(const char *key, char *out, size_t outsz) {
    static const char *files[] = { "/pss1/stdplus.ini", "/opt/stdplus.ini" };
    char ln[128];
    size_t kl = strlen(key), i;
    snprintf(out, outsz, "?");
    for (i = 0; i < 2; i++) {
        FILE *fp = fopen(files[i], "r");
        if (!fp) continue;
        while (fgets(ln, sizeof(ln), fp)) {
            char *v;
            if (strncmp(ln, key, kl)) continue;
            v = ln + kl;
            while (*v == ' ') v++;
            if (*v != '=') continue;
            v++;
            while (*v == ' ') v++;
            v[strcspn(v, "\r\n")] = 0;
            snprintf(out, outsz, "%s", v);
            fclose(fp);
            return;
        }
        fclose(fp);
    }
}

/* Test card: checks what was not verified about the framebuffer. Colour bars (pixel
 * format), a one-pixel border and corner marks (visible size), gradients (depth). */
static void draw_card(void) {
    static const uint8_t bars[8][3] = {
        {255,255,255},{255,255,0},{0,255,255},{0,255,0},{255,0,255},{255,0,0},{0,0,255},{0,0,0} };
    rgb yellow = RGB(255, 220, 0);
    int i, x, y, ty, k;
    char ap[40], sw[24];
    DIR *d;

    rect(0, 0, W, H, RGB(16, 16, 40));
    for (i = 0; i < 8; i++)   /* white yellow cyan green magenta red blue black */
        rect(20 + i * (W - 40) / 8, 20, (W - 40) / 8, 70, RGB(bars[i][0], bars[i][1], bars[i][2]));
    for (x = 20; x < W - 20; x++) {   /* gradients: banding shows the depth */
        int v = (x - 20) * 255 / (W - 41);
        for (y = 0; y < 12; y++) {
            px(x, 96 + y, RGB(v, 0, 0));
            px(x, 108 + y, RGB(0, v, 0));
            px(x, 120 + y, RGB(0, 0, v));
            px(x, 132 + y, RGB(v, v, v));
        }
    }
    /* one-pixel border on the outermost pixels, corner marks just inside */
    box(0, 0, W, H, C_WHITE);
    rect(4, 4, 10, 2, yellow); rect(4, 4, 2, 10, yellow);
    rect(W - 14, 4, 10, 2, yellow); rect(W - 6, 4, 2, 10, yellow);
    rect(4, H - 6, 10, 2, yellow); rect(4, H - 14, 2, 10, yellow);
    rect(W - 14, H - 6, 10, 2, yellow); rect(W - 6, H - 14, 2, 10, yellow);

    ty = 160;
    text(24, ty, F_SMALL, yellow, "RCD330 homebrew test card"); ty += 28;
    text(24, ty, F_SMALL, C_WHITE, "bars: white yellow cyan green magenta red blue black"); ty += 26;
    textf(24, ty, F_SMALL, C_WHITE, "fb: %ux%u (virtual %ux%u) %u bpp, line %u, yoffset %u",
          V.xres, V.yres, V.xres_virtual, V.yres_virtual, V.bits_per_pixel,
          F.line_length, V.yoffset); ty += 26;
    textf(24, ty, F_SMALL, C_WHITE, "rgb: r %u@%u  g %u@%u  b %u@%u  a %u@%u",
          V.red.length, V.red.offset, V.green.length, V.green.offset,
          V.blue.length, V.blue.offset, V.transp.length, V.transp.offset); ty += 26;
    ini_value("AP_VER", ap, sizeof(ap));
    ini_value("CUSTM_PQ", sw, sizeof(sw));
    textf(24, ty, F_SMALL, C_WHITE, "firmware: AP_VER %s  SW %s", ap, sw); ty += 26;
    textf(24, ty, F_SMALL, C_WHITE, "trigger: %s", g_why); ty += 26;

    drives_scan();
    if (!g_ndrv) { text(24, ty, F_SMALL, C_GREY, "no SD card or USB drive mounted"); ty += 26; }
    for (k = 0; k < g_ndrv && ty < H - 60; k++) {
        char dir[160], names[96] = "";
        snprintf(dir, sizeof(dir), "%s/homebrew", g_drv[k].mnt);
        d = opendir(dir);
        if (!d) {
            textf(24, ty, F_SMALL, C_WHITE, "%s: mounted, no homebrew/ folder", g_drv[k].label); ty += 26;
        } else {
            struct dirent *e;
            while ((e = readdir(d))) {
                if (e->d_name[0] == '.') continue;
                if (strlen(names) + strlen(e->d_name) + 3 >= sizeof(names)) break;
                if (names[0]) strcat(names, ", ");
                strcat(names, e->d_name);
            }
            closedir(d);
            textf(24, ty, F_SMALL, C_WHITE, "%s: homebrew/ contains %s", g_drv[k].label, names[0] ? names : "nothing"); ty += 26;
        }
    }
    if (g_tfd >= 0) text(24, H - 34, F_SMALL, C_GREY, "touch anywhere to go back");
}

static signed char g_v_userrot[MAX_IMAGES];   /* rotation chosen by hand, -1: none */

static int cmp_name(const void *a, const void *b) { return strcasecmp(a, b); }

/* Pictures in homebrew/images/ on every drive: USB first, then SD, by name on each. */
static void scan_images(void) {
    int k;
    g_nimgs = 0;
    g_img_dir[0] = 0;
    memset(g_v_userrot, -1, sizeof(g_v_userrot));
    drives_scan();
    for (k = 0; k < g_ndrv; k++) {
        char dir[160];
        struct dirent *e;
        int first = g_nimgs;
        DIR *d;
        snprintf(dir, sizeof(dir), "%s/homebrew/images", g_drv[k].mnt);
        d = opendir(dir);
        if (!d) continue;
        while ((e = readdir(d)) && g_nimgs < MAX_IMAGES) {
            if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof(g_imgs[0])) continue;
            if (!image_supported(e->d_name)) continue;
            g_img_drv[g_nimgs] = k;
            strcpy(g_imgs[g_nimgs++], e->d_name);
        }
        closedir(d);
        qsort(g_imgs[first], g_nimgs - first, sizeof(g_imgs[0]), cmp_name);
        logf_("viewer: %d image(s) in %s (%s)", g_nimgs - first, dir, g_drv[k].label);
    }
    if (!g_nimgs) logf_("viewer: no images on %d drive(s)", g_ndrv);
}

/* ---- image viewer ----
 *
 * A picture is decoded in a child process, which leaves a copy of at most ZPIX_MAX
 * pixels (2400x1440, 10.4 MB) in memory shared with the launcher and exits. Rotating,
 * zooming and panning draw from that copy, so the file is decoded once.
 *
 * Why a child: a large photo can need more memory than the unit has free; the kernel
 * then kills the process using the most, which must be this throwaway child and not the
 * launcher (or hmi). The child marks itself as the preferred victim (oom_score_adj 1000).
 *
 * Controls (stock-style boxes, drawn over the picture): back top right, previous / next
 * at the side edges, rotate / zoom out / zoom in bottom centre. They show when a picture
 * comes up and after a tap, and hide after g_ctl_hide_ms without a touch. With the
 * controls hidden a tap only shows them. Zoomed in, a drag pans; at fit size a sideways
 * drag goes to the previous / next picture. */

struct vshm { int ok, w, h, sw, sh, rot; long load_ms; char err[96]; };
static uint8_t *g_zshm;              /* kept copy, sw x sh, 3 bytes per pixel */
static struct vshm *g_zr;
static size_t g_zlen;
static uint8_t *g_v_view;            /* the rendered view, without controls */
static int g_v_loaded = -1, g_v_ok, g_v_rot, g_v_zi, g_v_ctl, g_v_viewdirty, g_v_fast;
static long g_v_ctl_since;
static int g_ctl_hide_ms = 3000;
static float g_v_cx, g_v_cy;         /* view centre, in rotated picture pixels */
static const float zoom_levels[] = { 1, 1.5f, 2, 3, 4, 6 };
#define ZOOM_N ((int)(sizeof(zoom_levels) / sizeof(zoom_levels[0])))

static void viewer_free(void) {
    if (g_zshm) munmap(g_zshm, g_zlen);
    free(g_v_view);
    g_zshm = NULL; g_zr = NULL; g_v_view = NULL;
    g_v_loaded = -1; g_v_ok = 0;
}

/* Decode path in a child and leave the kept copy in g_zshm. 0, or -1 with g_zr->err. */
static int viewer_load(const char *path) {
    int status = 0;
    pid_t pid;
    if (!g_zshm) {
        g_zlen = (size_t)ZPIX_MAX * 3 + sizeof(struct vshm);
        g_zshm = mmap(NULL, g_zlen, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
        if (g_zshm == MAP_FAILED) { g_zshm = NULL; return -1; }
        g_zr = (struct vshm *)(g_zshm + (size_t)ZPIX_MAX * 3);
    }
    memset(g_zr, 0, sizeof(*g_zr));
    pid = fork();
    if (pid == 0) {
        struct image im = {0, 0, NULL};
        struct vshm *r = g_zr;
        int fd = open("/proc/self/oom_score_adj", O_WRONLY);
        if (fd >= 0) { if (write(fd, "1000", 4) < 0) { /* older kernel */ } close(fd); }
        g_ofd = -1;                 /* a crash in this child must not switch the parent's overlay off */
        {   long _t0 = now_ms(); int _rc = load_image(path, &im, r->err, sizeof(r->err)); r->load_ms = now_ms() - _t0; if (_rc != 0) _exit(0); }
        {
            int sw = im.w, sh = im.h;
            if ((unsigned long long)sw * sh > ZPIX_MAX) {
                double f = sqrt((double)ZPIX_MAX / ((double)sw * sh));
                sw = (int)(sw * f); sh = (int)(sh * f);
                if (sw < 1) sw = 1;
                if (sh < 1) sh = 1;
            }
            scale_image(g_zshm, sw, sh, &im);
            r->w = im.w; r->h = im.h; r->sw = sw; r->sh = sh;
            r->rot = exif_rotation(path);
            r->ok = 1;
        }
        _exit(0);
    }
    if (pid < 0) { snprintf(g_zr->err, sizeof(g_zr->err), "cannot start the decoder: %s", strerror(errno)); return -1; }
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) ;
    if (WIFSIGNALED(status)) {
        g_zr->ok = 0;
        snprintf(g_zr->err, sizeof(g_zr->err), WTERMSIG(status) == SIGKILL ?
                 "not enough free memory to decode this picture" : "the decoder crashed (signal %d)",
                 WTERMSIG(status));
    }
    if (g_zr->ok) logf_("image: decoded in %ld ms -> %dx%d (kept %dx%d)", g_zr->load_ms, g_zr->w, g_zr->h, g_zr->sw, g_zr->sh);
    return g_zr->ok ? 0 : -1;
}

/* kept-copy pixel for rotated-picture coordinates (u,v); the caller keeps them in range */
static const uint8_t *vsrc(int u, int v) {
    int sw = g_zr->sw, sh = g_zr->sh, x, y;
    switch (g_v_rot) {
    case 0: x = u; y = v; break;
    case 1: x = v; y = sh - 1 - u; break;
    case 2: x = sw - 1 - u; y = sh - 1 - v; break;
    default: x = sw - 1 - v; y = u; break;
    }
    return g_zshm + ((size_t)y * sw + x) * 3;
}

static void viewer_dims(int *rw, int *rh) {
    if (g_v_rot & 1) { *rw = g_zr->sh; *rh = g_zr->sw; } else { *rw = g_zr->sw; *rh = g_zr->sh; }
}

/* screen pixels per rotated-picture pixel */
static float viewer_scale(void) {
    int rw, rh;
    float fx, fy;
    viewer_dims(&rw, &rh);
    fx = (float)W / rw; fy = (float)H / rh;
    return (fx < fy ? fx : fy) * zoom_levels[g_v_zi];
}

static void viewer_clamp(void) {
    int rw, rh;
    float sc = viewer_scale(), hw = W / 2.0f / sc, hh = H / 2.0f / sc;
    viewer_dims(&rw, &rh);
    if (rw <= 2 * hw) g_v_cx = rw / 2.0f;
    else if (g_v_cx < hw) g_v_cx = hw;
    else if (g_v_cx > rw - hw) g_v_cx = rw - hw;
    if (rh <= 2 * hh) g_v_cy = rh / 2.0f;
    else if (g_v_cy < hh) g_v_cy = hh;
    else if (g_v_cy > rh - hh) g_v_cy = rh - hh;
}

static void viewer_recentre(void) {
    int rw, rh;
    viewer_dims(&rw, &rh);
    g_v_cx = rw / 2.0f; g_v_cy = rh / 2.0f;
    viewer_clamp();
}

/* Render the view into g_v_view. Shrinking averages source blocks, enlarging blends the
 * four nearest pixels; fast (while dragging) takes the nearest pixel. */
static void viewer_render(int fast) {
    int rw, rh, dx, dy;
    float sc = viewer_scale(), step = 1 / sc;
    float u0 = g_v_cx - W / 2.0f * step, v0 = g_v_cy - H / 2.0f * step;
    viewer_dims(&rw, &rh);
    for (dy = 0; dy < H; dy++) {
        uint8_t *d = g_v_view + (size_t)dy * W * 3;
        float vf = v0 + dy * step;
        int va = (int)floorf(vf), vb = (int)floorf(vf + step);
        for (dx = 0; dx < W; dx++, d += 3) {
            float uf = u0 + dx * step;
            int ua = (int)floorf(uf), ub = (int)floorf(uf + step);
            float uc = uf + step / 2, vc = vf + step / 2;
            if (uc < 0 || vc < 0 || uc >= rw || vc >= rh) { d[0] = d[1] = d[2] = 0; continue; }
            if (fast || (step > 0.999f && step < 1.25f)) {
                const uint8_t *s = vsrc((int)uc, (int)vc);
                d[0] = s[0]; d[1] = s[1]; d[2] = s[2];
            } else if (step >= 1.25f) {
                unsigned r = 0, g = 0, b = 0, cnt = 0;
                int u, v, a0 = ua < 0 ? 0 : ua, a1 = ub > rw ? rw : ub, b0 = va < 0 ? 0 : va, b1 = vb > rh ? rh : vb;
                if (a1 <= a0) a1 = a0 + 1;
                if (b1 <= b0) b1 = b0 + 1;
                if (a1 > rw) { a0 = rw - 1; a1 = rw; }
                if (b1 > rh) { b0 = rh - 1; b1 = rh; }
                for (v = b0; v < b1; v++)
                    for (u = a0; u < a1; u++) {
                        const uint8_t *s = vsrc(u, v);
                        r += s[0]; g += s[1]; b += s[2]; cnt++;
                    }
                d[0] = r / cnt; d[1] = g / cnt; d[2] = b / cnt;
            } else {
                float fu = uc - 0.5f, fv = vc - 0.5f;
                int iu = (int)floorf(fu), iv = (int)floorf(fv), k;
                int wu = (int)((fu - iu) * 256), wv = (int)((fv - iv) * 256);
                int u1 = iu + 1 < rw ? iu + 1 : rw - 1, v1 = iv + 1 < rh ? iv + 1 : rh - 1;
                const uint8_t *p00, *p10, *p01, *p11;
                if (iu < 0) { iu = 0; wu = 0; }
                if (iv < 0) { iv = 0; wv = 0; }
                p00 = vsrc(iu, iv); p10 = vsrc(u1, iv); p01 = vsrc(iu, v1); p11 = vsrc(u1, v1);
                for (k = 0; k < 3; k++) {
                    int top = p00[k] * (256 - wu) + p10[k] * wu, bot = p01[k] * (256 - wu) + p11[k] * wu;
                    d[k] = (top * (256 - wv) + bot * wv) >> 16;
                }
            }
        }
    }
}

/* button positions */
#define VB_PREV_X 12
#define VB_NEXT_X (W - 12 - BTNC_W)
#define VB_SIDE_Y (H / 2 - BTNC_W / 2)
#define VB_ROW_Y (H - BTNC_W - 11)
#define VB_ROT_X ((W - 3 * BTNC_W - 24) / 2)
#define VB_ZOUT_X (VB_ROT_X + BTNC_W + 12)
#define VB_ZIN_X (VB_ZOUT_X + BTNC_W + 12)
#define C_DIM RGB(70, 70, 70)

static void draw_side_buttons(void) {
    int cy = VB_SIDE_Y + BTNC_W / 2, cx;
    if (g_nimgs < 2) return;
    draw_btn_box(VB_PREV_X, VB_SIDE_Y);
    cx = VB_PREV_X + BTNC_W / 2;
    line(cx + 6, cy - 13, cx - 7, cy, 2, C_WHITE);
    line(cx - 7, cy, cx + 6, cy + 13, 2, C_WHITE);
    draw_btn_box(VB_NEXT_X, VB_SIDE_Y);
    cx = VB_NEXT_X + BTNC_W / 2;
    line(cx - 6, cy - 13, cx + 7, cy, 2, C_WHITE);
    line(cx + 7, cy, cx - 6, cy + 13, 2, C_WHITE);
}

static void viewer_controls(void) {
    char label[160];
    int cx, cy = VB_ROW_Y + BTNC_W / 2, i, tw;
    rgb c;
    draw_back_button();
    draw_side_buttons();
    /* rotate: three quarters of a circle, clockwise, with an arrow head at its end */
    draw_btn_box(VB_ROT_X, VB_ROW_Y);
    cx = VB_ROT_X + BTNC_W / 2;
    for (i = 0; i < 18; i++) {
        double a0 = (-90 + i * 15) * M_PI / 180, a1 = (-90 + (i + 1) * 15) * M_PI / 180;
        line(cx + (int)lround(12 * cos(a0)), cy + (int)lround(12 * sin(a0)),
             cx + (int)lround(12 * cos(a1)), cy + (int)lround(12 * sin(a1)), 2, C_WHITE);
    }
    line(cx - 12, cy, cx - 19, cy + 7, 2, C_WHITE);     /* head at the 9 o'clock end, pointing up */
    line(cx - 12, cy, cx - 5, cy + 7, 2, C_WHITE);
    /* zoom out / in */
    draw_btn_box(VB_ZOUT_X, VB_ROW_Y);
    cx = VB_ZOUT_X + BTNC_W / 2;
    c = g_v_zi > 0 ? C_WHITE : C_DIM;
    rect(cx - 11, cy - 1, 23, 3, c);
    draw_btn_box(VB_ZIN_X, VB_ROW_Y);
    cx = VB_ZIN_X + BTNC_W / 2;
    c = g_v_zi < ZOOM_N - 1 ? C_WHITE : C_DIM;
    rect(cx - 11, cy - 1, 23, 3, c);
    rect(cx - 1, cy - 11, 3, 23, c);
    /* label: position, name, zoom */
    snprintf(label, sizeof(label), "%d/%d   %s: %.60s", g_img_idx + 1, g_nimgs, img_label(g_img_idx), g_imgs[g_img_idx]);
    if (g_v_zi) snprintf(label + strlen(label), sizeof(label) - strlen(label), "   %gx", (double)zoom_levels[g_v_zi]);
    tw = text_width(F_SMALL, label);
    if (tw > BTNC_X - 40) tw = BTNC_X - 40;
    rect(8, 8, tw + 16, 30, C_BLACK);
    box(8, 8, tw + 16, 30, C_BOX);
    text(16, 16, F_SMALL, C_WHITE, label);
}

static void draw_viewer(void) {
    char path[400];
    if (!g_nimgs) {
        draw_title("Image viewer");
        text(48, 100, F_LIST, C_WHITE, "No images found.");
        text(48, 160, F_SMALL, C_GREY, "Put pictures in homebrew/images/ on a USB drive or the SD card.");
#ifdef HB_HAVE_STB
        text(48, 190, F_SMALL, C_GREY, "Formats: JPEG, PNG, BMP.");
#else
        text(48, 190, F_SMALL, C_GREY, "Formats: BMP (24/32 bit) in this build.");
#endif
        draw_back_button();
        return;
    }
    if (g_v_loaded != g_img_idx) {
        long t0 = now_ms();
        img_path(g_img_idx, path, sizeof(path));
        if (g_fbfd >= 0) {               /* a large photo takes a while: say so first, in the label's place */
            char label[160];
            int tw;
            snprintf(label, sizeof(label), "Loading %d/%d   %s: %.60s", g_img_idx + 1, g_nimgs,
                     img_label(g_img_idx), g_imgs[g_img_idx]);
            tw = text_width(F_SMALL, label);
            if (tw > BTNC_X - 40) tw = BTNC_X - 40;
            rect(8, 8, tw + 16, 30, C_BLACK);
            box(8, 8, tw + 16, 30, C_BOX);
            text(16, 16, F_SMALL, C_WHITE, label);
            present();
        }
        if (!g_v_view) g_v_view = malloc((size_t)W * H * 3);
        g_v_ok = g_v_view && viewer_load(path) == 0;
        g_v_loaded = g_img_idx;
        if (g_v_ok) {
            g_v_rot = g_v_userrot[g_img_idx] >= 0 ? g_v_userrot[g_img_idx] : g_zr->rot;
            g_v_zi = 0; g_v_fast = 0; g_v_viewdirty = 1;
            viewer_recentre();
            logf_("viewer: %s %dx%d (kept %dx%d, rotation %d) shown in %ld ms", g_imgs[g_img_idx],
                  g_zr->w, g_zr->h, g_zr->sw, g_zr->sh, g_v_rot, now_ms() - t0);
        } else {
            logf_("viewer: %s: %s", g_imgs[g_img_idx], g_zr ? g_zr->err : "out of memory");
        }
        g_v_ctl = 1; g_v_ctl_since = now_ms();
    }
    if (!g_v_ok) {
        draw_title("Image viewer");
        text(48, 100, F_LIST, C_WHITE, "This picture cannot be shown.");
        textf(48, 160, F_SMALL, C_GREY, "%d/%d   %.70s", g_img_idx + 1, g_nimgs, g_imgs[g_img_idx]);
        textf(48, 190, F_SMALL, C_GREY, "%.90s", g_zr ? g_zr->err : "out of memory");
        draw_back_button();
        draw_side_buttons();
        return;
    }
    if (g_v_viewdirty) { viewer_render(g_v_fast); g_v_viewdirty = 0; }
    memcpy(g_cv, g_v_view, (size_t)W * H * 3);
    if (g_v_ctl) viewer_controls();
}

static void viewer_step(int d) {
    if (g_nimgs > 1) g_img_idx = (g_img_idx + g_nimgs + d) % g_nimgs;
}

/* A tap in the viewer: returns the next page. */
static int viewer_tap(int x, int y) {
    if (btn_hit(BTNC_X, BACK_Y, x, y) && (g_v_ctl || !g_v_ok || !g_nimgs)) return g_v_back;
    if (!g_nimgs) return PAGE_VIEWER;
    if (g_v_fast) { g_v_fast = 0; g_v_viewdirty = 1; }   /* a short drag that ended as a tap */
    if (g_v_ok && !g_v_ctl) { g_v_ctl = 1; g_v_ctl_since = now_ms(); return PAGE_VIEWER; }
    g_v_ctl_since = now_ms();
    if (g_nimgs > 1 && btn_hit(VB_PREV_X, VB_SIDE_Y, x, y)) { viewer_step(-1); return PAGE_VIEWER; }
    if (g_nimgs > 1 && btn_hit(VB_NEXT_X, VB_SIDE_Y, x, y)) { viewer_step(1); return PAGE_VIEWER; }
    if (!g_v_ok) return PAGE_VIEWER;
    if (btn_hit(VB_ROT_X, VB_ROW_Y, x, y)) {
        g_v_rot = (g_v_rot + 1) & 3;
        g_v_userrot[g_img_idx] = g_v_rot;
        g_v_zi = 0;
        viewer_recentre();
        g_v_viewdirty = 1;
        logf_("viewer: rotation %d", g_v_rot);
    } else if (btn_hit(VB_ZOUT_X, VB_ROW_Y, x, y)) {
        if (g_v_zi > 0) { g_v_zi--; viewer_clamp(); g_v_viewdirty = 1; logf_("viewer: zoom %gx", (double)zoom_levels[g_v_zi]); }
    } else if (btn_hit(VB_ZIN_X, VB_ROW_Y, x, y)) {
        if (g_v_zi < ZOOM_N - 1) { g_v_zi++; viewer_clamp(); g_v_viewdirty = 1; logf_("viewer: zoom %gx", (double)zoom_levels[g_v_zi]); }
    } else {
        g_v_ctl = 0;                     /* a tap on the picture hides the controls */
    }
    return PAGE_VIEWER;
}

/* Finger moved (or, with end set, was lifted after a drag). Returns 1 to redraw. */
static int viewer_drag(int end) {
    if (!g_v_ok) return 0;
    if (g_v_zi > 0) {
        float step = 1 / viewer_scale();
        g_v_cx -= g_t_dx * step; g_v_cy -= g_t_dy * step;
        viewer_clamp();
        g_v_fast = !end;
        g_v_viewdirty = 1;
        if (end) logf_("viewer: panned to %.0f,%.0f", (double)g_v_cx, (double)g_v_cy);
        return 1;
    }
    if (end && abs(g_t_sx - g_t_x0) > 80 && abs(g_t_sx - g_t_x0) > 2 * abs(g_t_sy - g_t_y0)) {
        viewer_step(g_t_sx < g_t_x0 ? 1 : -1);     /* swipe left = next */
        return 1;
    }
    return 0;
}

/* Called every loop turn in the viewer: hides the controls when their time is up. */
static int viewer_tick(void) {
    if (g_v_ok && g_v_ctl && now_ms() - g_v_ctl_since > g_ctl_hide_ms) { g_v_ctl = 0; return 1; }
    return 0;
}

/* ---- system info reports: run shell commands, show the text, save it to the card ---- */

struct report { const char *label, *slug, *script; };
static const struct report reports[] = {
    /* first, so it is one tap away: our own logs and what is using the small /tmp. The
     * environment dump carries the same, but it failed in the first car test and its
     * message was gone before it could be read. */
    { "Homebrew logs", "logs",
      "for f in /dev/shm/hb.log /tmp/hb.log /dev/shm/albumart/log /tmp/albumart/log; do"
      " [ -e $f ] && { echo \"== $f\"; tail -n 150 $f; echo; }; done;"
      "echo '== df'; df 2>&1; echo; echo '== /tmp'; ls -la /tmp 2>&1; echo; echo '== /dev/shm'; ls -la /dev/shm /dev/shm/albumart 2>&1" },
    { "Overview", "overview",
      "echo '== firmware (stdplus.ini)'; cat /pss1/stdplus.ini 2>/dev/null || cat /opt/stdplus.ini;"
      "echo; echo '== kernel'; cat /proc/version; echo; echo '== cmdline'; cat /proc/cmdline;"
      "echo; echo '== uptime / load'; cat /proc/uptime /proc/loadavg; echo; echo '== date'; date" },
    { "Memory and CPU", "memcpu",
      "echo '== meminfo'; cat /proc/meminfo; echo; echo '== cpuinfo'; cat /proc/cpuinfo;"
      "echo; echo '== loadavg'; cat /proc/loadavg" },
    { "Processes", "processes", "ps" },
    { "Storage", "storage",
      "echo '== mounts'; cat /proc/mounts; echo; echo '== df'; df 2>&1; echo;"
      "echo '== partitions'; cat /proc/partitions; echo; echo '== mtd'; cat /proc/mtd 2>&1" },
    { "Devices", "devices",
      "echo '== input devices'; cat /proc/bus/input/devices; echo '== framebuffers'; cat /proc/fb;"
      "echo; echo '== usb'; lsusb 2>&1; echo; echo '== modules'; cat /proc/modules;"
      "echo; echo '== /dev'; ls /dev" },
    { "Network", "network",
      "echo '== ifconfig'; ifconfig -a 2>&1; echo '== routes'; cat /proc/net/route;"
      "echo; echo '== resolv.conf'; cat /etc/resolv.conf 2>&1" },
    { "Kernel log", "dmesg", "dmesg 2>&1" },
    { "Interrupts and I/O", "irq_io",
      "echo '== interrupts'; cat /proc/interrupts; echo; echo '== iomem'; cat /proc/iomem;"
      "echo; echo '== devices'; cat /proc/devices" },
};
#define REPORT_N ((int)(sizeof(reports) / sizeof(reports[0])))
static const char *report_labels[REPORT_N];
static struct list report_list = { "System info", REPORT_N, 0, report_labels };

#define TEXT_X 16
#define TEXT_WMAX 690               /* wrap width in pixels (left of the scroll column) */
#define TEXT_Y0 76
#define TEXT_LINE_H 25
#define TEXT_ROWS 15
#define TEXT_MAX (256 * 1024)
static char *g_txt, **g_txt_line;   /* wrapped text: NUL-separated lines + pointers */
static int g_txt_lines, g_txt_top;
static char g_txt_title[40], g_txt_status[176];

/* Save buf to homebrew/reports/<slug>_NNN.txt (first unused number) on the first drive
 * that already has a homebrew/ folder (USB before SD), or else on the first drive. */
static void save_report(const char *slug, const char *buf, size_t len) {
    char path[220], dir[160];
    struct stat st;
    int n, fd = -1, k, pick = -1;
    drives_scan();
    for (k = 0; k < g_ndrv && pick < 0; k++) {
        snprintf(dir, sizeof(dir), "%s/homebrew", g_drv[k].mnt);
        if (!stat(dir, &st) && S_ISDIR(st.st_mode)) pick = k;
    }
    if (pick < 0 && g_ndrv) pick = 0;
    if (pick < 0) { snprintf(g_txt_status, sizeof(g_txt_status), "Not saved: no USB drive or SD card"); return; }
    snprintf(dir, sizeof(dir), "%s/homebrew", g_drv[pick].mnt);
    mkdir(dir, 0777);
    snprintf(dir, sizeof(dir), "%s/homebrew/reports", g_drv[pick].mnt);
    mkdir(dir, 0777);
    for (n = 1; n < 1000 && fd < 0; n++) {
        snprintf(path, sizeof(path), "%s/%s_%03d.txt", dir, slug, n);
        fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd < 0 && errno != EEXIST) break;
    }
    if (fd < 0) { snprintf(g_txt_status, sizeof(g_txt_status), "Not saved: %s", strerror(errno)); return; }
    if (write(fd, buf, len) != (ssize_t)len || fsync(fd)) {
        snprintf(g_txt_status, sizeof(g_txt_status), "Not saved: %s", strerror(errno));
        close(fd); unlink(path); return;
    }
    close(fd);
    snprintf(g_txt_status, sizeof(g_txt_status), "Saved to %s: %s", g_drv[pick].label, path + strlen(g_drv[pick].mnt) + 1);
    logf_("report saved: %s (%u bytes)", path, (unsigned)len);
}

/* Wrap len bytes of text by pixel width into g_txt / g_txt_line for the text page. UTF-8
 * is kept (a multi-byte character is never split); a tab becomes four spaces, other
 * control characters a '?'. */
static void text_set(const char *raw, size_t len) {
    size_t i = 0, cap_lines = len + 2;
    float wpx = 0;
    char *o;
    free(g_txt); free(g_txt_line); g_txt = NULL; g_txt_line = NULL; g_txt_lines = g_txt_top = 0;
    g_txt = malloc(len * 5 + 8);                   /* worst case: every character a line of its own */
    g_txt_line = malloc(cap_lines * sizeof(char *));
    if (!g_txt || !g_txt_line) { free(g_txt); free(g_txt_line); g_txt = NULL; g_txt_line = NULL; return; }
    o = g_txt;
    g_txt_line[0] = o;
    while (i < len) {
        unsigned char c = raw[i];
        int n = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1, reps = 1, k, cp;
        const char *q;
        float adv;
        if (c == '\r') { i++; continue; }
        if (c == '\n') { *o++ = 0; g_txt_line[++g_txt_lines] = o; wpx = 0; i++; continue; }
        if (i + n > len) n = 1;
        for (k = 1; k < n; k++) if (((unsigned char)raw[i + k] & 0xc0) != 0x80) { n = 1; break; }
        if (n == 1) {
            if (c == '\t') { c = ' '; reps = 4; }
            else if (c < 32 || c > 126) c = '?';
            cp = c;
        } else {
            char tmp[5];
            memcpy(tmp, raw + i, n); tmp[n] = 0;
            q = tmp;
            cp = utf8_next(&q);
        }
        adv = glyph_adv(cp, F_SMALL);
        while (reps--) {
            if (wpx + adv > TEXT_WMAX) { *o++ = 0; g_txt_line[++g_txt_lines] = o; wpx = 0; }
            if (n == 1) *o++ = c; else { memcpy(o, raw + i, n); o += n; }
            wpx += adv;
        }
        i += n;
    }
    *o = 0;
    if (o > g_txt_line[g_txt_lines]) g_txt_lines++;
}

/* Run a shell script, wrap its output for the text page; slug: also save it to the card. */
static void run_text(const char *title, const char *script, const char *slug) {
    size_t clen = strlen(script) + 16;
    char *cmd = malloc(clen), *raw = malloc(TEXT_MAX);
    size_t len = 0;
    FILE *fp;
    snprintf(g_txt_title, sizeof(g_txt_title), "%s", title);
    g_txt_status[0] = 0;
    if (!raw || !cmd) { free(raw); free(cmd); text_set("", 0); snprintf(g_txt_status, sizeof(g_txt_status), "Out of memory"); return; }
    snprintf(cmd, clen, "( %s ) 2>&1", script);      /* any length: a cut-off script printed nothing at all */
    fp = popen(cmd, "r");
    free(cmd);
    if (fp) {
        size_t got;
        while (len < TEXT_MAX && (got = fread(raw + len, 1, TEXT_MAX - len, fp)) > 0) len += got;
        pclose(fp);
    } else {
        len = snprintf(raw, TEXT_MAX, "cannot run the report: %s\n", strerror(errno));
    }
    logf_("report %s: %u bytes", slug ? slug : title, (unsigned)len);
    if (slug) save_report(slug, raw, len);

    text_set(raw, len);
    free(raw);
}

static void run_report(int idx) { run_text(reports[idx].label, reports[idx].script, reports[idx].slug); }

static int g_txt_back = PAGE_REPORTS;   /* page the text page's back button returns to */

static void draw_text_page(void) {
    int i, pages = (g_txt_lines + TEXT_ROWS - 1) / TEXT_ROWS;
    draw_title(g_txt_title);
    draw_back_button();
    for (i = 0; i < TEXT_ROWS && g_txt_line && g_txt_top + i < g_txt_lines; i++)
        text(TEXT_X, TEXT_Y0 + i * TEXT_LINE_H, F_SMALL, C_WHITE, g_txt_line[g_txt_top + i]);
    textf(TEXT_X, H - 22, F_SMALL, C_GREY, "%d/%d   %.70s", g_txt_top / TEXT_ROWS + 1, pages ? pages : 1, g_txt_status);
    draw_scroll(g_txt_top > 0, g_txt_top + TEXT_ROWS < g_txt_lines, g_txt_top / TEXT_ROWS, pages);
}

/* ---- file browser ----
 * Top level: the drives (USB first, then SD) and the system's root directory. Below
 * that, one directory per page list: folders first, then files, by name. A folder opens;
 * a picture opens in the viewer with the other pictures of that folder as its list; any
 * other regular file opens as text (first TEXT_MAX bytes). The back button goes up one
 * folder, and from the top level to the menu. Nothing is ever written. */
#define FE_MAX 2000
struct fent { char name[200]; char target[100]; unsigned char dir; long long size; };
static struct fent *g_fe;
static int g_fn, g_ftop, g_ferr;
static char g_fpath[400];            /* "" = top level */
static char g_froot[100], g_frootlabel[8];   /* the top-level entry the current path is under */

static int fent_cmp(const void *a, const void *b) {
    const struct fent *x = a, *y = b;
    if (x->dir != y->dir) return y->dir - x->dir;
    return strcasecmp(x->name, y->name);
}

static void files_load(void) {
    g_fn = 0; g_ftop = 0; g_ferr = 0;
    if (!g_fe) g_fe = malloc(FE_MAX * sizeof(*g_fe));
    if (!g_fe) { g_ferr = ENOMEM; return; }
    if (!g_fpath[0]) {
        int k;
        drives_scan();
        for (k = 0; k < g_ndrv && g_fn < FE_MAX - 1; k++) {
            struct fent *e = &g_fe[g_fn++];
            snprintf(e->name, sizeof(e->name), "%s", !strncmp(g_drv[k].label, "USB", 3) ? "USB drive" : "SD card");
            if (g_drv[k].label[strlen(g_drv[k].label) - 1] >= '2')      /* second USB / SD: keep its number */
                snprintf(e->name, sizeof(e->name), "%s %s", !strncmp(g_drv[k].label, "USB", 3) ? "USB drive" : "SD card",
                         g_drv[k].label + (g_drv[k].label[0] == 'U' ? 3 : 2));
            snprintf(e->target, sizeof(e->target), "%s", g_drv[k].mnt);
            e->dir = 1; e->size = 0;
        }
        snprintf(g_fe[g_fn].name, sizeof(g_fe[0].name), "System files");
        snprintf(g_fe[g_fn].target, sizeof(g_fe[0].target), "/");
        g_fe[g_fn].dir = 1; g_fe[g_fn].size = 0;
        g_fn++;
        return;
    }
    {
        DIR *d = opendir(g_fpath);
        struct dirent *de;
        if (!d) { g_ferr = errno; logf_("files: %s: %s", g_fpath, strerror(errno)); return; }
        while ((de = readdir(d)) && g_fn < FE_MAX) {
            struct fent *e = &g_fe[g_fn];
            struct stat st;
            char p[640];
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            if (strlen(de->d_name) >= sizeof(e->name)) continue;
            strcpy(e->name, de->d_name);
            e->target[0] = 0;
            snprintf(p, sizeof(p), "%s/%s", strcmp(g_fpath, "/") ? g_fpath : "", de->d_name);
            if (stat(p, &st)) { e->dir = 0; e->size = -1; }
            else { e->dir = S_ISDIR(st.st_mode); e->size = S_ISREG(st.st_mode) ? (long long)st.st_size : -1; }
            g_fn++;
        }
        closedir(d);
        qsort(g_fe, g_fn, sizeof(*g_fe), fent_cmp);
        logf_("files: %s: %d entries", g_fpath, g_fn);
    }
}

/* s shortened with "..." to fit maxpx at this size */
static void fit_label(char *out, size_t outsz, const char *s, int size, int maxpx) {
    size_t n = strlen(s);
    snprintf(out, outsz, "%s", s);
    if (text_width(size, out) <= maxpx) return;
    while (n > 1) {
        n--;
        while (n > 0 && ((unsigned char)s[n] & 0xc0) == 0x80) n--;      /* never cut inside a UTF-8 character */
        if (n + 4 > outsz) continue;
        memcpy(out, s, n); strcpy(out + n, "...");
        if (text_width(size, out) <= maxpx) return;
    }
}

static void size_text(long long sz, char *out, size_t outsz) {
    if (sz < 0) out[0] = 0;
    else if (sz < 1024) snprintf(out, outsz, "%lld B", sz);
    else if (sz < 1024 * 1024) snprintf(out, outsz, "%lld KB", (sz + 512) / 1024);
    else snprintf(out, outsz, "%.1f MB", sz / 1048576.0);
}

static void draw_files(void) {
    char title[200], lab[260], szs[24];
    const char *t = "Files";
    int i, pages = (g_fn + ROWS_PER_PAGE - 1) / ROWS_PER_PAGE;
    if (g_fpath[0]) {
        const char *rest = g_fpath + strlen(g_froot);
        /* the path below the drive, e.g. "USB: music/album" */
        if (!strcmp(g_froot, "/")) snprintf(title, sizeof(title), "%s", g_fpath);
        else snprintf(title, sizeof(title), "%s:%s%s", g_frootlabel, *rest ? " " : "", *rest == '/' ? rest + 1 : rest);
        t = title;
        if (text_width(F_TITLE, t) > BTNC_X - 50) {      /* long path: keep its end */
            const char *q = t + strlen(t);
            while (q > t && text_width(F_TITLE, q - 1) < BTNC_X - 90) { q--; while (q > t && ((unsigned char)*q & 0xc0) == 0x80) q--; }
            snprintf(lab, sizeof(lab), "...%s", q);
            snprintf(title, sizeof(title), "%s", lab);
            t = title;
        }
    }
    draw_title(t);
    draw_back_button();
    if (g_ferr) { text(48, 100, F_LIST, C_WHITE, "This folder cannot be read."); textf(48, 160, F_SMALL, C_GREY, "%s", strerror(g_ferr)); return; }
    if (!g_fn) { text(48, 100, F_LIST, C_WHITE, "Empty folder."); return; }
    for (i = 0; i < ROWS_PER_PAGE && g_ftop + i < g_fn; i++) {
        const struct fent *e = &g_fe[g_ftop + i];
        int y = ROW_Y0 + i * ROW_PITCH, sw = 0;
        szs[0] = 0;
        if (!e->dir && !e->target[0]) size_text(e->size, szs, sizeof(szs));
        if (szs[0]) sw = text_width(F_SMALL, szs) + 24;
        if (e->dir && !e->target[0]) snprintf(lab + 200, 56, "/");      /* scratch for the suffix */
        else lab[200] = 0;
        {
            char nm[220];
            snprintf(nm, sizeof(nm), "%s%s", e->name, lab + 200);
            fit_label(lab, 200, nm, F_LIST, ROW_W - 44 - sw);
        }
        draw_row(i, lab);
        if (szs[0]) text(ROW_X + ROW_W - sw, y + 24, F_SMALL, RGB(40, 40, 40), szs);
    }
    if (g_fn > ROWS_PER_PAGE) draw_scroll(g_ftop > 0, g_ftop + ROWS_PER_PAGE < g_fn, g_ftop / ROWS_PER_PAGE, pages);
}

static void text_set(const char *raw, size_t len);
static int g_txt_back;

/* Show a file as text: the first TEXT_MAX bytes. Opened non-blocking, so a file that
 * would wait for data (e.g. /proc/kmsg) just shows what is there. */
static int files_open_text(const char *path, const char *name, long long size) {
    char *raw = malloc(TEXT_MAX);
    size_t len = 0;
    int fd;
    struct stat st;
    snprintf(g_txt_title, sizeof(g_txt_title), "%s", name);
    g_txt_status[0] = 0;
    if (!raw) { text_set("", 0); snprintf(g_txt_status, sizeof(g_txt_status), "Out of memory"); return PAGE_TEXT; }
    if (stat(path, &st) || !S_ISREG(st.st_mode)) {
        len = snprintf(raw, TEXT_MAX, "Not a regular file, so it is not opened.\n");
    } else if ((fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC)) < 0) {
        len = snprintf(raw, TEXT_MAX, "Cannot open: %s\n", strerror(errno));
    } else {
        for (;;) {
            ssize_t n = read(fd, raw + len, TEXT_MAX - len);
            if (n <= 0) break;
            len += n;
            if (len >= TEXT_MAX) break;
        }
        close(fd);
        if (size > (long long)len) snprintf(g_txt_status, sizeof(g_txt_status), "first %u KB of %lld KB", (unsigned)(len / 1024), size / 1024);
        else snprintf(g_txt_status, sizeof(g_txt_status), "%u bytes", (unsigned)len);
        if (!len) len = snprintf(raw, TEXT_MAX, "(empty)\n");
    }
    logf_("files: text %s, %u bytes shown", path, (unsigned)len);
    text_set(raw, len);
    free(raw);
    g_txt_back = PAGE_FILES;
    return PAGE_TEXT;
}

/* Play the video at entry i of the file list, then go on as the play mode says.
 *
 * One file: as before. Repeat one file: the same file again each time it ends. Folder:
 * the video files of this folder in the list's order, from the opened one to the last.
 * Repeat folder: the same, starting over after the last. Shuffle folder: the opened file
 * first, then the others in a random order, and a new random order for each further
 * round (never the same file twice in a row).
 *
 * Each file is one media_run (video and sound on the overlay plane), so the picture is
 * full screen and a touch stops it; a stop (touch, key, time limit) ends the whole
 * sequence. A file whose run reports an error, or ends without gst-launch's end-of-stream
 * line, is skipped; the sequence ends
 * after three failures in a row or a round without one good file, and repeat one file
 * ends on its first failure, so a file that cannot be played never loops. If the last
 * run ended cleanly the file list comes back; if not, its output is shown, and the back
 * button there leads to the list of test variants for that file.
 *
 * Reports: one per file as in a single run, but only for the first 40 files of a
 * sequence, so that a repeat mode left running does not fill the drive.
 *
 * For tests: the first line of homebrew/play_variant on a drive, a number 0..6, replaces
 * the variant (the MV_ list; 5 = software decode without picture, the one that runs in
 * the emulator). */
static int video_play_from(int i) {
    static int order[FE_MAX];
    static int seeded;
    int n = 0, pos = 0, k, fails = 0, good_round = 0, played = 0, ok = 0, variant = MV_BOTH_FG;
    if (!seeded) { srand((unsigned)time(NULL) ^ (unsigned)now_ms() ^ (unsigned)getpid()); seeded = 1; }
    for (k = 0; k < g_fn; k++) {
        if (g_fe[k].dir || g_fe[k].target[0] || !video_supported(g_fe[k].name)) continue;
        if (k == i) pos = n;
        order[n++] = k;
    }
    if (g_pm == PM_ONE || g_pm == PM_REP1 || !n) { order[0] = i; n = 1; pos = 0; }
    if (g_pm == PM_SHUFFLE) {
        k = order[0]; order[0] = order[pos]; order[pos] = k; pos = 0;
        for (k = n - 1; k > 1; k--) { int j = 1 + rand() % k, t = order[k]; order[k] = order[j]; order[j] = t; }
    }
    drives_scan();
    for (k = 0; k < g_ndrv; k++) {
        char pv[160], line[8];
        FILE *fp;
        snprintf(pv, sizeof(pv), "%s/homebrew/play_variant", g_drv[k].mnt);
        if (!(fp = fopen(pv, "r"))) continue;
        if (fgets(line, sizeof(line), fp) && line[0] >= '0' && line[0] < '0' + MV_N) variant = line[0] - '0';
        fclose(fp);
        break;
    }
    g_mv_back = PAGE_FILES;
    logf_("files: play mode %s, %d file(s), variant %d", pm_names[g_pm], n, variant);
    for (;;) {
        const struct fent *e = &g_fe[order[pos]];
        int good;
        snprintf(g_mv_path, sizeof(g_mv_path), "%s/%s", strcmp(g_fpath, "/") ? g_fpath : "", e->name);
        fit_label(g_mv_title, sizeof(g_mv_title), e->name, F_TITLE, 560);
        mv_list.top = 0;
        if (g_pm == PM_ONE) g_mv_seq[0] = 0;
        else if (g_pm == PM_REP1) snprintf(g_mv_seq, sizeof(g_mv_seq), "Play mode: %s, time %d.", pm_names[g_pm], played + 1);
        else snprintf(g_mv_seq, sizeof(g_mv_seq), "Play mode: %s, file %d of %d.", pm_names[g_pm], pos + 1, n);
        g_mv_noreport = played >= 40;
        logf_("files: play %s", g_mv_path);
        ok = media_run(variant);
        played++;
        if (g_mv_end) break;                                            /* stopped, killed or not started */
        good = ok && g_mv_eos;
        if (good) { fails = 0; good_round = 1; } else { fails++; logf_("files: %s did not play (%ld ms%s), %d in a row", e->name, g_mv_ms, g_mv_err ? ", error" : ", no end of stream", fails); }
        if (g_pm == PM_ONE) break;
        if (g_pm == PM_REP1) { if (!good) break; continue; }
        if (fails >= 3) break;
        if (++pos >= n) {
            if (g_pm == PM_ALL || !good_round) break;
            pos = 0; good_round = 0;
            if (g_pm == PM_SHUFFLE && n > 1) {
                int last = order[n - 1];
                for (k = n - 1; k > 0; k--) { int j = rand() % (k + 1), t = order[k]; order[k] = order[j]; order[j] = t; }
                if (order[0] == last) { int j = 1 + rand() % (n - 1); order[0] = order[j]; order[j] = last; }
            }
        }
    }
    logf_("files: sequence over after %d run(s), last %s", played, g_mv_end ? "stopped" : ok ? "ended cleanly" : "failed");
    g_mv_seq[0] = 0; g_mv_noreport = 0;
    /* a stop that was asked for leads back to the list also when the program was ended by
     * the signal itself (a touch in its first moments, before it handles the signal) */
    if (ok || (g_mv_end == 1 && !g_mv_err)) return PAGE_FILES;
    g_txt_back = PAGE_VPLAY;
    return PAGE_TEXT;
}

static int files_tap(int x, int y) {
    int hit = hit_buttons(x, y), i;
    char p[640];
    if (hit == HIT_BACK) {
        char *slash;
        if (!g_fpath[0]) return PAGE_MENU;
        if (!strcmp(g_fpath, g_froot)) g_fpath[0] = 0;                  /* top of a drive: back to the drives */
        else if ((slash = strrchr(g_fpath, '/')) == g_fpath) strcpy(g_fpath, "/");
        else if (slash) *slash = 0;
        files_load();
        return PAGE_FILES;
    }
    if (g_fn > ROWS_PER_PAGE) {
        if (hit == HIT_UP) { if (g_ftop >= ROWS_PER_PAGE) g_ftop -= ROWS_PER_PAGE; return PAGE_FILES; }
        if (hit == HIT_DOWN) { if (g_ftop + ROWS_PER_PAGE < g_fn) g_ftop += ROWS_PER_PAGE; return PAGE_FILES; }
    }
    if (hit != HIT_NONE || x < ROW_X || x >= ROW_X + ROW_W || y < ROW_Y0) return PAGE_FILES;
    i = (y - ROW_Y0) / ROW_PITCH;
    if ((y - ROW_Y0) % ROW_PITCH >= ROW_H || g_ftop + i >= g_fn) return PAGE_FILES;
    i += g_ftop;
    if (g_fe[i].target[0]) {                                            /* a drive or the system root */
        snprintf(g_fpath, sizeof(g_fpath), "%s", g_fe[i].target);
        snprintf(g_froot, sizeof(g_froot), "%s", g_fe[i].target);
        snprintf(g_frootlabel, sizeof(g_frootlabel), "%s", !strcmp(g_froot, "/") ? "/" : !strncmp(g_fe[i].name, "USB", 3) ? "USB" : "SD");
        files_load();
        return PAGE_FILES;
    }
    snprintf(p, sizeof(p), "%s/%s", strcmp(g_fpath, "/") ? g_fpath : "", g_fe[i].name);
    if (g_fe[i].dir) {
        if (strlen(p) < sizeof(g_fpath)) { strcpy(g_fpath, p); files_load(); }
        return PAGE_FILES;
    }
    if (image_supported(g_fe[i].name)) {                                /* viewer over this folder's pictures */
        int k;
        g_nimgs = 0; g_img_idx = 0;
        memset(g_v_userrot, -1, sizeof(g_v_userrot));
        snprintf(g_img_dir, sizeof(g_img_dir), "%s", g_fpath);
        snprintf(g_img_dirlabel, sizeof(g_img_dirlabel), "%s", g_frootlabel);
        for (k = 0; k < g_fn && g_nimgs < MAX_IMAGES; k++) {
            if (g_fe[k].dir || !image_supported(g_fe[k].name) || strlen(g_fe[k].name) >= sizeof(g_imgs[0])) continue;
            if (k == i) g_img_idx = g_nimgs;
            strcpy(g_imgs[g_nimgs++], g_fe[k].name);
        }
        g_v_loaded = -1;
        g_v_back = PAGE_FILES;
        logf_("files: viewer on %s, %d picture(s), starting at %d", g_fpath, g_nimgs, g_img_idx + 1);
        return PAGE_VIEWER;
    }
    if (video_supported(g_fe[i].name)) return video_play_from(i);
    return files_open_text(p, g_fe[i].name, g_fe[i].size);
}

static void draw_page(int page) {
    if (page == PAGE_MENU) draw_list(&main_list);
    else if (page == PAGE_FILES) draw_files();
    else if (page == PAGE_VIEWER) draw_viewer();
    else if (page == PAGE_CARD) draw_card();
    else if (page == PAGE_REPORTS) draw_list(&report_list);
    else if (page == PAGE_TEXT) draw_text_page();
    else if (page == PAGE_MEDIA) draw_list(&media_list);
    else if (page == PAGE_VPLAY) draw_list(&mv_list);
    else if (page == PAGE_APPS) {
        draw_list(&app_list);
        if (g_napp == 0) {
            text(48, 110, F_LIST, C_WHITE, "No apps found.");
            text(48, 150, F_SMALL, C_GREY, "Put an executable at homebrew/apps/<name>/app on a drive");
            text(48, 178, F_SMALL, C_GREY, "(optional homebrew/apps/<name>/app.ini: name=, args=, env=).");
            if (g_apps_status[0]) text(48, 220, F_SMALL, C_GREY, g_apps_status);
        }
    }
}

/* A tap at (x,y) on page: returns the next page. */
static int handle_tap(int page, int x, int y) {
    int hit;
    if (page == PAGE_MENU) {
        hit = list_hit(&main_list, x, y);
        if (hit == HIT_BACK) return PAGE_EXIT;
        if (hit == 0) { g_fpath[0] = 0; files_load(); return PAGE_FILES; }
        if (hit == 1) { apps_scan(); app_list.top = 0; return PAGE_APPS; }
        if (hit == 2) {
            /* tools/net/hb_net.sh (patcher --net-shell): loads the USB Ethernet driver, sets
             * an address and starts the SSH server, if a drive has homebrew/net/authorized_keys.
             * Its output is the page, and is saved as a report. */
            const char *sc = getenv("HB_NET");
            char cmd[400];
            draw_title("Network");
            draw_back_button();
            text(48, 100, F_LIST, C_WHITE, "Starting...");
            text(48, 150, F_SMALL, C_GREY, "Up to half a minute (driver, address, server).");
            if (g_fbfd >= 0) present();
            snprintf(cmd, sizeof(cmd), "S=%s; if [ -f $S ]; then sh $S start 2>&1; else echo \"This build has no network script ($S): build with the patcher option --net-shell.\"; fi",
                     sc ? sc : "/opt/hb_net.sh");
            run_text("Network", cmd, "network");
            g_txt_back = PAGE_MENU;
            return PAGE_TEXT;
        }
        if (hit == 3) { media_list.top = 0; return PAGE_MEDIA; }
        if (hit == 4) { report_list.top = 0; return PAGE_REPORTS; }
        if (hit == 5) {
            const char *sc = getenv("HB_ENVDUMP");
            char cmd[300];
            draw_title("Environment dump");
            draw_back_button();
            text(48, 100, F_LIST, C_WHITE, "Collecting...");
            if (g_fbfd >= 0) present();
            snprintf(cmd, sizeof(cmd), "%s --now", sc ? sc : "/opt/hb_envdump.sh");
            run_text("Environment dump", cmd, "envdump_result");     /* the outcome is also saved as a report */
            g_txt_back = PAGE_MENU;
            return PAGE_TEXT;
        }
        if (hit == 6) return PAGE_CARD;
        return PAGE_MENU;
    }
    if (page == PAGE_APPS) {
        hit = list_hit(&app_list, x, y);
        if (hit == HIT_BACK) return PAGE_MENU;
        if (hit >= 0 && hit < g_napp) return launch_app(hit);
        return PAGE_APPS;
    }
    if (page == PAGE_MEDIA) {
        hit = list_hit(&media_list, x, y);
        if (hit == HIT_BACK) return PAGE_MENU;
        if (hit == 0) { media_info(); g_txt_back = PAGE_MEDIA; return PAGE_TEXT; }
        if (hit == 3) {
            g_adev_choice = (g_adev_choice + 1) % (int)(sizeof(adev_choices) / sizeof(adev_choices[0]));
            snprintf(g_adev_row, sizeof(g_adev_row), "Sound output: %s", g_adev_choice ? adev_choices[g_adev_choice] : "automatic");
            logf_("media: sound output set to %s", g_adev_choice ? adev_choices[g_adev_choice] : "automatic");
            return PAGE_MEDIA;
        }
        if (hit == 2) {
            g_pm = (g_pm + 1) % PM_N;
            snprintf(g_pm_row, sizeof(g_pm_row), "Play mode: %s", pm_names[g_pm]);
            logf_("media: play mode set to %s", pm_names[g_pm]);
            return PAGE_MEDIA;
        }
        if (hit >= 1 && hit <= 4) {
            static const int v[] = { 0, MV_TONE, MV_TONE_APLAY, MV_TONE_DEFAULT, MV_TONE_ALL };
            media_run(v[hit]); g_txt_back = PAGE_MEDIA; return PAGE_TEXT;
        }
        if (hit == 5) {
            if (g_mv_path[0]) { mv_list.top = 0; g_mv_back = PAGE_MEDIA; return PAGE_VPLAY; }
            snprintf(g_txt_title, sizeof(g_txt_title), "Media test");
            g_txt_status[0] = 0;
            {
                static const char msg[] = "No video has been opened yet.\nOpen an .mp4, .m4v or .mov file in Files first.\n";
                text_set(msg, sizeof(msg) - 1);
            }
            g_txt_back = PAGE_MEDIA;
            return PAGE_TEXT;
        }
        return PAGE_MEDIA;
    }
    if (page == PAGE_VPLAY) {
        hit = list_hit(&mv_list, x, y);
        if (hit == HIT_BACK) return g_mv_back;
        if (hit >= 0 && hit < MV_N) { media_run(hit); g_txt_back = PAGE_VPLAY; return PAGE_TEXT; }
        return PAGE_VPLAY;
    }
    if (page == PAGE_VIEWER) return viewer_tap(x, y);
    if (page == PAGE_FILES) return files_tap(x, y);
    if (page == PAGE_REPORTS) {
        hit = list_hit(&report_list, x, y);
        if (hit == HIT_BACK) return PAGE_MENU;
        if (hit >= 0) { run_report(hit); g_txt_back = PAGE_REPORTS; return PAGE_TEXT; }
        return PAGE_REPORTS;
    }
    if (page == PAGE_TEXT) {
        hit = hit_buttons(x, y);
        if (hit == HIT_BACK) return g_txt_back;
        if (hit == HIT_NONE && y >= 70) hit = y >= 70 + (H - 70) / 2 ? HIT_DOWN : HIT_UP;
        if (hit == HIT_DOWN && g_txt_top + TEXT_ROWS < g_txt_lines) g_txt_top += TEXT_ROWS;
        if (hit == HIT_UP) g_txt_top = g_txt_top >= TEXT_ROWS ? g_txt_top - TEXT_ROWS : 0;
        return PAGE_TEXT;
    }
    return PAGE_MENU;   /* test card: any touch goes back */
}

/* ================= keys / main ================= */

static int g_sock = -1, g_key_a = 3, g_key_b = 5, g_hold_ms = 2000;
/* Where key records are read from: the unix socket hb_tap feeds (normal mode), or
 * /dev/event0 directly (--app mode, when this launcher runs as a child of another and
 * there is no socket feeder). The record format is the same 16-byte input_event either
 * way, so keys_read() reads whichever with read(). */
static int g_key_src = -1, g_app_mode;
static unsigned g_down;
static long g_both_since;
static int g_fired;      /* this chord press has already triggered */
/* Function keys that close an open session when released (hmi handles the same key
 * itself and shows its page): codes 1-5 and 10 cover RADIO, MEDIA, PHONE, VOICE, APP and
 * SETUP on PQ and MQB units. Code 6 (press of the tuning dial) and anything else is left
 * alone. Only a key that went down while the session was open counts, so letting go of
 * the chord keys after opening does not close it. */
static unsigned g_close_mask = 1u << 1 | 1u << 2 | 1u << 3 | 1u << 4 | 1u << 5 | 1u << 10;
static unsigned g_sess_pressed;
static int g_in_session, g_close_key, g_no_overlay;
static long g_press_ms[32];          /* when each key went down */
#define CLOSE_MIN_PRESS_MS 120       /* a shorter press is contact bounce, not a key press */

/* Read forwarded key records and update the chord state. */
static void keys_read(void) {
    struct hb_ev ev[4];
    unsigned chord = (1u << g_key_a) | (1u << g_key_b);
    ssize_t got = read(g_key_src, ev, sizeof(ev));      /* g_key_src is non-blocking */
    int i;
    for (i = 0; i < (int)(got / (ssize_t)sizeof(ev[0])); i++) {
        unsigned was = g_down;
        if (ev[i].type != 1 || ev[i].code > 31) continue;
        if (ev[i].value) g_down |= 1u << ev[i].code;
        else g_down &= ~(1u << ev[i].code);
        logf_("key code=%u value=%d down=0x%x", ev[i].code, ev[i].value, g_down);
        if ((g_down & chord) == chord && (was & chord) != chord) g_both_since = now_ms();
        if ((g_down & chord) != chord) g_fired = 0;
        if (ev[i].value && !(was & (1u << ev[i].code))) g_press_ms[ev[i].code] = now_ms();
        if (g_in_session) {
            unsigned bit = 1u << ev[i].code;
            if (ev[i].value) g_sess_pressed |= bit;
            else if ((g_sess_pressed & bit & g_close_mask) && !g_close_key) {
                /* a real press only: the keypad may bounce when the chord keys are let go
                 * right after the session opened (release, press, release within ms) */
                if (now_ms() - g_press_ms[ev[i].code] >= CLOSE_MIN_PRESS_MS) g_close_key = ev[i].code;
                else { g_sess_pressed &= ~bit; logf_("key %u: %ld ms press ignored", ev[i].code, now_ms() - g_press_ms[ev[i].code]); }
            }
        }
    }
}

/* ms until the chord would trigger, 0 if due now, -1 if not pending */
static int chord_wait(void) {
    unsigned chord = (1u << g_key_a) | (1u << g_key_b);
    long left;
    if ((g_down & chord) != chord || g_fired) return -1;
    left = g_both_since + g_hold_ms - now_ms();
    return left > 0 ? (int)left : 0;
}

/* ================= media test =================
 * Diagnostic for a video player and for sound from a program of ours. Nothing here is a
 * player yet: each entry runs one gst-launch pipeline built from elements the firmware
 * already has (vpudec = hardware decoder, mfw_v4lsink = video output, ffdec_aac,
 * alsasink) plus qtdemux from the media patch, and shows and saves what gst-launch
 * printed, how it ended and how long it ran. Whether there was a picture, where, and
 * whether there was sound has to be seen and heard by the person in the car.
 *
 * Planes: mfw_v4lsink draws through /dev/video17 ("DISP3 FG", the plane the session's
 * own picture is on) or /dev/video16 ("DISP3 BG", hmi's plane). For the overlay variants
 * the session stops drawing and leaves fb1 the opaque top plane; for the main plane
 * variant fb1 is blanked. Afterwards the session takes fb1 back (overlay_resume).
 *
 * The two "decode speed" entries decode the whole file as fast as possible into
 * fakesink: running time against the file's length says whether the hardware decoder
 * works at all, and how far software decoding (ffdec_h264) is from real time. */
#include <sys/wait.h>
#include <math.h>

/* The firmware ships /usr/bin/gst-launch-0.10 and gst-inspect-0.10 without the execute
 * bit (mode 0644, on a read-only root file system; seen in the package and in the unit's
 * environment dump), so "gst-launch" answers "Permission denied". They are started
 * through the dynamic loader instead, which only needs to read the file. $G and $I are
 * the two commands. */
#define MEDIA_ENV_ \
    "R=/tmp; [ -d /dev/shm ] && R=/dev/shm; export HB_R=$R GST_REGISTRY=$R/hb_gst_registry.bin " \
    "GST_PLUGIN_PATH=/opt/gstplugins GST_REGISTRY_FORK=no GST_DEBUG_NO_COLOR=1; " \
    "L=; for l in /lib/ld-linux.so.3 /lib/ld-linux-armhf.so.3 /lib/ld-linux.so.2; do [ -e $l ] && { L=$l; break; }; done; " \
    "G=/usr/bin/gst-launch-0.10; [ -x $G ] || G=\"$L $G\"; I=/usr/bin/gst-inspect-0.10; [ -x $I ] || I=\"$L $I\"; "
static const char MEDIA_ENV[] = MEDIA_ENV_ "export GST_DEBUG=2; ";

static const char *media_tmp(void) { struct stat st; return (!stat("/dev/shm", &st) && S_ISDIR(st.st_mode)) ? "/dev/shm" : "/tmp"; }

static void media_info(void) {
    static const char sc[] =
        MEDIA_ENV_
        "echo \"== commands: $G / $I\"; ls -l /usr/bin/gst-launch-0.10 /usr/bin/gst-inspect-0.10 /usr/bin/aplay /lib/ld-linux* 2>&1;"
        "echo '== sound cards'; cat /proc/asound/cards 2>&1; echo '== pcm'; cat /proc/asound/pcm 2>&1;"
        /* Reading a stream's status file can block for ever (it did in the emulator, on
         * card0/pcm0c), so each file is read by its own background cat, and whatever has
         * not answered after two seconds is killed. */
        "echo '== pcm stream status and hw params (2 s limit per file)'; T=$R/hb_pcm; i=100; PIDS=;"
        "for f in /proc/asound/card*/pcm*/sub*/status /proc/asound/card*/pcm*/sub*/hw_params; do [ -e $f ] || continue;"
        " ( echo \"-- $f\"; exec cat $f ) > $T.$i 2>&1 & PIDS=\"$PIDS $!\"; i=$((i+1)); done;"
        "sleep 2; for q in $PIDS; do kill -9 $q 2>/dev/null && echo \"(a read did not answer and was stopped)\"; done;"
        "cat $T.* 2>/dev/null; rm -f $T.*;"
        "echo '== /dev/snd'; ls -l /dev/snd 2>&1;"
        "echo '== video devices'; for d in /sys/class/video4linux/*; do [ -e $d/name ] && echo \"$d: $(cat $d/name)\"; done;"
        "ls -l /dev/video* /dev/mxc_vpu /dev/mxc_ipu 2>&1;"
        "echo '== framebuffers'; for d in /sys/class/graphics/fb*; do echo \"$d: $(cat $d/name 2>/dev/null)"
        " blank=$(cat $d/blank 2>/dev/null) mode=$(cat $d/mode 2>/dev/null) bpp=$(cat $d/bits_per_pixel 2>/dev/null)"
        " virtual=$(cat $d/virtual_size 2>/dev/null)\"; done;"
        "echo '== elements'; for e in qtdemux vpudec mfw_v4lsink ffdec_h264 ffdec_aac alsasink wavparse audioconvert"
        " audioresample fakesink queue; do if $I $e >/dev/null 2>&1; then echo \"$e: present\"; else echo \"$e: MISSING\"; fi; done;"
        "echo '== vpudec'; $I vpudec 2>&1 | head -n 140;"
        "echo '== mfw_v4lsink'; $I mfw_v4lsink 2>&1 | head -n 140;"
        "echo '== alsasink'; $I alsasink 2>&1 | head -n 80;"
        "echo '== asound.conf (pcm names)'; grep -n '^pcm\\|^ctl\\|pcm \"' /etc/asound.conf 2>&1;"
        "echo '== media processes'; ps | grep -i 'media\\|gst\\|carplay\\|hmi' | grep -v grep";
    draw_title("Media test");
    draw_back_button();
    text(48, 100, F_LIST, C_WHITE, "Collecting...");
    if (g_fbfd >= 0) present();
    run_text("Audio and video info", sc, "media_info");
}

/* 3 s of 440 Hz, 44.1 kHz 16-bit stereo, about -12 dB, 30 ms fades */
static int media_write_tone(const char *path) {
    enum { RATE = 44100, N = RATE * 3 };
    static const unsigned char hdr0[] = "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0\x02\0\x44\xac\0\0\x10\xb1\x02\0\x04\0\x10\0data\0\0\0\0";
    unsigned char hdr[44];
    int16_t *pcm = malloc((size_t)N * 4);
    uint32_t dlen = N * 4, rlen = dlen + 36;
    FILE *fp;
    int i, ok;
    if (!pcm) return -1;
    memcpy(hdr, hdr0, 44);
    memcpy(hdr + 4, &rlen, 4); memcpy(hdr + 40, &dlen, 4);        /* little-endian host and target */
    for (i = 0; i < N; i++) {
        double env = i < RATE * 3 / 100 ? i / (RATE * 0.03) : i > N - RATE * 3 / 100 ? (N - i) / (RATE * 0.03) : 1.0;
        int16_t v = (int16_t)(8000.0 * env * sin(2.0 * 3.14159265358979 * 440.0 * i / RATE));
        pcm[2 * i] = pcm[2 * i + 1] = v;
    }
    fp = fopen(path, "wb");
    ok = fp && fwrite(hdr, 1, 44, fp) == 44 && fwrite(pcm, 4, N, fp) == (size_t)N;
    if (fp) fclose(fp);
    free(pcm);
    return ok ? 0 : -1;
}

/* output of a short shell command into out (always NUL-terminated) */
static void media_capture(const char *cmd, char *out, size_t cap) {
    FILE *fp = popen(cmd, "r");
    size_t n = 0;
    if (fp) { n = fread(out, 1, cap - 1, fp); pclose(fp); }
    out[n] = 0;
}

static int media_run(int variant) {
    static int reg_ms = -1;
    static const char *const slugs[] = { "media_av_overlay", "media_v_overlay", "media_audio", "media_av_sw_overlay", "media_dec_hw", "media_dec_sw", "media_av_main", "", "media_tone", "media_tone_aplay", "media_tone_default", "media_tone_all" };
    /* By container. MP4/MOV: qtdemux, which hands H.264 over in the MP4 layout (length
     * prefixed, "avc"). AVI: the stock avidemux, where H.264 is in the byte-stream layout
     * (start codes), as the decoder gets it from the stock software; sound there is MP3.
     * .h264/.264: a raw byte stream straight into the decoder, no sound.
     *
     * On the unit (builds 5.9.9.43 and 44) the hardware decoder plays the byte-stream
     * layout and MPEG-4 and MJPEG from MP4/MOV, and fails on H.264 in the MP4 layout. So
     * for H.264 in MP4/MOV the hardware variants get the video from this program itself
     * (hb_mp4.h: `hb_launcher --avi FILE | gst-launch fdsrc ! avidemux ! ...`), and qtdemux
     * only supplies the sound, in a second branch of the same pipeline. The video goes
     * through the pipe as an AVI stream so that the stock avidemux hands the decoder one
     * whole frame per buffer, stamped from the track's frame rate: a bare byte stream
     * arrives in 4 KiB pieces, and 720p and 1080p then dropped nearly every picture on
     * the unit (5.9.9.45). */
    int is_avi = has_ext(g_mv_path, ".avi"), is_raw = has_ext(g_mv_path, ".h264") || has_ext(g_mv_path, ".264");
    char VDEC[200], ADEC[200];
    static char irq0[400], irq1[400], kmsg[3000], speed[200];
    static const char *const tlabel[] = { "Tone, media output, GStreamer", "Tone, media output, aplay", "Tone, default output, aplay", "Tone on each output in turn" };
    int tone = variant >= MV_TONE;
    const char *label = tone ? tlabel[variant - MV_TONE] : mv_items[variant];
    const char *how = "ended by itself";
    const char *tmp = media_tmp();
    char pipe_[700], cmd[1500], logp[64], tonep[64], hdr[3200], *raw;
    int plane = (variant == MV_BOTH_FG || variant == MV_VIDEO_FG || variant == MV_SW_FG) ? 17 : variant == MV_BOTH_BG ? 16 : 0;
    int with_sound = !is_raw && variant != MV_VIDEO_FG;
    int feed = 0;                 /* H.264 from MP4 through --avi */
    struct mp4_avc mp4;
    char mp4why[160] = "", self[256] = "/opt/hb_launcher";
    int status = 0, stopping = 0, done = 0, hl, late_stop = 0;
    long t0, t_stop = 0, last_draw = 0, ms;
    size_t len = 0, cap = TEXT_MAX;
    struct stat st;
    pid_t pid;

    snprintf(logp, sizeof(logp), "%s/hb_media.log", tmp);
    snprintf(tonep, sizeof(tonep), "%s/hb_tone.wav", tmp);
    if (tone) {
        if (media_write_tone(tonep)) logf_("media: cannot write %s: %s", tonep, strerror(errno));
        if (variant == MV_TONE) snprintf(pipe_, sizeof(pipe_), "filesrc location=%s ! wavparse ! audioconvert ! audioresample ! alsasink device=$HB_ADEV", tonep);
        else if (variant == MV_TONE_APLAY) snprintf(pipe_, sizeof(pipe_), "aplay -D $HB_ADEV %s", tonep);
        else if (variant == MV_TONE_DEFAULT) snprintf(pipe_, sizeof(pipe_), "aplay %s", tonep);
        else snprintf(pipe_, sizeof(pipe_),        /* every playback stream of both cards, 3 s each */
                      "for d in 0,0 0,1 0,2 0,3 0,4 1,1 1,2; do echo \"== output plughw:$d\"; aplay -D plughw:$d %s; echo \"exit code $?\"; done", tonep);
    } else {
        /* a raw stream carries no caps, and a bare "video/x-h264" filter is refused ("Filter
         * caps do not completely specify the output format"); with size and frame rate it
         * is accepted (emulator). The values are nominal: the decoder takes the real size
         * from the stream, and the frame rate only paces the display (25 per second). */
        if (is_raw) snprintf(VDEC, sizeof(VDEC), "filesrc location=\"$HB_F\" ! \"video/x-h264,width=854,height=480,framerate=(fraction)25/1\" ! ");
        else snprintf(VDEC, sizeof(VDEC), "filesrc location=\"$HB_F\" ! %s name=d d.video_00 ! queue ! ", is_avi ? "avidemux" : "qtdemux");
        snprintf(ADEC, sizeof(ADEC), "d.audio_00 ! queue ! %s ! audioconvert ! audioresample ! alsasink device=$HB_ADEV", is_avi ? "ffdec_mp3" : "ffdec_aac");
        memset(&mp4, 0, sizeof(mp4));
        if (!is_avi && !is_raw && variant != MV_SW_FG && variant != MV_DEC_SW && variant != MV_AUDIO &&
            mp4_probe(g_mv_path, &mp4, mp4why, sizeof(mp4why))) {
            ssize_t sl = readlink("/proc/self/exe", self, sizeof(self) - 1);
            if (sl > 0) self[sl] = 0; else snprintf(self, sizeof(self), "/opt/hb_launcher");
            feed = 1;
            if (strcmp(mp4.sound, "mp4a")) with_sound = 0;        /* no sound track, or not AAC */
            snprintf(VDEC, sizeof(VDEC), "fdsrc ! avidemux name=v v.video_00 ! queue ! ");
            snprintf(ADEC, sizeof(ADEC), "filesrc location=\"$HB_F\" ! qtdemux name=d d.audio_00 ! queue ! ffdec_aac ! audioconvert ! audioresample ! alsasink device=$HB_ADEV");
        }
        if (plane) {
            snprintf(pipe_, sizeof(pipe_), "%s%s ! mfw_v4lsink device=/dev/video%d%s%s", VDEC, variant == MV_SW_FG ? "ffdec_h264" : "vpudec", plane,
                     with_sound ? " " : "", with_sound ? ADEC : "");
        } else if (variant == MV_AUDIO) {
            if (is_raw) snprintf(pipe_, sizeof(pipe_), "filesrc location=\"$HB_F\" ! fakesink");       /* no sound in a raw stream */
            else snprintf(pipe_, sizeof(pipe_), "filesrc location=\"$HB_F\" ! %s name=d %s", is_avi ? "avidemux" : "qtdemux", ADEC);
        } else {
            /* fakesink reports every buffer (-v prints it): frames and media time are counted from that */
            snprintf(pipe_, sizeof(pipe_), "%s%s ! fakesink sync=false", VDEC, variant == MV_DEC_HW ? "vpudec" : "ffdec_h264");
        }
    }
    setenv("HB_F", g_mv_path, 1);
    setenv("HB_SELF", self, 1);
    {   /* Sound device. The ALSA "default" of this unit leads to hw:1,1 (the MirrorLink
         * stream); the stock player is started with "hw:0,2" and opens plughw:0,2, so that
         * is used here. The first line of a file homebrew/audio_device on a drive
         * replaces it, for trying others without a new build. */
        /* Default 5.9.9.46..52 was plughw:1,1; from the next build it is plughw:0,2 =
         * ESAI_ASRC, the same ESAI the stock player uses but through the i.MX6 hardware
         * ASRC (confirmed via /proc/asound/pcm over SSH, 2026-12-19), so any rate is
         * resampled in hardware. 0,0 is the direct ESAI (dmix path); 1,1 is the MirrorLink
         * SSI on card 1. The menu "Sound output" row and a homebrew/audio_device file still
         * override this. */
        char adev[48] = "plughw:0,2", p[160];
        int k;
        drives_scan();
        if (g_adev_choice) snprintf(adev, sizeof(adev), "%s", adev_choices[g_adev_choice]);     /* chosen in the menu: wins over the file */
        for (k = 0; k < g_ndrv && !g_adev_choice; k++) {
            FILE *fp;
            snprintf(p, sizeof(p), "%s/homebrew/audio_device", g_drv[k].mnt);
            if ((fp = fopen(p, "r"))) {
                char line[48];
                if (fgets(line, sizeof(line), fp)) {
                    size_t n = strcspn(line, "\r\n \t");
                    line[n] = 0;
                    if (n && strspn(line, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:,_.-") == n) snprintf(adev, sizeof(adev), "%s", line);
                }
                fclose(fp);
                break;
            }
        }
        setenv("HB_ADEV", adev, 1);
        snprintf(g_mv_adev, sizeof(g_mv_adev), "%s", adev);
    }

    draw_title("Media test");
    draw_back_button();
    text(48, 100, F_LIST, C_WHITE, label);
    text(48, 150, F_SMALL, C_GREY, "Preparing...");
    if (!tone && g_mv_seq[0]) text(48, 230, F_SMALL, C_GREY, g_mv_seq);
    if (g_fbfd >= 0) present();
    if (reg_ms < 0) {             /* the first GStreamer start scans every plugin: keep that out of the timing */
        long r0 = now_ms();
        snprintf(cmd, sizeof(cmd), "%s $I fakesink >/dev/null 2>&1", MEDIA_ENV);
        if (system(cmd)) logf_("media: gst-inspect did not run cleanly");
        reg_ms = (int)(now_ms() - r0);
        logf_("media: plugin registry prepared in %d ms", reg_ms);
    }
    if (variant == MV_TONE_ALL) snprintf(cmd, sizeof(cmd), "%s", pipe_);
    else if (tone && variant != MV_TONE) snprintf(cmd, sizeof(cmd), "exec %s", pipe_);
    else if (feed) snprintf(cmd, sizeof(cmd), "%s \"$HB_SELF\" --avi \"$HB_F\" | $G -v %s", MEDIA_ENV, pipe_);
    else snprintf(cmd, sizeof(cmd), "%s exec $G -v %s", MEDIA_ENV, pipe_);

    /* the screen during the run */
    if (plane) {
        text(48, 190, F_SMALL, C_GREY, "The picture should appear now. Touch the screen to stop.");
        if (g_fbfd >= 0) present();
        overlay_pause(plane == 16);
    }
    logf_("media: %s: %s", label, pipe_);
    media_capture("grep -i 'vpu\\|ipu' /proc/interrupts 2>&1", irq0, sizeof(irq0));
    t0 = now_ms();
    pid = fork();
    if (pid == 0) {
        int fd = open(logp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); }
        fd = open("/dev/null", O_RDONLY);
        if (fd >= 0) { dup2(fd, 0); if (fd > 0) close(fd); }
        g_ofd = -1;                                   /* not ours to release */
        setpgid(0, 0);                                /* own process group: a stop reaches a shell loop's children */
        signal(SIGINT, SIG_DFL); signal(SIGTERM, SIG_DFL);
        execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
    if (pid < 0) { logf_("media: fork: %s", strerror(errno)); done = 1; how = "could not start"; }
    while (!done) {
        struct pollfd pfd[2] = { { g_sock, POLLIN, 0 }, { g_tfd, POLLIN, 0 } };
        int x, y, t;
        poll(pfd, g_tfd >= 0 ? 2 : 1, 100);
        if (pfd[0].revents & POLLIN) keys_read();
        t = (g_tfd >= 0 && (pfd[1].revents & POLLIN)) ? touch_poll(&x, &y) : 0;
        if (waitpid(pid, &status, WNOHANG) == pid) {
            /* a tap read in the same turn as the end of the program still counts as a stop
             * for a sequence (emulator: the launcher gets little CPU time while a file
             * decodes, and three taps in a row arrived exactly then) */
            if (!stopping && ((t & TOUCH_TAP) || g_close_key)) late_stop = 1;
            break;
        }
        if (!stopping) {
            const char *why = NULL;
            if (t & TOUCH_TAP) why = "stopped by touch";
            else if (g_close_key || chord_wait() == 0) why = "stopped by a key";
            else if (now_ms() - t0 > 20 * 60 * 1000L) why = "stopped after 20 minutes";
            if (why) { how = why; stopping = 1; t_stop = now_ms(); kill(-pid, SIGINT); kill(pid, SIGINT); }
        } else if (stopping == 1 && now_ms() - t_stop > 4000) {
            how = "did not stop when asked, killed"; stopping = 2; kill(-pid, SIGKILL); kill(pid, SIGKILL);
        }
        if (!plane && now_ms() - last_draw >= 1000) {
            last_draw = now_ms();
            draw_title("Media test");
            draw_back_button();
            text(48, 100, F_LIST, C_WHITE, label);
            textf(48, 150, F_SMALL, C_GREY, "Running, %ld s. Touch the screen to stop.", (now_ms() - t0) / 1000);
            if (variant == MV_TONE_ALL) {             /* which output is sounding: last "== output" line of the log */
                FILE *lf = fopen(logp, "r");
                char line[120], cur[120] = "";
                if (lf) {
                    while (fgets(line, sizeof(line), lf)) if (!strncmp(line, "== output ", 10)) { line[strcspn(line, "\n")] = 0; snprintf(cur, sizeof(cur), "%s", line + 3); }
                    fclose(lf);
                }
                text(48, 210, F_LIST, C_WHITE, cur);
            }
            if (g_fbfd >= 0) present();
        }
    }
    if (pid > 0) {                /* a pipe leaves two programs behind the shell: wait until the whole group is gone */
        long w0 = now_ms();
        while (kill(-pid, 0) == 0 && now_ms() - w0 < 5000) usleep(50 * 1000);
        if (kill(-pid, 0) == 0) { kill(-pid, SIGKILL); usleep(200 * 1000); }
    }
    ms = now_ms() - t0;
    g_mv_ms = ms; g_mv_end = pid < 0 ? 3 : stopping ? stopping : late_stop;
    {   /* gst-launch 0.10 ends with exit code 0 after a pipeline error too (emulator: a file
         * of random bytes), so the outcome is read from its output */
        FILE *lf = fopen(logp, "r");
        char line[512];
        g_mv_eos = g_mv_err = 0;
        if (lf) {
            while (fgets(line, sizeof(line), lf)) {
                if (!strncmp(line, "ERROR: ", 7)) g_mv_err = 1;
                else if (!strncmp(line, "Got EOS from element", 20)) g_mv_eos = 1;
            }
            fclose(lf);
        }
    }
    if (plane) overlay_resume();
    media_capture("grep -i 'vpu\\|ipu' /proc/interrupts 2>&1", irq1, sizeof(irq1));
    media_capture("dmesg 2>&1 | tail -n 25", kmsg, sizeof(kmsg));
    speed[0] = 0;
    if (variant == MV_DEC_HW || variant == MV_DEC_SW) {        /* frames and media time reached, from fakesink's lines */
        FILE *lf = fopen(logp, "r");
        char line[512];
        long frames = 0;
        double last = -1;
        if (lf) {
            while (fgets(line, sizeof(line), lf)) {
                const char *t = strstr(line, "timestamp: ");
                int hh, mm; double ss;
                if (!strstr(line, "last-message") || !strstr(line, "chain")) continue;
                frames++;
                if (t && sscanf(t + 11, "%d:%d:%lf", &hh, &mm, &ss) == 3) last = hh * 3600.0 + mm * 60.0 + ss;
            }
            fclose(lf);
        }
        if (frames && ms > 0)
            snprintf(speed, sizeof(speed), "Decoded %ld frames, up to media time %.1f s, in %.1f s: %.1f frames per second, %.2f times real time\n",
                     frames, last, ms / 1000.0, frames * 1000.0 / ms, last > 0 ? last * 1000.0 / ms : 0.0);
        else snprintf(speed, sizeof(speed), "Decoded 0 frames\n");
    }

    hl = snprintf(hdr, sizeof(hdr), "Media test: %s\n", label);
    if (!tone) {
        long long fsz = stat(g_mv_path, &st) ? -1 : (long long)st.st_size;
        hl += snprintf(hdr + hl, sizeof(hdr) - hl, "File: %s (%lld bytes)\n", g_mv_path, fsz);
    }
    if (!tone && g_mv_seq[0]) hl += snprintf(hdr + hl, sizeof(hdr) - hl, "%s\n", g_mv_seq);
    hl += snprintf(hdr + hl, sizeof(hdr) - hl, "Result: %s", how);
    if (pid > 0) {
        if (WIFEXITED(status)) hl += snprintf(hdr + hl, sizeof(hdr) - hl, ", exit code %d", WEXITSTATUS(status));
        else if (WIFSIGNALED(status)) hl += snprintf(hdr + hl, sizeof(hdr) - hl, ", ended by signal %d", WTERMSIG(status));
    }
    hl += snprintf(hdr + hl, sizeof(hdr) - hl, "\nRan for %ld.%ld s (plugin registry prepared in %d ms before that)\n", ms / 1000, ms % 1000 / 100, reg_ms);
    hl += snprintf(hdr + hl, sizeof(hdr) - hl, "%s", speed);
    hl += snprintf(hdr + hl, sizeof(hdr) - hl, "Sound device ($HB_ADEV): %s%s\n", g_mv_adev, g_adev_choice ? " (chosen in the menu)" : "");
    if (!tone) hl += snprintf(hdr + hl, sizeof(hdr) - hl, "Decoder and display interrupts before:\n%sand after:\n%s", irq0, irq1);
    if (plane) hl += snprintf(hdr + hl, sizeof(hdr) - hl, "Video output: /dev/video%d (%s)\n", plane, plane == 17 ? "overlay plane, fb1 left on top" : "main plane, fb1 blanked");
    if (feed) hl += snprintf(hdr + hl, sizeof(hdr) - hl, "H.264 from MP4, converted by the launcher (start codes, one AVI chunk per frame): %dx%d, %u/%u frames per second, %u samples, "
                             "%u-byte lengths, sound track '%s'%s\nVideo source: \"$HB_SELF\" --avi \"$HB_F\" | (the pipeline, reading it with fdsrc ! avidemux)\n",
                             mp4.width, mp4.height, mp4.fps_n, mp4.fps_d, mp4.nsamples, mp4.nal_len, mp4.sound[0] ? mp4.sound : "none",
                             (mp4.sound[0] && strcmp(mp4.sound, "mp4a")) ? " (not AAC: played without sound)" : "");
    else if (!tone && !is_avi && !is_raw && mp4why[0]) hl += snprintf(hdr + hl, sizeof(hdr) - hl, "Not converted (%s): video straight from qtdemux\n", mp4why);
    if (feed) mp4_free(&mp4);
    hl += snprintf(hdr + hl, sizeof(hdr) - hl, "%s: %s\n\n--- output ---\n", (tone && variant != MV_TONE) ? "Command" : "Pipeline", pipe_);
    logf_("media: %s: %s, %ld ms, status 0x%x", label, how, ms, status);

    raw = malloc(cap);
    snprintf(g_txt_title, sizeof(g_txt_title), "%s", label);
    g_txt_status[0] = 0;
    if (!raw) { text_set(hdr, hl); return 0; }   /* (no memory for the log: header only) */
    memcpy(raw, hdr, hl); len = hl;
    {   /* the log: all of it if it fits, else its first and last part */
        FILE *fp = fopen(logp, "rb");
        size_t room = cap - len - 64 - sizeof(kmsg) - 64, half = room / 2;
        if (!fp) len += snprintf(raw + len, cap - len, "(no output file: %s)\n", strerror(errno));
        else {
            long total;
            fseek(fp, 0, SEEK_END); total = ftell(fp); fseek(fp, 0, SEEK_SET);
            if (total <= (long)room) len += fread(raw + len, 1, room, fp);
            else {
                len += fread(raw + len, 1, half, fp);
                len += snprintf(raw + len, 64, "\n[... %ld bytes left out ...]\n", total - 2 * (long)half);
                fseek(fp, -(long)half, SEEK_END);
                len += fread(raw + len, 1, half, fp);
            }
            if (!total) len += snprintf(raw + len, cap - len, "(nothing was printed)\n");
            fclose(fp);
        }
    }
    len += snprintf(raw + len, cap - len, "\n--- kernel log, last 25 lines ---\n%s", kmsg);
    if (!g_mv_noreport) save_report(slugs[variant], raw, len);
    text_set(raw, len);
    free(raw);
    return pid > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0 && !g_mv_err;      /* 1: ran and ended cleanly */
}

/* ================= app loader ================= */

/* One "key = value" line from an ini-style file (the launcher's own small format, as in
 * homebrew/audio_device and homebrew/net/config). 1 when the key was found. */
static int app_ini_value(const char *path, const char *key, char *out, size_t outsz) {
    FILE *fp = fopen(path, "r");
    char ln[256];
    size_t kl = strlen(key);
    int found = 0;
    out[0] = 0;
    if (!fp) return 0;
    while (fgets(ln, sizeof(ln), fp)) {
        char *p = ln, *e;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == ';' || strncmp(p, key, kl)) continue;
        p += kl;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '=') continue;
        p++;
        while (*p == ' ' || *p == '\t') p++;
        e = p + strcspn(p, "\r\n");
        while (e > p && (e[-1] == ' ' || e[-1] == '\t')) e--;
        *e = 0;
        snprintf(out, outsz, "%s", p);
        found = 1;
        break;
    }
    fclose(fp);
    return found;
}

/* Fill g_app_* from homebrew/apps/<name>/ on each drive (a directory holding an
 * executable "app"). The label is app.ini's name=, or the directory name. */
static void apps_scan(void) {
    int k;
    g_napp = 0;
    g_apps_status[0] = 0;
    drives_scan();
    for (k = 0; k < g_ndrv && g_napp < APP_MAX; k++) {
        char dpath[200];
        DIR *d;
        struct dirent *e;
        snprintf(dpath, sizeof(dpath), "%s/homebrew/apps", g_drv[k].mnt);
        d = opendir(dpath);
        if (!d) continue;
        while ((e = readdir(d)) && g_napp < APP_MAX) {
            char appbin[400], ini[400], nm[48];
            struct stat st;
            if (e->d_name[0] == '.') continue;
            snprintf(appbin, sizeof(appbin), "%s/%s/app", dpath, e->d_name);
            if (stat(appbin, &st) || !S_ISREG(st.st_mode)) continue;
            snprintf(g_app_dir[g_napp], sizeof(g_app_dir[0]), "%s/%s", dpath, e->d_name);
            snprintf(ini, sizeof(ini), "%s/%s/app.ini", dpath, e->d_name);
            if (!app_ini_value(ini, "name", nm, sizeof(nm)) || !nm[0]) snprintf(nm, sizeof(nm), "%s", e->d_name);
            snprintf(g_app_name[g_napp], sizeof(g_app_name[0]), "%s  (%s)", nm, g_drv[k].label);   /* drive tag, e.g. "(USB)" */
            g_app_items[g_napp] = g_app_name[g_napp];
            g_napp++;
        }
        closedir(d);
    }
    app_list.n = g_napp;
    logf_("apps: %d found", g_napp);
}

/* Run the app at index i: check it is an ARM ELF, copy it to tmpfs and make it runnable,
 * hand over the touchscreen and the overlay plane, run it as its own process group, and
 * take the screen back when it ends. A hardware close key (or the chord) ends it. The
 * result is shown as a text page and saved as a report. Returns the next page. */
static int launch_app(int i) {
    const char *tmp = media_tmp();
    char src[340], dstdir[80], dst[96], ini[340], args[256] = "", env[256] = "", msg[512];
    unsigned char hdr[20];
    int fd, machine = 0, is_elf = 0, cp_ok = 0;
    long t0;
    pid_t pid;
    size_t ml;

    if (i < 0 || i >= g_napp) return PAGE_APPS;
    snprintf(src, sizeof(src), "%s/app", g_app_dir[i]);
    snprintf(dstdir, sizeof(dstdir), "%s/hbapp", tmp);
    snprintf(dst, sizeof(dst), "%s/hbapp/app", tmp);
    snprintf(ini, sizeof(ini), "%s/app.ini", g_app_dir[i]);
    app_ini_value(ini, "args", args, sizeof(args));
    app_ini_value(ini, "env", env, sizeof(env));
    snprintf(g_txt_title, sizeof(g_txt_title), "Apps");
    g_txt_status[0] = 0;
    g_txt_back = PAGE_APPS;

    fd = open(src, O_RDONLY | O_CLOEXEC);
    if (fd < 0) { ml = snprintf(msg, sizeof(msg), "Could not open %s:\n%s\n", src, strerror(errno)); text_set(msg, ml); return PAGE_TEXT; }
    if (read(fd, hdr, sizeof(hdr)) == (ssize_t)sizeof(hdr) && !memcmp(hdr, "\177ELF", 4)) { is_elf = 1; machine = hdr[18] | (hdr[19] << 8); }
    close(fd);
    if (!is_elf) { ml = snprintf(msg, sizeof(msg), "%s is not an ELF program.\n", src); text_set(msg, ml); return PAGE_TEXT; }
    if (machine != 40) {   /* EM_ARM */
        ml = snprintf(msg, sizeof(msg), "%s is not an ARM program (ELF e_machine=%d).\nIt must be built for this unit: arm-linux, soft-float. See docs/running-homebrew-apps.md.\n", src, machine);
        text_set(msg, ml); return PAGE_TEXT;
    }

    mkdir(dstdir, 0755);
    {
        int in = open(src, O_RDONLY | O_CLOEXEC), out = open(dst, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0755);
        static char buf[65536];
        ssize_t n;
        cp_ok = in >= 0 && out >= 0;
        while (cp_ok && (n = read(in, buf, sizeof(buf))) > 0)
            if (mp4_write_all(out, (unsigned char *)buf, (size_t)n)) cp_ok = 0;
        if (in >= 0) close(in);
        if (out >= 0) close(out);
    }
    if (!cp_ok) { ml = snprintf(msg, sizeof(msg), "Could not copy the program to %s:\n%s\n", dst, strerror(errno)); text_set(msg, ml); return PAGE_TEXT; }
    chmod(dst, 0755);

    draw_title("Apps");
    draw_back_button();
    textf(48, 110, F_LIST, C_WHITE, "Starting %s...", g_app_name[i]);
    text(48, 160, F_SMALL, C_GREY, "Hold PHONE+SETUP together to return here (the home chord).");
    if (g_fbfd >= 0) present();

    if (g_tfd >= 0) ioctl(g_tfd, EVIOCGRAB, 0);     /* let the app grab the touchscreen */
    overlay_pause(1);                                /* blank fb1 so the app's fb0 drawing shows (it may take fb1) */
    logf_("app: launching %s from %s (args=[%s])", g_app_name[i], dst, args);
    t0 = now_ms();
    pid = fork();
    if (pid == 0) {
        char *av[32], *p = args, *q;
        int ac = 0;
        av[ac++] = dst;
        while (*p && ac < 31) { while (*p == ' ') p++; if (!*p) break; av[ac++] = p; while (*p && *p != ' ') p++; if (*p) *p++ = 0; }
        av[ac] = NULL;
        setpgid(0, 0);
        if (chdir(g_app_dir[i])) { /* data may not be found; run anyway */ }
        setenv("HB_APPDIR", g_app_dir[i], 1);
        for (q = env; *q; ) { char *kv; while (*q == ' ') q++; if (!*q) break; kv = q; while (*q && *q != ' ') q++; if (*q) *q++ = 0; putenv(kv); }
        execv(dst, av);
        _exit(127);
    }
    {
        int status = 0;
        long killed = 0;
        g_close_key = 0; g_fired = 0; g_sess_pressed = 0;
        if (pid > 0) setpgid(pid, pid);
        while (pid > 0) {
            struct pollfd pf = { g_key_src, POLLIN, 0 };
            if (waitpid(pid, &status, WNOHANG) == pid) break;
            poll(&pf, 1, 100);
            if (pf.revents & POLLIN) keys_read();
            /* only the PHONE+SETUP chord returns home, so an app is free to use the
             * individual keys itself. Apps that grab /dev/event0 (e.g. DOOM) don't reach
             * here - the grab blocks our read - so they handle the same chord themselves. */
            if (!killed && chord_wait() == 0) { kill(-pid, SIGINT); killed = now_ms(); logf_("app: home chord, SIGINT to the group"); }
            if (killed && now_ms() - killed > 4000) { kill(-pid, SIGKILL); killed = now_ms() + 100000000L; }
        }
        if (g_tfd >= 0) ioctl(g_tfd, EVIOCGRAB, 1);
        overlay_resume();
        unlink(dst);
        g_close_key = 0; g_fired = 0; g_sess_pressed = 0;
        if (pid < 0) ml = snprintf(msg, sizeof(msg), "Could not start %s (fork failed: %s).\n", g_app_name[i], strerror(errno));
        else if (WIFEXITED(status) && WEXITSTATUS(status) == 127) ml = snprintf(msg, sizeof(msg), "%s could not be run (exit 127).\nThe binary may not be for this unit, or %s may be mounted noexec.\n", g_app_name[i], tmp);
        else if (WIFEXITED(status)) ml = snprintf(msg, sizeof(msg), "%s ran for %ld s and exited (code %d).\n", g_app_name[i], (now_ms() - t0) / 1000, WEXITSTATUS(status));
        else if (WIFSIGNALED(status)) ml = snprintf(msg, sizeof(msg), "%s ran for %ld s and was stopped (signal %d).\n", g_app_name[i], (now_ms() - t0) / 1000, WTERMSIG(status));
        else ml = snprintf(msg, sizeof(msg), "%s ended.\n", g_app_name[i]);
        logf_("app: %.*s", (int)ml - 1, msg);
        save_report("app_run", msg, ml);
        text_set(msg, ml);
        return PAGE_TEXT;
    }
}

static void session(int idle_s) {
    int page = PAGE_MENU, dirty = 1;
    long last_touch = now_ms(), last_present = 0;
    char whybuf[40];
    const char *why = "back button";
    {   /* a file homebrew/no_overlay on a drive keeps the session off the overlay plane */
        int k;
        struct stat st;
        char p[160];
        drives_scan();
        g_o_disabled = g_no_overlay;
        for (k = 0; k < g_ndrv && !g_o_disabled; k++) {
            snprintf(p, sizeof(p), "%s/homebrew/no_overlay", g_drv[k].mnt);
            if (!stat(p, &st)) g_o_disabled = 1;
        }
    }
    if (fb_open()) return;
    if (touch_open()) logf_("no touchscreen: the session will only end by chord, key or timeout");
    main_list.top = 0;
    {   /* which build this is, in the title: the software label, and the last number of
         * AP_VER unless the label already carries it (patcher --sw-build: "5533NA.46") */
        char ap[32] = "", sw[24] = "";
        const char *b;
        ini_value("AP_VER", ap, sizeof(ap));
        ini_value("CUSTM_PQ", sw, sizeof(sw));
        if (!strcmp(ap, "?")) ap[0] = 0;
        if (!strcmp(sw, "?")) sw[0] = 0;
        b = strrchr(ap, '.');
        if (sw[0] && (strchr(sw, '.') || !b)) snprintf(g_main_title, sizeof(g_main_title), "Homebrew  %s", sw);
        else if (sw[0]) snprintf(g_main_title, sizeof(g_main_title), "Homebrew  %s%s", sw, b);
        else if (ap[0]) snprintf(g_main_title, sizeof(g_main_title), "Homebrew  %s", ap);
    }
    g_in_session = 1; g_sess_pressed = 0; g_close_key = 0;
    logf_("session open");
    while (page != PAGE_EXIT) {
        struct pollfd pfd[2] = { { g_key_src, POLLIN, 0 }, { g_tfd, POLLIN, 0 } };
        int cw, timeout = 40, x, y, t, need = 0;
        if (dirty) { draw_page(page); dirty = 0; last_touch = now_ms(); need = 1; }   /* idle counts from when the page is up */
        /* repaint when the page changed, when hmi flipped buffers or drew over the picture
         * (checked every 40 ms), and every 250 ms regardless */
        if (fb_track()) need = 1;
        if (!need && fb_overdrawn()) need = 1;
        if (need || now_ms() - last_present >= 250) { present(); last_present = now_ms(); }
        cw = chord_wait();
        if (cw >= 0 && cw < timeout) timeout = cw;
        poll(pfd, g_tfd >= 0 ? 2 : 1, timeout);
        if (pfd[0].revents & POLLIN) keys_read();
        if (chord_wait() == 0) { g_fired = 1; why = "chord"; break; }
        if (g_close_key) { snprintf(whybuf, sizeof(whybuf), "function key %d", g_close_key); why = whybuf; break; }
        t = (g_tfd >= 0 && (pfd[1].revents & POLLIN)) ? touch_poll(&x, &y) : 0;
        if (t) last_touch = now_ms();
        if (t & TOUCH_TAP) {
            int next = handle_tap(page, x, y);
            dirty = 1;
            if (next != page) logf_("page %d -> %d", page, next);
            page = next;
        } else if (page == PAGE_VIEWER && (t & (TOUCH_MOVE | TOUCH_DRAGEND))) {
            if (viewer_drag(t & TOUCH_DRAGEND)) dirty = 1;
        }
        if (page == PAGE_VIEWER && viewer_tick()) dirty = 1;
        /* no idle exit while a picture is up: looking at it is not idling */
        if (idle_s > 0 && !(page == PAGE_VIEWER && g_v_ok) && now_ms() - last_touch > idle_s * 1000L) { why = "idle timeout"; break; }
    }
    g_in_session = 0;
    viewer_free();
    touch_close();
    fb_close(1);
    logf_("session closed (%s), screen restored, touchscreen released", why);
}

/* --dump DIR: render the pages to PPM files in DIR without a framebuffer or touchscreen.
 * For looking at the layout on the build machine (compile natively, see the doc). */
static int dump_pages(const char *dir) {
    static const struct { int page; const char *name; } pages[] = {
        { PAGE_MENU, "menu" }, { PAGE_REPORTS, "reports" }, { PAGE_TEXT, "text" },
        { PAGE_CARD, "card" }, { PAGE_MEDIA, "media" }, { PAGE_VPLAY, "media_variants" }, { PAGE_VIEWER, "viewer" } };
    unsigned i;
    W = 800; H = 480;
    V.xres = W; V.yres = H; V.bits_per_pixel = 32;
    g_cv = calloc((size_t)W * H, 3);
    if (!g_cv) return 1;
    run_report(0);
    scan_images();
    {   /* file browser pages: top level, a folder, a text file (HB_DUMP_TEXT) */
        static const char *const fn[] = { "files_top", "files_dir", "files_text" };
        const char *tf = getenv("HB_DUMP_TEXT");
        for (i = 0; i < 3; i++) {
            char path[256];
            FILE *fp;
            int pg = PAGE_FILES;
            if (i == 0) { g_fpath[0] = 0; files_load(); }
            if (i == 1) { strcpy(g_froot, SD_ROOT); strcpy(g_frootlabel, "SD"); strcpy(g_fpath, SD_ROOT "/homebrew/images"); files_load(); }
            if (i == 2) { if (!tf) break; pg = files_open_text(tf, strrchr(tf, '/') ? strrchr(tf, '/') + 1 : tf, 0); }
            draw_page(pg);
            snprintf(path, sizeof(path), "%s/%s.ppm", dir, fn[i]);
            fp = fopen(path, "wb");
            if (!fp) { perror(path); return 1; }
            fprintf(fp, "P6\n%d %d\n255\n", W, H);
            fwrite(g_cv, 3, (size_t)W * H, fp);
            fclose(fp);
        }
    }
    for (i = 0; i < sizeof(pages) / sizeof(pages[0]) + 3; i++) {
        static const char *const extra[] = { "viewer_zoom", "viewer_rotated", "viewer_plain" };
        unsigned np = sizeof(pages) / sizeof(pages[0]);
        char path[256];
        FILE *fp;
        if (i >= np && !g_v_ok) break;
        if (i == np) { g_v_zi = 2; viewer_clamp(); g_v_viewdirty = 1; }                       /* 2x */
        if (i == np + 1) { g_v_zi = 0; g_v_rot = (g_v_rot + 1) & 3; viewer_recentre(); g_v_viewdirty = 1; }
        if (i == np + 2) g_v_ctl = 0;                                                        /* controls hidden */
        draw_page(i < np ? pages[i].page : PAGE_VIEWER);
        snprintf(path, sizeof(path), "%s/%s.ppm", dir, i < np ? pages[i].name : extra[i - np]);
        fp = fopen(path, "wb");
        if (!fp) { perror(path); return 1; }
        fprintf(fp, "P6\n%d %d\n255\n", W, H);
        fwrite(g_cv, 3, (size_t)W * H, fp);
        fclose(fp);
    }
    return 0;
}

int main(int argc, char **argv) {
    int idle_s = 0, once = 0, i;   /* 0 = never time out; the menu stays until Back/close */
    const char *dump = NULL;
    struct sockaddr_un sa;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--keys") && i + 1 < argc) sscanf(argv[++i], "%d,%d", &g_key_a, &g_key_b);
        else if (!strcmp(argv[i], "--hold") && i + 1 < argc) g_hold_ms = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--idle") && i + 1 < argc) idle_s = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--once")) once = 1;
        else if (!strcmp(argv[i], "--no-memcheck")) g_no_memcheck = 1;
        else if (!strcmp(argv[i], "--dump") && i + 1 < argc) dump = argv[++i];
        else if (!strcmp(argv[i], "--ctl-hide") && i + 1 < argc) g_ctl_hide_ms = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--close-keys") && i + 1 < argc) {
            const char *q = argv[++i];
            g_close_mask = 0;
            while (*q) { int c = atoi(q); if (c > 0 && c < 32) g_close_mask |= 1u << c; while (*q && *q != ',') q++; if (*q) q++; }
        }
        else if (!strcmp(argv[i], "--no-overlay")) g_no_overlay = 1;
        else if (!strcmp(argv[i], "--app")) g_app_mode = 1;
        else if (!strcmp(argv[i], "--probe")) return probe_main();
        else if ((!strcmp(argv[i], "--annexb") || !strcmp(argv[i], "--avi")) && i + 1 < argc) {      /* used by the media test, through a pipe */
            struct mp4_avc m;
            char why[160];
            long n;
            if (!mp4_probe(argv[i + 1], &m, why, sizeof(why))) { fprintf(stderr, "%s: %s: %s\n", argv[i] + 2, argv[i + 1], why); return 2; }
            n = mp4_feed(argv[i + 1], &m, 1, !strcmp(argv[i], "--avi"));
            fprintf(stderr, "%s: %ld of %u samples written\n", argv[i] + 2, n, m.nsamples);
            return n < 0;
        }
        else { fprintf(stderr, "usage: hb_launcher [--keys A,B] [--hold MS] [--idle S] [--close-keys LIST|none] [--ctl-hide MS] [--no-overlay] [--app] [--once] [--no-memcheck] [--dump DIR] [--probe]\n"); return 2; }
    }
    for (i = 0; i < REPORT_N; i++) report_labels[i] = reports[i].label;
    if (dump) return dump_pages(dump);
    if (once) {
        long end;
        if (fb_open()) return 1;
        draw_card();
        for (end = now_ms() + 6000; now_ms() < end; usleep(200000)) present();
        fb_close(1);
        return 0;
    }

    if (g_app_mode) {
        /* Run as a child of another launcher (the app loader started us): the session is
         * opened straight away, with keys read from /dev/event0 directly since there is no
         * socket feeder, and no chord-to-open wait. The session ends by the back button, a
         * close key or idle, and then this process exits back to the caller. */
        static const char *const devs[] = { "/dev/event0", "/dev/input/event0" };
        for (i = 0; i < 2 && g_key_src < 0; i++) g_key_src = open(devs[i], O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (g_key_src < 0) logf_("--app: no %s (%s): keys will not work; touch and the back button still do", devs[0], strerror(errno));
        logf_("--app: running as a loaded app, keys from /dev/event0");
        snprintf(g_why, sizeof(g_why), "--app");
        session(idle_s);
        return 0;
    }

    g_sock = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strcpy(sa.sun_path, HB_SOCK);
    unlink(HB_SOCK);
    if (g_sock < 0 || bind(g_sock, (struct sockaddr *)&sa, sizeof(sa))) {
        logf_("bind %s: %s", HB_SOCK, strerror(errno));
        return 1;
    }
    chmod(HB_SOCK, 0666);
    fcntl(g_sock, F_SETFL, O_NONBLOCK);   /* keys_read() uses read() */
    g_key_src = g_sock;
    logf_("listening, chord keys %d+%d held %d ms, idle exit %d s, close keys 0x%x, images: BMP%s",
          g_key_a, g_key_b, g_hold_ms, idle_s, g_close_mask,
#ifdef HB_HAVE_STB
          " JPEG PNG"
#else
          " only"
#endif
          );

    for (;;) {
        struct pollfd pfd = { g_key_src, POLLIN, 0 };
        int n = poll(&pfd, 1, chord_wait());
        if (n < 0 && errno != EINTR) { logf_("poll: %s", strerror(errno)); return 1; }
        if (n > 0) keys_read();
        if (chord_wait() == 0) {
            g_fired = 1;
            logf_("chord fired");
            snprintf(g_why, sizeof(g_why), "keys %d+%d held %d ms", g_key_a, g_key_b, g_hold_ms);
            session(idle_s);
        }
    }
}
