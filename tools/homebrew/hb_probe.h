/* hb_probe.h: `hb_launcher --probe`. Prints what the framebuffers and input devices
 * report, for hb_envdump.sh. Read only: nothing is written to a device, no events are
 * read from an input device (opening an evdev node gives this process its own queue,
 * it takes nothing from other readers), no device is grabbed.
 *
 * Framebuffers (/dev/fb0..5): the var/fix screen info, and for a 16/24/32 bit one two
 * samples of every buffer in the virtual area taken 500 ms apart: how many pixels are
 * not black, which alpha values occur, how many pixels changed between the samples and
 * the pan offset at each sample. That shows which buffer the UI draws to, whether it
 * page-flips, and which alpha values its pixels carry (the launcher marks its own
 * pixels with an unused alpha value, see hb_ui.h).
 *
 * Input devices (/dev/event0..9, /dev/input/event0..9): name, ids, event types, key
 * codes, relative axes, absolute axes with their ranges. */
#ifndef HB_PROBE_H
#define HB_PROBE_H

static void probe_fb_sample(int fd, const struct fb_var_screeninfo *v, const struct fb_fix_screeninfo *f) {
    int bpp = (v->bits_per_pixel + 7) / 8, nbuf, b, pass;
    size_t rowbytes = (size_t)v->xres * bpp, bufbytes = (size_t)f->line_length * v->yres;
    uint8_t *cur, *prev;
    if (bpp < 2 || bpp > 4 || !v->xres || !v->yres || !f->line_length) return;
    nbuf = v->yres_virtual / v->yres;
    if (nbuf < 1) nbuf = 1;
    if (nbuf > 4) nbuf = 4;
    cur = malloc(bufbytes); prev = malloc(bufbytes * nbuf);
    if (!cur || !prev) { printf("  (no memory to sample)\n"); free(cur); free(prev); return; }
    for (pass = 0; pass < 2; pass++) {
        struct fb_var_screeninfo vv;
        if (pass) usleep(500000);
        if (!ioctl(fd, FBIOGET_VSCREENINFO, &vv)) printf("  sample %d: pan offset %u,%u\n", pass, vv.xoffset, vv.yoffset);
        for (b = 0; b < nbuf; b++) {
            unsigned long nonblack = 0, changed = 0, alpha[256];
            size_t got = 0, y;
            int x, a_used = 0, ab = -1, k;
            if (lseek(fd, (off_t)b * bufbytes, SEEK_SET) < 0) { printf("  buffer %d: lseek: %s\n", b, strerror(errno)); continue; }
            while (got < bufbytes) {
                ssize_t n = read(fd, cur + got, bufbytes - got);
                if (n <= 0) break;
                got += n;
            }
            if (got < bufbytes) { printf("  buffer %d: read %lu of %lu bytes: %s\n", b, (unsigned long)got, (unsigned long)bufbytes, strerror(errno)); continue; }
            memset(alpha, 0, sizeof(alpha));
            if (bpp == 4 && v->transp.length == 8 && !(v->transp.offset % 8)) ab = v->transp.offset / 8;
            else if (bpp == 4) ab = 3;          /* no alpha field declared: look at the spare byte */
            for (y = 0; y < v->yres; y++) {
                const uint8_t *p = cur + y * f->line_length, *q = prev + (size_t)b * bufbytes + y * f->line_length;
                for (x = 0; x < (int)v->xres; x++, p += bpp, q += bpp) {
                    int nb = 0;
                    for (k = 0; k < bpp; k++) if (k != ab && p[k]) nb = 1;
                    nonblack += nb;
                    if (ab >= 0) alpha[p[ab]]++;
                    if (pass && memcmp(p, q, bpp)) changed++;
                }
            }
            printf("  buffer %d (rows %u..%u) sample %d: %lu of %lu pixels not black", b, b * v->yres,
                   (b + 1) * v->yres - 1, pass, nonblack, (unsigned long)v->xres * v->yres);
            if (pass) printf(", %lu changed since sample 0", changed);
            printf("\n");
            if (ab >= 0) {
                printf("    byte %d (alpha) values:", ab);
                for (k = 0; k < 256; k++) if (alpha[k]) { if (a_used++ < 12) printf(" %d x%lu", k, alpha[k]); }
                if (a_used > 12) printf(" ... (%d different values)", a_used);
                printf("\n");
            }
            if (!pass) {
                const uint8_t *p = cur + (size_t)(v->yres / 2) * f->line_length + (size_t)(v->xres / 2) * bpp;
                printf("    centre pixel bytes:");
                for (k = 0; k < bpp; k++) printf(" %02x", p[k]);
                printf("\n");
            }
            memcpy(prev + (size_t)b * bufbytes, cur, bufbytes);
        }
    }
    (void)rowbytes;
    free(cur); free(prev);
}

static void probe_fb(void) {
    int i;
    for (i = 0; i < 6; i++) {
        char path[32];
        struct fb_var_screeninfo v;
        struct fb_fix_screeninfo f;
        int fd;
        snprintf(path, sizeof(path), "/dev/fb%d", i);
        fd = open(path, O_RDONLY);
        if (fd < 0) { if (errno != ENOENT) printf("%s: %s\n", path, strerror(errno)); continue; }
        if (ioctl(fd, FBIOGET_VSCREENINFO, &v) || ioctl(fd, FBIOGET_FSCREENINFO, &f)) {
            printf("%s: ioctl: %s\n", path, strerror(errno)); close(fd); continue;
        }
        printf("%s: id \"%.16s\" %ux%u virtual %ux%u offset %u,%u bpp %u grayscale %u nonstd %u\n", path, f.id,
               v.xres, v.yres, v.xres_virtual, v.yres_virtual, v.xoffset, v.yoffset, v.bits_per_pixel, v.grayscale, v.nonstd);
        printf("  red %u@%u green %u@%u blue %u@%u alpha %u@%u\n", v.red.length, v.red.offset, v.green.length,
               v.green.offset, v.blue.length, v.blue.offset, v.transp.length, v.transp.offset);
        printf("  line_length %u smem_len %u smem_start 0x%lx type %u visual %u ypanstep %u ywrapstep %u accel %u\n",
               f.line_length, f.smem_len, f.smem_start, f.type, f.visual, f.ypanstep, f.ywrapstep, f.accel);
        printf("  pixclock %u margins l%u r%u u%u d%u hsync %u vsync %u sync 0x%x vmode 0x%x rotate %u activate 0x%x size %dx%d mm\n",
               v.pixclock, v.left_margin, v.right_margin, v.upper_margin, v.lower_margin, v.hsync_len, v.vsync_len,
               v.sync, v.vmode, v.rotate, v.activate, (int)v.width, (int)v.height);
        probe_fb_sample(fd, &v, &f);
        close(fd);
    }
}

#define PB_BITS(n) (((n) + 8 * sizeof(long) - 1) / (8 * sizeof(long)))
#define PB_TEST(arr, bit) ((arr)[(bit) / (8 * sizeof(long))] >> ((bit) % (8 * sizeof(long))) & 1)

static void probe_input(void) {
    static const char *const dirs[] = { "/dev/event%d", "/dev/input/event%d" };
    int d, i;
    for (d = 0; d < 2; d++)
        for (i = 0; i < 10; i++) {
            char path[40], name[128] = "?";
            unsigned long ev[PB_BITS(EV_MAX + 1)], bits[PB_BITS(KEY_MAX + 1)];
            struct input_id id;
            struct stat st;
            int fd, c, n;
            snprintf(path, sizeof(path), dirs[d], i);
            if (stat(path, &st)) continue;
            if (!S_ISCHR(st.st_mode)) { printf("%s: not a character device (mode 0%o)\n", path, (unsigned)st.st_mode); continue; }
            fd = open(path, O_RDONLY | O_NONBLOCK);
            if (fd < 0) { printf("%s: %s\n", path, strerror(errno)); continue; }
            memset(&id, 0, sizeof(id)); memset(ev, 0, sizeof(ev));
            ioctl(fd, EVIOCGNAME(sizeof(name)), name);
            ioctl(fd, EVIOCGID, &id);
            if (ioctl(fd, EVIOCGBIT(0, sizeof(ev)), ev) < 0) { printf("%s: not an event device: %s\n", path, strerror(errno)); close(fd); continue; }
            printf("%s: \"%s\" bus 0x%x vendor 0x%x product 0x%x version 0x%x, device %u:%u\n", path, name, id.bustype,
                   id.vendor, id.product, id.version, (unsigned)(st.st_rdev >> 8 & 0xfff), (unsigned)(st.st_rdev & 0xff));
            printf("  event types:");
            for (c = 0; c <= EV_MAX; c++) if (PB_TEST(ev, c)) printf(" %d", c);
            printf("   (0 SYN, 1 KEY, 2 REL, 3 ABS, 4 MSC)\n");
            if (PB_TEST(ev, EV_KEY)) {
                memset(bits, 0, sizeof(bits));
                ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits);
                printf("  key codes:");
                for (c = 0, n = 0; c <= KEY_MAX; c++) if (PB_TEST(bits, c)) { if (n++ < 80) printf(" %d", c); }
                if (n > 80) printf(" ... (%d codes)", n);
                printf("\n");
            }
            if (PB_TEST(ev, EV_REL)) {
                memset(bits, 0, sizeof(bits));
                ioctl(fd, EVIOCGBIT(EV_REL, sizeof(bits)), bits);
                printf("  relative axes:");
                for (c = 0; c <= REL_MAX; c++) if (PB_TEST(bits, c)) printf(" %d", c);
                printf("\n");
            }
            if (PB_TEST(ev, EV_ABS)) {
                memset(bits, 0, sizeof(bits));
                ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(bits)), bits);
                for (c = 0; c <= ABS_MAX; c++) if (PB_TEST(bits, c)) {
                    struct input_absinfo a;
                    memset(&a, 0, sizeof(a));
                    ioctl(fd, EVIOCGABS(c), &a);
                    printf("  abs 0x%02x: value %d min %d max %d fuzz %d flat %d\n", c, a.value, a.minimum, a.maximum, a.fuzz, a.flat);
                }
            }
            close(fd);
        }
}

static int probe_main(void) {
    printf("== framebuffers\n");
    probe_fb();
    printf("== input devices\n");
    probe_input();
    return 0;
}

#endif /* HB_PROBE_H */
