/*
 * media_player fix shim (DT_NEEDED-injected via patchelf into media_player and,
 * as of 2026-12-02, also opt/hmi -- see piece 5 below for why that's safe now,
 * unlike the historical global LD_PRELOAD-into-everything approach that hung
 * boot, see project memory). Several independent pieces:
 *
 * 1. force_race_logs: flips media_player's gboRaceLogs .bss byte on, unlocking
 *    its own ~400 gated diagnostic fprintf/fwrite call sites.
 *
 * 2. register_mp4_typefind: the shipped Debian libgstisomp4.so (qtdemux) never
 *    calls gst_type_find_register() anywhere in its plugin_init chain (confirmed
 *    by decompiling it in full: plugin_init -> gst_element_register("qtdemux"/
 *    "rtpxqtdepay") -> gst_qt_mux_register() (mux elements only) ->
 *    gst_element_register("qtmoovrecover") -> return, no typefind call at all).
 *    So qtdemux's ELEMENT works fine once selected, but GStreamer's typefind
 *    element can never recognize an M4A/MP4 file's content in the first place,
 *    which is the actual, now-confirmed root cause of "TypeFind Failed" /
 *    "Could not determine type of stream" for M4A. This constructor registers
 *    a minimal correct replacement: peeks the first top-level box, and if it's
 *    an 'ftyp' atom (the standard, near-universal signature for a modern
 *    ISO-BMFF/MP4/M4A file -- true for every real encoder's output, including
 *    our own ffmpeg-made test files), suggests audio/x-m4a at MAXIMUM
 *    probability. This is real content sniffing, not an extension hack --
 *    extensions[] is only GStreamer's own tie-break hint, not the detector.
 *
 * 3. per-invocation sequential GST_DEBUG_FILE: the unit has no serial console,
 *    so diagnosis relies on GST_DEBUG_FILE + a USB-copy loop in launch.sh.
 *    GStreamer opens that path in truncate mode once per process, and
 *    media_player re-execs fresh per track -- a static path in launch.sh means
 *    every new attempt overwrites the last, so a capture grabbed even slightly
 *    late (anything other than immediately after the failing attempt) shows
 *    nothing useful. Fixed the same way as the typefind registration: inside
 *    the gst_init_check() interposer (still before the real call, so the env
 *    vars are in place when GStreamer's own debug-init reads them), pick the
 *    next unused /tmp/gst_logs/gst_NNNN.log path and setenv() both
 *    GST_DEBUG_FILE and GST_DEBUG there -- no launch.sh involvement, so every
 *    single attempt gets its own permanent file.
 *
 * 4. stdout/stderr capture to /tmp/gst_logs/app_NNNN.log (same NNNN as that
 *    invocation's GST_DEBUG_FILE, for correlation): GST_DEBUG_FILE only
 *    captures GStreamer's OWN internal debug logging. It does NOT capture
 *    media_player's own gboRaceLogs-gated fprintf/fwrite diagnostics (the
 *    "TypeFind Failed" / "Error creating pvDiscoverer instance: %s" lines
 *    that are the actual payoff of unlocking gboRaceLogs in the first place),
 *    nor GLib's own g_warning()/g_critical() output (a separate default
 *    handler that prints straight to stderr, bypassing GST_DEBUG entirely).
 *    Both just go to this process's stdout/stderr, which on this unit (no
 *    serial, no visible console for media_player) otherwise go nowhere and
 *    are lost. Earliest-priority constructor (runs before force_race_logs,
 *    before anything else in this file, as early as the dynamic linker will
 *    run any constructor at all) freopen()s both streams to a fresh numbered
 *    file and writes a small header (timestamp, comm, full /proc/self/cmdline)
 *    so a pile of these files is self-describing without cross-referencing
 *    anything. The sequence number is computed once and shared with the
 *    GST_DEBUG_FILE path via ensure_log_seq() below, so app_NNNN.log and
 *    gst_NNNN.log from the same attempt always carry the same NNNN.
 *
 * 5. opt/hmi stdout/stderr capture to /tmp/gst_logs/hmi_NNNN.log: same
 *    capture mechanism as piece 4, but gated on running_as_hmi() instead of
 *    running_as_media_player(), so it only ever fires inside the HMI/UI
 *    binary. This is the first time this shim is add-needed into opt/hmi
 *    at all. That's safe in a way the old global-LD_PRELOAD approach (the
 *    thing that "hung boot, confirmed the hard way" per project memory)
 *    was not: every piece in this file, including this one, checks its own
 *    exact process name before doing anything, so loading the .so into
 *    opt/hmi makes pieces 1-3 (all gated on running_as_media_player())
 *    complete no-ops there, and this piece is the only one that activates
 *    -- doing nothing but freopen()ing stdout/stderr, no symbol
 *    interposition, no .bss pokes, nothing that assumes media_player's
 *    binary layout. Still, given the history, any build that patches
 *    opt/hmi gets validated booting in the QEMU emulator (which does
 *    render the real HMI, see re-notes/findings.md) before ever being flashed
 *    to real hardware.
 *
 * 6. opt/media (the VMF media/browse service) diagnostics, gated on
 *    running_as_opt_media(): forces gboRaceLogs on (like piece 1, but via a
 *    different path -- librace_iface.so exports gboRaceLogs with default
 *    visibility, confirmed via `nm -D`, and opt/media links that .so
 *    directly, so dlsym(RTLD_DEFAULT, "gboRaceLogs") resolves to the SAME
 *    variable media_player's copy of this shim flips; no hardcoded-address
 *    fallback here, unlike piece 1's 0x52e90 -- that address is specific to
 *    media_player's own ELF layout and would be meaningless (and unsafe to
 *    write to) inside opt/media's address space, so if dlsym ever fails for
 *    opt/media this piece just does nothing rather than guess) and captures
 *    stdout/stderr to /tmp/gst_logs/media_NNNN.log. Added to chase a
 *    confirmed real bug: a drive with only M4A files never gets scanned at
 *    all (opt/media rejects the whole browse/play request before
 *    media_player is ever invoked), while adding one MP3 fixes it. RE
 *    traced the chain to opt/media building a "PlayScope" request struct
 *    that librace_iface.so's pfw_validate_playscope_parameters (0xdcef8)
 *    validates against a global format mask, rejecting with
 *    "No playable Content Type set" / "Invalid Content or Format
 *    filters..." (both gboRaceLogs-gated prints, incl. the exact compared
 *    mask values) when they don't overlap -- but couldn't pin the exact
 *    struct offsets opt/media uses to build its side of that request from
 *    static analysis alone. This piece turns that from a guess into
 *    something observable on the next real-hardware test.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

typedef void GstPlugin;
typedef void GstCaps;
typedef void GstTypeFind;

extern int gst_type_find_register(GstPlugin *plugin, const char *name, unsigned rank,
                                   void (*func)(GstTypeFind *, void *), const char **extensions,
                                   GstCaps *caps, void *data, void *data_notify);
extern const uint8_t *gst_type_find_peek(GstTypeFind *find, long long offset, unsigned size);
extern void gst_type_find_suggest(GstTypeFind *find, unsigned probability, GstCaps *caps);
extern GstCaps *gst_caps_from_string(const char *string);

static int running_as_media_player(void)
{
    FILE *f = fopen("/proc/self/comm", "r");
    if (!f)
        return 0;
    char name[64] = {0};
    int ok = fgets(name, sizeof(name), f) != NULL;
    fclose(f);
    if (!ok)
        return 0;
    size_t len = strlen(name);
    if (len && name[len - 1] == '\n')
        name[len - 1] = 0;
    return strcmp(name, "media_player") == 0;
}

static int running_as_hmi(void)
{
    FILE *f = fopen("/proc/self/comm", "r");
    if (!f)
        return 0;
    char name[64] = {0};
    int ok = fgets(name, sizeof(name), f) != NULL;
    fclose(f);
    if (!ok)
        return 0;
    size_t len = strlen(name);
    if (len && name[len - 1] == '\n')
        name[len - 1] = 0;
    return strcmp(name, "hmi") == 0;
}

static int running_as_opt_media(void)
{
    FILE *f = fopen("/proc/self/comm", "r");
    if (!f)
        return 0;
    char name[64] = {0};
    int ok = fgets(name, sizeof(name), f) != NULL;
    fclose(f);
    if (!ok)
        return 0;
    size_t len = strlen(name);
    if (len && name[len - 1] == '\n')
        name[len - 1] = 0;
    return strcmp(name, "media") == 0;
}

/* Diagnostics switch. All logging pieces (forced gboRaceLogs, stdout/stderr
 * capture, GST_DEBUG to /tmp/gst_logs) run only if this marker file exists AND
 * its first line is the AP_VER of the installed firmware (the [Version] AP_VER
 * line of /opt/stdplus.ini). The patcher ships the marker, holding the build's
 * AP_VER, in debug builds and omits it with --no-debug-logs. The playback fixes
 * (typefinders, ALAC) never depend on it.
 *
 * Why the version check: a firmware update overlays files, it does not remove
 * ones that are missing from the package. On the owner's unit an empty marker
 * left by an early debug build survived every later release build, so every
 * track wrote a GStreamer debug log to /tmp/gst_logs and filled the unit's 5 MB
 * /tmp after about seven tracks (found in the environment dump of 2026-12-16).
 * An old or empty marker no longer matches, so it is ignored.
 * To switch logging on by hand on a release build, write the installed AP_VER
 * into the file. */
#define DEBUG_MARKER "/opt/lib/media_fixes.debug"
#define STDPLUS_INI "/opt/stdplus.ini"
static int read_small(const char *path, char *buf, size_t sz)
{
    FILE *f = fopen(path, "r");
    size_t n;
    if (!f)
        return -1;
    n = fread(buf, 1, sz - 1, f);
    fclose(f);
    buf[n] = 0;
    return (int)n;
}

static int debug_enabled(void)
{
    static int cached = -1;
    if (cached < 0) {
        char mark[64], ini[1024], *p, *e;
        cached = 0;
        if (read_small(DEBUG_MARKER, mark, sizeof(mark)) > 0 &&
            read_small(STDPLUS_INI, ini, sizeof(ini)) > 0) {
            mark[strcspn(mark, "\r\n \t")] = 0;
            p = ini;
            while (p && *p) {                       /* the line that starts with AP_VER= */
                if (strncmp(p, "AP_VER=", 7) == 0) {
                    p += 7;
                    e = p + strcspn(p, "\r\n \t");
                    *e = 0;
                    cached = mark[0] && strcmp(mark, p) == 0;
                    break;
                }
                p = strchr(p, '\n');
                if (p)
                    p++;
            }
        }
    }
    return cached;
}

static void mp4_type_find(GstTypeFind *find, void *user_data)
{
    (void)user_data;
    const uint8_t *box_type = gst_type_find_peek(find, 4, 4);
    if (!box_type)
        return;
    if (memcmp(box_type, "ftyp", 4) == 0) {
        GstCaps *caps = gst_caps_from_string("audio/x-m4a");
        if (caps)
            gst_type_find_suggest(find, 100, caps);
    }
}

static const char *mp4_extensions[] = { "m4a", "m4b", "mp4", "m4p", "m4v", "mov", NULL };

/*
 * Same missing-typefind-registration pattern as isomp4, confirmed in this
 * firmware's actual oggdemux build (Debian gst-plugins-base0.10 0.10.30-1
 * armel, chosen specifically because the gst-plugins-base 0.10.36 build
 * originally tried needs g_type_class_adjust_private_offset, a GLib 2.38+
 * symbol this firmware's GLib 2.36 doesn't have -- 0.10.30-1 predates that
 * dependency and loads clean). oggdemux's element factory registers fine;
 * its typefind does not. Ogg's container signature is the literal 4-byte
 * ASCII magic "OggS" at offset 0 of every valid Ogg file -- simpler and more
 * unambiguous than MP4's ftyp box, no heuristics needed.
 */
static void ogg_type_find(GstTypeFind *find, void *user_data)
{
    (void)user_data;
    const uint8_t *magic = gst_type_find_peek(find, 0, 4);
    if (!magic)
        return;
    if (memcmp(magic, "OggS", 4) == 0) {
        GstCaps *caps = gst_caps_from_string("application/ogg");
        if (caps)
            gst_type_find_suggest(find, 100, caps);
    }
}

static const char *ogg_extensions[] = { "ogg", "oga", "ogv", NULL };

/*
 * WAV: not a Debian drop-in problem -- the firmware's own
 * libgsttypefindfunctions.so is a stripped vendor build that only registers
 * asf, id3v1/v2, apetag, audio/mpeg, ape and flac. With platform=opensource
 * media_player typefinds every file, so .wav dies with "Could not determine
 * type of stream" before wavparse is ever tried. RIFF....WAVE is the whole
 * signature.
 */
static void wav_type_find(GstTypeFind *find, void *user_data)
{
    (void)user_data;
    const uint8_t *hdr = gst_type_find_peek(find, 0, 12);
    if (!hdr)
        return;
    if (memcmp(hdr, "RIFF", 4) == 0 && memcmp(hdr + 8, "WAVE", 4) == 0) {
        GstCaps *caps = gst_caps_from_string("audio/x-wav");
        if (caps)
            gst_type_find_suggest(find, 100, caps);
    }
}

static const char *wav_extensions[] = { "wav", NULL };

#define GST_LOG_DIR "/tmp/gst_logs"

/* The sequence number for THIS process, computed once and shared by the
 * stdout/stderr-capture constructor and the gst_init_check() interposer, so
 * app_NNNN.log and gst_NNNN.log from the same attempt always match. 0 means
 * "not yet assigned". */
static long g_log_seq = 0;

/* Finds the highest existing gst_NNNN.log/app_NNNN.log in GST_LOG_DIR and
 * returns NNNN+1. Creates the directory if missing. Idempotent per-process:
 * the first caller computes and caches it, everyone after just reads the
 * cached value, so two different log files from the same process can never
 * end up numbered differently even if this is called from more than one
 * place. On any lookup failure (can't open dir, etc.) falls back to 1, which
 * is still a genuinely new file on a fresh /tmp. */
static long ensure_log_seq(void)
{
    if (g_log_seq != 0)
        return g_log_seq;
    mkdir(GST_LOG_DIR, 0755);
    long max_n = 0;
    DIR *d = opendir(GST_LOG_DIR);
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            long n = 0;
            if ((sscanf(de->d_name, "gst_%ld.log", &n) == 1 ||
                 sscanf(de->d_name, "app_%ld.log", &n) == 1) && n > max_n)
                max_n = n;
        }
        closedir(d);
    }
    g_log_seq = max_n + 1;
    return g_log_seq;
}

/* opt/hmi only ever runs once per boot (no per-track respawn), so it gets
 * its own independent sequence number scanned from hmi_NNNN.log entries --
 * no need to share numbering with media_player's app_NNNN.log/gst_NNNN.log
 * pairs, they're unrelated log streams. */
static long g_hmi_log_seq = 0;

static long ensure_hmi_log_seq(void)
{
    if (g_hmi_log_seq != 0)
        return g_hmi_log_seq;
    mkdir(GST_LOG_DIR, 0755);
    long max_n = 0;
    DIR *d = opendir(GST_LOG_DIR);
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            long n = 0;
            if (sscanf(de->d_name, "hmi_%ld.log", &n) == 1 && n > max_n)
                max_n = n;
        }
        closedir(d);
    }
    g_hmi_log_seq = max_n + 1;
    return g_hmi_log_seq;
}

/* opt/media is also a long-running per-boot service (like opt/hmi), so it
 * gets its own independent sequence number scanned from media_NNNN.log
 * entries. */
static long g_opt_media_log_seq = 0;

static long ensure_opt_media_log_seq(void)
{
    if (g_opt_media_log_seq != 0)
        return g_opt_media_log_seq;
    mkdir(GST_LOG_DIR, 0755);
    long max_n = 0;
    DIR *d = opendir(GST_LOG_DIR);
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            long n = 0;
            if (sscanf(de->d_name, "media_%ld.log", &n) == 1 && n > max_n)
                max_n = n;
        }
        closedir(d);
    }
    g_opt_media_log_seq = max_n + 1;
    return g_opt_media_log_seq;
}

/* Shared by both capture paths below: freopen() stdout/stderr to
 * GST_LOG_DIR/<prefix>_NNNN.log and write a small self-describing header
 * (timestamp, pid, full /proc/self/cmdline) so a pile of these files needs
 * no cross-referencing to make sense of. */
static void redirect_stdio_to_log(const char *prefix, const char *label, long seq)
{
    char path[256];
    snprintf(path, sizeof(path), "%s/%s_%04ld.log", GST_LOG_DIR, prefix, seq);
    /* freopen with mode "w": fresh file, never overwrites an earlier NNNN
     * since the caller's seq is always an unused number. */
    FILE *out = freopen(path, "w", stdout);
    FILE *err = freopen(path, "a", stderr);
    if (out)
        setvbuf(out, NULL, _IOLBF, 0);
    if (err)
        setvbuf(err, NULL, _IOLBF, 0);
    time_t now = time(NULL);
    char cmdline[512] = {0};
    FILE *cf = fopen("/proc/self/cmdline", "r");
    if (cf) {
        size_t n = fread(cmdline, 1, sizeof(cmdline) - 1, cf);
        for (size_t i = 0; i < n; i++)
            if (cmdline[i] == '\0')
                cmdline[i] = ' ';
        fclose(cf);
    }
    fprintf(stderr, "=== %s stdout/stderr capture #%04ld ===\n", label, seq);
    fprintf(stderr, "=== started %s", ctime(&now));
    fprintf(stderr, "=== pid=%d cmdline: %s\n", (int)getpid(), cmdline);
    fflush(stderr);
}

/* Earliest-priority constructor (101 = highest priority GCC allows for
 * user code, i.e. runs first): redirect stdout/stderr to a fresh numbered
 * file before anything else in the process has a chance to print, so we
 * don't lose early output to whatever stdout/stderr were inherited as
 * (nothing visible on this unit). Exactly one of these two branches can
 * ever be true in a given process (comm is one of "media_player"/"hmi"/
 * "media", never more than one), so there's no risk of double-redirecting. */
__attribute__((constructor(101)))
static void capture_stdio(void)
{
    if (!debug_enabled())
        return;
    if (running_as_media_player())
        redirect_stdio_to_log("app", "media_player", ensure_log_seq());
    else if (running_as_hmi())
        redirect_stdio_to_log("hmi", "hmi", ensure_hmi_log_seq());
    else if (running_as_opt_media())
        redirect_stdio_to_log("media", "opt_media", ensure_opt_media_log_seq());
}

__attribute__((constructor))
static void force_race_logs(void)
{
    if (!debug_enabled())
        return;
    if (running_as_media_player()) {
        void *sym = dlsym(RTLD_DEFAULT, "gboRaceLogs");
        if (!sym)
            sym = (void *)0x52e90;
        *(volatile unsigned char *)sym = 1;
    } else if (running_as_opt_media()) {
        /* librace_iface.so exports gboRaceLogs with default visibility and
         * opt/media links it directly, so dlsym should always resolve here.
         * No hardcoded-address fallback: 0x52e90 is specific to
         * media_player's own ELF layout and would be meaningless (and
         * unsafe to write to) inside opt/media's address space -- if dlsym
         * ever fails here, do nothing rather than guess. */
        void *sym = dlsym(RTLD_DEFAULT, "gboRaceLogs");
        if (sym)
            *(volatile unsigned char *)sym = 1;
    }
}

/*
 * __attribute__((constructor)) runs at load time, BEFORE media_player's own
 * main() calls gst_init_check() -- too early: GObject's type system isn't up
 * yet, so gst_type_find_register() (which allocates a GstTypeFindFactory
 * GObject) would operate on an uninitialized type system. Instead we
 * interpose gst_init_check itself (confirmed via RE this is the actual
 * entry point media_player calls, not plain gst_init): call through to the
 * real one first via dlsym(RTLD_NEXT, ...), then register once GStreamer is
 * actually up. (Setting GST_DEBUG_FILE/GST_DEBUG has no such ordering
 * constraint -- they're plain env vars the real gst_init_check() reads
 * internally -- so that part happens before the real call instead.)
 */
/* ---- 5. ALAC-in-M4A -------------------------------------------------------
 * media_player cannot play Apple Lossless for two independent reasons
 * (re-notes/media-formats.md):
 *   a) its GstDiscoverer pre-scan autoplugs Freescale aiurdemux (highest rank)
 *      for MP4, whose parser errors out on ALAC -> discoverer result ERROR ->
 *      media_player gives up before building any playback pipeline;
 *   b) the .m4a playback pipeline has ONE decoder slot, created from the
 *      "aacdec" role (ffdec_aac) no matter what codec is inside.
 * Both are decided before the demuxer has run, so the codec has to be known up
 * front: read the file's own stsd sample entry when media_player hands the URI
 * to the discoverer. Only if it says 'alac': drop aiurdemux's autoplug rank for
 * this (per-track) process so decodebin2 picks qtdemux, and hand out ffdec_alac
 * when the "audio-decoder" element is requested. AAC files take the unmodified
 * path. */
extern void *gst_element_factory_find(const char *name);
extern void gst_plugin_feature_set_rank(void *feature, unsigned rank);
extern void gst_object_unref(void *object);

static int g_cur_is_alac = 0;

static uint32_t rd_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

/* Find the first child box of `type` inside [start,end); returns payload range. */
static int mp4_child(FILE *f, long start, long end, const char *type, long *pstart, long *pend)
{
    long pos = start;
    int guard = 0;
    while (pos + 8 <= end && guard++ < 4096) {
        uint8_t h[16];
        if (fseek(f, pos, SEEK_SET) != 0 || fread(h, 1, 8, f) != 8)
            return 0;
        unsigned long long size = rd_be32(h);
        long hdr = 8;
        if (size == 1) {
            if (fread(h + 8, 1, 8, f) != 8 || rd_be32(h + 8) != 0)
                return 0;                      /* >4 GiB box: not handled */
            size = rd_be32(h + 12);
            hdr = 16;
        } else if (size == 0) {
            size = (unsigned long long)(end - pos);
        }
        if (size < (unsigned long long)hdr || pos + (long)size > end)
            return 0;
        if (memcmp(h + 4, type, 4) == 0) {
            *pstart = pos + hdr;
            *pend = pos + (long)size;
            return 1;
        }
        pos += (long)size;
    }
    return 0;
}

static int mp4_file_is_alac(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    int result = 0;
    long fsize, a, b;
    if (fseek(f, 0, SEEK_END) != 0 || (fsize = ftell(f)) <= 0)
        goto out;
    if (!mp4_child(f, 0, fsize, "moov", &a, &b))
        goto out;
    long tpos = a, mend = b;
    for (int n = 0; n < 16; n++) {            /* each trak in moov */
        long ts, te, s, e;
        if (!mp4_child(f, tpos, mend, "trak", &ts, &te))
            break;
        tpos = te;
        if (mp4_child(f, ts, te, "mdia", &s, &e) && mp4_child(f, s, e, "minf", &s, &e) &&
            mp4_child(f, s, e, "stbl", &s, &e) && mp4_child(f, s, e, "stsd", &s, &e)) {
            uint8_t ent[16];                   /* ver/flags, count, entry size, fourcc */
            if (e - s >= 16 && fseek(f, s, SEEK_SET) == 0 && fread(ent, 1, 16, f) == 16 &&
                memcmp(ent + 12, "alac", 4) == 0) {
                result = 1;
                break;
            }
        }
    }
out:
    fclose(f);
    return result;
}

static int uri_is_alac(const char *uri)
{
    if (strncmp(uri, "file://", 7) != 0)
        return 0;
    char path[1024];
    size_t o = 0;
    for (const char *p = uri + 7; *p && o + 1 < sizeof(path); p++) {
        if (p[0] == '%' && p[1] && p[2]) {
            char hex[3] = { p[1], p[2], 0 };
            path[o++] = (char)strtol(hex, NULL, 16);
            p += 2;
        } else {
            path[o++] = *p;
        }
    }
    path[o] = 0;
    return mp4_file_is_alac(path);
}

typedef void *(*discover_uri_func)(void *disc, const char *uri, void **err);

void *gst_discoverer_discover_uri(void *disc, const char *uri, void **err)
{
    static discover_uri_func real_fn = NULL;
    if (!real_fn)
        real_fn = (discover_uri_func)dlsym(RTLD_NEXT, "gst_discoverer_discover_uri");
    if (uri && running_as_media_player()) {
        g_cur_is_alac = uri_is_alac(uri);
        if (g_cur_is_alac) {
            void *feat = gst_element_factory_find("aiurdemux");
            if (feat) {
                gst_plugin_feature_set_rank(feat, 0);
                gst_object_unref(feat);
            }
            if (debug_enabled())
                fprintf(stderr, "[media_fixes] ALAC stream detected: aiurdemux rank -> 0, "
                            "audio-decoder -> ffdec_alac\n");
        }
    }
    return real_fn ? real_fn(disc, uri, err) : NULL;
}

typedef void *(*factory_make_func)(const char *factoryname, const char *name);

void *gst_element_factory_make(const char *factoryname, const char *name)
{
    static factory_make_func real_fn = NULL;
    if (!real_fn)
        real_fn = (factory_make_func)dlsym(RTLD_NEXT, "gst_element_factory_make");
    if (g_cur_is_alac && factoryname && name && strcmp(name, "audio-decoder") == 0 &&
        (strcmp(factoryname, "ffdec_aac") == 0 || strcmp(factoryname, "mfw_aacdecoder") == 0))
        factoryname = "ffdec_alac";
    return real_fn ? real_fn(factoryname, name) : NULL;
}

typedef int (*gst_init_check_func)(int *argc, char ***argv, void **error);

int gst_init_check(int *argc, char ***argv, void **error)
{
    static gst_init_check_func real_fn = NULL;
    if (!real_fn)
        real_fn = (gst_init_check_func)dlsym(RTLD_NEXT, "gst_init_check");

    if (running_as_media_player() && debug_enabled()) {
        char logpath[256];
        snprintf(logpath, sizeof(logpath), "%s/gst_%04ld.log", GST_LOG_DIR, ensure_log_seq());
        setenv("GST_DEBUG_FILE", logpath, 1);
        setenv("GST_DEBUG",
               "*:2,GST_ELEMENT_FACTORY:4,GST_ERROR_SYSTEM:5,GST_TYPEFIND:5,"
               "GST_STATES:3,GST_PLUGIN_LOADING:3,GST_PADS:3,GST_EVENT:3,"
               "qtdemux:5,oggdemux:5,aacdec:5,mfw_vorbisdecoder:5,"
               "allgoflacdec:5,ffmpeg:4,discoverer:4,uridecodebin:3,"
               "decodebin:3",
               1);
    }

    int ret = real_fn ? real_fn(argc, argv, error) : 0;

    if (running_as_media_player()) {
        gst_type_find_register(0, "mp4-ftyp-fix", 256, mp4_type_find, mp4_extensions, 0, 0, 0);
        gst_type_find_register(0, "ogg-oggs-fix", 256, ogg_type_find, ogg_extensions, 0, 0, 0);
        gst_type_find_register(0, "wav-riff-fix", 256, wav_type_find, wav_extensions, 0, 0, 0);
    }

    return ret;
}
