/*
 * HMD860 / neptune-y2 (Allwinner H6) recovery helper: FLASH BOOT
 *
 * Runs as root inside stock recovery (via signed OTA sideload).
 * Copies /sdcard image into the boot partition (/dev/block/mmcblk0p4),
 * then reads it back and verifies a rolling checksum.
 *
 * Source path: /data/media/0/rootwork/flash.img
 *              (falls back to .../magisk_boot.img)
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

static unsigned char iobuf[1 << 20];

void real_main(long *sp);
__attribute__((naked, noreturn)) void _start(void) { __asm__ volatile("mov x0, sp\n\tb real_main\n"); }

void real_main(long *sp) {
    char **argv = (char **)(sp + 1);
    if (argv[2]) diagfd = (int)atoi(argv[2]);

    xmkdir("/data", 0777);
    long m1 = xmount("/dev/block/by-name/UDISK", "/data", "ext4", 0, "");
    if (m1 != 0) m1 = xmount("/dev/block/mmcblk0p1", "/data", "ext4", 0, "");

    const char *paths[3];
    paths[0] = "/data/media/0/rootwork/flash.img";
    paths[1] = "/data/media/0/rootwork/magisk_boot.img";
    paths[2] = 0;

    i64 src = -1;
    for (int i = 0; paths[i]; i++) {
        src = xopen(paths[i], O_RDONLY, 0);
        if (src >= 0) break;
    }
    i64 dst = xopen("/dev/block/mmcblk0p4", O_WRONLY, 0);

    spos = 0; sadd("R: src="); snum(src); sadd(" dst="); snum(dst); dline();
    if (src < 0 || dst < 0) { spos = 0; sadd("R: ABORT (missing image or cannot open boot)"); dline(); sys6(SYS_exit, 0, 0, 0, 0, 0, 0); for (;;) {} }

    unsigned long sum = 0;
    long total = 0;
    for (;;) {
        i64 r = xread(src, iobuf, sizeof(iobuf));
        if (r <= 0) break;
        for (i64 i = 0; i < r; i++) sum = sum * 31 + iobuf[i];
        long off = 0;
        while (off < r) { i64 w = xwrite(dst, iobuf + off, r - off); if (w <= 0) break; off += w; }
        total += r;
    }
    xclose(src);
    xclose(dst);
    sys6(SYS_sync, 0, 0, 0, 0, 0, 0);
    spos = 0; sadd("R: wrote "); snum(total); dline();

    i64 vf = xopen("/dev/block/mmcblk0p4", O_RDONLY, 0);
    unsigned long vsum = 0;
    long vtotal = 0;
    if (vf >= 0) {
        for (;;) {
            i64 r = xread(vf, iobuf, sizeof(iobuf));
            if (r <= 0) break;
            for (i64 i = 0; i < r; i++) vsum = vsum * 31 + iobuf[i];
            vtotal += r;
        }
        xclose(vf);
    }
    spos = 0;
    sadd("R: verify "); snum(vtotal);
    sadd(sum == vsum && total == vtotal ? " MATCH" : " DIFF");
    dline();

    sys6(SYS_exit, 0, 0, 0, 0, 0, 0);
    for (;;) {}
}
