/* hb_mp4.h: H.264 out of an MP4/MOV file as a byte stream (Annex B).
 *
 * Why: on the unit the hardware decoder (vpudec) decodes H.264 only when it arrives with
 * start codes (raw .h264 file, AVI). From qtdemux it arrives in the MP4 layout (each NAL
 * unit prefixed with its length, parameter sets in the "avcC" box) and the decoder fails
 * with "VPU_DecDecodeBuf failed" (docs/homebrew-launcher.md). No element on the unit
 * converts between the two (no h264parse), and Freescale's own MP4 demuxer does not
 * work in this firmware (re-notes/m4a-aac-ogg-decode-fix.md). So the launcher converts:
 *
 *   mp4_probe()  reads the sample tables of the first H.264 video track
 *   mp4_feed()   writes that track to a file descriptor: SPS and PPS first, then every
 *                sample in file (decode) order, each length prefix replaced by a start code
 *
 * `hb_launcher --annexb FILE` runs mp4_feed() to stdout, for a pipe into
 * `gst-launch fdsrc ! video/x-h264,... ! vpudec`.
 *
 * `hb_launcher --avi FILE` writes the same samples as a video-only AVI stream (one
 * "00dc" chunk per sample, no index), for `fdsrc ! avidemux ! vpudec`. Why: a bare byte
 * stream reaches the decoder in fdsrc's 4,096-byte pieces, and on the unit 720p and
 * 1080p then dropped nearly every picture (build 5.9.9.45), while the stock avidemux
 * hands the decoder one whole frame per buffer with a time stamp and played every
 * frame. The AVI is only a framing for the pipe: avidemux reads it in order.
 *
 * Limits: plain MP4 only (sample tables in "moov"; fragmented files have none and are
 * refused), first avc1/avc3 track, no edit lists, no timestamps (the pipeline paces the
 * picture by the frame rate given in its caps, taken from the track here).
 */
#ifndef HB_MP4_H
#define HB_MP4_H
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct mp4_avc {
    int width, height;
    unsigned fps_n, fps_d;            /* frame rate as a fraction (time scale / usual sample duration) */
    unsigned nal_len;                 /* bytes of each length prefix: 1, 2 or 4 (3 is accepted too) */
    unsigned char *ps; size_t ps_len; /* SPS and PPS, already with start codes */
    uint32_t nsamples, fixed_size, max_size;
    uint32_t *sizes;                  /* per sample, NULL when fixed_size */
    uint32_t nchunks; uint64_t *chunk_off;
    uint32_t nstsc; uint32_t *stsc;   /* triples: first chunk (1-based), samples per chunk, description */
    char codec[5];
    char sound[5];                    /* format of the first sound track ("mp4a" = AAC), empty when there is none */
};

static uint32_t mp4_u32(const unsigned char *p) { return ((uint32_t)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }
static uint64_t mp4_u64(const unsigned char *p) { return ((uint64_t)mp4_u32(p) << 32) | mp4_u32(p + 4); }

/* child box `type` inside [p, p+len): returns its payload and length, NULL when absent.
 * *next (optional) is set to the byte after the box, for walking siblings of one type. */
static const unsigned char *mp4_find(const unsigned char *p, size_t len, const char *type, size_t *plen, const unsigned char **next) {
    size_t o = 0;
    while (o + 8 <= len) {
        uint64_t sz = mp4_u32(p + o);
        size_t h = 8;
        if (sz == 1) { if (o + 16 > len) break; sz = mp4_u64(p + o + 8); h = 16; }
        else if (sz == 0) sz = len - o;
        if (sz < h || sz > len - o) break;
        if (!memcmp(p + o + 4, type, 4)) {
            *plen = (size_t)sz - h;
            if (next) *next = p + o + sz;
            return p + o + h;
        }
        o += (size_t)sz;
    }
    return NULL;
}

static void mp4_free(struct mp4_avc *m) {
    free(m->ps); free(m->sizes); free(m->chunk_off); free(m->stsc);
    memset(m, 0, sizeof(*m));
}

static unsigned mp4_gcd(unsigned a, unsigned b) { while (b) { unsigned t = a % b; a = b; b = t; } return a ? a : 1; }

/* one "trak": 1 when it is an H.264 video track and m is filled, 0 otherwise */
static int mp4_trak(const unsigned char *trak, size_t tl, struct mp4_avc *m, char *why, size_t whycap) {
    size_t l, ml, sl, el, i;
    const unsigned char *mdia = mp4_find(trak, tl, "mdia", &ml, NULL), *b, *minf, *stbl, *e;
    uint32_t timescale, n, best_n = 0, best_d = 0;
    if (!mdia) return 0;
    if (!(b = mp4_find(mdia, ml, "hdlr", &l, NULL)) || l < 12 || memcmp(b + 8, "vide", 4)) return 0;
    if (!(b = mp4_find(mdia, ml, "mdhd", &l, NULL)) || l < 24) return 0;
    timescale = b[0] == 1 ? (l >= 32 ? mp4_u32(b + 20) : 0) : mp4_u32(b + 12);
    if (!(minf = mp4_find(mdia, ml, "minf", &l, NULL)) || !(stbl = mp4_find(minf, l, "stbl", &sl, NULL))) return 0;

    if (!(b = mp4_find(stbl, sl, "stsd", &l, NULL)) || l < 8 + 86) return 0;
    e = b + 8; el = mp4_u32(e);                         /* first sample description */
    if (el < 86 || el > l - 8) return 0;
    memcpy(m->codec, e + 4, 4); m->codec[4] = 0;
    if (memcmp(e + 4, "avc1", 4) && memcmp(e + 4, "avc3", 4)) { snprintf(why, whycap, "video codec is '%s', not H.264", m->codec); return 0; }
    m->width = (e[32] << 8) | e[33]; m->height = (e[34] << 8) | e[35];
    if (!(b = mp4_find(e + 86, el - 86, "avcC", &l, NULL)) || l < 7 || b[0] != 1) { snprintf(why, whycap, "no usable avcC box"); return 0; }
    m->nal_len = (b[4] & 3) + 1;
    {   /* parameter sets -> start code form */
        size_t o = 5, pass;
        m->ps = malloc(l * 3 + 16);
        if (!m->ps) return 0;
        for (pass = 0; pass < 2; pass++) {
            unsigned cnt;
            if (o >= l) break;
            cnt = pass ? b[o] : (b[o] & 31);
            o++;
            while (cnt--) {
                unsigned len;
                if (o + 2 > l) goto bad_ps;
                len = (b[o] << 8) | b[o + 1]; o += 2;
                if (o + len > l) goto bad_ps;
                memcpy(m->ps + m->ps_len, "\0\0\0\1", 4); memcpy(m->ps + m->ps_len + 4, b + o, len);
                m->ps_len += 4 + len; o += len;
            }
        }
        if (0) { bad_ps: snprintf(why, whycap, "avcC box is damaged"); return 0; }
    }

    if ((b = mp4_find(stbl, sl, "stts", &l, NULL)) && l >= 8) {         /* the duration most samples have */
        n = mp4_u32(b + 4);
        for (i = 0; i < n && 8 + (i + 1) * 8 <= l; i++)
            if (mp4_u32(b + 8 + i * 8) > best_n) { best_n = mp4_u32(b + 8 + i * 8); best_d = mp4_u32(b + 12 + i * 8); }
    }
    if (timescale && best_d) { unsigned g = mp4_gcd(timescale, best_d); m->fps_n = timescale / g; m->fps_d = best_d / g; }
    else { m->fps_n = 25; m->fps_d = 1; }

    if (!(b = mp4_find(stbl, sl, "stsz", &l, NULL)) || l < 12) { snprintf(why, whycap, "no sample size table"); return 0; }
    m->fixed_size = mp4_u32(b + 4); m->nsamples = mp4_u32(b + 8);
    if (!m->nsamples) { snprintf(why, whycap, "no samples in the sample table (fragmented MP4?)"); return 0; }
    m->max_size = m->fixed_size;
    if (!m->fixed_size) {
        if ((l - 12) / 4 < m->nsamples || !(m->sizes = malloc((size_t)m->nsamples * 4))) { snprintf(why, whycap, "sample size table is cut short"); return 0; }
        for (i = 0; i < m->nsamples; i++) { m->sizes[i] = mp4_u32(b + 12 + i * 4); if (m->sizes[i] > m->max_size) m->max_size = m->sizes[i]; }
    }
    if (m->max_size > 64u * 1024 * 1024) { snprintf(why, whycap, "a sample of %u bytes", m->max_size); return 0; }

    if ((b = mp4_find(stbl, sl, "stco", &l, NULL)) && l >= 8) {
        m->nchunks = mp4_u32(b + 4);
        if ((l - 8) / 4 < m->nchunks || !(m->chunk_off = malloc((size_t)m->nchunks * 8 + 8))) return 0;
        for (i = 0; i < m->nchunks; i++) m->chunk_off[i] = mp4_u32(b + 8 + i * 4);
    } else if ((b = mp4_find(stbl, sl, "co64", &l, NULL)) && l >= 8) {
        m->nchunks = mp4_u32(b + 4);
        if ((l - 8) / 8 < m->nchunks || !(m->chunk_off = malloc((size_t)m->nchunks * 8 + 8))) return 0;
        for (i = 0; i < m->nchunks; i++) m->chunk_off[i] = mp4_u64(b + 8 + i * 8);
    } else { snprintf(why, whycap, "no chunk offset table"); return 0; }

    if (!(b = mp4_find(stbl, sl, "stsc", &l, NULL)) || l < 8) { snprintf(why, whycap, "no sample-to-chunk table"); return 0; }
    m->nstsc = mp4_u32(b + 4);
    if (!m->nstsc || (l - 8) / 12 < m->nstsc || !(m->stsc = malloc((size_t)m->nstsc * 12))) { snprintf(why, whycap, "sample-to-chunk table is cut short"); return 0; }
    for (i = 0; i < (size_t)m->nstsc * 3; i++) m->stsc[i] = mp4_u32(b + 8 + i * 4);
    return 1;
}

/* 1 = first H.264 track found and described in *m (free with mp4_free);
 * 0 = not such a file, with the reason in why. */
static int mp4_probe(const char *path, struct mp4_avc *m, char *why, size_t whycap) {
    int fd = open(path, O_RDONLY | O_CLOEXEC), ok = 0;
    off_t pos = 0, end;
    unsigned char h[16], *moov = NULL;
    size_t moov_len = 0, tl;
    const unsigned char *p, *trak, *next;
    memset(m, 0, sizeof(*m));
    snprintf(why, whycap, "no H.264 video track");
    if (fd < 0) { snprintf(why, whycap, "cannot open: %s", strerror(errno)); return 0; }
    end = lseek(fd, 0, SEEK_END);
    while (pos + 8 <= end) {                              /* top-level boxes, to "moov" */
        uint64_t sz;
        size_t hl = 8;
        if (pread(fd, h, 16, pos) < 8) break;
        sz = mp4_u32(h);
        if (sz == 1) { sz = mp4_u64(h + 8); hl = 16; } else if (sz == 0) sz = (uint64_t)(end - pos);
        if (sz < hl || (off_t)sz > end - pos) break;
        if (!memcmp(h + 4, "moov", 4)) {
            moov_len = (size_t)(sz - hl);
            if (moov_len > 96u * 1024 * 1024 || !(moov = malloc(moov_len ? moov_len : 1))) { snprintf(why, whycap, "index of %zu bytes is too large", moov_len); moov_len = 0; break; }
            if (pread(fd, moov, moov_len, pos + (off_t)hl) != (ssize_t)moov_len) { snprintf(why, whycap, "index cannot be read"); moov_len = 0; }
            break;
        }
        pos += (off_t)sz;
    }
    close(fd);
    if (!moov_len) { if (!moov) snprintf(why, whycap, "no moov box (not an MP4/MOV file?)"); free(moov); return 0; }
    for (p = moov; (trak = mp4_find(p, moov_len - (size_t)(p - moov), "trak", &tl, &next)); p = next) {
        if (mp4_trak(trak, tl, m, why, whycap)) { ok = 1; break; }
        mp4_free(m);
    }
    for (p = moov; ok && !m->sound[0] && (trak = mp4_find(p, moov_len - (size_t)(p - moov), "trak", &tl, &next)); p = next) {
        size_t ml, l;                                     /* first sound track: its sample format */
        const unsigned char *mdia = mp4_find(trak, tl, "mdia", &ml, NULL), *b;
        if (!mdia || !(b = mp4_find(mdia, ml, "hdlr", &l, NULL)) || l < 12 || memcmp(b + 8, "soun", 4)) continue;
        if ((b = mp4_find(mdia, ml, "minf", &l, NULL)) && (b = mp4_find(b, l, "stbl", &l, NULL)) && (b = mp4_find(b, l, "stsd", &l, NULL)) && l >= 16)
            memcpy(m->sound, b + 12, 4);
    }
    free(moov);
    return ok;
}

static int mp4_write_all(int fd, const unsigned char *p, size_t n) {
    while (n) {
        ssize_t w = write(fd, p, n);
        if (w < 0) { if (errno == EINTR) continue; return -1; }
        p += w; n -= (size_t)w;
    }
    return 0;
}

static void mp4_le32(unsigned char *p, uint32_t v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24); }

/* AVI headers for a video-only H.264 stream of this track, up to and including the
 * "movi" list header: 224 bytes into h. movi_bytes = the chunks that follow. Sizes
 * above 2 GiB are written as 2 GiB (the reader then stops there). */
#define MP4_AVI_HDR 224
static void mp4_avi_header(const struct mp4_avc *m, uint64_t movi_bytes, unsigned char *h) {
    uint64_t riff = (uint64_t)MP4_AVI_HDR - 8 + movi_bytes, movi = 4 + movi_bytes;
    uint32_t fps_n = m->fps_n ? m->fps_n : 25, fps_d = m->fps_d ? m->fps_d : 1;
    memset(h, 0, MP4_AVI_HDR);
    memcpy(h, "RIFF", 4); mp4_le32(h + 4, riff > 0x7ffffff0u ? 0x7ffffff0u : (uint32_t)riff); memcpy(h + 8, "AVI ", 4);
    memcpy(h + 12, "LIST", 4); mp4_le32(h + 16, 192); memcpy(h + 20, "hdrl", 4);
    memcpy(h + 24, "avih", 4); mp4_le32(h + 28, 56);
    mp4_le32(h + 32, (uint32_t)(1000000ull * fps_d / fps_n));       /* microseconds per frame */
    mp4_le32(h + 32 + 16, m->nsamples);                             /* total frames */
    mp4_le32(h + 32 + 24, 1);                                       /* streams */
    mp4_le32(h + 32 + 28, m->max_size + (uint32_t)m->ps_len);       /* suggested buffer size */
    mp4_le32(h + 32 + 32, (uint32_t)m->width); mp4_le32(h + 32 + 36, (uint32_t)m->height);
    memcpy(h + 88, "LIST", 4); mp4_le32(h + 92, 116); memcpy(h + 96, "strl", 4);
    memcpy(h + 100, "strh", 4); mp4_le32(h + 104, 56);
    memcpy(h + 108, "vids", 4); memcpy(h + 112, "H264", 4);
    mp4_le32(h + 108 + 20, fps_d); mp4_le32(h + 108 + 24, fps_n);   /* scale, rate */
    mp4_le32(h + 108 + 32, m->nsamples);                            /* length */
    mp4_le32(h + 108 + 36, m->max_size + (uint32_t)m->ps_len);
    mp4_le32(h + 108 + 40, 0xffffffffu);                            /* quality: default */
    h[108 + 52] = (unsigned char)m->width; h[108 + 53] = (unsigned char)(m->width >> 8);      /* rcFrame right, bottom */
    h[108 + 54] = (unsigned char)m->height; h[108 + 55] = (unsigned char)(m->height >> 8);
    memcpy(h + 164, "strf", 4); mp4_le32(h + 168, 40);
    mp4_le32(h + 172, 40); mp4_le32(h + 176, (uint32_t)m->width); mp4_le32(h + 180, (uint32_t)m->height);
    h[184] = 1; h[186] = 24;                                        /* planes, bits per pixel */
    memcpy(h + 188, "H264", 4); mp4_le32(h + 192, (uint32_t)m->width * (uint32_t)m->height * 3);
    memcpy(h + 212, "LIST", 4); mp4_le32(h + 216, movi > 0x7ffffff0u ? 0x7ffffff0u : (uint32_t)movi); memcpy(h + 220, "movi", 4);
}

/* The track to out_fd: as a byte stream (avi = 0), or as a video-only AVI stream with
 * one chunk per sample (avi = 1; SPS and PPS are put in front of the first sample).
 * Returns samples written, -1 on a read or write error (a closed pipe counts: the
 * reader stopped). */
static long mp4_feed(const char *path, const struct mp4_avc *m, int out_fd, int avi) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    /* length prefixes shorter than a start code need room to grow: 3 extra bytes per NAL
     * unit, at most one unit per (nal_len + 1) bytes */
    size_t cap = (size_t)m->max_size + 16, ocap = m->nal_len >= 3 ? 0 : cap * 4;
    unsigned char *buf = malloc(cap), *obuf = ocap ? malloc(ocap) : NULL;
    uint32_t chunk, s = 0, e = 0;
    long written = -1;
    if (fd < 0 || !buf || (ocap && !obuf)) goto out;
    if (avi) {
        /* chunk sizes are known in advance when a start code is as long as the length
         * prefix it replaces (3 or 4 bytes, the usual case); otherwise the lists are
         * declared at their maximum and the stream simply ends earlier */
        unsigned char h[MP4_AVI_HDR];
        uint64_t total = 0;
        uint32_t i;
        if (ocap) total = 0x7ffffff0u;
        else for (i = 0; i < m->nsamples; i++) {
            uint64_t sz = (m->fixed_size ? m->fixed_size : m->sizes[i]) + (i ? 0 : m->ps_len);
            total += 8 + sz + (sz & 1);
        }
        mp4_avi_header(m, total, h);
        if (mp4_write_all(out_fd, h, sizeof(h))) goto out;
    } else if (mp4_write_all(out_fd, m->ps, m->ps_len)) goto out;
    for (chunk = 0; chunk < m->nchunks && s < m->nsamples; chunk++) {
        uint64_t off = m->chunk_off[chunk];
        uint32_t k, per;
        while (e + 1 < m->nstsc && m->stsc[(e + 1) * 3] <= chunk + 1) e++;
        per = m->stsc[e * 3 + 1];
        for (k = 0; k < per && s < m->nsamples; k++, s++) {
            uint32_t sz = m->fixed_size ? m->fixed_size : m->sizes[s];
            size_t o = 0, oo = 0;
            if (pread(fd, buf, sz, (off_t)off) != (ssize_t)sz) goto out;
            off += sz;
            while (o + m->nal_len <= sz) {
                uint32_t nl = m->nal_len == 4 ? mp4_u32(buf + o) : m->nal_len == 3 ? (uint32_t)((buf[o] << 16) | (buf[o + 1] << 8) | buf[o + 2])
                            : m->nal_len == 2 ? (uint32_t)((buf[o] << 8) | buf[o + 1]) : buf[o];
                if (nl > sz - o - m->nal_len) nl = sz - o - m->nal_len;      /* damaged length: take what is there */
                if (m->nal_len == 4) memcpy(buf + o, "\0\0\0\1", 4);
                else if (m->nal_len == 3) memcpy(buf + o, "\0\0\1", 3);
                else { memcpy(obuf + oo, "\0\0\0\1", 4); memcpy(obuf + oo + 4, buf + o + m->nal_len, nl); oo += 4 + nl; }
                o += m->nal_len + nl;
            }
            if (avi) {
                unsigned char ch[8], pad = 0;
                size_t n = (ocap ? oo : o) + (s ? 0 : m->ps_len);
                memcpy(ch, "00dc", 4); mp4_le32(ch + 4, (uint32_t)n);
                if (mp4_write_all(out_fd, ch, 8)) goto out;
                if (!s && mp4_write_all(out_fd, m->ps, m->ps_len)) goto out;
                if (mp4_write_all(out_fd, ocap ? obuf : buf, ocap ? oo : o)) goto out;
                if ((n & 1) && mp4_write_all(out_fd, &pad, 1)) goto out;
            } else if (mp4_write_all(out_fd, ocap ? obuf : buf, ocap ? oo : o)) goto out;
        }
    }
    written = (long)s;
out:
    if (fd >= 0) close(fd);
    free(buf); free(obuf);
    return written;
}

#endif
