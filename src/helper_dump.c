/*
 * HMD860 / neptune-y2 (Allwinner H6) recovery helper: DUMP
 *
 * Runs as root inside stock recovery (via signed OTA sideload).
 * Mounts /data, dumps every eMMC partition that starts with the
 * Android boot magic "ANDROID!" into /data/media/0/rootwork, then
 * chowns them to media_rw(1023) so /sdcard exposes them to adb shell.
 */
typedef long i64;
#define SYS_openat   56
#define SYS_close    57
#define SYS_read     63
#define SYS_write    64
#define SYS_mkdirat  34
#define SYS_mount    40
#define SYS_fchmodat 53
#define SYS_fchownat 54
#define SYS_sync     81
#define SYS_exit     93
#define AT_FDCWD (-100)
#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT  0100
#define O_TRUNC  01000

static i64 sys6(long n, long a, long b, long c, long d, long e, long f) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    register long x4 __asm__("x4") = e;
    register long x5 __asm__("x5") = f;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory");
    return x0;
}
static i64 xopen(const char *p, long fl, long m) { return sys6(SYS_openat, AT_FDCWD, (long)p, fl, m, 0, 0); }
static i64 xread(long fd, void *b, long n) { return sys6(SYS_read, fd, (long)b, n, 0, 0, 0); }
static i64 xwrite(long fd, const void *b, long n) { return sys6(SYS_write, fd, (long)b, n, 0, 0, 0); }
static i64 xclose(long fd) { return sys6(SYS_close, fd, 0, 0, 0, 0, 0); }
static i64 xmount(const char *s, const char *t, const char *f, long fl, const void *d) {
    return sys6(SYS_mount, (long)s, (long)t, (long)f, fl, (long)d, 0);
}
static i64 xmkdir(const char *p, long m) { return sys6(SYS_mkdirat, AT_FDCWD, (long)p, m, 0, 0, 0); }
static i64 xchmod(const char *p, long m) { return sys6(SYS_fchmodat, AT_FDCWD, (long)p, m, 0, 0, 0); }
static i64 xchown(const char *p, long u, long g) { return sys6(SYS_fchownat, AT_FDCWD, (long)p, u, g, 0, 0); }
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static long atoi(const char *s) { long v = 0; while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; } return v; }

static int diagfd = -1;
static char sbuf[300];
static int spos;
static void sadd(const char *s) { while (*s && spos < 270) sbuf[spos++] = *s++; }
static void snum(long v) {
    char t[16]; int n = 0;
    if (v < 0) { if (spos < 280) sbuf[spos++] = '-'; v = -v; }
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n && spos < 280) sbuf[spos++] = t[--n];
}
static void dline(void) {
    if (diagfd < 0) return;
    xwrite(diagfd, "ui_print ", 9);
    xwrite(diagfd, sbuf, spos);
    xwrite(diagfd, "\n", 1);
}

static unsigned char head[65536];
static unsigned char iobuf[1 << 20];

static long dump(const char *src, const char *dst) {
    i64 in = xopen(src, O_RDONLY, 0);
    if (in < 0) return in;
    i64 out = xopen(dst, O_WRONLY | O_CREAT | O_TRUNC, 0660);
    if (out < 0) { xclose(in); return out; }
    long total = 0;
    for (;;) {
        i64 r = xread(in, iobuf, sizeof(iobuf));
        if (r <= 0) break;
        long off = 0;
        while (off < r) { i64 w = xwrite(out, iobuf + off, r - off); if (w <= 0) break; off += w; }
        total += r;
    }
    xclose(in); xclose(out);
    xchown(dst, 1023, 1023);
    xchmod(dst, 0660);
    return total;
}

void real_main(long *sp);
__attribute__((naked, noreturn)) void _start(void) { __asm__ volatile("mov x0, sp\n\tb real_main\n"); }

void real_main(long *sp) {
    char **argv = (char **)(sp + 1);
    if (argv[2]) diagfd = (int)atoi(argv[2]);

    xmkdir("/data", 0777);
    long m1 = -1;
    i64 probe = xopen("/data/media/0", O_RDONLY, 0);
    if (probe >= 0) { xclose(probe); m1 = 0; }   /* /data already mounted */
    else {
        m1 = xmount("/dev/block/by-name/UDISK", "/data", "ext4", 0, "");
        if (m1 != 0) m1 = xmount("/dev/block/mmcblk0p1", "/data", "ext4", 0, "");
    }
    if (m1 != 0) { spos = 0; sadd("R: mount /data failed"); dline(); sys6(SYS_exit, 0, 0, 0, 0, 0, 0); for (;;) {} }

    xmkdir("/data/media/0/rootwork", 0777);
    xchmod("/data/media/0/rootwork", 0777);
    xchown("/data/media/0/rootwork", 1023, 1023);

    for (int n = 1; n <= 24; n++) {
        char dev[64], img[160];
        char *p = dev; const char *pre = "/dev/block/mmcblk0p";
        while (*pre) *p++ = *pre++;
        { char b[16]; int k = 0; long v = n; do { b[k++] = (char)('0' + v % 10); v /= 10; } while (v); while (k) *p++ = b[--k]; }
        *p = 0;

        i64 fd = xopen(dev, O_RDONLY, 0);
        if (fd < 0) continue;
        i64 r = xread(fd, head, sizeof(head));
        xclose(fd);
        if (r <= 0) continue;

        long magic = -1;
        for (long i = 0; i + 8 <= r; i++)
            if (head[i]=='A'&&head[i+1]=='N'&&head[i+2]=='D'&&head[i+3]=='R'&&head[i+4]=='O'&&head[i+5]=='I'&&head[i+6]=='D'&&head[i+7]=='!') { magic = i; break; }
        if (magic < 0) continue;

        char *q = img; const char *a = "/data/media/0/rootwork/boot_p";
        while (*a) *q++ = *a++;
        { char b[16]; int k = 0; long v = n; do { b[k++] = (char)('0' + v % 10); v /= 10; } while (v); while (k) *q++ = b[--k]; }
        const char *z = ".img"; while (*z) *q++ = *z++; *q = 0;

        long sz = dump(dev, img);
        spos = 0; sadd("R: p"); snum(n); sadd(" = "); snum(sz); sadd(" bytes"); dline();
    }

    sys6(SYS_sync, 0, 0, 0, 0, 0, 0);
    spos = 0; sadd("R: DUMP DONE -> /sdcard/rootwork"); dline();
    sys6(SYS_exit, 0, 0, 0, 0, 0, 0);
    for (;;) {}
}
