/* HDFilter SMOD v4.2-fast - HDF Highlight Diffusion Filter for Sony ILCE-7C FW 2.00
 * still JPEG capture (asynchronous post-save architecture + Sony Fsys SD backend).
 *
 * v4.2-fast (speed + per-phase telemetry; JPEG pixels/bitstream byte-identical to v4.0/v4.1):
 *  - fixes HDF_OUT_WIN 2 MB write batching (flush at >= 1.5 MB instead of every MCU row;
 *    cuts 6000x4000 Fsys_Write calls from 250-500 down to 4-5).
 *  - HDF luma/chroma loops step (gx0, wx) incrementally with left-edge plateau hoisting
 *    and drop mathematically redundant hdf_clamp in chroma desat (1.48-1.58x faster HDF).
 *  - branchless quantize + block-local bit writer (pos+8 <= cap fast path) in fp_jpeg.h.
 *  - direct d->src[pos] reads (removes 4 KB rbuf copy/range check); keeps 8-bit Huffman
 *    tables to stay friendly to Cortex-A5 L1 cache.
 *  - logs `hdf_wtime` (p1_ms, wr_ms, (wr_cnt<<16)|fld_ms) once per shot so real hardware
 *    immediately exposes CPU vs SD/Fsys split.
 *
 * v4.1-fast (speed only; JPEG pixels/bitstream stay byte-identical to v4.0):
 *  - worker runs SCHED_OTHER at normal priority (nice 0) instead of nice 19; on the
 *    camera's 2-core CFS scheduler nice 19 got only ~1.5% weight and was starved by
 *    camera tasks, which is why 0.3 s of host CPU took 35-45 s on the real A7C.
 *  - no 250 ms startup sleep; scan every 30 ms (was 150 ms) and accept a complete
 *    file after two equal stats 15 ms apart (was two stats 120 ms apart).
 *  - encode streams directly over the original file (Fsys 0x0e) instead of writing
 *    HDFTMP.TMP, reading it back and writing the original again (~18 MB less SD I/O).
 *    Original bytes stay in RAM (`in_map`) and are restored on any failure/abort.
 *  - hot bit-writer loop keeps accumulator/cursor in registers (same bitstream).
 *
 * v3.0: restores the exact v2.8 full-frame HDF look (all-pixel soft blend, highlight
 * diffusion, slight haze, saturation lift; user-preferred for portraits) and keeps the
 * v2.9 speed work: two-core producer/consumer MCU-row pipeline and O(1)-per-pixel sliding
 * box blurs. Output is byte-identical to v2.8. Also fixes the v2.9 last-strip race
 * (producer posting the final strip just before done=1 could make the consumer return
 * -10) and keeps pctx alive until the producer's last instruction (exited flag).
 *
 * Why v2: running the full 24 MP decode/blur/re-encode synchronously inside
 * MprIf::WriteStill kept the capture thread busy long enough for the camera watchdog to
 * reset it (black screen + reboot, original JPEG lost). v2 never processes inside the
 * write path: it lets the original WriteStill save the stock JPEG immediately, then wakes
 * a low-traffic worker thread that finds the new JPEG on the SD card, applies HDF, writes
 * a temp file and atomically renames it over the original. If anything fails or the camera
 * is switched off mid-run, the original JPEG stays untouched.
 *
 * Hook: MprIf::WriteStill in libmpr.so (FW 2.00 vaddr 0x008C1420, ref base 0x07576000 ->
 * 0x07E37420): the hook tail-calls the original first, then sets a wake flag and returns.
 *
 * Worker: uses Sony's own libInfraFsys.so (the only safe way to access the exFAT card on
 * FW 2.00, since the Linux kernel has no exFAT mount) to list DCF JPEGs under SD DCIM, read the
 * new JPEG, and run the same integer HDF pipeline (DC-only pass, three box blurs, full
 * decode + per-pixel HDF + streaming JPEG encode to a temp file in the same DCIM folder).
 * The temp file is flushed, then renamed over the original (original kept as .BAK until
 * the swap succeeds). Peak extra memory is ~16 MB (input + 2 MB output window + ~2 MB
 * planes/contexts); all image work happens after WriteStill returned, never in the write path.
 *
 * v2.5 worker: created with the camera's own pthread_create (resolved from /proc/self/maps
 * with signature checks) instead of raw SYS_clone.  The raw clone shared the menu thread's
 * glibc TLS/TCB and inherited its real-time scheduling class: Fsys calls from that thread
 * entered libpthread mutex code with the wrong thread identity, and the 24 MP CPU work
 * could starve av-cam / Fsys.  The pthread worker has its own TLS/TCB and immediately
 * drops to SCHED_OTHER, nice 19, CPUs 0-1 (same bounded-worker precedent as FilmPost).
 *
 * Strength: the Mods menu SMNU submenu ("强度": 1 弱 / 2 中 / 3 强, default 2) writes
 * the selected option index into HDF->ui_strength before on() and calls hdf_cfg(2) on
 * live edits. optional text file <SD>:/mods/HDF.cfg (read through Sony Fsys) can set
 * "quality=92" (60..97) and a fallback "strength=2"; when the submenu byte is valid
 * (0..2) the menu selection takes precedence over HDF.cfg strength.
 *
 * Log: <SD>:/mods/HDF.log (persistent across reboot, written through Sony Fsys; falls back
 * to /tmp_bt/mods/HDF.log then /tmp/hdf.log only if Fsys is unavailable).
 */
#include <stddef.h>
#include <stdint.h>

#define HDF_ENABLE_PROF 1
#include "fp_jpeg.h"

#define HDF_MAGIC        0x31464448u /* "HDF1" */
#define HDF_MAX_PIXELS   34000000u   /* safety cap (34 MP) */
#define HDF_MAX_BYTES    (32u * 1024u * 1024u)
#define HDF_BSS_BYTES    4096u
#define HDF_DEFAULT_Q    99
#define HDF_WORKER_STACK (256u * 1024u)
#define HDF_OUT_WIN      (2u * 1024u * 1024u)
#define HDF_FSYS_LEN     427984u       /* FW 2.00 /usr/lib/libInfraFsys.so exact size */
#define HDF_FSYS_FNV204  0xade51b89u  /* FNV-1a 32 of its first 204 bytes */

/* FW 2.00 libInfraFsys.so entry offsets (Thumb bit already set), verified against
 * remote_transfer_fw200/preference.h + rt_core.h and our firmware dump's dynsym. */
#define HDF_FSYS_OFF_DRIVE  0x00018d51u /* Fsys_GetDriveLetter("/dev/mmca") */
#define HDF_FSYS_OFF_CLOSE  0x00018e55u /* Fsys_Close */
#define HDF_FSYS_OFF_READ   0x00018f1du /* Fsys_Read */
#define HDF_FSYS_OFF_WRITE  0x00019139u /* Fsys_Write */
#define HDF_FSYS_OFF_SEEK   0x00019721u /* Fsys_Seek */
#define HDF_FSYS_OFF_FLUSH  0x00019bcdu /* Fsys_Flush */
#define HDF_FSYS_OFF_FIRST  0x00019d1du /* Fsys_FindFirst */
#define HDF_FSYS_OFF_NEXT   0x00019f09u /* Fsys_FindNext */
#define HDF_FSYS_OFF_REMOVE 0x0001a071u /* Fsys_Remove */
#define HDF_FSYS_OFF_RENAME 0x0001a559u /* Fsys_Rename */
#define HDF_FSYS_OFF_STAT   0x0001ae99u /* Fsys_Stat */
#define HDF_FSYS_OFF_OPEN   0x0001e411u /* Fsys_Open */

struct hdf_sink { int kind; int fd; uint32_t fh; }; /* kind 0 = POSIX fd, 1 = Fsys handle */

struct hdf_state {
    uint32_t magic;
    uint32_t active;
    volatile int32_t wake;
    volatile int32_t worker_alive;
    uint32_t worker_tid;
    volatile int32_t worker_exited; /* worker present: 1 after spawn, worker clears to 0 on exit */
    uint32_t worker_stack;          /* unused (pthread manages its own stack); kept for layout */
    uint32_t log_lock;              /* tiny spin guard for Fsys log appends */
    uint32_t strength;      /* 1..3 */
    uint32_t quality;       /* 60..97 */
    uint32_t frames_ok;
    uint32_t frames_skip;
    uint32_t last_wh;
    uint32_t last_in;
    uint32_t last_out;
    uint32_t last_ms;
    uint32_t last_reason;
    uint32_t fsys_base;     /* verified libInfraFsys load base, 0 = unavailable */
    uint32_t fsys_ready;
    uint32_t pthread_base;  /* verified libpthread load base, 0 = not resolved */
    char sd_letter;         /* 'A'..'Z' as returned for /dev/mmca */
    char sd_pad[3];
    char sd_root[32];       /* "A:" when Fsys is ready */
    char last_rel[64];
    uint64_t last_mtime;
    uint64_t last_size;
    /* SMOD v2 SMNU submenu writes selected option indices here (1 byte each):
     * byte 200 = ui_strength (0..2 -> 1..3), byte 201 = ui_quality (0..3 -> 92/95/97/99). */
    uint8_t ui_strength;
    uint8_t ui_quality;
    uint8_t ui_pad[2];
};
_Static_assert(sizeof(struct hdf_state) <= HDF_BSS_BYTES, "hdf_state fits --bss");
_Static_assert(offsetof(struct hdf_state, ui_strength) == 200u,
               "HDF_SUB_STRENGTH_OFF must match pack_smod --submenu-bss-off");
_Static_assert(offsetof(struct hdf_state, ui_quality) == 201u,
               "ui_quality must immediately follow ui_strength");

extern uint8_t __smod_bss[] __attribute__((visibility("hidden")));
#define HDF_BSS ((struct hdf_state *)__smod_bss)

extern int hdf_orig_write_still(void *this_ptr, void *param, uint8_t *still_info, uint32_t flags)
    __attribute__((visibility("hidden")));

/* ------------------------------------------------------------------ platform layer */
typedef struct { char b[320]; int n; } hdf_lbuf_t;

static void hl_ch(hdf_lbuf_t *l, char c) { if (l->n < (int)sizeof(l->b) - 1) l->b[l->n++] = c; }
static void hl_str(hdf_lbuf_t *l, const char *s) { while (*s) hl_ch(l, *s++); }
static void hl_hex(hdf_lbuf_t *l, uint32_t v, int digits) {
    for (int sh = (digits - 1) * 4; sh >= 0; sh -= 4) {
        uint32_t nib = (v >> sh) & 0xfu;
        hl_ch(l, (char)(nib < 10u ? ('0' + nib) : ('a' + nib - 10u)));
    }
}
static void hl_dec_u32(hdf_lbuf_t *l, uint32_t v) {
    char tmp[12];
    int n = 0;
    if (v == 0u) { hl_ch(l, '0'); return; }
    while (v != 0u && n < (int)sizeof(tmp)) {
        uint32_t rem = 0u;
        v = fp_udivmod(v, 10u, &rem);
        tmp[n++] = (char)('0' + rem);
    }
    while (n > 0) hl_ch(l, tmp[--n]);
}
static void hl_kv_dec(hdf_lbuf_t *l, const char *k, uint32_t v) {
    hl_ch(l, ' ');
    hl_str(l, k);
    hl_ch(l, '=');
    hl_dec_u32(l, v);
}

#if defined(HDF_HOST_TEST) || defined(HDF_HOST_MOCK)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <pthread.h>

static void *hdf_mmap_anon(size_t len) {
    void *p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return (p == MAP_FAILED) ? NULL : p;
}
static void hdf_munmap_anon(void *ptr, size_t len) { if (ptr && len) munmap(ptr, len); }
static int hdf_range_mapped(uintptr_t addr, size_t len) { (void)addr; (void)len; return 1; }
static int hdf_range_writable(uintptr_t addr, size_t len) { (void)addr; (void)len; return 1; }
static uint32_t hdf_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000L));
}
static uint32_t hdf_now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000000u + (uint64_t)(ts.tv_nsec / 1000L));
}
static void hdf_nanosleep_ms(uint32_t ms) { usleep((useconds_t)ms * 1000u); }
#ifdef HDF_HOST_MOCK
static void hdf_mock_log(const char *buf, int n);
static void hdf_log(const char *buf, int n) { hdf_mock_log(buf, n); }
static uint32_t hdf_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
/* Implemented by host/test_hdf_worker.c (POSIX-backed fake SD card). */
static int hdf_fsys_init(struct hdf_state *s);
static int hdf_fsys_path(const struct hdf_state *s, char *out, int cap, const char *tail);
static int hdf_fsys_open(const char *path, uint32_t *h, int flags);
static int hdf_fsys_create(const char *path, uint32_t *h);
static int hdf_fsys_read(uint32_t h, void *buf, int32_t n);
static int hdf_fsys_write(uint32_t h, const void *buf, int32_t n);
static int hdf_fsys_close(uint32_t h);
static int hdf_fsys_flush(uint32_t h);
static int hdf_fsys_seek(uint32_t h, int64_t off, int whence, uint64_t *pos);
static int hdf_fsys_find_first(const char *pat, uint32_t mask, void *fb);
static int hdf_fsys_find_next(void *fb);
static int hdf_fsys_remove(const char *path);
static int hdf_fsys_rename(const char *from, const char *to);
static int hdf_fsys_write_all(uint32_t h, const void *buf, size_t len);
static int hdf_fsys_stat_path(const char *path, uint64_t *size_out, uint32_t *stamp_out,
                              uint8_t *attr_out);
#else
static void hdf_log(const char *buf, int n) { (void)buf; (void)n; }
#endif
static void hdf_futex_wait(volatile int32_t *addr, int32_t val) { (void)addr; (void)val; }
static void hdf_futex_wake(volatile int32_t *addr, int n) { (void)addr; (void)n; }
static int hdf_read_file(const char *path, char *dst, int cap) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    int n = (int)read(fd, dst, (size_t)cap);
    close(fd);
    return n;
}
static int hdf_fd_write_all(int fd, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    while (len > 0u) {
        ssize_t r = write(fd, p, len);
        if (r <= 0) return -1;
        p += (size_t)r;
        len -= (size_t)r;
    }
    return 0;
}
#else /* ---- camera: raw ARM EABI syscalls, zero libc ---- */

static long sc1(long n, long a) {
    register long r0 __asm__("r0") = a;
    register long r7 __asm__("r7") = n;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7) : "memory");
    return r0;
}

static long sc2(long n, long a, long b) {
    register long r0 __asm__("r0") = a, r1 __asm__("r1") = b;
    register long r7 __asm__("r7") = n;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r7) : "memory");
    return r0;
}

static long sc3(long n, long a, long b, long c) {
    register long r0 __asm__("r0") = a, r1 __asm__("r1") = b, r2 __asm__("r2") = c;
    register long r7 __asm__("r7") = n;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
    return r0;
}

static long sc6(long n, long a, long b, long c, long d, long e, long f) {
    register long r0 __asm__("r0") = a, r1 __asm__("r1") = b, r2 __asm__("r2") = c,
                  r3 __asm__("r3") = d, r4 __asm__("r4") = e, r5 __asm__("r5") = f;
    register long r7 __asm__("r7") = n;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r7)
                     : "memory");
    return r0;
}

static void *hdf_mmap_anon(size_t len) {
    long r = sc6(192 /* SYS_mmap2 */, 0, (long)len, 3 /* PROT_READ|PROT_WRITE */,
                 0x22 /* MAP_PRIVATE|MAP_ANONYMOUS */, -1, 0);
    if (r < 0 && r > -4096) return NULL;
    return (void *)(uintptr_t)r;
}

static void hdf_munmap_anon(void *ptr, size_t len) {
    if (ptr && len > 0u) sc3(91 /* SYS_munmap */, (long)(uintptr_t)ptr, (long)len, 0);
}

static int hdf_range_mapped(uintptr_t addr, size_t len) {
    if (len == 0u || addr < 0x00100000u) return 0;
    uintptr_t end = addr + (uintptr_t)(len - 1u);
    if (end < addr) return 0;
    uintptr_t p = addr & ~(uintptr_t)4095u;
    uintptr_t last = end & ~(uintptr_t)4095u;
    uint8_t vec[256];
    for (;;) {
        size_t rem_pages = ((last - p) >> 12) + 1u;
        size_t chunk = rem_pages > sizeof(vec) ? sizeof(vec) : rem_pages;
        long r = sc3(219 /* SYS_mincore */, (long)p, (long)(chunk << 12), (long)(uintptr_t)vec);
        if (r != 0) return 0;
        if (rem_pages == chunk) break;
        p += chunk << 12;
    }
    return 1;
}

static uintptr_t hdf_parse_hex_tok(const char *s, int *pos_inout) {
    uintptr_t v = 0u;
    int i = *pos_inout;
    int any = 0;
    while (s[i] == ' ') i++;
    for (;;) {
        char c = s[i];
        uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
        else break;
        v = (v << 4) | d;
        any = 1;
        i++;
    }
    *pos_inout = i;
    return any ? v : 0u;
}

static int hdf_range_writable(uintptr_t addr, size_t len) {
    if (len == 0u || addr < 0x00100000u) return 0;
    uintptr_t end = addr + (uintptr_t)(len - 1u);
    if (end < addr) return 0;
    long fd = sc3(5 /* open */, (long)"/proc/self/maps", 0 /* O_RDONLY */, 0);
    if (fd < 0) return 0;
    uintptr_t cur = addr;
    int ok = 0;
    char rbuf[512];
    char line[192];
    int llen = 0;
    for (;;) {
        long nr = sc3(3 /* SYS_read */, fd, (long)rbuf, (long)sizeof(rbuf));
        if (nr <= 0) break;
        for (long i = 0; i < nr && !ok; ++i) {
            char ch = rbuf[i];
            if (ch != '\n') {
                if (llen < (int)sizeof(line) - 1) line[llen++] = ch;
                continue;
            }
            line[llen] = '\0';
            llen = 0;
            int p = 0;
            uintptr_t lo = hdf_parse_hex_tok(line, &p);
            if (p == 0 || line[p] != '-') continue;
            p++;
            int p_hi0 = p;
            uintptr_t hi = hdf_parse_hex_tok(line, &p);
            if (p == p_hi0 || line[p] != ' ' || hi <= lo) continue;
            while (line[p] == ' ') p++;
            if (!line[p] || line[p + 1] != 'w') continue;
            if (lo <= cur && cur < hi) {
                if (end < hi) { ok = 1; break; }
                cur = hi;
            }
        }
        if (ok) break;
    }
    sc3(6 /* close */, fd, 0, 0);
    return ok;
}

/* ---------------- Sony libInfraFsys.so bridge (FW 2.00, exFAT SD, no kernel mount) ---------------- */
/* The card is exFAT; FW 2.00 Linux has no exFAT driver, so /mnt/mmca1 never exists.
 * Sony's own im.elf accesses the card through libInfraFsys.so; calling the same library
 * keeps its cache/owner state coherent (unlike raw /dev/mmca writes). All offsets and
 * calling conventions are taken from remote_transfer_fw200 (verified on ILCE-7C 2.00). */
typedef uint32_t (*hdf_fsys_drive_fn)(const char *);
typedef int (*hdf_fsys_open_fn)(const char *, uint32_t *, int);
typedef int (*hdf_fsys_read_fn)(uint32_t, void *, int32_t);
typedef int (*hdf_fsys_write_fn)(uint32_t, const void *, int32_t);
typedef int (*hdf_fsys_close_fn)(uint32_t);
typedef int (*hdf_fsys_flush_fn)(uint32_t);
typedef int (*hdf_fsys_seek_fn)(uint32_t, int64_t, int, uint64_t *);
typedef int (*hdf_fsys_find_fn)(const char *, uint32_t, void *);
typedef int (*hdf_fsys_next_fn)(void *);
typedef int (*hdf_fsys_stat_fn)(const char *, void *);
typedef int (*hdf_fsys_remove_fn)(const char *);
typedef int (*hdf_fsys_rename_fn)(const char *, const char *);

struct hdf_fsys_sig { uint32_t off, w0, w1; };
static const struct hdf_fsys_sig HDF_FSYS_SIGS[] = {
    { 0x18d50u, 0xe92d4939u, 0x460541f0u }, /* drive */
    { 0x18e54u, 0xb5f0492cu, 0xb0834604u }, /* close */
    { 0x18f1cu, 0x4ff0e92du, 0x497f460eu }, /* read */
    { 0x19138u, 0x43f0e92du, 0x4937460eu }, /* write */
    { 0x19720u, 0x4ff0e92du, 0xaf04b08du }, /* seek */
    { 0x19bccu, 0x4602494au, 0xb083b5f0u }, /* flush */
    { 0x19d1cu, 0x43f0e92du, 0xf5ad4688u }, /* find first */
    { 0x19f08u, 0xe92d4954u, 0x460443f8u }, /* find next */
    { 0x1a070u, 0xf5adb5f0u, 0x49736d8au }, /* remove */
    { 0x1a558u, 0x43f0e92du, 0xf5ad460eu }, /* rename */
    { 0x1ae98u, 0x41f0e92du, 0x4971460eu }, /* stat */
    { 0x1e410u, 0x43f0e92du, 0x4939460du }, /* open */
};

static void hdf_zero_bytes(void *p, uint32_t n) {
    uint8_t *b = (uint8_t *)p;
    while (n--) *b++ = 0;
}
static uint32_t hdf_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint32_t hdf_fnv32_mem(const uint8_t *p, int n) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; ++i) h = (h ^ p[i]) * 16777619u;
    return h;
}
static uintptr_t hdf_find_lib_base(const char *suffix) {
    long fd = sc3(5 /* open */, (long)"/proc/self/maps", 0, 0);
    if (fd < 0) return 0u;
    char rbuf[512];
    char line[256];
    int lp = 0;
    uintptr_t found = 0u;
    int slen = 0;
    while (suffix[slen]) slen++;
    for (;;) {
        long n = sc3(3 /* read */, fd, (long)rbuf, (long)sizeof(rbuf));
        if (n == -4) continue;
        if (n <= 0) break;
        for (long i = 0; i < n && !found; ++i) {
            char ch = rbuf[i];
            if (ch == '\n') {
                line[lp] = 0;
                lp = 0;
                int pos = 0;
                uintptr_t lo = hdf_parse_hex_tok(line, &pos);
                if (pos == 0 || line[pos] != '-') continue;
                pos++;
                int h0 = pos;
                (void)hdf_parse_hex_tok(line, &pos);
                if (pos == h0 || line[pos] != ' ') continue;
                while (line[pos] == ' ') pos++;
                if (line[pos] != 'r' || line[pos + 2] != 'x') continue;
                while (line[pos] && line[pos] != ' ') pos++;
                while (line[pos] == ' ') pos++;
                uintptr_t off = hdf_parse_hex_tok(line, &pos);
                if (off != 0u || line[pos] != ' ') continue;
                while (line[pos] == ' ') pos++;
                int llen = 0;
                while (line[pos + llen]) llen++;
                if (llen < slen) continue;
                int k = 0;
                while (k < slen && line[pos + llen - slen + k] == suffix[k]) k++;
                if (k == slen) found = lo;
            } else if (lp < (int)sizeof(line) - 1) {
                line[lp++] = ch;
            }
        }
        if (found) break;
    }
    sc3(6 /* close */, fd, 0, 0);
    return found;
}
static int hdf_fsys_open(const char *path, uint32_t *h, int flags) {
    hdf_fsys_open_fn f = (hdf_fsys_open_fn)(uintptr_t)(HDF_BSS->fsys_base + HDF_FSYS_OFF_OPEN);
    return f(path, h, flags);
}
/* FW 2.00 Fsys_Open access mask (verified against libInfraFsys.so Fsys_Open and the
 * physically exercised write path in prism-research/mods/wifisync): 1=read,
 * 2=write, 4=create-if-missing, 0x0e=create/truncate fallback. */
static int hdf_fsys_create(const char *path, uint32_t *h) {
    *h = 0u;
    if (hdf_fsys_open(path, h, 6) == 0) return 0;
    *h = 0u;
    return hdf_fsys_open(path, h, 0x0e);
}
static int hdf_fsys_read(uint32_t h, void *buf, int32_t n) {
    hdf_fsys_read_fn f = (hdf_fsys_read_fn)(uintptr_t)(HDF_BSS->fsys_base + HDF_FSYS_OFF_READ);
    return f(h, buf, n);
}
static int hdf_fsys_write(uint32_t h, const void *buf, int32_t n) {
    hdf_fsys_write_fn f = (hdf_fsys_write_fn)(uintptr_t)(HDF_BSS->fsys_base + HDF_FSYS_OFF_WRITE);
    return f(h, buf, n);
}
static int hdf_fsys_close(uint32_t h) {
    hdf_fsys_close_fn f = (hdf_fsys_close_fn)(uintptr_t)(HDF_BSS->fsys_base + HDF_FSYS_OFF_CLOSE);
    return f(h);
}
static int hdf_fsys_flush(uint32_t h) {
    hdf_fsys_flush_fn f = (hdf_fsys_flush_fn)(uintptr_t)(HDF_BSS->fsys_base + HDF_FSYS_OFF_FLUSH);
    return f(h);
}
static int hdf_fsys_seek(uint32_t h, int64_t off, int whence, uint64_t *pos) {
    hdf_fsys_seek_fn f = (hdf_fsys_seek_fn)(uintptr_t)(HDF_BSS->fsys_base + HDF_FSYS_OFF_SEEK);
    return f(h, off, whence, pos);
}
static int hdf_fsys_find_first(const char *pat, uint32_t mask, void *fb) {
    hdf_fsys_find_fn f = (hdf_fsys_find_fn)(uintptr_t)(HDF_BSS->fsys_base + HDF_FSYS_OFF_FIRST);
    return f(pat, mask, fb);
}
static int hdf_fsys_find_next(void *fb) {
    hdf_fsys_next_fn f = (hdf_fsys_next_fn)(uintptr_t)(HDF_BSS->fsys_base + HDF_FSYS_OFF_NEXT);
    return f(fb);
}
static int hdf_fsys_stat(const char *path, void *st) {
    hdf_fsys_stat_fn f = (hdf_fsys_stat_fn)(uintptr_t)(HDF_BSS->fsys_base + HDF_FSYS_OFF_STAT);
    return f(path, st);
}
static int hdf_fsys_remove(const char *path) {
    hdf_fsys_remove_fn f = (hdf_fsys_remove_fn)(uintptr_t)(HDF_BSS->fsys_base + HDF_FSYS_OFF_REMOVE);
    return f(path);
}
static int hdf_fsys_rename(const char *from, const char *to) {
    hdf_fsys_rename_fn f = (hdf_fsys_rename_fn)(uintptr_t)(HDF_BSS->fsys_base + HDF_FSYS_OFF_RENAME);
    return f(from, to);
}
static int hdf_fsys_path(const struct hdf_state *s, char *out, int cap, const char *tail) {
    int n = 0;
    if (!s->sd_letter || cap < 4) return 0;
    out[n++] = s->sd_letter;
    out[n++] = ':';
    while (*tail && n < cap - 1) out[n++] = *tail++;
    out[n] = 0;
    return n;
}
static int hdf_fsys_write_all(uint32_t h, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    while (len > 0u) {
        uint32_t take = (len > 65536u) ? 65536u : (uint32_t)len;
        int r = hdf_fsys_write(h, p, (int32_t)take);
        if (r <= 0) return -1;
        if ((uint32_t)r > take) return -1;
        p += (uint32_t)r;
        len -= (uint32_t)r;
    }
    return 0;
}
static int hdf_fsys_stat_path(const char *path, uint64_t *size_out, uint32_t *stamp_out, uint8_t *attr_out) {
    uint8_t st[64] __attribute__((aligned(8)));
    hdf_zero_bytes(st, sizeof(st));
    if (hdf_fsys_stat(path, st) != 0) return -1;
    uint64_t sz = (uint64_t)hdf_rd32(st) | ((uint64_t)hdf_rd32(st + 4) << 32);
    uint32_t stamp = hdf_rd32(st + 12);
    if (stamp == 0u) stamp = hdf_rd32(st + 8);
    if (size_out) *size_out = sz;
    if (stamp_out) *stamp_out = stamp;
    if (attr_out) *attr_out = st[30];
    return 0;
}
static void hdf_fsys_log_line(const char *buf, int n) {
    struct hdf_state *s = HDF_BSS;
    if (!s->fsys_ready || !s->sd_letter || n <= 0) return;
    char path[32];
    if (hdf_fsys_path(s, path, (int)sizeof(path), "/mods/HDF.log") <= 0) return;
    uint32_t h = 0u;
    int rc = hdf_fsys_open(path, &h, 3); /* existing: read+write, no create/truncate */
    if (rc == 0) {
        uint64_t pos = 0u;
        if (hdf_fsys_seek(h, 0, 2 /* SEEK_END */, &pos) != 0 || pos >= 65536u) {
            (void)hdf_fsys_close(h);
            h = 0u;
            if (hdf_fsys_remove(path) != 0) return;
            if (hdf_fsys_create(path, &h) != 0) return;
        }
    } else {
        if (hdf_fsys_create(path, &h) != 0) return;
    }
    if (hdf_fsys_write_all(h, buf, (size_t)n) == 0) (void)hdf_fsys_flush(h);
    (void)hdf_fsys_close(h);
}
static int hdf_fsys_init(struct hdf_state *s) {
    s->fsys_base = 0u;
    s->fsys_ready = 0u;
    s->sd_letter = 0;
    s->sd_root[0] = 0;
    uintptr_t base = hdf_find_lib_base("/libInfraFsys.so");
    if (!base || (base & 4095u) != 0u) return -1;
    if (!hdf_range_mapped(base, 0x30000u)) return -20;
    if (hdf_fnv32_mem((const uint8_t *)base, 204) != HDF_FSYS_FNV204) return -21;
    unsigned nsig = (unsigned)(sizeof(HDF_FSYS_SIGS) / sizeof(HDF_FSYS_SIGS[0]));
    for (unsigned i = 0; i < nsig; ++i) {
        const uint8_t *q = (const uint8_t *)(base + (uintptr_t)HDF_FSYS_SIGS[i].off);
        if (hdf_rd32(q) != HDF_FSYS_SIGS[i].w0 || hdf_rd32(q + 4) != HDF_FSYS_SIGS[i].w1) return -22;
    }
    s->fsys_base = (uint32_t)base;
    hdf_fsys_drive_fn drvfn = (hdf_fsys_drive_fn)(base + HDF_FSYS_OFF_DRIVE);
    uint32_t drv = drvfn("/dev/mmca");
    if (drv < (uint32_t)'A' || drv > (uint32_t)'Z') {
        s->fsys_base = 0u;
        return -23;
    }
    s->sd_letter = (char)drv;
    s->sd_root[0] = (char)drv;
    s->sd_root[1] = ':';
    s->sd_root[2] = 0;
    s->fsys_ready = 1u;
    return 0;
}

static uint32_t hdf_now_ms(void) {
    uint32_t ts[2] = { 0u, 0u };
    if (sc3(263 /* SYS_clock_gettime */, 1 /* CLOCK_MONOTONIC */, (long)(uintptr_t)ts, 0) < 0) {
        return 0u;
    }
    return ts[0] * 1000u + fp_udiv(ts[1], 1000000u);
}

static uint32_t hdf_now_us(void) {
    uint32_t ts[2] = { 0u, 0u };
    if (sc3(263 /* SYS_clock_gettime */, 1 /* CLOCK_MONOTONIC */, (long)(uintptr_t)ts, 0) < 0) {
        return 0u;
    }
    return ts[0] * 1000000u + fp_udiv(ts[1], 1000u);
}

static void hdf_futex_wait(volatile int32_t *addr, int32_t val) {
    sc6(240 /* SYS_futex */, (long)(uintptr_t)addr, 128 /* FUTEX_WAIT_PRIVATE */, val, 0, 0, 0);
}

static void hdf_futex_wake(volatile int32_t *addr, int n) {
    sc6(240 /* SYS_futex */, (long)(uintptr_t)addr, 129 /* FUTEX_WAKE_PRIVATE */, n, 0, 0, 0);
}

static void hdf_nanosleep_ms(uint32_t ms) {
    uint32_t ts[2];
    ts[0] = ms / 1000u;
    ts[1] = (ms % 1000u) * 1000000u;
    sc3(162 /* nanosleep */, (long)(uintptr_t)ts, 0, 0);
}

static void hdf_log_raw(struct hdf_state *st, const char *buf, int n) {
    if (st->fsys_ready) {
        hdf_fsys_log_line(buf, n);
        return;
    }
    char path[96];
    int pos = 0;
    if (st->sd_root[0]) {
        const char *p = st->sd_root;
        while (*p && pos < (int)sizeof(path) - 20) path[pos++] = *p++;
        const char *suf = "/mods/HDF.log";
        while (*suf) path[pos++] = *suf++;
    } else {
        const char *p = "/tmp_bt/mods/HDF.log";
        while (*p) path[pos++] = *p++;
    }
    path[pos] = 0;
    long fd = sc3(5 /* open */, (long)path, 01 | 0100 | 02000, 0644);
    if (fd < 0) {
        const char *fb = "/tmp/hdf.log";
        pos = 0;
        while (*fb) path[pos++] = *fb++;
        path[pos] = 0;
        fd = sc3(5 /* open */, (long)path, 01 | 0100 | 02000, 0644);
    }
    if (fd < 0) return;
    if (sc3(19 /* lseek */, fd, 0, 2 /* SEEK_END */) >= 65536) {
        static const char note[] = "[hdf] log truncated at 64 KiB\n";
        sc3(6 /* close */, fd, 0, 0);
        fd = sc3(5 /* open */, (long)path, 01 | 0100 | 01000 /* O_TRUNC */, 0644);
        if (fd >= 0) sc3(4 /* write */, fd, (long)note, (long)sizeof(note) - 1);
    }
    if (fd >= 0) {
        sc3(4 /* write */, fd, (long)buf, (long)n);
        sc3(118 /* fsync */, fd, 0, 0);
        sc3(6 /* close */, fd, 0, 0);
    }
}

static void hdf_log(const char *buf, int n) {
    struct hdf_state *st = HDF_BSS;
    int got = 0;
    for (int i = 0; i < 200; ++i) {
        if (__atomic_exchange_n(&st->log_lock, 1u, __ATOMIC_ACQ_REL) == 0u) { got = 1; break; }
        uint32_t ts[2] = { 0u, 1000000u };
        sc3(162 /* nanosleep */, (long)(uintptr_t)ts, 0, 0);
    }
    if (!got) return;
    hdf_log_raw(st, buf, n);
    __atomic_store_n(&st->log_lock, 0u, __ATOMIC_RELEASE);
}

static int hdf_read_file(const char *path, char *dst, int cap) {
    long fd = sc3(5 /* open */, (long)path, 0 /* O_RDONLY */, 0);
    if (fd < 0) return -1;
    long n = sc3(3 /* SYS_read */, fd, (long)dst, (long)cap);
    sc3(6 /* close */, fd, 0, 0);
    return (n < 0) ? -1 : (int)n;
}

/* ---------------- asynchronous worker helpers (raw syscalls, zero libc) ---------------- */
static int hdf_fd_write_all(int fd, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    while (len > 0u) {
        long r = sc3(4 /* write */, fd, (long)p, (long)len);
        if (r == -4) continue;             /* EINTR */
        if (r <= 0) return -1;
        p += (size_t)r;
        len -= (size_t)r;
    }
    return 0;
}

#endif /* HDF_HOST_TEST */

#if !defined(HDF_HOST_TEST) || defined(HDF_HOST_MOCK)
static int hdf_cstr_len(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}

static int hdf_cstr_eq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static int hdf_path_make(char *out, int cap, const char *a, const char *b) {
    int n = 0;
    while (*a && n < cap - 1) out[n++] = *a++;
    while (*b && n < cap - 1) out[n++] = *b++;
    out[n] = 0;
    return n;
}

static int hdf_is_jpg_name(const char *name) {
    int n = hdf_cstr_len(name);
    if (n < 5) return 0;
    char c0 = name[n - 4], c1 = name[n - 3], c2 = name[n - 2], c3 = name[n - 1];
    if (c1 != 'J' && c1 != 'j') return 0;
    if (c2 != 'P' && c2 != 'p') return 0;
    if (c3 != 'G' && c3 != 'g') return 0;
    if (c0 != '.') return 0;
    return 1;
}

static uint16_t hdf_rd16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

#define HDF_FIND_BYTES 2112u

/* DOS date/time packed as date in low halfword, time in high halfword (FW 2.00 Fsys). */
static int hdf_dos_newer(uint32_t a, uint32_t b) {
    uint32_t da = a & 0xffffu, db = b & 0xffffu;
    if (da != db) return da > db;
    return (a >> 16) > (b >> 16);
}

static const char *hdf_fb_name(const uint8_t *fb) {
    uintptr_t p = (uintptr_t)hdf_rd32(fb);
    if (p >= (uintptr_t)fb && p + 1u < (uintptr_t)fb + HDF_FIND_BYTES)
        return (const char *)(uintptr_t)p;
    const char *s83 = (const char *)(fb + 0x4a2u);
    if (s83[0]) return s83;
    return "";
}

/* Scans SD DCIM subfolders via Sony Fsys_FindFirst/Next and returns the newest
 * JPEG (by DOS write timestamp, then name). rel_out is "folder/name". */
static int hdf_scan_newest(struct hdf_state *s, char *rel_out, int rel_cap,
                           uint64_t *stamp_out, uint64_t *size_out) {
    if (!s->fsys_ready || !s->sd_letter) return -1;
    uint8_t *bufs = (uint8_t *)hdf_mmap_anon(2u * HDF_FIND_BYTES);
    if (!bufs) return -1;
    uint8_t *fb_dir = bufs;
    uint8_t *fb_file = bufs + HDF_FIND_BYTES;
    char base[32];
    if (hdf_fsys_path(s, base, (int)sizeof(base), "/DCIM/") <= 0) {
        hdf_munmap_anon(bufs, 2u * HDF_FIND_BYTES);
        return -1;
    }
    char pat[48];
    hdf_path_make(pat, sizeof(pat), base, "*");
    int found = 0;
    uint64_t best_sz = 0u;
    uint32_t best_stamp = 0u;
    char best_rel[64];
    best_rel[0] = 0;
    int rc = hdf_fsys_find_first(pat, 0x80u, fb_dir);
    int guard = 0;
    while (rc == 0 && guard++ < 128) {
        const char *nm = hdf_fb_name(fb_dir);
        uint8_t attr = fb_dir[0x26];
        char folder[16];
        int fn = 0;
        while (nm[fn] && fn < (int)sizeof(folder) - 1) { folder[fn] = nm[fn]; fn++; }
        folder[fn] = 0;
        if ((attr & 0x10u) && fn > 0 && nm[0] != '.' && fn <= 12) {
            char fpat[80];
            int fl = hdf_path_make(fpat, sizeof(fpat), base, folder);
            if (fl < (int)sizeof(fpat) - 3) {
                fpat[fl++] = '/'; fpat[fl++] = '*'; fpat[fl] = 0;
                int rc2 = hdf_fsys_find_first(fpat, 0x80u, fb_file);
                int guard2 = 0;
                while (rc2 == 0 && guard2++ < 256) {
                    const char *nm2 = hdf_fb_name(fb_file);
                    uint8_t attr2 = fb_file[0x26];
                    if (!(attr2 & 0x10u) && nm2[0] && nm2[0] != '.' && hdf_is_jpg_name(nm2)) {
                        uint64_t sz = (uint64_t)hdf_rd32(fb_file + 8) |
                                      ((uint64_t)hdf_rd32(fb_file + 12) << 32);
                        uint32_t stamp = hdf_rd32(fb_file + 0x14);
                        if (stamp == 0u) stamp = hdf_rd32(fb_file + 0x10);
                        if (sz >= 1024u && sz <= HDF_MAX_BYTES) {
                            char rel[64];
                            int rl = 0;
                            for (int k = 0; folder[k] && rl < (int)sizeof(rel) - 1; ++k) rel[rl++] = folder[k];
                            if (rl < (int)sizeof(rel) - 1) rel[rl++] = '/';
                            for (int k = 0; nm2[k] && rl < (int)sizeof(rel) - 1; ++k) rel[rl++] = nm2[k];
                            rel[rl] = 0;
                            int better = 0;
                            if (!found) better = 1;
                            else if (stamp == best_stamp) {
                                int i = 0;
                                while (rel[i] && best_rel[i] && rel[i] == best_rel[i]) i++;
                                if ((unsigned char)rel[i] > (unsigned char)best_rel[i]) better = 1;
                            } else if (hdf_dos_newer(stamp, best_stamp)) {
                                better = 1;
                            }
                            if (better) {
                                found = 1;
                                best_stamp = stamp;
                                best_sz = sz;
                                int k = 0;
                                while (rel[k] && k < (int)sizeof(best_rel) - 1) { best_rel[k] = rel[k]; k++; }
                                best_rel[k] = 0;
                            }
                        }
                    }
                    rc2 = hdf_fsys_find_next(fb_file);
                }
            }
        }
        rc = hdf_fsys_find_next(fb_dir);
    }
    hdf_munmap_anon(bufs, 2u * HDF_FIND_BYTES);
    if (!found) return -1;
    int k = 0;
    while (best_rel[k] && k < rel_cap - 1) { rel_out[k] = best_rel[k]; k++; }
    rel_out[k] = 0;
    if (stamp_out) *stamp_out = (uint64_t)best_stamp;
    if (size_out) *size_out = best_sz;
    return 0;
}

static int hdf_find_sd_root(char *out, int cap) {
    struct hdf_state *s = HDF_BSS;
    if (hdf_fsys_init(s) != 0) return -1;
    int k = 0;
    while (s->sd_root[k] && k < cap - 1) { out[k] = s->sd_root[k]; k++; }
    out[k] = 0;
    return 0;
}

#endif /* shared scan helpers */

static int hdf_sink_write(struct hdf_sink *sk, const void *buf, size_t len) {
    if (!sk) return -1;
#if defined(HDF_HOST_TEST) && !defined(HDF_HOST_MOCK)
    return hdf_fd_write_all(sk->fd, buf, len);
#else
    if (sk->kind == 1) return hdf_fsys_write_all(sk->fh, buf, len);
    return hdf_fd_write_all(sk->fd, buf, len);
#endif
}

/* ------------------------------------------------------------------ look (Nikon PhotoFX HDF port) */
/* Ported from BCLWC/z502-plugins plugins/photofx v0.2.0:
 *   - highlight mask: Y > 112, squared excess over 112, averaged per 32x32 cell
 *   - dual-scale 2D symmetric IIR diffusion (core grid + half-resolution wide grid)
 *   - rational fuse raw*65280/(raw+36000)
 *   - per-row bilinear upsample + screen blend, with slight local chroma desaturation
 * Our JPEG decoder already provides an 8x8-block DC luma plane, so the 32x32
 * cell averages are built from 4x4 block averages (no second full decode). */
typedef struct {
    uint8_t mist_alpha;    /* portrait-tuned 96 / 128 / 168 (PhotoFX original 200 / 228 / 246) */
    uint8_t pole_c_hi;     /* gw >= 140 */
    uint8_t pole_w_hi;
    uint8_t pole_c_lo;     /* narrow images */
    uint8_t pole_w_lo;
    uint16_t k_core;
    uint16_t k_wide;
} hdf_preset_t;

static const hdf_preset_t HDF_PRESETS[4] = {
    {   0,   0,   0,   0,   0,   0,    0 }, /* 0: unused (off handled by loader) */
    {  96, 122, 168,  96, 136, 260,  420 }, /* 1: HDF light   */
    { 128, 132, 178, 108, 148, 440,  820 }, /* 2: HDF medium  */
    { 168, 142, 188, 120, 160, 680, 1440 }  /* 3: HDF strong  */
};

#define HDF_GRID_MAX_W 256
#define HDF_GRID_MAX_H 256
#define HDF_WIDE_MAX_W 128
#define HDF_WIDE_MAX_H 128
#define HDF_GRID_BYTES ((size_t)HDF_GRID_MAX_W * HDF_GRID_MAX_H * sizeof(uint16_t))
#define HDF_WIDE_BYTES ((size_t)HDF_WIDE_MAX_W * HDF_WIDE_MAX_H * sizeof(uint16_t))
#define HDF_DIFF_MAX (HDF_GRID_MAX_W + 4)

typedef struct {
    uint16_t *core;
    uint16_t *wide;
    int gw, gh, wgw, wgh;
    int shift;
    uint32_t wx_step;
    uint32_t mist_alpha;
} hdf_field_t;

/* Highlight energy LUT: e = clamp(((max(v,112)-112)^2 * 255) / 143^2, 0, 255) */
static const uint8_t HDF_HLUT[256] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3,
    3, 4, 4, 5, 5, 5, 6, 7, 7, 8, 8, 9, 10, 10, 11, 12,
    13, 14, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 28,
    29, 30, 31, 32, 34, 35, 36, 38, 39, 41, 42, 43, 45, 46, 48, 49,
    51, 53, 54, 56, 58, 59, 61, 63, 65, 66, 68, 70, 72, 74, 76, 78,
    80, 82, 84, 86, 88, 90, 92, 94, 97, 99, 101, 103, 106, 108, 110, 113,
    115, 117, 120, 122, 125, 127, 130, 132, 135, 137, 140, 143, 145, 148, 151, 154,
    156, 159, 162, 165, 168, 171, 174, 177, 180, 183, 186, 189, 192, 195, 198, 201,
    204, 208, 211, 214, 217, 221, 224, 227, 231, 234, 237, 241, 244, 248, 251, 255,
};

/* Fuse LUT: raw*65280/(raw+36000), sampled every 2048, linearly interpolated. */
static const uint16_t HDF_FUSE_LUT[513] = {
    0, 3513, 6668, 9516, 12101, 14456, 16612, 18592, 20417, 22105, 23670, 25126,
    26484, 27753, 28941, 30056, 31105, 32094, 33027, 33908, 34743, 35535, 36286, 37001,
    37681, 38329, 38947, 39538, 40103, 40643, 41161, 41658, 42134, 42592, 43032, 43455,
    43862, 44255, 44633, 44998, 45350, 45690, 46019, 46337, 46645, 46942, 47231, 47510,
    47781, 48044, 48299, 48547, 48787, 49021, 49248, 49469, 49684, 49893, 50097, 50295,
    50488, 50676, 50860, 51039, 51213, 51384, 51550, 51712, 51871, 52026, 52177, 52325,
    52469, 52611, 52749, 52885, 53017, 53147, 53274, 53398, 53520, 53639, 53756, 53870,
    53983, 54093, 54201, 54307, 54411, 54513, 54613, 54711, 54808, 54902, 54995, 55087,
    55176, 55264, 55351, 55436, 55520, 55602, 55683, 55763, 55841, 55918, 55994, 56068,
    56142, 56214, 56285, 56355, 56424, 56492, 56558, 56624, 56689, 56753, 56816, 56878,
    56939, 56999, 57058, 57117, 57174, 57231, 57287, 57343, 57397, 57451, 57504, 57556,
    57608, 57659, 57709, 57759, 57808, 57856, 57904, 57951, 57997, 58043, 58089, 58133,
    58178, 58221, 58265, 58307, 58349, 58391, 58432, 58473, 58513, 58552, 58592, 58630,
    58669, 58707, 58744, 58781, 58818, 58854, 58890, 58925, 58960, 58995, 59029, 59063,
    59096, 59129, 59162, 59194, 59227, 59258, 59290, 59321, 59352, 59382, 59412, 59442,
    59472, 59501, 59530, 59559, 59587, 59615, 59643, 59670, 59698, 59725, 59751, 59778,
    59804, 59830, 59856, 59881, 59907, 59932, 59957, 59981, 60006, 60030, 60054, 60077,
    60101, 60124, 60147, 60170, 60193, 60215, 60237, 60259, 60281, 60303, 60324, 60346,
    60367, 60388, 60409, 60429, 60450, 60470, 60490, 60510, 60529, 60549, 60568, 60588,
    60607, 60626, 60645, 60663, 60682, 60700, 60718, 60736, 60754, 60772, 60790, 60807,
    60825, 60842, 60859, 60876, 60893, 60909, 60926, 60942, 60959, 60975, 60991, 61007,
    61023, 61039, 61054, 61070, 61085, 61100, 61116, 61131, 61146, 61160, 61175, 61190,
    61204, 61219, 61233, 61247, 61261, 61275, 61289, 61303, 61317, 61330, 61344, 61357,
    61371, 61384, 61397, 61410, 61423, 61436, 61449, 61462, 61475, 61487, 61500, 61512,
    61524, 61537, 61549, 61561, 61573, 61585, 61597, 61608, 61620, 61632, 61643, 61655,
    61666, 61678, 61689, 61700, 61711, 61722, 61733, 61744, 61755, 61766, 61777, 61787,
    61798, 61808, 61819, 61829, 61840, 61850, 61860, 61870, 61880, 61890, 61900, 61910,
    61920, 61930, 61940, 61949, 61959, 61969, 61978, 61988, 61997, 62006, 62016, 62025,
    62034, 62043, 62052, 62061, 62070, 62079, 62088, 62097, 62106, 62115, 62123, 62132,
    62141, 62149, 62158, 62166, 62175, 62183, 62191, 62200, 62208, 62216, 62224, 62232,
    62240, 62248, 62256, 62264, 62272, 62280, 62288, 62296, 62303, 62311, 62319, 62326,
    62334, 62342, 62349, 62357, 62364, 62371, 62379, 62386, 62393, 62401, 62408, 62415,
    62422, 62429, 62436, 62443, 62450, 62457, 62464, 62471, 62478, 62485, 62491, 62498,
    62505, 62512, 62518, 62525, 62532, 62538, 62545, 62551, 62558, 62564, 62570, 62577,
    62583, 62589, 62596, 62602, 62608, 62614, 62621, 62627, 62633, 62639, 62645, 62651,
    62657, 62663, 62669, 62675, 62681, 62687, 62693, 62698, 62704, 62710, 62716, 62721,
    62727, 62733, 62738, 62744, 62750, 62755, 62761, 62766, 62772, 62777, 62783, 62788,
    62793, 62799, 62804, 62810, 62815, 62820, 62825, 62831, 62836, 62841, 62846, 62851,
    62856, 62862, 62867, 62872, 62877, 62882, 62887, 62892, 62897, 62902, 62907, 62911,
    62916, 62921, 62926, 62931, 62936, 62940, 62945, 62950, 62955, 62959, 62964, 62969,
    62973, 62978, 62983, 62987, 62992, 62996, 63001, 63005, 63010, 63014, 63019, 63023,
    63028, 63032, 63036, 63041, 63045, 63050, 63054, 63058, 63062, 63067, 63071, 63075,
    63079, 63084, 63088, 63092, 63096, 63100, 63104, 63109, 63113,
};

static inline int32_t hdf_clamp(int32_t v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

static inline uint32_t hdf_fuse_q8(uint32_t raw) {
    uint32_t x = raw >> 11;
    if (x >= 512u) return HDF_FUSE_LUT[512];
    uint32_t frac = raw & 2047u;
    uint32_t a = HDF_FUSE_LUT[x];
    uint32_t b = HDF_FUSE_LUT[x + 1u];
    return a + (((b - a) * frac + 1024u) >> 11);
}

/* Symmetric 2D causal+anti-causal 1st-order IIR blur on a Q8 energy grid. */
static void hdf_iir2d_pass(uint16_t *grid, int gw, int gh, uint32_t pole256) {
    uint32_t inv = 256u - pole256;
    for (int y = 0; y < gh; ++y) {
        uint16_t *row = grid + (size_t)y * (size_t)gw;
        uint32_t acc = (uint32_t)row[0] << 8;
        for (int x = 1; x < gw; ++x) {
            acc = (acc * pole256 + ((uint32_t)row[x] << 8) * inv + 128u) >> 8;
            row[x] = (uint16_t)((acc + 128u) >> 8);
        }
        acc = (uint32_t)row[gw - 1] << 8;
        for (int x = gw - 1; x > 0; --x) {
            acc = (acc * pole256 + ((uint32_t)row[x - 1] << 8) * inv + 128u) >> 8;
            row[x - 1] = (uint16_t)((acc + 128u) >> 8);
        }
    }
    for (int x = 0; x < gw; ++x) {
        uint32_t acc = (uint32_t)grid[x] << 8;
        for (int y = 1; y < gh; ++y) {
            uint16_t *cell = &grid[(size_t)y * (size_t)gw + (size_t)x];
            acc = (acc * pole256 + ((uint32_t)*cell << 8) * inv + 128u) >> 8;
            *cell = (uint16_t)((acc + 128u) >> 8);
        }
        acc = (uint32_t)grid[(size_t)(gh - 1) * (size_t)gw + (size_t)x] << 8;
        for (int y = gh - 1; y > 0; --y) {
            uint16_t *cell = &grid[(size_t)(y - 1) * (size_t)gw + (size_t)x];
            acc = (acc * pole256 + ((uint32_t)*cell << 8) * inv + 128u) >> 8;
            *cell = (uint16_t)((acc + 128u) >> 8);
        }
    }
}

/* Second half of field construction: core_mem already holds the Q8 cell energy
 * grid (gw x gh), run dual-scale IIR and fuse into the final tile grid. */
static void hdf_field_finish(uint16_t *core_mem, int gw, int gh, int shift,
                             const hdf_preset_t *p, hdf_field_t *f, uint16_t *wide_mem) {
    int wgw = (gw + 1) >> 1;
    int wgh = (gh + 1) >> 1;
    f->core = core_mem; f->wide = wide_mem;
    f->gw = gw; f->gh = gh; f->wgw = wgw; f->wgh = wgh;
    f->shift = shift; f->wx_step = (uint32_t)(512 >> shift);
    f->mist_alpha = p->mist_alpha;

    uint32_t pole_c = (gw >= 140) ? p->pole_c_hi : p->pole_c_lo;
    uint32_t pole_w = (gw >= 140) ? p->pole_w_hi : p->pole_w_lo;
    hdf_iir2d_pass(core_mem, gw, gh, pole_c);
    for (int ky = 0; ky < wgh; ++ky) {
        int by0 = ky << 1;
        int by1 = by0 + 1 < gh ? by0 + 1 : gh - 1;
        for (int kx = 0; kx < wgw; ++kx) {
            int bx0 = kx << 1;
            int bx1 = bx0 + 1 < gw ? bx0 + 1 : gw - 1;
            uint32_t v = (uint32_t)core_mem[(size_t)by0 * (size_t)gw + (size_t)bx0] +
                         core_mem[(size_t)by0 * (size_t)gw + (size_t)bx1] +
                         core_mem[(size_t)by1 * (size_t)gw + (size_t)bx0] +
                         core_mem[(size_t)by1 * (size_t)gw + (size_t)bx1];
            wide_mem[(size_t)ky * (size_t)wgw + (size_t)kx] = (uint16_t)((v + 2u) >> 2);
        }
    }
    hdf_iir2d_pass(core_mem, gw, gh, pole_c);
    hdf_iir2d_pass(wide_mem, wgw, wgh, pole_w);
    hdf_iir2d_pass(wide_mem, wgw, wgh, pole_w);

    for (int by = 0; by < gh; ++by) {
        int ky = by >> 1;
        int kyo = ((by & 1) == 0) ? (ky > 0 ? ky - 1 : 0) : (ky + 1 < wgh ? ky + 1 : wgh - 1);
        uint16_t *crow = core_mem + (size_t)by * (size_t)gw;
        const uint16_t *wr0 = wide_mem + (size_t)ky * (size_t)wgw;
        const uint16_t *wr1 = wide_mem + (size_t)kyo * (size_t)wgw;
        for (int bx = 0; bx < gw; ++bx) {
            int kx = bx >> 1;
            int kxo = ((bx & 1) == 0) ? (kx > 0 ? kx - 1 : 0) : (kx + 1 < wgw ? kx + 1 : wgw - 1);
            uint32_t wv = ((uint32_t)wr0[kx] * 9u + wr0[kxo] * 3u + wr1[kx] * 3u + wr1[kxo] + 8u) >> 4;
            uint32_t raw = ((uint32_t)crow[bx] * (uint32_t)p->k_core + wv * (uint32_t)p->k_wide + 128u) >> 8;
            crow[bx] = (uint16_t)hdf_fuse_q8(raw);
        }
    }
}

static int hdf_build_field(const uint8_t *yl, int bw, int bh, int pw, int ph,
                           const hdf_preset_t *p, hdf_field_t *f,
                           uint16_t *core_mem, uint16_t *wide_mem) {
    int shift = (pw >= 1024) ? 5 : ((pw >= 320) ? 4 : 3);
    int cell = 1 << shift;
    int gw = (pw + cell - 1) >> shift;
    int gh = (ph + cell - 1) >> shift;
    if (gw <= 0 || gh <= 0 || gw > HDF_GRID_MAX_W || gh > HDF_GRID_MAX_H) return -1;
    int wgw = (gw + 1) >> 1;
    int wgh = (gh + 1) >> 1;
    if (wgw > HDF_WIDE_MAX_W || wgh > HDF_WIDE_MAX_H) return -1;

    /* 8x8 block grid -> 32x32 (or 16x16) cell grid; keep energy per 8x8 block. */
    int bshift = shift - 3; /* 2 for 32px cells, 1 for 16px, 0 for 8px */
    int bcell = 1 << bshift;
    int n_cells = gw * gh;
    for (int i = 0; i < n_cells; ++i) core_mem[i] = 0u;
    for (int by = 0; by < bh; ++by) {
        int gy = by >> bshift;
        if (gy >= gh) gy = gh - 1;
        uint16_t *crow = core_mem + (size_t)gy * (size_t)gw;
        for (int bx = 0; bx < bw; ++bx) {
            int gx = bx >> bshift;
            if (gx >= gw) gx = gw - 1;
            crow[gx] = (uint16_t)(crow[gx] + HDF_HLUT[yl[(size_t)by * (size_t)bw + (size_t)bx]]);
        }
    }
    for (int gy = 0; gy < gh; ++gy) {
        int by0 = gy << bshift;
        int by1 = by0 + bcell;
        if (by1 > bh) by1 = bh;
        uint32_t nya = (uint32_t)(by1 - by0);
        if (!nya) nya = 1u;
        uint16_t *crow = core_mem + (size_t)gy * (size_t)gw;
        for (int gx = 0; gx < gw; ++gx) {
            int bx0 = gx << bshift;
            int bx1 = bx0 + bcell;
            if (bx1 > bw) bx1 = bw;
            uint32_t nxb = (uint32_t)(bx1 - bx0);
            if (!nxb) nxb = 1u;
            uint32_t cnt = nya * nxb;
            uint32_t sum = crow[gx];
            /* Each block energy was already summed; divide by actual block count. */
            uint32_t avg_q8 = fp_udiv(sum << 8, cnt);
            if (avg_q8 > 65280u) avg_q8 = 65280u;
            crow[gx] = (uint16_t)avg_q8;
        }
    }

    hdf_field_finish(core_mem, gw, gh, shift, p, f, wide_mem);
    return 0;
}

/* ---------------- v4.3: APP2 MPF / embedded preview fast path ---------------- */
/* A camera JPEG embeds a small baseline preview (MPF second image or an APPn
 * thumbnail).  If its dimensions/aspect/baseline mode pass strict checks we
 * decode only that preview's DC plane and resample it into core_mem for the
 * main grid, skipping the full 24 MP DC-only Pass 1.  Any doubt falls back to
 * the complete Pass 1, keeping output byte-identical to v4.2. */
#define HDF_PREVIEW_SCAN_LIMIT 262144u
#define HDF_PREV_MAX 8

struct hdf_prev_cand { uint32_t off, len; };

static uint16_t hdf_mpf_u16(const uint8_t *p, int be) {
    return be ? (uint16_t)(((uint16_t)p[0] << 8) | p[1]) : (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t hdf_mpf_u32(const uint8_t *p, int be) {
    if (be) return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int hdf_mpf_candidates(const uint8_t *buf, uint32_t file_size, uint32_t seg_off,
                              uint32_t slen, struct hdf_prev_cand *out, int maxout) {
    if (slen < 20u) return 0;
    const uint8_t *seg = buf + seg_off;
    if (!(seg[0] == 'M' && seg[1] == 'P' && seg[2] == 'F' && seg[3] == 0)) return 0;
    const uint8_t *ti = seg + 4u;
    uint32_t ti_len = slen - 4u;
    int be;
    if (ti[0] == 'M' && ti[1] == 'M' && ti[2] == 0 && ti[3] == 42) be = 1;
    else if (ti[0] == 'I' && ti[1] == 'I' && ti[2] == 42 && ti[3] == 0) be = 0;
    else return 0;
    uint32_t ifd = hdf_mpf_u32(ti + 4u, be);
    if (ifd < 8u || (uint64_t)ifd + 2u > (uint64_t)ti_len) return 0;
    uint32_t n = hdf_mpf_u16(ti + ifd, be);
    uint64_t ent_base = (uint64_t)ifd + 2u;
    if (ent_base + (uint64_t)n * 12u + 4u > (uint64_t)ti_len) return 0;
    uint32_t mdata_off = 0u, mdata_bytes = 0u;
    for (uint32_t e = 0; e < n; ++e) {
        const uint8_t *ent = ti + (size_t)(ent_base + (uint64_t)e * 12u);
        uint16_t tag = hdf_mpf_u16(ent, be);
        uint16_t type = hdf_mpf_u16(ent + 2u, be);
        uint32_t cnt = hdf_mpf_u32(ent + 4u, be);
        if (tag == 0xB002u && type == 7u && cnt >= 32u) {
            uint32_t valoff = hdf_mpf_u32(ent + 8u, be);
            if ((uint64_t)valoff + (uint64_t)cnt <= (uint64_t)ti_len) {
                mdata_off = valoff;
                mdata_bytes = cnt;
                break;
            }
        }
    }
    if (!mdata_bytes || mdata_bytes < 32u) return 0;
    int nimg = (int)(mdata_bytes / 16u);
    int got = 0;
    for (int i = 1; i < nimg && got < maxout; ++i) {
        const uint8_t *me = ti + (size_t)((uint64_t)mdata_off + (uint64_t)i * 16u);
        uint32_t sz = hdf_mpf_u32(me + 4u, be);
        uint32_t off = hdf_mpf_u32(me + 8u, be);
        /* CIPA DC-007 MPF: DataOffset is relative to the TIFF header start (seg_off + 4),
         * and the preview JPEG usually resides after the primary image EOI. */
        if (sz < 128u || off < 4u) continue;
        uint64_t foff = (uint64_t)seg_off + 4u + (uint64_t)off;
        uint64_t fend = foff + (uint64_t)sz;
        if (fend <= foff || fend > (uint64_t)file_size) continue;
        out[got].off = (uint32_t)foff;
        out[got].len = sz;
        got++;
    }
    return got;
}

/* Finds the end (just past EOI) of an embedded baseline JPEG starting at `start`. */
static uint32_t hdf_embedded_jpeg_end(const uint8_t *buf, uint32_t start, uint32_t limit) {
    if (start + 4u > limit) return 0u;
    if (buf[start] != 0xFFu || buf[start + 1u] != 0xD8u) return 0u;
    uint32_t p = start + 2u;
    while (p + 2u <= limit) {
        if (buf[p] != 0xFFu) return 0u;
        while (p < limit && buf[p] == 0xFFu) p++;
        if (p >= limit) return 0u;
        uint8_t m = buf[p++];
        if (m == 0xD9u) return p - start;
        if (m == 0x00u || m == 0x01u || (m >= 0xD0u && m <= 0xD8u)) continue;
        if (p + 2u > limit) return 0u;
        uint16_t seglen = fp_be16(buf + p);
        if (seglen < 2u || (uint64_t)p + (uint64_t)seglen > (uint64_t)limit) return 0u;
        if (m == 0xDAu) {
            p += seglen;
            while (p < limit) {
                uint8_t b = buf[p++];
                if (b != 0xFFu) continue;
                if (p >= limit) return 0u;
                uint8_t m2 = buf[p];
                if (m2 == 0x00u) { p++; continue; }
                if (m2 >= 0xD0u && m2 <= 0xD7u) { p++; continue; }
                if (m2 == 0xFFu) continue;
                if (m2 == 0xD9u) { p++; return p - start; }
                return 0u;
            }
            return 0u;
        }
        p += seglen;
    }
    return 0u;
}

static int hdf_cand_add(struct hdf_prev_cand *cands, int *nc, int maxc,
                        uint32_t off, uint32_t len) {
    for (int i = 0; i < *nc; ++i) {
        if (cands[i].off == off && cands[i].len == len) return 0;
    }
    if (*nc >= maxc) return -1;
    cands[*nc].off = off;
    cands[*nc].len = len;
    (*nc)++;
    return 0;
}

static int hdf_scan_previews(const uint8_t *buf, uint32_t size,
                             struct hdf_prev_cand *cands, int maxc) {
    uint32_t lim = size < HDF_PREVIEW_SCAN_LIMIT ? size : HDF_PREVIEW_SCAN_LIMIT;
    int nc = 0;
    if (size < 64u || buf[0] != 0xFFu) return 0;
    uint32_t p;
    int has_soi = 0;
    if (buf[1] == 0xD8u) { has_soi = 1; p = 2u; }
    else if (buf[1] == 0xDBu || buf[1] == 0xC0u || buf[1] == 0xC4u || buf[1] == 0xDDu ||
             (buf[1] >= 0xE0u && buf[1] <= 0xEFu)) p = 0u;
    else return 0;
    uint32_t header_end = lim;
    while (p + 2u <= lim) {
        while (p < lim && buf[p] != 0xFFu) p++;
        while (p < lim && buf[p] == 0xFFu) p++;
        if (p >= lim) break;
        uint8_t m = buf[p++];
        if (m == 0x00u || (m >= 0xD0u && m <= 0xD8u)) continue;
        if (m == 0xD9u) { header_end = p; break; }
        if (m == 0xDAu) { header_end = (p >= 2u) ? (p - 2u) : lim; break; }
        if (p + 2u > lim) break;
        uint16_t seglen = fp_be16(buf + p);
        if (seglen < 2u || (uint64_t)p + (uint64_t)seglen > (uint64_t)size) break;
        if (m == 0xE2u && seglen >= 24u) {
            uint32_t seg_off = p + 2u;
            uint32_t slen = (uint32_t)seglen - 2u;
            if (buf[seg_off] == 'M' && buf[seg_off+1] == 'P' &&
                buf[seg_off+2] == 'F' && buf[seg_off+3] == 0) {
                struct hdf_prev_cand tmp[HDF_PREV_MAX];
                int n = hdf_mpf_candidates(buf, size, seg_off, slen, tmp, HDF_PREV_MAX);
                for (int i = 0; i < n && nc < maxc; ++i)
                    (void)hdf_cand_add(cands, &nc, maxc, tmp[i].off, tmp[i].len);
            }
        }
        p += seglen;
    }
    if (header_end > lim) header_end = lim;
    uint32_t i = has_soi ? 2u : 0u;
    while (i + 3u <= header_end) {
        if (buf[i] == 0xFFu && buf[i+1] == 0xD8u && buf[i+2] == 0xFFu) {
            uint32_t jl = hdf_embedded_jpeg_end(buf, i, header_end);
            if (jl >= 128u) {
                (void)hdf_cand_add(cands, &nc, maxc, i, jl);
                i += jl;
                continue;
            }
        }
        i++;
    }
    return nc;
}

static int hdf_preview_validate(const uint8_t *p, uint32_t plen, int W, int H,
                                fp_jpeg_info_t *info) {
    fp_jpeg_info_t pi;
    if (!p || plen < 128u) return -1;
    if (fp_jpeg_probe(p, plen, &pi) != 0) return -1;
    if (!pi.has_soi) return -1;
    if (pi.width < 160 || pi.height < 120) return -1;
    if (pi.width > W || pi.height > H) return -1;
    if (pi.width > 8192 || pi.height > 8192) return -1;
    if ((uint32_t)pi.width * (uint32_t)pi.height > HDF_MAX_PIXELS) return -1;
    uint64_t lhs = (uint64_t)pi.width * (uint64_t)H;
    uint64_t rhs = (uint64_t)pi.height * (uint64_t)W;
    uint64_t diff = lhs > rhs ? lhs - rhs : rhs - lhs;
    if (diff * 100u > rhs * 3u) return -1;
    if (pi.src_mode < 0 || pi.src_mode > 2) return -1; /* baseline 4:4:4/4:2:2/4:2:0 */
    if (info) *info = pi;
    return 0;
}

/* Tries every candidate preview; on success fills core_mem (Q8 grid) for the main
 * image geometry and returns 0. Does not modify main processing state on failure. */
static int hdf_preview_fill_core(const uint8_t *buf, uint32_t size,
                                 int W, int H, int pw, int ph,
                                 fp_jdec_ctx_t *jdec, uint8_t *yl, size_t plane_bytes,
                                 uint8_t *work, size_t work_bytes,
                                 uint16_t *core_mem, int *gw_out, int *gh_out, int *shift_out) {
    struct hdf_prev_cand cands[HDF_PREV_MAX];
    int nc = hdf_scan_previews(buf, size, cands, HDF_PREV_MAX);
    for (int ci = 0; ci < nc; ++ci) {
        uint32_t off = cands[ci].off, plen = cands[ci].len;
        if ((uint64_t)off + (uint64_t)plen > (uint64_t)size) continue;
        const uint8_t *pp = buf + off;
        fp_jpeg_info_t vi;
        if (hdf_preview_validate(pp, plen, W, H, &vi) != 0) continue;
        fp_jpeg_info_t pi;
        if (fp_jdec_begin(pp, plen, jdec, &pi) != 0) continue;
        if (pi.width != vi.width || pi.height != vi.height || pi.src_mode != vi.src_mode) continue;
        if (jdec->src_mode != 0 && jdec->mcu_w != 16) continue;
        int p_mcu_h = jdec->mcu_h;
        int p_pw = jdec->mcus_x * jdec->mcu_w;
        int p_ph = jdec->mcus_y * p_mcu_h;
        if (p_pw <= 0 || p_ph <= 0 || p_pw > pw || p_ph > ph) continue;
        int p_bw = p_pw >> 3, p_bh = p_ph >> 3;
        if ((size_t)p_bw * (size_t)p_bh > plane_bytes) continue;
        size_t py_bytes = ((size_t)p_pw * (size_t)p_mcu_h + 15u) & ~(size_t)15u;
        size_t pc_bytes = ((size_t)p_pw * 8u + 15u) & ~(size_t)15u;
        if (py_bytes + pc_bytes > work_bytes) continue;
        uint8_t *py_strip = work;
        uint8_t *pc_strip = work + py_bytes;
        int cy = jdec->scan_order[0];
        int hsf = (int)jdec->comp[cy].hsf;
        int vsf = (int)jdec->comp[cy].vsf;
        int ok = 1;
        for (int my = 0; my < jdec->mcus_y; ++my) {
            if (fp_jdec_decode_mcu_row(jdec, my, py_strip, p_pw, pc_strip, p_pw, 1) != 0) {
                ok = 0;
                break;
            }
            if (jdec->src_mode == 0) {
                int by = my; /* 4:4:4: mcu_h == 8, one block row per MCU row */
                for (int mx = 0; mx < jdec->mcus_x; ++mx)
                    yl[(size_t)by * (size_t)p_bw + (size_t)mx] = py_strip[(size_t)mx * 8u];
            } else {
                int by0 = (my * p_mcu_h) >> 3;
                for (int mx = 0; mx < jdec->mcus_x; ++mx) {
                    for (int vy = 0; vy < vsf; ++vy) {
                        const uint8_t *src = py_strip + (size_t)(vy * 8) * (size_t)p_pw + (size_t)(mx * 16);
                        uint8_t *dst = yl + (size_t)(by0 + vy) * (size_t)p_bw + (size_t)(mx * 2);
                        for (int hx = 0; hx < hsf; ++hx) dst[hx] = src[hx * 8];
                    }
                }
            }
        }
        if (!ok) continue;

        int shift = (pw >= 1024) ? 5 : ((pw >= 320) ? 4 : 3);
        int cell = 1 << shift;
        int gw = (pw + cell - 1) >> shift;
        int gh = (ph + cell - 1) >> shift;
        if (gw <= 0 || gh <= 0 || gw > HDF_GRID_MAX_W || gh > HDF_GRID_MAX_H) continue;
        if (((gw + 1) >> 1) > HDF_WIDE_MAX_W || ((gh + 1) >> 1) > HDF_WIDE_MAX_H) continue;

        uint32_t step_x_q8 = fp_udiv((uint32_t)cell * (uint32_t)p_bw * 256u, (uint32_t)pw);
        uint32_t step_y_q8 = fp_udiv((uint32_t)cell * (uint32_t)p_bh * 256u, (uint32_t)ph);
        int32_t start_x_q8 = (int32_t)fp_udiv((uint32_t)(cell / 2) * (uint32_t)p_bw * 256u, (uint32_t)pw) - 128;
        int32_t start_y_q8 = (int32_t)fp_udiv((uint32_t)(cell / 2) * (uint32_t)p_bh * 256u, (uint32_t)ph) - 128;
        int32_t max_xq = (p_bw - 1) * 256;
        int32_t max_yq = (p_bh - 1) * 256;
        for (int gy = 0; gy < gh; ++gy) {
            int32_t yq = start_y_q8 + (int32_t)step_y_q8 * gy;
            if (yq < 0) yq = 0;
            else if (yq > max_yq) yq = max_yq;
            int iy = (int)(yq >> 8);
            uint32_t fy = (uint32_t)(yq & 255);
            int iy1 = (iy + 1 < p_bh) ? (iy + 1) : iy;
            const uint8_t *row0 = yl + (size_t)iy * (size_t)p_bw;
            const uint8_t *row1 = yl + (size_t)iy1 * (size_t)p_bw;
            int32_t xq = start_x_q8;
            for (int gx = 0; gx < gw; ++gx) {
                int32_t cxq = xq;
                if (cxq < 0) cxq = 0;
                else if (cxq > max_xq) cxq = max_xq;
                int ix = (int)(cxq >> 8);
                uint32_t fx = (uint32_t)(cxq & 255);
                int ix1 = (ix + 1 < p_bw) ? (ix + 1) : ix;
                uint32_t e00 = HDF_HLUT[row0[ix]];
                uint32_t e01 = HDF_HLUT[row0[ix1]];
                uint32_t e10 = HDF_HLUT[row1[ix]];
                uint32_t e11 = HDF_HLUT[row1[ix1]];
                uint32_t top = e00 * (256u - fx) + e01 * fx;
                uint32_t bot = e10 * (256u - fx) + e11 * fx;
                uint32_t e = (top * (256u - fy) + bot * fy + 32768u) >> 16;
                if (e > 255u) e = 255u;
                core_mem[(size_t)gy * (size_t)gw + (size_t)gx] = (uint16_t)(e << 8);
                xq += (int32_t)step_x_q8;
            }
        }
        *gw_out = gw;
        *gh_out = gh;
        *shift_out = shift;
        return 0;
    }
    return -1;
}

static inline void hdf_prepare_diff_row(const hdf_field_t *f, int y, uint16_t *diff_row) {
    int gw = f->gw, gh = f->gh;
    uint32_t y_pos = ((uint32_t)y << 8) >> f->shift;
    uint32_t ry = y_pos > 128u ? y_pos - 128u : 0u;
    uint32_t gy0 = ry >> 8;
    if (gy0 >= (uint32_t)gh) gy0 = (uint32_t)(gh - 1);
    uint32_t gy1 = gy0 + 1u < (uint32_t)gh ? gy0 + 1u : gy0;
    uint32_t wy = ry & 255u, iwy = 256u - wy;
    const uint16_t *dr0 = f->core + (size_t)gy0 * (size_t)gw;
    const uint16_t *dr1 = f->core + (size_t)gy1 * (size_t)gw;
    for (int gx = 0; gx < gw; ++gx)
        diff_row[gx] = (uint16_t)(((uint32_t)dr0[gx] * iwy + (uint32_t)dr1[gx] * wy + 128u) >> 8);
    diff_row[gw] = diff_row[gw - 1];
}

static inline uint32_t hdf_wa_from(const hdf_field_t *f, const uint16_t *diff_row,
                                   uint32_t gx0, uint32_t wx) {
    uint32_t d0 = diff_row[gx0], d1 = diff_row[gx0 + 1u];
    uint32_t bloom_q8 = (d0 * (256u - wx) + d1 * wx + 128u) >> 8;
    uint32_t bloom = (bloom_q8 + 128u) >> 8;
    uint32_t wa = (bloom * f->mist_alpha + 128u) >> 8;
    if (wa > 255u) wa = 255u;
    return wa;
}

static void hdf_apply_row(const hdf_field_t *f, uint8_t *row, int pw, int y) {
    uint16_t diff_row[HDF_DIFF_MAX];
    hdf_prepare_diff_row(f, y, diff_row);
    int pairs = pw >> 1;
    uint32_t step = f->wx_step;          /* 16 / 32 / 64 Q8 cells per pixel pair */
    uint32_t warm = 1u << (f->shift - 2);         /* pairs with rx == 0 (left-edge plateau) */
    int plateau = (int)(warm + 1u);
    if (plateau > pairs) plateau = pairs;
    uint32_t mist_alpha = f->mist_alpha;
    uint32_t wa0 = hdf_wa_from(f, diff_row, 0u, 0u);
    if (wa0) {
        for (int i = 0; i < plateau; ++i) {
            int x = i << 1;
            uint32_t a = row[x], b = row[x + 1u];
            a += (wa0 * (255u - a) + 128u) >> 8;
            b += (wa0 * (255u - b) + 128u) >> 8;
            row[x] = (uint8_t)a;
            row[x + 1u] = (uint8_t)b;
        }
    }
    int gx0 = 0;
    uint32_t wx = step;
    int cell_sh = 9 - f->shift; /* step == 512 >> shift == 1 << (9 - shift) */
    int gw_last = f->gw - 1;
    int i = plateau;
    /* Cell-level loop: skips non-highlight cells (60-90% of a typical photo) in
     * one branch, removes the per-pair wx>=256 check, and fast-paths flat cells. */
    while (i < pairs) {
        uint32_t d0 = diff_row[gx0], d1 = diff_row[gx0 + 1];
        uint32_t rem_wx = 256u - wx;
        int cell_n = (int)((rem_wx + step - 1u) >> cell_sh);
        if (i + cell_n > pairs) cell_n = pairs - i;
        uint32_t dmax = (d0 >= d1) ? d0 : d1;
        uint32_t max_wa = (((dmax + 128u) >> 8) * mist_alpha + 128u) >> 8;
        if (max_wa == 0u) {
            i += cell_n;
            wx += (uint32_t)cell_n * step;
        } else if (d0 == d1) {
            uint32_t wa = max_wa;
            if (wa > 255u) wa = 255u;
            uint8_t *rp = row + (i << 1);
            for (int k = 0; k < cell_n; ++k) {
                uint32_t a = rp[0], b = rp[1];
                a += (wa * (255u - a) + 128u) >> 8;
                b += (wa * (255u - b) + 128u) >> 8;
                rp[0] = (uint8_t)a;
                rp[1] = (uint8_t)b;
                rp += 2;
            }
            i += cell_n;
            wx += (uint32_t)cell_n * step;
        } else {
            int32_t delta = (int32_t)d1 - (int32_t)d0;
            int32_t inc = delta * (int32_t)step;
            int32_t acc = (int32_t)d0 * 256 + 128 + delta * (int32_t)wx;
            uint8_t *rp = row + (i << 1);
            for (int k = 0; k < cell_n; ++k) {
                uint32_t bloom_q8 = (uint32_t)acc >> 8;
                uint32_t bloom = (bloom_q8 + 128u) >> 8;
                uint32_t wa = (bloom * mist_alpha + 128u) >> 8;
                if (wa > 255u) wa = 255u;
                acc += inc;
                if (wa) {
                    uint32_t a = rp[0], b = rp[1];
                    a += (wa * (255u - a) + 128u) >> 8;
                    b += (wa * (255u - b) + 128u) >> 8;
                    rp[0] = (uint8_t)a;
                    rp[1] = (uint8_t)b;
                }
                rp += 2;
            }
            i += cell_n;
            wx += (uint32_t)cell_n * step;
        }
        if (wx >= 256u) {
            wx -= 256u;
            if (gx0 < gw_last) gx0++;
        }
    }
}

static void hdf_apply_chroma(const hdf_field_t *f, uint8_t *cbcr, int stride, int rows, int pw, int y0, int is_420) {
    uint16_t diff_row[HDF_DIFF_MAX];
    uint32_t step = f->wx_step;
    uint32_t warm = 1u << (f->shift - 2);
    int pairs = pw >> 1;
    int plateau = (int)(warm + 1u);
    if (plateau > pairs) plateau = pairs;
    int gw_last = f->gw - 1;
    uint32_t mist_alpha = f->mist_alpha;
    for (int j = 0; j < rows; ++j) {
        int yy = y0 + (is_420 ? (j * 2 + 1) : j);
        hdf_prepare_diff_row(f, yy, diff_row);
        uint8_t *cp = cbcr + (size_t)j * (size_t)stride;
        uint32_t wa0 = hdf_wa_from(f, diff_row, 0u, 0u);
        uint32_t desat0 = wa0 >> 2; /* HDF: slight local desaturation */
        if (desat0) {
            uint32_t keep = 256u - desat0;
            uint32_t neutral = desat0 * 128u;
            for (int i = 0; i < plateau; ++i) {
                int x = i << 1;
                uint32_t cb = cp[x], cr = cp[x + 1u];
                cb = (cb * keep + neutral + 128u) >> 8;
                cr = (cr * keep + neutral + 128u) >> 8;
                cp[x] = (uint8_t)cb;
                cp[x + 1u] = (uint8_t)cr;
            }
        }
        int gx0 = 0;
        uint32_t wx = step;
        int cell_sh = 9 - f->shift;
        int i = plateau;
        while (i < pairs) {
            uint32_t d0 = diff_row[gx0], d1 = diff_row[gx0 + 1];
            uint32_t rem_wx = 256u - wx;
            int cell_n = (int)((rem_wx + step - 1u) >> cell_sh);
            if (i + cell_n > pairs) cell_n = pairs - i;
            uint32_t dmax = (d0 >= d1) ? d0 : d1;
            uint32_t max_wa = (((dmax + 128u) >> 8) * mist_alpha + 128u) >> 8;
            if (max_wa > 255u) max_wa = 255u;
            if ((max_wa >> 2) == 0u) {
                i += cell_n;
                wx += (uint32_t)cell_n * step;
            } else if (d0 == d1) {
                uint32_t desat = max_wa >> 2;
                uint32_t keep = 256u - desat;
                uint32_t neutral = desat * 128u;
                uint8_t *rp = cp + (i << 1);
                for (int k = 0; k < cell_n; ++k) {
                    uint32_t cb = rp[0], cr = rp[1];
                    rp[0] = (uint8_t)((cb * keep + neutral + 128u) >> 8);
                    rp[1] = (uint8_t)((cr * keep + neutral + 128u) >> 8);
                    rp += 2;
                }
                i += cell_n;
                wx += (uint32_t)cell_n * step;
            } else {
                int32_t delta = (int32_t)d1 - (int32_t)d0;
                int32_t inc = delta * (int32_t)step;
                int32_t acc = (int32_t)d0 * 256 + 128 + delta * (int32_t)wx;
                uint8_t *rp = cp + (i << 1);
                for (int k = 0; k < cell_n; ++k) {
                    uint32_t bloom_q8 = (uint32_t)acc >> 8;
                    uint32_t bloom = (bloom_q8 + 128u) >> 8;
                    uint32_t wa = (bloom * mist_alpha + 128u) >> 8;
                    if (wa > 255u) wa = 255u;
                    acc += inc;
                    uint32_t desat = wa >> 2;
                    if (desat) {
                        uint32_t keep = 256u - desat;
                        uint32_t neutral = desat * 128u;
                        uint32_t cb = rp[0], cr = rp[1];
                        rp[0] = (uint8_t)((cb * keep + neutral + 128u) >> 8);
                        rp[1] = (uint8_t)((cr * keep + neutral + 128u) >> 8);
                    }
                    rp += 2;
                }
                i += cell_n;
                wx += (uint32_t)cell_n * step;
            }
            if (wx >= 256u) {
                wx -= 256u;
                if (gx0 < gw_last) gx0++;
            }
        }
    }
}

/* ------------------------------------------------------------------ core pipeline */
/* Runs the whole filter on one baseline JPEG held in `buf` (capacity `cap` >= `size`).
 * On success `*size_io` is the new size and the bytes are written back into `buf`.
 * Returns 0 on success, negative on a fail-safe skip. */
static int hdf_run_jpeg(uint8_t *buf, uint32_t size, uint32_t cap, uint32_t *size_io,
                        const hdf_preset_t *p, int quality) {
    if (!buf || !size_io || size < 512u || cap < size || cap > HDF_MAX_BYTES) return -1;
    if (!hdf_range_writable((uintptr_t)buf, (size_t)cap)) return -2;

    fp_jpeg_info_t probe;
    if (fp_jpeg_probe(buf, size, &probe) != 0) return -3;
    if (probe.width < 64 || probe.height < 64 || probe.width > 8192 || probe.height > 8192) return -4;
    if ((uint32_t)probe.width * (uint32_t)probe.height > HDF_MAX_PIXELS) return -5;

    const int W = probe.width;
    const int H = probe.height;
    const int is_420 = probe.is_420;

    size_t ctx_dec_bytes = (sizeof(fp_jdec_ctx_t) + 15u) & ~(size_t)15u;
    size_t ctx_enc_bytes = (sizeof(fp_jenc_ctx_t) + 15u) & ~(size_t)15u;

    /* The encoder only emits 16x16 (4:2:0) / 16x8 (4:2:2) MCUs; 4:4:4 sources are skipped. */
    fp_jdec_ctx_t *jdec = (fp_jdec_ctx_t *)hdf_mmap_anon(ctx_dec_bytes);
    if (!jdec) return -6;
    fp_jenc_ctx_t *jenc = (fp_jenc_ctx_t *)hdf_mmap_anon(ctx_enc_bytes);
    if (!jenc) { hdf_munmap_anon(jdec, ctx_dec_bytes); return -6; }

    fp_jpeg_info_t dec_info;
    if (fp_jdec_begin(buf, size, jdec, &dec_info) != 0 ||
        dec_info.width != W || dec_info.height != H || dec_info.is_420 != is_420) {
        hdf_munmap_anon(jenc, ctx_enc_bytes);
        hdf_munmap_anon(jdec, ctx_dec_bytes);
        return -7;
    }
    if (jdec->src_mode == 0 || jdec->mcu_w != 16) {
        hdf_munmap_anon(jenc, ctx_enc_bytes);
        hdf_munmap_anon(jdec, ctx_dec_bytes);
        return -8;
    }

    const int mcu_h = jdec->mcu_h;
    const int mcus_x = jdec->mcus_x;
    const int mcus_y = jdec->mcus_y;
    const int pw = mcus_x * 16;
    const int ph = mcus_y * mcu_h;
    const int bw = pw >> 3;
    const int bh = ph >> 3;
    const int cy = jdec->scan_order[0];
    const int hsf = (int)jdec->comp[cy].hsf;
    const int vsf = (int)jdec->comp[cy].vsf;

    size_t plane_bytes = ((size_t)bw * (size_t)bh + 15u) & ~(size_t)15u;
    size_t y_strip_bytes = ((size_t)pw * (size_t)mcu_h + 15u) & ~(size_t)15u;
    size_t c_strip_bytes = ((size_t)pw * 8u + 15u) & ~(size_t)15u;

    /* The scratch JPEG buffer is larger than the in-place capacity so that a full encode can be
     * measured; the result is only copied back when it fits the original buffer. */
    size_t out_cap = (size_t)cap + (size_t)cap / 4u + 65536u;
    if (out_cap > (size_t)HDF_MAX_BYTES) out_cap = (size_t)HDF_MAX_BYTES;
    size_t out_bytes = (out_cap + 15u) & ~(size_t)15u;

    size_t total = plane_bytes + HDF_GRID_BYTES + HDF_WIDE_BYTES +
                   y_strip_bytes + c_strip_bytes + out_bytes;
    total = (total + 4095u) & ~(size_t)4095u;

    uint8_t *mem = (uint8_t *)hdf_mmap_anon(total);
    if (!mem) {
        hdf_munmap_anon(jenc, ctx_enc_bytes);
        hdf_munmap_anon(jdec, ctx_dec_bytes);
        return -9;
    }

    size_t off = 0u;
    uint8_t *yl = mem + off; off += plane_bytes;
    uint16_t *core_mem = (uint16_t *)(void *)(mem + off); off += HDF_GRID_BYTES;
    uint16_t *wide_mem = (uint16_t *)(void *)(mem + off); off += HDF_WIDE_BYTES;
    uint8_t *y_strip = mem + off; off += y_strip_bytes;
    uint8_t *c_strip = mem + off; off += c_strip_bytes;
    uint8_t *out_jpg = mem + off;

    /* ---- pass 1: DC-only decode into the block luma plane ---- */
    for (int my = 0; my < mcus_y; ++my) {
        if (fp_jdec_decode_mcu_row(jdec, my, y_strip, pw, c_strip, pw, 1) != 0) {
            hdf_munmap_anon(mem, total);
            hdf_munmap_anon(jenc, ctx_enc_bytes);
            hdf_munmap_anon(jdec, ctx_dec_bytes);
            return -10;
        }
        int by0 = (my * mcu_h) >> 3;
        for (int mx = 0; mx < mcus_x; ++mx) {
            for (int vy = 0; vy < vsf; ++vy) {
                const uint8_t *src = y_strip + (size_t)(vy * 8) * (size_t)pw + (size_t)(mx * 16);
                uint8_t *dst = yl + (size_t)(by0 + vy) * (size_t)bw + (size_t)(mx * 2);
                for (int hx = 0; hx < hsf; ++hx) {
                    dst[hx] = src[hx * 8];
                }
            }
        }
    }

    /* ---- PhotoFX-style highlight field: 32x32 cell grid + dual-scale IIR ---- */
    hdf_field_t field;
    if (hdf_build_field(yl, bw, bh, pw, ph, p, &field, core_mem, wide_mem) != 0) {
        hdf_munmap_anon(mem, total);
        hdf_munmap_anon(jenc, ctx_enc_bytes);
        hdf_munmap_anon(jdec, ctx_dec_bytes);
        return -11;
    }

    /* ---- pass 2: decode, filter, encode (quality ladder, must fit `cap`) ---- */
    int q_try = quality;
    if (q_try < 60) q_try = 60;
    if (q_try > 99) q_try = 99;
    size_t new_size = 0u;

    for (int t = 0; t < 4 && new_size == 0u; ++t) {
        if (fp_jdec_begin(buf, size, jdec, &dec_info) != 0) break;
        if (fp_jenc_begin(W, H, is_420, q_try, probe.has_soi, buf, size, out_jpg,
                          (uint32_t)out_cap, jenc) != 0) {
            break;
        }
        int ok = 1;
        for (int my = 0; my < mcus_y && ok; ++my) {
            if (fp_jdec_decode_mcu_row(jdec, my, y_strip, pw, c_strip, pw, 0) != 0) { ok = 0; break; }
            int y_start = my * mcu_h;
            int strip_h = H - y_start;
            if (strip_h > mcu_h) strip_h = mcu_h;
            if (strip_h < 0) strip_h = 0;
            for (int ly = 0; ly < strip_h; ++ly) {
                hdf_apply_row(&field, y_strip + (size_t)ly * (size_t)pw, pw, y_start + ly);
            }
            hdf_apply_chroma(&field, c_strip, pw, 8, pw, y_start, (mcu_h == 16));
            if (fp_jenc_encode_mcu_row(jenc, y_strip, pw, c_strip, pw) != 0) { ok = 0; break; }
        }
        size_t cand = ok ? fp_jenc_finish(jenc) : 0u;
        if (cand == 0u) {
            /* scratch overflow or encoder error: no usable measurement, drop quality hard */
            int nq = (q_try * 3) / 4;
            if (nq < 45 || nq >= q_try) break;
            q_try = nq;
            continue;
        }
        if (cand <= (size_t)cap) { new_size = cand; break; }
        /* proportional step down (size scales roughly linearly with quality here) */
        uint32_t nq = fp_udiv((uint32_t)q_try * (uint32_t)cap, (uint32_t)cand);
        nq = (nq * 97u) / 100u;
        if (nq > (uint32_t)(q_try - 3)) nq = (uint32_t)(q_try - 3);
        if (nq < 45u || nq >= (uint32_t)q_try) break;
        q_try = (int)nq;
    }

    int rc = 0;
    if (new_size > 0u) {
        fp_copy_aligned32(buf, out_jpg, new_size);
        *size_io = (uint32_t)new_size;
    } else {
        rc = -11;
    }

    hdf_munmap_anon(mem, total);
    hdf_munmap_anon(jenc, ctx_enc_bytes);
    hdf_munmap_anon(jdec, ctx_dec_bytes);
    return rc;
}

/* Two-core producer/consumer pipeline: helper thread decodes MCU rows, applies the
 * v2.8 full-frame HDF luma/chroma ops and posts ready strips into a 4-slot ring; the
 * worker thread (the only thread that calls Fsys/logging) encodes and streams them.
 * The per-pixel math is unchanged from v2.8, so the output is byte-identical. */
#define HDF_PIPE_SLOTS 4

struct hdf_pipe_slot {
    volatile int32_t state; /* 0 free, 1 ready */
    uint8_t *y;
    uint8_t *c;
};

struct hdf_pipe_ctx {
    const uint8_t *buf;
    uint32_t size;
    fp_jdec_ctx_t *jdec;
    int H, mcu_h, mcus_y, pw;
    const hdf_preset_t *p;
    const hdf_field_t *field;
    int is_420;
    volatile uint32_t *active;
    volatile int32_t cancel;
    volatile int32_t done;
    volatile int32_t exited; /* set last by producer; consumer waits before pctx goes out of scope */
    volatile int32_t err;
    struct hdf_pipe_slot slots[HDF_PIPE_SLOTS];
};

static void hdf_pipe_producer(void *arg) {
    struct hdf_pipe_ctx *pc = (struct hdf_pipe_ctx *)arg;
#if !defined(HDF_HOST_TEST) && !defined(HDF_HOST_MOCK)
    /* Inherit the worker's SCHED_OTHER/nice19/CPU0-1 policy, but enforce it
     * silently: the helper must never write HDF.log / call Fsys. */
    {
        int prm = 0;
        (void)sc3(156, 0, 0, (long)(uintptr_t)&prm);
        uint32_t mask = 3u;
        (void)sc3(241, 0, 4, (long)(uintptr_t)&mask);
    }
#endif
    int rc = 0;
    fp_jpeg_info_t di;
    if (fp_jdec_begin(pc->buf, pc->size, pc->jdec, &di) != 0) rc = -7;
    for (int my = 0; my < pc->mcus_y && rc == 0; ++my) {
        if ((pc->active && __atomic_load_n(pc->active, __ATOMIC_ACQUIRE) == 0u) ||
            __atomic_load_n(&pc->cancel, __ATOMIC_ACQUIRE) != 0) { rc = -20; break; }
        struct hdf_pipe_slot *sl = &pc->slots[my & (HDF_PIPE_SLOTS - 1)];
        while (__atomic_load_n(&sl->state, __ATOMIC_ACQUIRE) != 0) {
            if ((pc->active && __atomic_load_n(pc->active, __ATOMIC_ACQUIRE) == 0u) ||
                __atomic_load_n(&pc->cancel, __ATOMIC_ACQUIRE) != 0) { rc = -20; goto out; }
            hdf_futex_wait(&sl->state, 1);
        }
        if (fp_jdec_decode_mcu_row(pc->jdec, my, sl->y, pc->pw, sl->c, pc->pw, 0) != 0) {
            rc = -10; break;
        }
        int y0 = my * pc->mcu_h;
        int sh = pc->H - y0;
        if (sh > pc->mcu_h) sh = pc->mcu_h;
        if (sh < 0) sh = 0;
        for (int ly = 0; ly < sh; ++ly) {
            hdf_apply_row(pc->field, sl->y + (size_t)ly * (size_t)pc->pw, pc->pw, y0 + ly);
        }
        hdf_apply_chroma(pc->field, sl->c, pc->pw, 8, pc->pw, y0, pc->is_420);
        __atomic_store_n(&sl->state, 1, __ATOMIC_RELEASE);
        hdf_futex_wake(&sl->state, 1);
    }
out:
    __atomic_store_n(&pc->err, rc, __ATOMIC_RELEASE);
    __atomic_store_n(&pc->done, 1, __ATOMIC_RELEASE);
    hdf_futex_wake(&pc->done, 1);
    for (int i = 0; i < HDF_PIPE_SLOTS; ++i) hdf_futex_wake(&pc->slots[i].state, 1);
    /* Must be the very last access to pctx: the consumer's stack frame is freed as
     * soon as it returns, so it waits for this flag before leaving hdf_run_jpeg_to_fd. */
    __atomic_store_n(&pc->exited, 1, __ATOMIC_RELEASE);
}

#if !defined(HDF_HOST_TEST) && !defined(HDF_HOST_MOCK)
extern int hdf_spawn_thread(void *stack_top, void (*fn)(void *), void *arg, uint32_t *ctid);
#endif

static int hdf_spawn_aux(void (*fn)(void *), void *arg) {
#if defined(HDF_HOST_TEST)
    pthread_attr_t attr;
    pthread_t t;
    if (pthread_attr_init(&attr) != 0) return -1;
    (void)pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    (void)pthread_attr_setstacksize(&attr, HDF_WORKER_STACK);
    int r = pthread_create(&t, &attr, (void *(*)(void *))(uintptr_t)fn, arg);
    pthread_attr_destroy(&attr);
    return (r == 0) ? 1 : -1;
#elif !defined(HDF_HOST_MOCK)
    return hdf_spawn_thread(0, fn, arg, 0);
#else
    (void)fn; (void)arg;
    return -1;
#endif
}

/* ------------------------------------------------------------------ v4.6 round-robin 4-core encode */
/* One producer decodes raw MCU rows and round-robin dispatches row `my` to
 * worker `my & 3` (each owning a small 4-slot ring and its own compressed-row
 * output buffer).  Every MCU row is encoded as one complete restart interval
 * (restart_interval = mcus_x), ending with RST(my & 7) or EOI on the last row.
 * After all workers finish, header (in out_win) + rows 0..mcus_y-1 are merged
 * in order and written in ~2 MB batches.  Byte-identical to v4.5. */
#define HDF_ENC_BANDS 4
#define HDF_ENC_Q_SLOTS 8
_Static_assert(HDF_ENC_BANDS == 4, "4 worker contexts (3 pinned aux + producer helper)");
_Static_assert(HDF_ENC_Q_SLOTS == 8, "power-of-two shared ring");

struct hdf_sparse_slot {
    volatile int32_t state; /* 0 = free, (my + 1) = ready for MCU row my */
    int16_t *dc;            /* [blks_per_row] */
    uint8_t *nnz;           /* [blks_per_row] */
    uint32_t *off;          /* [blks_per_row] */
    uint8_t *pos;           /* [blks_per_row * 63] sequential zigzag idx */
    int16_t *val;           /* [blks_per_row * 63] sequential dequant val */
};

struct hdf_band_prof {
    uint32_t wall_us;
    uint32_t wait_us;
    uint32_t idct_us;
    uint32_t blur_y_us;
    uint32_t blur_c_us;
    uint32_t enc_us;
    uint32_t fin_us;
    uint32_t rows;
    uint32_t s_fdct_us;
    uint32_t s_qh_us;
    uint32_t s_blk;
};

struct hdf_pipe_prof {
    uint32_t p1_ms;
    uint32_t fld_ms;
    uint32_t join_us;
    uint32_t wr_us;
    uint32_t prod_wall_us;
    uint32_t prod_begin_us;
    uint32_t prod_dec_us;
    uint32_t prod_wait_us;
    uint32_t prod_wake_us;
    uint32_t prod_rows;
    uint32_t prod_s_ent_us;
    uint32_t prod_s_idct_us;
    uint32_t prod_s_blk;
    uint32_t prod_s_iblk;
    struct hdf_band_prof b[HDF_ENC_BANDS];
};

struct hdf_enc_pipe;

struct hdf_band_ctx {
    fp_jenc_ctx_t jenc;
    struct hdf_enc_pipe *pc;
    uint8_t *out;
    size_t out_cap;
    size_t out_len;          /* total compressed bytes written by this worker */
    uint8_t *y_work;         /* private hot Y strip [pw * mcu_h] */
    uint8_t *c_work;         /* private hot CbCr strip [pw * 8] */
    int worker_id;           /* 0..2 pinned to CPU 1..3; 3 runs on CPU 0 after prod */
    int my_start, my_end;
    int last_band;
    uint32_t mcu_start;
    struct hdf_band_prof tp;
    volatile int32_t done;
    volatile int32_t exited;
    volatile int32_t err;
};

struct hdf_enc_pipe {
    const uint8_t *buf;
    uint32_t size;
    fp_jdec_ctx_t *jdec;
    int W, H, mcu_h, mcus_y, mcus_x, pw;
    int y_hsf, y_vsf;        /* immutable snapshot from jdec after fp_jdec_begin */
    const hdf_preset_t *p;
    const hdf_field_t *field;
    int is_420;
    int quality;
    uint32_t *row_off;       /* [mcus_y] byte offset inside bands[row_band[my]].out */
    uint32_t *row_len;       /* [mcus_y] compressed byte length of row my */
    uint8_t *row_band;       /* [mcus_y] worker_id that encoded row my */
    volatile int32_t next_row;
    volatile uint32_t *active;
    volatile int32_t cancel;
    volatile int32_t done;
    volatile int32_t exited;
    volatile int32_t err;
    uint32_t prod_wall_us;
    uint32_t prod_begin_us;
    uint32_t prod_dec_us;
    uint32_t prod_wait_us;
    uint32_t prod_wake_us;
    uint32_t prod_rows;
    uint32_t prod_s_ent_us;
    uint32_t prod_s_idct_us;
    uint32_t prod_s_blk;
    uint32_t prod_s_iblk;
    struct hdf_sparse_slot slots[HDF_ENC_Q_SLOTS];
    struct hdf_band_ctx bands[HDF_ENC_BANDS];
};

static void hdf_wake_all_slots(struct hdf_enc_pipe *pc) {
    for (int i = 0; i < HDF_ENC_Q_SLOTS; ++i)
        hdf_futex_wake(&pc->slots[i].state, 8);
}

static void hdf_enc_worker_loop(struct hdf_band_ctx *b);

/* Single producer pinned to CPU 0 (zero oversubscription: 4 threads on 4 cores):
 * streams sparse linear AC rows into the 8-slot shared ring, then immediately
 * joins the workers on CPU 0 (bands[3]) until every row is encoded. */
static void hdf_enc_producer(void *arg) {
    struct hdf_enc_pipe *pc = (struct hdf_enc_pipe *)arg;
#if !defined(HDF_HOST_TEST) && !defined(HDF_HOST_MOCK)
    {
        int prm = 0;
        (void)sc3(156, 0, 0, (long)(uintptr_t)&prm);
        uint32_t mask = 0x1u; /* dedicated CPU 0 */
        (void)sc3(241, 0, 4, (long)(uintptr_t)&mask);
    }
#endif
    int rc = 0;
    uint32_t tp_start = hdf_now_us();
    fp_jpeg_info_t di;
    if (fp_jdec_begin(pc->buf, pc->size, pc->jdec, &di) != 0) rc = -7;
    pc->prod_begin_us = hdf_now_us() - tp_start;
#ifdef HDF_ENABLE_PROF
    /* Disabled on release: 1/64 block clock_gettime adds ~47k syscalls/shot. */
    pc->jdec->prof_en = 0u;
#endif
    for (int my = 0; my < pc->mcus_y && rc == 0; ++my) {
        if ((pc->active && __atomic_load_n(pc->active, __ATOMIC_ACQUIRE) == 0u) ||
            __atomic_load_n(&pc->cancel, __ATOMIC_ACQUIRE) != 0) { rc = -20; break; }
        struct hdf_sparse_slot *sl = &pc->slots[my & (HDF_ENC_Q_SLOTS - 1)];
        int32_t cur = __atomic_load_n(&sl->state, __ATOMIC_ACQUIRE);
        if (cur != 0) {
            uint32_t tw = hdf_now_us();
            while ((cur = __atomic_load_n(&sl->state, __ATOMIC_ACQUIRE)) != 0) {
                if ((pc->active && __atomic_load_n(pc->active, __ATOMIC_ACQUIRE) == 0u) ||
                    __atomic_load_n(&pc->cancel, __ATOMIC_ACQUIRE) != 0) { rc = -20; goto out; }
                hdf_futex_wait(&sl->state, cur);
            }
            pc->prod_wait_us += hdf_now_us() - tw;
        }
        uint32_t td = hdf_now_us();
        if (fp_jdec_decode_mcu_row_sparse(pc->jdec, my, sl->dc, sl->nnz, sl->off,
                                          sl->pos, sl->val) != 0) {
            rc = -10; break;
        }
        uint32_t t_wk = hdf_now_us();
        pc->prod_dec_us += t_wk - td;
        pc->prod_rows++;
        __atomic_store_n(&sl->state, my + 1, __ATOMIC_RELEASE);
        hdf_futex_wake(&sl->state, 4);
        pc->prod_wake_us += hdf_now_us() - t_wk;
    }
out:
    pc->prod_wall_us = hdf_now_us() - tp_start;
#ifdef HDF_ENABLE_PROF
    pc->prod_s_ent_us = pc->jdec->prof_ent_us;
    pc->prod_s_idct_us = pc->jdec->prof_idct_us;
    pc->prod_s_blk = pc->jdec->prof_blocks;
    pc->prod_s_iblk = pc->jdec->prof_idct_blocks;
#endif
    if (rc != 0) __atomic_store_n(&pc->cancel, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&pc->err, rc, __ATOMIC_RELEASE);
    __atomic_store_n(&pc->done, 1, __ATOMIC_RELEASE);
    hdf_futex_wake(&pc->done, 1);
    hdf_wake_all_slots(pc);
    /* Become the 4th worker on CPU 0 to steal any remaining rows with zero idle tail. */
    hdf_enc_worker_loop(&pc->bands[3]);
    __atomic_store_n(&pc->exited, 1, __ATOMIC_RELEASE);
}

/* Dynamic work-stealing worker loop: atomically claims the next MCU row, waits for
 * its sparse slot, runs IDCT into its private L1/L2-hot strip, releases the slot
 * immediately, then runs HDF blur + FDCT + quant + Huffman. */
#ifdef HDF_HOST_TEST
static volatile uint32_t g_blur_ms = 0u, g_enc_ms = 0u;
#endif

static void hdf_enc_worker_loop(struct hdf_band_ctx *b) {
    struct hdf_enc_pipe *pc = b->pc;
    int stride = pc->pw;
    int rc = 0;
    uint32_t tw_start = hdf_now_us();
#ifdef HDF_ENABLE_PROF
    b->jenc.prof_en = 0u;
#endif
    for (;;) {
        if ((pc->active && __atomic_load_n(pc->active, __ATOMIC_ACQUIRE) == 0u) ||
            __atomic_load_n(&pc->cancel, __ATOMIC_ACQUIRE) != 0) { rc = -20; break; }
        int my = (int)__atomic_fetch_add(&pc->next_row, 1, __ATOMIC_ACQ_REL);
        if (my >= pc->mcus_y) break;
        struct hdf_sparse_slot *sl = &pc->slots[my & (HDF_ENC_Q_SLOTS - 1)];
        int32_t want = my + 1;
        int32_t cur = __atomic_load_n(&sl->state, __ATOMIC_ACQUIRE);
        if (cur != want) {
            uint32_t tw = hdf_now_us();
            while ((cur = __atomic_load_n(&sl->state, __ATOMIC_ACQUIRE)) != want) {
                if ((pc->active && __atomic_load_n(pc->active, __ATOMIC_ACQUIRE) == 0u) ||
                    __atomic_load_n(&pc->cancel, __ATOMIC_ACQUIRE) != 0) { rc = -20; break; }
                if (__atomic_load_n(&pc->done, __ATOMIC_ACQUIRE) != 0 &&
                    __atomic_load_n(&pc->err, __ATOMIC_ACQUIRE) != 0) { rc = -20; break; }
                if (__atomic_load_n(&pc->done, __ATOMIC_ACQUIRE) != 0 &&
                    __atomic_load_n(&sl->state, __ATOMIC_ACQUIRE) != want) { rc = -22; break; }
                hdf_futex_wait(&sl->state, cur);
            }
            b->tp.wait_us += hdf_now_us() - tw;
        }
        if (rc != 0) break;

        uint32_t ti0 = hdf_now_us();
        fp_jdec_idct_mcu_row_sparse(pc->mcus_x, pc->y_hsf, pc->y_vsf,
                                    sl->dc, sl->nnz, sl->off, sl->pos, sl->val,
                                    b->y_work, stride, b->c_work, stride);
        uint32_t t0 = hdf_now_us();
        b->tp.idct_us += t0 - ti0;

        /* Release ring slot immediately after IDCT so the producer can reuse it
         * while this worker finishes blur + FDCT + Huffman on its private strip. */
        __atomic_store_n(&sl->state, 0, __ATOMIC_RELEASE);
        hdf_futex_wake(&sl->state, 4);

        int y0 = my * pc->mcu_h;
        int sh = pc->H - y0;
        if (sh > pc->mcu_h) sh = pc->mcu_h;
        if (sh < 0) sh = 0;
        for (int ly = 0; ly < sh; ++ly)
            hdf_apply_row(pc->field, b->y_work + (size_t)ly * (size_t)pc->pw, pc->pw, y0 + ly);
        uint32_t t1 = hdf_now_us();
        hdf_apply_chroma(pc->field, b->c_work, pc->pw, 8, pc->pw, y0, pc->is_420);
        uint32_t t2 = hdf_now_us();

        /* Each row is an independent restart interval starting on a byte boundary
         * with zeroed DC predictors and global mcu_cnt = my * mcus_x. */
        size_t row_off = b->jenc.pos;
        b->jenc.bit_buf = 0u;
        b->jenc.bit_cnt = 0;
        b->jenc.dc_y_pred = 0;
        b->jenc.dc_cb_pred = 0;
        b->jenc.dc_cr_pred = 0;
        b->jenc.mcu_cnt = (uint32_t)my * (uint32_t)pc->mcus_x;

        if (fp_jenc_band_encode_row(&b->jenc, b->y_work, stride, b->c_work, stride) != 0) {
            rc = -12; break;
        }
        uint32_t t3 = hdf_now_us();
        if (my == pc->mcus_y - 1) {
            uint32_t tf = hdf_now_us();
            if (fp_jenc_band_finish(&b->jenc, 1) == 0u) { rc = -12; break; }
            b->tp.fin_us += hdf_now_us() - tf;
        }
        size_t row_len = b->jenc.pos - row_off;
        if (row_len == 0u) { rc = -12; break; }
        pc->row_off[my] = (uint32_t)row_off;
        pc->row_len[my] = (uint32_t)row_len;
        pc->row_band[my] = (uint8_t)b->worker_id;

        b->tp.blur_y_us += t1 - t0;
        b->tp.blur_c_us += t2 - t1;
        b->tp.enc_us += t3 - t2;
        b->tp.rows++;
#ifdef HDF_HOST_TEST
        __atomic_fetch_add(&g_blur_ms, (t2 - t0) / 1000u, __ATOMIC_RELAXED);
        __atomic_fetch_add(&g_enc_ms, (t3 - t2) / 1000u, __ATOMIC_RELAXED);
#endif
    }
    if (rc == 0) {
        b->out_len = b->jenc.pos;
    } else {
        __atomic_store_n(&pc->cancel, 1, __ATOMIC_RELEASE);
        hdf_wake_all_slots(pc);
    }
    b->tp.wall_us = hdf_now_us() - tw_start;
#ifdef HDF_ENABLE_PROF
    b->tp.s_fdct_us = b->jenc.prof_fdct_us;
    b->tp.s_qh_us = b->jenc.prof_qh_us;
    b->tp.s_blk = b->jenc.prof_blocks;
#endif
    __atomic_store_n(&b->err, rc, __ATOMIC_RELEASE);
    __atomic_store_n(&b->done, 1, __ATOMIC_RELEASE);
    hdf_futex_wake(&b->done, 1);
}

static void hdf_enc_band_worker(void *arg) {
    struct hdf_band_ctx *b = (struct hdf_band_ctx *)arg;
#if !defined(HDF_HOST_TEST) && !defined(HDF_HOST_MOCK)
    {
        int prm = 0;
        (void)sc3(156, 0, 0, (long)(uintptr_t)&prm);
        /* Pin workers 0..2 strictly to CPUs 1..3 (1:1 core mapping with prod on CPU 0). */
        uint32_t mask = 1u << (uint32_t)(b->worker_id + 1);
        (void)sc3(241, 0, 4, (long)(uintptr_t)&mask);
    }
#endif
    hdf_enc_worker_loop(b);
    __atomic_store_n(&b->exited, 1, __ATOMIC_RELEASE);
}

/* Async pipeline: same HDF math, but the JPEG is read-only input and the encoded JPEG is
 * streamed to an already-open output fd in 2 MB windows (flush at >= 1.5 MB).
 * Checks *active once per MCU row so switching the mod OFF aborts within ~one row.
 * Optional `prof[4]` receives: [0]=pass1_ms, [1]=field_ms, [2]=write_ms, [3]=write_calls. */
#ifndef HDF_HOST_TEST
static void hdf_log_kv3(const char *tag, const char *path, uint32_t a, uint32_t b, uint32_t c);
#else
static void hdf_log_kv3(const char *tag, const char *path, uint32_t a, uint32_t b, uint32_t c) {
    (void)tag; (void)path; (void)a; (void)b; (void)c;
}
#endif

static int hdf_run_jpeg_to_fd(const uint8_t *buf, uint32_t size, struct hdf_sink *sink,
                              uint32_t *out_size, const hdf_preset_t *p, int quality,
                              volatile uint32_t *active, uint32_t *prof,
                              struct hdf_pipe_prof *pprof) {
    if (prof) { prof[0] = 0u; prof[1] = 0u; prof[2] = 0u; prof[3] = 0u; }
    if (pprof) fp_memset(pprof, 0u, sizeof(*pprof));
    if (!buf || !sink || !out_size || size < 512u || size > HDF_MAX_BYTES) return -1;
    fp_jpeg_info_t probe;
    if (fp_jpeg_probe(buf, size, &probe) != 0) return -3;
    if (probe.width < 64 || probe.height < 64 || probe.width > 8192 || probe.height > 8192) return -4;
    if ((uint32_t)probe.width * (uint32_t)probe.height > HDF_MAX_PIXELS) return -5;

    const int W = probe.width;
    const int H = probe.height;
    const int is_420 = probe.is_420;

    fp_jdec_ctx_t *jdec = NULL;
    fp_jenc_ctx_t *jenc = NULL;
    uint8_t *mem = NULL;
    uint8_t *out_win = NULL;
    uint8_t *band_mem = NULL;
    size_t total = 0u;
    size_t ctx_dec_bytes = (sizeof(fp_jdec_ctx_t) + 15u) & ~(size_t)15u;
    size_t ctx_enc_bytes = (sizeof(fp_jenc_ctx_t) + 15u) & ~(size_t)15u;
    int rc = 0;

    jdec = (fp_jdec_ctx_t *)hdf_mmap_anon(ctx_dec_bytes);
    if (!jdec) { rc = -6; goto done; }
    jenc = (fp_jenc_ctx_t *)hdf_mmap_anon(ctx_enc_bytes);
    if (!jenc) { rc = -6; goto done; }

    fp_jpeg_info_t dec_info;
    if (fp_jdec_begin(buf, size, jdec, &dec_info) != 0 ||
        dec_info.width != W || dec_info.height != H || dec_info.is_420 != is_420) {
        rc = -7; goto done;
    }
    if (jdec->src_mode == 0 || jdec->mcu_w != 16) { rc = -8; goto done; }

    const int mcu_h = jdec->mcu_h;
    const int mcus_x = jdec->mcus_x;
    const int mcus_y = jdec->mcus_y;
    const int pw = mcus_x * 16;
    const int ph = mcus_y * mcu_h;
    const int bw = pw >> 3;
    const int bh = ph >> 3;
    const int cy = jdec->scan_order[0];
    const int hsf = (int)jdec->comp[cy].hsf;
    const int vsf = (int)jdec->comp[cy].vsf;

    const int blks_per_mcu = hsf * vsf + 2;
    const size_t blks_per_row = (size_t)mcus_x * (size_t)blks_per_mcu;
    size_t plane_bytes = ((size_t)bw * (size_t)bh + 15u) & ~(size_t)15u;
    size_t y_strip_bytes = ((size_t)pw * (size_t)mcu_h + 15u) & ~(size_t)15u;
    size_t c_strip_bytes = ((size_t)pw * 8u + 15u) & ~(size_t)15u;
    size_t work_strip_bytes = y_strip_bytes + c_strip_bytes;
    size_t dc_bytes = (blks_per_row * sizeof(int16_t) + 15u) & ~(size_t)15u;
    size_t nnz_bytes = (blks_per_row * sizeof(uint8_t) + 15u) & ~(size_t)15u;
    size_t off_bytes = (blks_per_row * sizeof(uint32_t) + 15u) & ~(size_t)15u;
    size_t pos_bytes = (blks_per_row * 63u * sizeof(uint8_t) + 15u) & ~(size_t)15u;
    size_t val_bytes = (blks_per_row * 63u * sizeof(int16_t) + 15u) & ~(size_t)15u;
    size_t pipe_slot_bytes = dc_bytes + nnz_bytes + off_bytes + pos_bytes + val_bytes;
    size_t pipe_bytes = (size_t)HDF_ENC_Q_SLOTS * pipe_slot_bytes;
    size_t work_bytes = (size_t)HDF_ENC_BANDS * work_strip_bytes;
    size_t row_idx_bytes = (((size_t)mcus_y * sizeof(uint32_t)) + 15u) & ~(size_t)15u;
    size_t row_band_bytes = ((size_t)mcus_y + 15u) & ~(size_t)15u;
    total = plane_bytes + HDF_GRID_BYTES + HDF_WIDE_BYTES + y_strip_bytes + c_strip_bytes +
            pipe_bytes + work_bytes + row_idx_bytes * 2u + row_band_bytes;
    total = (total + 4095u) & ~(size_t)4095u;

    mem = (uint8_t *)hdf_mmap_anon(total);
    if (!mem) { rc = -9; goto done; }
    out_win = (uint8_t *)hdf_mmap_anon(HDF_OUT_WIN);
    if (!out_win) { rc = -9; goto done; }
    /* One compressed-row output buffer per worker (demand-paged; ~3 MB resident). */
    size_t band_cap = ((size_t)size / 2u) + (1u << 20);
    band_cap = (band_cap + 4095u) & ~(size_t)4095u;
    band_mem = (uint8_t *)hdf_mmap_anon((size_t)HDF_ENC_BANDS * band_cap);
    if (!band_mem) { rc = -9; goto done; }

    size_t off = 0u;
    uint8_t *yl = mem + off; off += plane_bytes;
    uint16_t *core_mem = (uint16_t *)(void *)(mem + off); off += HDF_GRID_BYTES;
    uint16_t *wide_mem = (uint16_t *)(void *)(mem + off); off += HDF_WIDE_BYTES;
    uint8_t *y_strip = mem + off; off += y_strip_bytes;
    uint8_t *c_strip = mem + off; off += c_strip_bytes;
    uint8_t *pipe_mem = mem + off; off += pipe_bytes;
    uint8_t *work_mem = mem + off; off += work_bytes;
    uint32_t *row_off = (uint32_t *)(void *)(mem + off); off += row_idx_bytes;
    uint32_t *row_len = (uint32_t *)(void *)(mem + off); off += row_idx_bytes;
    uint8_t *row_band = mem + off; off += row_band_bytes;

    /* v4.3: try embedded APP2 MPF / baseline preview first to skip 24 MP Pass 1;
     * any failure or aspect mismatch falls back seamlessly to the full DC-only Pass 1. */
    hdf_field_t field;
    int gw_p = 0, gh_p = 0, shift_p = 0;
    uint32_t t_p1 = prof ? hdf_now_ms() : 0u;
    int used_preview = (hdf_preview_fill_core(buf, size, W, H, pw, ph, jdec, yl, plane_bytes,
                                              y_strip, y_strip_bytes + c_strip_bytes + pipe_bytes + work_bytes,
                                              core_mem, &gw_p, &gh_p, &shift_p) == 0);
    if (used_preview) {
        uint32_t t_fld = prof ? hdf_now_ms() : 0u;
        if (prof) prof[0] = t_fld - t_p1;
        hdf_field_finish(core_mem, gw_p, gh_p, shift_p, p, &field, wide_mem);
        if (prof) prof[1] = hdf_now_ms() - t_fld;
    } else {
        /* Fallback: re-init decoder in case a candidate preview touched jdec. */
        if (fp_jdec_begin(buf, size, jdec, &dec_info) != 0 ||
            dec_info.width != W || dec_info.height != H || dec_info.is_420 != is_420) {
            rc = -7; goto done;
        }
        for (int my = 0; my < mcus_y; ++my) {
            if (active && __atomic_load_n(active, __ATOMIC_ACQUIRE) == 0u) { rc = -20; goto done; }
            if (fp_jdec_decode_mcu_row(jdec, my, y_strip, pw, c_strip, pw, 1) != 0) { rc = -10; goto done; }
            int by0 = (my * mcu_h) >> 3;
            for (int mx = 0; mx < mcus_x; ++mx) {
                for (int vy = 0; vy < vsf; ++vy) {
                    const uint8_t *src = y_strip + (size_t)(vy * 8) * (size_t)pw + (size_t)(mx * 16);
                    uint8_t *dst = yl + (size_t)(by0 + vy) * (size_t)bw + (size_t)(mx * 2);
                    for (int hx = 0; hx < hsf; ++hx) dst[hx] = src[hx * 8];
                }
            }
        }
        uint32_t t_fld = prof ? hdf_now_ms() : 0u;
        if (prof) prof[0] = t_fld - t_p1;

        /* PhotoFX-style highlight field: 32x32 cell grid + dual-scale IIR */
        if (hdf_build_field(yl, bw, bh, pw, ph, p, &field, core_mem, wide_mem) != 0) {
            rc = -11; goto done;
        }
        if (prof) prof[1] = hdf_now_ms() - t_fld;
    }
    if (active && __atomic_load_n(active, __ATOMIC_ACQUIRE) == 0u) { rc = -20; goto done; }
    hdf_log_kv3("hdf_p1", "", (uint32_t)W, (uint32_t)H, (uint32_t)used_preview);

    int q_try = quality;
    if (q_try < 60) q_try = 60;
    if (q_try > 99) q_try = 99;
    if (fp_jdec_begin(buf, size, jdec, &dec_info) != 0 ||
        dec_info.width != W || dec_info.height != H || dec_info.is_420 != is_420) {
        rc = -7; goto done;
    }

    size_t total_out = 0u;
    uint32_t wr_ms = 0u;
    uint32_t wr_cnt = 0u;

    /* v4.6: round-robin 4-core encode.  Emit JPEG header + DRI once into out_win;
     * each worker encodes rows worker_id, worker_id+4, ... as independent RST slices
     * into its own compressed buffer, recorded in (row_off, row_len). */
    struct hdf_enc_pipe ep;
    size_t hdr_len = 0u;
    {
        uint16_t interval = (uint16_t)mcus_x;
        uint32_t total_mcus = (uint32_t)mcus_x * (uint32_t)mcus_y;
        if (fp_jenc_band_begin(W, H, is_420, q_try, 1, interval,
                               0u, total_mcus, buf, size,
                               out_win, HDF_OUT_WIN, jenc) != 0) {
            rc = -12; goto done;
        }
        hdr_len = jenc->pos;
        if (hdr_len == 0u || hdr_len >= HDF_OUT_WIN) { rc = -12; goto done; }

        ep.buf = buf; ep.size = size; ep.jdec = jdec;
        ep.W = W; ep.H = H; ep.mcu_h = mcu_h; ep.mcus_y = mcus_y; ep.mcus_x = mcus_x; ep.pw = pw;
        ep.y_hsf = (int)jdec->comp[0].hsf; ep.y_vsf = (int)jdec->comp[0].vsf;
        ep.p = p; ep.field = &field; ep.is_420 = is_420; ep.quality = q_try;
        ep.row_off = row_off; ep.row_len = row_len; ep.row_band = row_band;
        ep.next_row = 0;
        ep.active = active;
        ep.cancel = 0; ep.done = 0; ep.exited = 0; ep.err = 0;
        ep.prod_wall_us = 0u; ep.prod_begin_us = 0u; ep.prod_dec_us = 0u;
        ep.prod_wait_us = 0u; ep.prod_wake_us = 0u; ep.prod_rows = 0u;
        ep.prod_s_ent_us = 0u; ep.prod_s_idct_us = 0u; ep.prod_s_blk = 0u; ep.prod_s_iblk = 0u;
        for (int i = 0; i < HDF_ENC_Q_SLOTS; ++i) {
            uint8_t *sb = pipe_mem + (size_t)i * pipe_slot_bytes;
            size_t so = 0u;
            ep.slots[i].state = 0;
            ep.slots[i].dc  = (int16_t *)(void *)(sb + so); so += dc_bytes;
            ep.slots[i].nnz = sb + so; so += nnz_bytes;
            ep.slots[i].off = (uint32_t *)(void *)(sb + so); so += off_bytes;
            ep.slots[i].pos = sb + so; so += pos_bytes;
            ep.slots[i].val = (int16_t *)(void *)(sb + so);
        }
        for (int b = 0; b < HDF_ENC_BANDS; ++b) {
            struct hdf_band_ctx *bc = &ep.bands[b];
            bc->pc = &ep;
            bc->out = band_mem + (size_t)b * band_cap;
            bc->out_cap = band_cap;
            bc->out_len = 0u;
            bc->y_work = work_mem + (size_t)b * work_strip_bytes;
            bc->c_work = bc->y_work + y_strip_bytes;
            bc->worker_id = b;
            bc->my_start = 0;
            bc->my_end = mcus_y;
            bc->last_band = 0;
            bc->mcu_start = 0u;
            bc->tp.wall_us = 0u; bc->tp.wait_us = 0u; bc->tp.idct_us = 0u;
            bc->tp.blur_y_us = 0u; bc->tp.blur_c_us = 0u; bc->tp.enc_us = 0u; bc->tp.fin_us = 0u;
            bc->tp.rows = 0u; bc->tp.s_fdct_us = 0u; bc->tp.s_qh_us = 0u; bc->tp.s_blk = 0u;
            bc->done = 0; bc->exited = 0; bc->err = 0;
            if (fp_jenc_band_begin(W, H, is_420, q_try, 0, interval,
                                   0u, total_mcus, buf, size,
                                   bc->out, bc->out_cap, &bc->jenc) != 0) {
                rc = -12; goto done;
            }
        }
    }

    int enc_parallel = 0;
    int spawned_w = 0;
    if (hdf_spawn_aux(hdf_enc_producer, &ep) > 0) {
        enc_parallel = 1;
        /* Spawn 3 dedicated aux workers (CPU 1..3); producer runs bands[3] on CPU 0. */
        for (int b = 0; b < HDF_ENC_BANDS - 1; ++b) {
            if (hdf_spawn_aux(hdf_enc_band_worker, &ep.bands[b]) <= 0) {
                enc_parallel = 0;
                __atomic_store_n(&ep.cancel, 1, __ATOMIC_RELEASE);
                hdf_wake_all_slots(&ep);
                break;
            }
            spawned_w++;
        }
        if (!enc_parallel) {
            uint32_t t_drain = hdf_now_ms();
            for (int b = 0; b < spawned_w; ++b)
                while (__atomic_load_n(&ep.bands[b].exited, __ATOMIC_ACQUIRE) == 0 &&
                       hdf_now_ms() - t_drain < 5000u)
                    hdf_nanosleep_ms(1);
            while (__atomic_load_n(&ep.exited, __ATOMIC_ACQUIRE) == 0 &&
                   hdf_now_ms() - t_drain < 5000u)
                hdf_nanosleep_ms(1);
        }
    }
    hdf_log_kv3("hdf_par", "", (uint32_t)enc_parallel, (uint32_t)mcus_y, (uint32_t)mcus_x);

    if (enc_parallel) {
        uint32_t t_wait = hdf_now_ms();
        uint32_t t_join_us = hdf_now_us();
        for (int b = 0; b < HDF_ENC_BANDS - 1; ++b)
            while (__atomic_load_n(&ep.bands[b].done, __ATOMIC_ACQUIRE) == 0) {
                if (hdf_now_ms() - t_wait > 30000u) {
                    __atomic_store_n(&ep.cancel, 1, __ATOMIC_RELEASE);
                    hdf_wake_all_slots(&ep);
                    hdf_log_kv3("hdf_timeout", "", (uint32_t)b, 1u, 0u);
                    rc = -30; goto done;
                }
                hdf_nanosleep_ms(5);
            }
        for (int b = 0; b < HDF_ENC_BANDS - 1; ++b)
            while (__atomic_load_n(&ep.bands[b].exited, __ATOMIC_ACQUIRE) == 0) {
                if (hdf_now_ms() - t_wait > 30000u) {
                    __atomic_store_n(&ep.cancel, 1, __ATOMIC_RELEASE);
                    hdf_wake_all_slots(&ep);
                    hdf_log_kv3("hdf_timeout", "", (uint32_t)b, 2u, 0u);
                    rc = -30; goto done;
                }
            }
        while (__atomic_load_n(&ep.exited, __ATOMIC_ACQUIRE) == 0) {
            if (hdf_now_ms() - t_wait > 30000u) {
                __atomic_store_n(&ep.cancel, 1, __ATOMIC_RELEASE);
                hdf_wake_all_slots(&ep);
                hdf_log_kv3("hdf_timeout", "", 0u, 3u, 0u);
                rc = -30; goto done;
            }
            hdf_nanosleep_ms(2);
        }
        uint32_t join_us = hdf_now_us() - t_join_us;
        if (pprof) {
            pprof->join_us = join_us;
            pprof->prod_wall_us = ep.prod_wall_us;
            pprof->prod_begin_us = ep.prod_begin_us;
            pprof->prod_dec_us = ep.prod_dec_us;
            pprof->prod_wait_us = ep.prod_wait_us;
            pprof->prod_wake_us = ep.prod_wake_us;
            pprof->prod_rows = ep.prod_rows;
            pprof->prod_s_ent_us = ep.prod_s_ent_us;
            pprof->prod_s_idct_us = ep.prod_s_idct_us;
            pprof->prod_s_blk = ep.prod_s_blk;
            pprof->prod_s_iblk = ep.prod_s_iblk;
            for (int b = 0; b < HDF_ENC_BANDS; ++b) pprof->b[b] = ep.bands[b].tp;
        }
        int perr = (int)__atomic_load_n(&ep.err, __ATOMIC_ACQUIRE);
        if (perr != 0) { rc = perr; goto done; }
        for (int b = 0; b < HDF_ENC_BANDS; ++b) {
            int berr = (int)__atomic_load_n(&ep.bands[b].err, __ATOMIC_ACQUIRE);
            if (berr != 0) { rc = berr; goto done; }
        }
        uint32_t t_wr_us = hdf_now_us();
        /* Header is already sitting at out_win[0..hdr_len-1]; coalesce compressed
         * rows 0..mcus_y-1 in order into HDF_OUT_WIN (~2 MB) write batches. */
        size_t wpos = hdr_len;
        total_out = hdr_len;
        for (int my = 0; my < mcus_y; ++my) {
            int bb = (int)ep.row_band[my];
            const uint8_t *rp = ep.bands[bb].out + ep.row_off[my];
            uint32_t rlen = ep.row_len[my];
            if (rlen == 0u) { rc = -12; goto done; }
            if (wpos + rlen > HDF_OUT_WIN && wpos > 0u) {
                uint32_t tw = prof ? hdf_now_ms() : 0u;
                if (hdf_sink_write(sink, out_win, wpos) != 0) { rc = -13; goto done; }
                if (prof) { wr_ms += hdf_now_ms() - tw; wr_cnt++; }
                wpos = 0u;
            }
            if (rlen > HDF_OUT_WIN) {
                uint32_t tw = prof ? hdf_now_ms() : 0u;
                if (hdf_sink_write(sink, rp, rlen) != 0) { rc = -13; goto done; }
                if (prof) { wr_ms += hdf_now_ms() - tw; wr_cnt++; }
            } else {
                fp_copy_aligned32(out_win + wpos, rp, rlen);
                wpos += rlen;
            }
            total_out += rlen;
        }
        if (wpos > 0u) {
            uint32_t tw = prof ? hdf_now_ms() : 0u;
            if (hdf_sink_write(sink, out_win, wpos) != 0) { rc = -13; goto done; }
            if (prof) { wr_ms += hdf_now_ms() - tw; wr_cnt++; }
        }
        if (pprof) pprof->wr_us = hdf_now_us() - t_wr_us;
    } else {
        /* Single-thread fallback: re-init the decoder and band 0's encoder with the
         * FULL band_mem as output — a whole-image JPEG exceeds a single band's slot. */
        if (fp_jdec_begin(buf, size, jdec, &dec_info) != 0 ||
            dec_info.width != W || dec_info.height != H || dec_info.is_420 != is_420) {
            rc = -7; goto done;
        }
        fp_jenc_ctx_t *be = &ep.bands[0].jenc;
        {
            size_t band_cap = ((size_t)size / HDF_ENC_BANDS) + (1u << 20);
            band_cap = (band_cap + 4095u) & ~(size_t)4095u;
            if (fp_jenc_band_begin(W, H, is_420, q_try, 1, (uint16_t)mcus_x,
                                   0u, (uint32_t)mcus_x * (uint32_t)mcus_y,
                                   buf, size, band_mem, (size_t)HDF_ENC_BANDS * band_cap, be) != 0) {
                rc = -12; goto done;
            }
        }
        for (int my = 0; my < mcus_y; ++my) {
            if (active && __atomic_load_n(active, __ATOMIC_ACQUIRE) == 0u) { rc = -20; goto done; }
            if (fp_jdec_decode_mcu_row(jdec, my, y_strip, pw, c_strip, pw, 0) != 0) { rc = -10; goto done; }
            int y_start = my * mcu_h;
            int strip_h = H - y_start;
            if (strip_h > mcu_h) strip_h = mcu_h;
            if (strip_h < 0) strip_h = 0;
            for (int ly = 0; ly < strip_h; ++ly) {
                hdf_apply_row(&field, y_strip + (size_t)ly * (size_t)pw, pw, y_start + ly);
            }
            hdf_apply_chroma(&field, c_strip, pw, 8, pw, y_start, (mcu_h == 16));
            if (fp_jenc_band_encode_row(be, y_strip, pw, c_strip, pw) != 0) { rc = -12; goto done; }
        }
        size_t n = fp_jenc_band_finish(be, 1);
        if (n == 0u) { rc = -12; goto done; }
        uint32_t tw = prof ? hdf_now_ms() : 0u;
        if (hdf_sink_write(sink, ep.bands[0].out, n) != 0) { rc = -13; goto done; }
        if (prof) { wr_ms += hdf_now_ms() - tw; wr_cnt++; }
        total_out += n;
    }

    if (prof) { prof[2] = wr_ms; prof[3] = wr_cnt; }
    if (pprof && prof) { pprof->p1_ms = prof[0]; pprof->fld_ms = prof[1]; }
    *out_size = (uint32_t)total_out;
    rc = 0;

done:
    if (band_mem) {
        size_t band_cap = ((size_t)size / HDF_ENC_BANDS) + (1u << 20);
        band_cap = (band_cap + 4095u) & ~(size_t)4095u;
        hdf_munmap_anon(band_mem, (size_t)HDF_ENC_BANDS * band_cap);
    }
    if (out_win) hdf_munmap_anon(out_win, HDF_OUT_WIN);
    if (mem) hdf_munmap_anon(mem, total);
    if (jenc) hdf_munmap_anon(jenc, ctx_enc_bytes);
    if (jdec) hdf_munmap_anon(jdec, ctx_dec_bytes);
    return rc;
}

/* ------------------------------------------------------------------ config */
/* One flat blob on purpose: an array of pointers would need a relocated .data.rel.ro
 * section, which an SMOD blob cannot carry. */
static const char HDF_CFG_BLOB[] =
    "/mnt/mmca1/mods/HDF.cfg\n"
    "/media/mmca1/mods/HDF.cfg\n"
    "/mnt/sd/mods/HDF.cfg\n"
    "/tmp_bt/mods/HDF.cfg\n"
    "/mnt/mmca1/HDF.cfg\n"
    "/media/mmca1/HDF.cfg\n"
    "/mnt/sd/HDF.cfg\n"
    "/tmp_bt/HDF.cfg\n";

static int hdf_cfg_value(const char *buf, int n, const char *key, uint32_t *out) {
    int klen = 0;
    while (key[klen]) klen++;
    for (int i = 0; i + klen < n; ++i) {
        int j = 0;
        while (j < klen && buf[i + j] == key[j]) j++;
        if (j != klen) continue;
        int p2 = i + klen;
        while (p2 < n && (buf[p2] == ' ' || buf[p2] == '\t')) p2++;
        if (p2 >= n || buf[p2] != '=') continue;
        p2++;
        while (p2 < n && (buf[p2] == ' ' || buf[p2] == '\t')) p2++;
        uint32_t v = 0u;
        int digits = 0;
        while (p2 < n && buf[p2] >= '0' && buf[p2] <= '9' && digits < 6) {
            v = v * 10u + (uint32_t)(buf[p2] - '0');
            p2++;
            digits++;
        }
        if (digits == 0) return 0;
        *out = v;
        return 1;
    }
    return 0;
}

static void hdf_cfg_apply(struct hdf_state *s, const char *buf, int got) {
    uint32_t v;
    if (hdf_cfg_value(buf, got, "strength", &v) && v >= 1u && v <= 3u) s->strength = v;
    if (hdf_cfg_value(buf, got, "quality", &v) && v >= 60u && v <= 97u) s->quality = v;
    hdf_lbuf_t l;
    l.n = 0;
    hl_str(&l, "hdf_cfg st=");
    hl_hex(&l, s->strength, 2);
    hl_str(&l, " q=");
    hl_hex(&l, s->quality, 2);
    hl_ch(&l, '\n');
    hdf_log(l.b, l.n);
}

#if !defined(HDF_HOST_TEST) || defined(HDF_HOST_MOCK)
static void hdf_load_cfg(struct hdf_state *s) {
    char buf[128];
    if (s->fsys_ready) {
        char path[32];
        uint32_t h = 0u;
        if (hdf_fsys_path(s, path, (int)sizeof(path), "/mods/HDF.cfg") > 0 &&
            hdf_fsys_open(path, &h, 1) == 0) {
            int got = hdf_fsys_read(h, buf, (int32_t)sizeof(buf) - 1);
            (void)hdf_fsys_close(h);
            if (got > 0) {
                buf[got] = 0;
                hdf_cfg_apply(s, buf, got);
                return;
            }
        }
    }
}

#endif /* config loader */

/* SMNU option index 0/1/2 -> strength 1/2/3; anything else falls back to HDF.cfg/default. */
static uint32_t hdf_ui_strength(const struct hdf_state *s) {
    uint8_t sel = s->ui_strength;
    return (sel <= 2u) ? ((uint32_t)sel + 1u) : 0u;
}

/* SMNU option index 0..3 -> JPEG quality 92/95/97/99; anything else falls back. */
static uint32_t hdf_ui_quality(const struct hdf_state *s) {
    static const uint8_t Q_MAP[4] = { 92u, 95u, 97u, 99u };
    uint8_t sel = s->ui_quality;
    return (sel < 4u) ? (uint32_t)Q_MAP[sel] : 0u;
}

/* ------------------------------------------------------------------ async worker + entries */
#ifndef HDF_HOST_TEST
extern int hdf_spawn_thread(void *stack_top, void (*fn)(void *), void *arg, uint32_t *ctid);

static void hdf_log_kv3(const char *tag, const char *path, uint32_t a, uint32_t b, uint32_t c) {
    hdf_lbuf_t l;
    l.n = 0;
    hl_str(&l, tag);
    if (path && path[0]) { hl_ch(&l, ' '); hl_str(&l, path); }
    hl_ch(&l, ' '); hl_hex(&l, a, 8);
    hl_ch(&l, ' '); hl_hex(&l, b, 8);
    hl_ch(&l, ' '); hl_hex(&l, c, 8);
    hl_ch(&l, '\n');
    hdf_log(l.b, l.n);
}

#ifndef HDF_HOST_MOCK
/* libpthread-2.11.2.so (FW 2.00 rootfs nflasha7, also used by the A7C im.elf process).
 * Function offsets include the Thumb bit.  Signatures are checked at runtime so we fail
 * closed instead of jumping into a different libpthread build. */
#define HDF_PTH_OFF_CREATE       0x000052f1u
#define HDF_PTH_OFF_ATTR_INIT    0x0000625du
#define HDF_PTH_OFF_SETSTACK     0x000063d9u
#define HDF_PTH_OFF_SETDETACH    0x000062a9u
struct hdf_pth_sig { uint32_t off, word0; };
static const struct hdf_pth_sig HDF_PTH_SIGS[] = {
    { 0x000052f0u, 0x4ff0e92du }, /* pthread_create */
    { 0x0000625cu, 0x2400b538u }, /* pthread_attr_init */
    { 0x000063d8u, 0x4f80f5b1u }, /* pthread_attr_setstacksize */
    { 0x000062a8u, 0x46032901u }, /* pthread_attr_setdetachstate */
};
typedef int (*hdf_pth_attr_init_fn)(void *);
typedef int (*hdf_pth_setstack_fn)(void *, uint32_t);
typedef int (*hdf_pth_setdetach_fn)(void *, int);
typedef int (*hdf_pth_create_fn)(uint32_t *, const void *, void *(*)(void *), void *);

static int hdf_pthread_resolve(struct hdf_state *s) {
    if (s->pthread_base) return 0;
    uintptr_t base = hdf_find_lib_base("libpthread-2.11.2.so");
    if (!base) base = hdf_find_lib_base("libpthread.so.0");
    if (!base) return -30;
    if ((base & 4095u) != 0u) return -31;
    if (!hdf_range_mapped(base, 0x70000u)) return -32;
    unsigned nsig = (unsigned)(sizeof(HDF_PTH_SIGS) / sizeof(HDF_PTH_SIGS[0]));
    for (unsigned i = 0; i < nsig; ++i) {
        const uint8_t *q = (const uint8_t *)(base + (uintptr_t)HDF_PTH_SIGS[i].off);
        if (hdf_rd32(q) != HDF_PTH_SIGS[i].word0) return -33;
    }
    s->pthread_base = (uint32_t)base;
    return 0;
}

static void hdf_worker_demote(struct hdf_state *s) {
    int prm = 0;
    int pol0 = (int)sc3(157 /* sched_getscheduler */, 0, 0, 0);
    int r1 = (int)sc3(156 /* sched_setscheduler */, 0, 0 /* SCHED_OTHER */, (long)(uintptr_t)&prm);
    /* v4.1: normal CFS priority (nice 0), still SCHED_OTHER and CPUs 0-1.  nice 19
     * left the 24 MP job with only spare cycles (38 s real vs ~0.3 s host). */
    int r2 = (int)sc3(97 /* setpriority: PRIO_PROCESS, tid 0, nice 0 */, 0, 0, 0);
    uint32_t mask = 3u; /* ILCE-7C has CPU0..1 in this process's mask (E9318) */
    int r3 = (int)sc3(241 /* sched_setaffinity */, 0, 4, (long)(uintptr_t)&mask);
    hdf_log_kv3("hdf_wsched", "", (uint32_t)pol0,
                (uint32_t)((r1 == 0) ? r2 : r1), (uint32_t)r3);
}
#endif /* !HDF_HOST_MOCK */

static int hdf_make_full_path(struct hdf_state *s, const char *rel, char *full, int cap) {
    char tail[96];
    int n = 0;
    const char pre[] = "/DCIM/";
    for (int i = 0; pre[i] && n < (int)sizeof(tail) - 1; ++i) tail[n++] = pre[i];
    for (int i = 0; rel[i] && n < (int)sizeof(tail) - 1; ++i) tail[n++] = rel[i];
    tail[n] = 0;
    return hdf_fsys_path(s, full, cap, tail);
}

static void hdf_scan_and_log(struct hdf_state *s) {
    char rel[64];
    uint64_t mt = 0u, sz = 0u;
    if (hdf_scan_newest(s, rel, (int)sizeof(rel), &mt, &sz) == 0) {
        int k = 0;
        while (rel[k] && k < (int)sizeof(s->last_rel) - 1) { s->last_rel[k] = rel[k]; k++; }
        s->last_rel[k] = 0;
        s->last_mtime = mt;
        s->last_size = sz;
        hdf_log_kv3("hdf_base", s->last_rel, (uint32_t)mt, (uint32_t)sz, 0u);
    } else {
        s->last_rel[0] = 0;
        hdf_log_kv3("hdf_base", "none", 0u, 0u, 0u);
    }
}

/* v4.3: small stack log batcher to collapse 6-7 SD open/seek/flush/close cycles per photo into 1. */
typedef struct { char b[640]; int n; } hdf_log_batch_t;
static void hlb_kv3(hdf_log_batch_t *lb, const char *tag, const char *path,
                    uint32_t a, uint32_t b, uint32_t c) {
    hdf_lbuf_t l;
    l.n = 0;
    hl_str(&l, tag);
    if (path && path[0]) { hl_ch(&l, ' '); hl_str(&l, path); }
    hl_ch(&l, ' '); hl_hex(&l, a, 8);
    hl_ch(&l, ' '); hl_hex(&l, b, 8);
    hl_ch(&l, ' '); hl_hex(&l, c, 8);
    hl_ch(&l, '\n');
    if (lb->n + l.n > (int)sizeof(lb->b)) {
        if (lb->n > 0) { hdf_log(lb->b, lb->n); lb->n = 0; }
    }
    for (int i = 0; i < l.n && lb->n < (int)sizeof(lb->b); ++i) lb->b[lb->n++] = l.b[i];
}
static void hlb_line(hdf_log_batch_t *lb, const hdf_lbuf_t *l) {
    if (lb->n + l->n > (int)sizeof(lb->b)) {
        if (lb->n > 0) { hdf_log(lb->b, lb->n); lb->n = 0; }
    }
    for (int i = 0; i < l->n && lb->n < (int)sizeof(lb->b); ++i) lb->b[lb->n++] = l->b[i];
}
static void hlb_flush(hdf_log_batch_t *lb) {
    if (lb->n > 0) { hdf_log(lb->b, lb->n); lb->n = 0; }
}
static void hdf_log_pipe_prof(hdf_log_batch_t *lb, const struct hdf_pipe_prof *pp,
                              uint32_t scan_ms, uint32_t read_ms, uint32_t fl_ms) {
    hdf_lbuf_t l;
    l.n = 0;
    hl_str(&l, "hdf_pt_io");
    hl_kv_dec(&l, "scan", scan_ms);
    hl_kv_dec(&l, "read", read_ms);
    hl_kv_dec(&l, "p1", pp->p1_ms);
    hl_kv_dec(&l, "fld", pp->fld_ms);
    hl_kv_dec(&l, "join", fp_udiv(pp->join_us, 1000u));
    hl_kv_dec(&l, "wr", fp_udiv(pp->wr_us, 1000u));
    hl_kv_dec(&l, "fl", fl_ms);
    hl_ch(&l, '\n');
    hlb_line(lb, &l);

    l.n = 0;
    hl_str(&l, "hdf_pt_prod");
    hl_kv_dec(&l, "wall", fp_udiv(pp->prod_wall_us, 1000u));
    hl_kv_dec(&l, "beg", fp_udiv(pp->prod_begin_us, 1000u));
    hl_kv_dec(&l, "dec", fp_udiv(pp->prod_dec_us, 1000u));
    hl_kv_dec(&l, "wait", fp_udiv(pp->prod_wait_us, 1000u));
    hl_kv_dec(&l, "wake", fp_udiv(pp->prod_wake_us, 1000u));
    hl_kv_dec(&l, "rows", pp->prod_rows);
    hl_kv_dec(&l, "s_ent", pp->prod_s_ent_us);
    hl_kv_dec(&l, "s_idct", pp->prod_s_idct_us);
    hl_kv_dec(&l, "s_blk", pp->prod_s_blk);
    hl_kv_dec(&l, "s_iblk", pp->prod_s_iblk);
    hl_ch(&l, '\n');
    hlb_line(lb, &l);

    struct hdf_band_prof sum, mx;
    fp_memset(&sum, 0u, sizeof(sum));
    fp_memset(&mx, 0u, sizeof(mx));
    for (int b = 0; b < HDF_ENC_BANDS; ++b) {
        const struct hdf_band_prof *bp = &pp->b[b];
        l.n = 0;
        hl_str(&l, "hdf_pt_w"); hl_ch(&l, (char)('0' + b));
        hl_kv_dec(&l, "wall", fp_udiv(bp->wall_us, 1000u));
        hl_kv_dec(&l, "wait", fp_udiv(bp->wait_us, 1000u));
        hl_kv_dec(&l, "idct", fp_udiv(bp->idct_us, 1000u));
        hl_kv_dec(&l, "by", fp_udiv(bp->blur_y_us, 1000u));
        hl_kv_dec(&l, "bc", fp_udiv(bp->blur_c_us, 1000u));
        hl_kv_dec(&l, "enc", fp_udiv(bp->enc_us, 1000u));
        hl_kv_dec(&l, "fin", fp_udiv(bp->fin_us, 1000u));
        hl_kv_dec(&l, "rows", bp->rows);
        hl_kv_dec(&l, "s_fdct", bp->s_fdct_us);
        hl_kv_dec(&l, "s_qh", bp->s_qh_us);
        hl_kv_dec(&l, "s_blk", bp->s_blk);
        hl_ch(&l, '\n');
        hlb_line(lb, &l);

        sum.wall_us += bp->wall_us; sum.wait_us += bp->wait_us; sum.idct_us += bp->idct_us;
        sum.blur_y_us += bp->blur_y_us; sum.blur_c_us += bp->blur_c_us;
        sum.enc_us += bp->enc_us; sum.fin_us += bp->fin_us; sum.rows += bp->rows;
        sum.s_fdct_us += bp->s_fdct_us; sum.s_qh_us += bp->s_qh_us; sum.s_blk += bp->s_blk;
        if (bp->wall_us > mx.wall_us) mx.wall_us = bp->wall_us;
        if (bp->wait_us > mx.wait_us) mx.wait_us = bp->wait_us;
        if (bp->idct_us > mx.idct_us) mx.idct_us = bp->idct_us;
        if (bp->blur_y_us > mx.blur_y_us) mx.blur_y_us = bp->blur_y_us;
        if (bp->blur_c_us > mx.blur_c_us) mx.blur_c_us = bp->blur_c_us;
        if (bp->enc_us > mx.enc_us) mx.enc_us = bp->enc_us;
        if (bp->fin_us > mx.fin_us) mx.fin_us = bp->fin_us;
    }

    l.n = 0;
    hl_str(&l, "hdf_pt_sum");
    hl_kv_dec(&l, "wall", fp_udiv(sum.wall_us, 1000u));
    hl_kv_dec(&l, "wait", fp_udiv(sum.wait_us, 1000u));
    hl_kv_dec(&l, "idct", fp_udiv(sum.idct_us, 1000u));
    hl_kv_dec(&l, "by", fp_udiv(sum.blur_y_us, 1000u));
    hl_kv_dec(&l, "bc", fp_udiv(sum.blur_c_us, 1000u));
    hl_kv_dec(&l, "enc", fp_udiv(sum.enc_us, 1000u));
    hl_kv_dec(&l, "fin", fp_udiv(sum.fin_us, 1000u));
    hl_kv_dec(&l, "rows", sum.rows);
    hl_kv_dec(&l, "s_fdct", sum.s_fdct_us);
    hl_kv_dec(&l, "s_qh", sum.s_qh_us);
    hl_kv_dec(&l, "s_blk", sum.s_blk);
    hl_ch(&l, '\n');
    hlb_line(lb, &l);

    l.n = 0;
    hl_str(&l, "hdf_pt_max");
    hl_kv_dec(&l, "wall", fp_udiv(mx.wall_us, 1000u));
    hl_kv_dec(&l, "wait", fp_udiv(mx.wait_us, 1000u));
    hl_kv_dec(&l, "idct", fp_udiv(mx.idct_us, 1000u));
    hl_kv_dec(&l, "by", fp_udiv(mx.blur_y_us, 1000u));
    hl_kv_dec(&l, "bc", fp_udiv(mx.blur_c_us, 1000u));
    hl_kv_dec(&l, "enc", fp_udiv(mx.enc_us, 1000u));
    hl_kv_dec(&l, "fin", fp_udiv(mx.fin_us, 1000u));
    hl_ch(&l, '\n');
    hlb_line(lb, &l);
}

static void hdf_process_newest(struct hdf_state *s) {
    hdf_log_batch_t lb;
    lb.n = 0;
    uint32_t t0 = hdf_now_ms();
    uint32_t t0_mono = t0;
    if (!s->fsys_ready) {
        int ir = hdf_fsys_init(s);
        if (ir != 0) {
            s->frames_skip++;
            hdf_log_kv3("hdf_nofsys", "", (uint32_t)(-ir), 0u, 0u);
            return;
        }
        hdf_scan_and_log(s);
    }
    /* v4.1: the hook wakes us after the original WriteStill returned, so the JPEG
     * is already on the card.  Scan immediately instead of sleeping 250 ms. */
    if (__atomic_load_n(&s->active, __ATOMIC_ACQUIRE) == 0u) return;
    hlb_kv3(&lb, "hdf_wscan", "", 0u, 0u, 0u);
    hlb_flush(&lb); /* v4.4 diag: flush early so a mid-encode crash still logs wscan */

    char rel[64];
    uint64_t mt = 0u, sz = 0u;
    int have = 0;
    for (int i = 0; i < 12 && !have; ++i) {
        if (__atomic_load_n(&s->active, __ATOMIC_ACQUIRE) == 0u) return;
        if (hdf_scan_newest(s, rel, (int)sizeof(rel), &mt, &sz) == 0) {
            if (s->last_rel[0] == 0) {
                int k = 0;
                while (rel[k] && k < (int)sizeof(s->last_rel) - 1) { s->last_rel[k] = rel[k]; k++; }
                s->last_rel[k] = 0;
                s->last_mtime = mt;
                s->last_size = sz;
                hlb_kv3(&lb, "hdf_base2", s->last_rel, (uint32_t)mt, (uint32_t)sz, 0u);
                hlb_flush(&lb);
                return;
            }
            if (!hdf_cstr_eq(rel, s->last_rel) || hdf_dos_newer((uint32_t)mt, (uint32_t)s->last_mtime)) { have = 1; break; }
        }
        hdf_nanosleep_ms(30u);
    }
    if (!have) {
        s->frames_skip++;
        hlb_kv3(&lb, "hdf_none", s->last_rel, (uint32_t)mt, (uint32_t)sz, 0u);
        hlb_flush(&lb);
        return;
    }
    hlb_kv3(&lb, "hdf_wfound", rel, (uint32_t)sz, (uint32_t)mt, 0u);
    hlb_flush(&lb); /* v4.4 diag: flush after found so a read/encode crash still logs wfound */
    char full[128];
    if (hdf_make_full_path(s, rel, full, (int)sizeof(full)) <= 0) {
        s->frames_skip++;
        hlb_kv3(&lb, "hdf_path", rel, 0u, 0u, 0u);
        hlb_flush(&lb);
        return;
    }
    /* Wait until the directory size/timestamp is stable across two checks. */
    uint64_t sz2 = 0u, prev_sz = 0u;
    uint32_t st2 = 0u, prev_st = 0u;
    int stable = 0;
    for (int i = 0; i < 40; ++i) {
        if (__atomic_load_n(&s->active, __ATOMIC_ACQUIRE) == 0u) return;
        if (hdf_fsys_stat_path(full, &sz2, &st2, NULL) == 0) {
            if (i > 0 && sz2 == prev_sz && st2 == prev_st && sz2 >= 1024u &&
                sz2 <= HDF_MAX_BYTES) { stable = 1; break; }
            prev_sz = sz2;
            prev_st = st2;
        }
        hdf_nanosleep_ms(15u);
    }
    if (!stable) {
        s->frames_skip++;
        hlb_kv3(&lb, "hdf_unstable", rel, (uint32_t)prev_sz, prev_st, 0u);
        hlb_flush(&lb);
        return;
    }
    sz = sz2;
    uint32_t scan_ms = hdf_now_ms() - t0_mono;
    uint32_t t_read = hdf_now_ms();
    uint32_t in_len = (uint32_t)sz;
    hlb_kv3(&lb, "hdf_wread", rel, in_len, 0u, 0u);

    /* Read the whole JPEG through Fsys. */
    uint32_t ifh = 0u;
    int rc = hdf_fsys_open(full, &ifh, 1 /* read existing */);
    if (rc != 0) {
        s->frames_skip++;
        hlb_kv3(&lb, "hdf_openin", rel, (uint32_t)rc, in_len, 0u);
        hlb_flush(&lb);
        return;
    }
    uint32_t map_len = (in_len + 4095u) & ~4095u;
    uint8_t *in_map = (uint8_t *)hdf_mmap_anon(map_len);
    if (!in_map) {
        (void)hdf_fsys_close(ifh);
        s->frames_skip++;
        hlb_kv3(&lb, "hdf_mmapin", rel, in_len, 0u, 0u);
        hlb_flush(&lb);
        return;
    }
    uint32_t got = 0u;
    int rfail = 0;
    while (got < in_len) {
        if (__atomic_load_n(&s->active, __ATOMIC_ACQUIRE) == 0u) {
            (void)hdf_fsys_close(ifh);
            hdf_munmap_anon(in_map, map_len);
            return;
        }
        uint32_t take = in_len - got;
        if (take > 262144u) take = 262144u;
        int r = hdf_fsys_read(ifh, in_map + got, (int32_t)take);
        if (r <= 0 || (uint32_t)r > take) { rfail = 1; break; }
        got += (uint32_t)r;
    }
    (void)hdf_fsys_close(ifh);
    if (rfail || got != in_len) {
        hdf_munmap_anon(in_map, map_len);
        s->frames_skip++;
        hlb_kv3(&lb, "hdf_readin", rel, (uint32_t)got, rfail, 0u);
        hlb_flush(&lb);
        return;
    }
    if (in_map[in_len - 2] != 0xffu || in_map[in_len - 1] != 0xd9u) {
        hdf_munmap_anon(in_map, map_len);
        s->frames_skip++;
        hlb_kv3(&lb, "hdf_noeoi", rel, in_len, 0u, 0u);
        hlb_flush(&lb);
        return;
    }
    uint32_t read_ms = hdf_now_ms() - t_read;
    hlb_kv3(&lb, "hdf_wproc", rel, in_len, 0u, 0u);
    hlb_flush(&lb); /* v4.4 diag: flush before truncate so a mid-encode crash still logs wproc */

    /* v4.1: stream the HDF JPEG straight back over the original JPEG with
     * Fsys 0x0e (create/truncate+write). The original bytes stay in in_map and
     * are restored on any encode error, active=0 abort, short write or size
     * mismatch. Removes the old HDFTMP.TMP write + readback + second write. */
    uint32_t ofh = 0u;
    rc = hdf_fsys_open(full, &ofh, 0x0e /* create/truncate+write */);
    if (rc != 0) {
        hdf_munmap_anon(in_map, map_len);
        s->frames_skip++;
        hlb_kv3(&lb, "hdf_openout", rel, (uint32_t)rc, 0u, 0u);
        hlb_flush(&lb);
        return;
    }
    struct hdf_sink sk;
    sk.kind = 1; sk.fd = -1; sk.fh = ofh;
    uint32_t out_sz = 0u;
    uint32_t t_enc = hdf_now_ms();
    uint32_t enc_strength = __atomic_load_n(&s->strength, __ATOMIC_ACQUIRE);
    uint32_t enc_quality = __atomic_load_n(&s->quality, __ATOMIC_ACQUIRE);
    if (enc_strength < 1u || enc_strength > 3u) enc_strength = 2u;
    if (enc_quality < 60u || enc_quality > 99u) enc_quality = (uint32_t)HDF_DEFAULT_Q;
    uint32_t prof[4] = { 0u, 0u, 0u, 0u };
    struct hdf_pipe_prof pprof;
    rc = hdf_run_jpeg_to_fd(in_map, in_len, &sk, &out_sz,
                            &HDF_PRESETS[enc_strength], (int)enc_quality, &s->active, prof, &pprof);
    hlb_kv3(&lb, "hdf_wenc", rel, out_sz, (uint32_t)(-rc), hdf_now_ms() - t_enc);
    hlb_kv3(&lb, "hdf_wtime", rel, prof[0], prof[2], (prof[3] << 16) | (prof[1] & 0xffffu));
    uint32_t t_fl = hdf_now_ms();
    int fl = 0, cl = 0;
    if (rc == 0) {
        fl = hdf_fsys_flush(ofh);
        cl = hdf_fsys_close(ofh);
        ofh = 0u;
    } else {
        (void)hdf_fsys_close(ofh);
        ofh = 0u;
    }
    uint32_t fl_ms = hdf_now_ms() - t_fl;
    hdf_log_pipe_prof(&lb, &pprof, scan_ms, read_ms, fl_ms);
    uint64_t out_chk = 0u;
    uint32_t out_stamp = 0u;
    int owrc = rc;
    if (owrc == 0) {
        if (fl != 0 || cl != 0) owrc = -30;
        else if (hdf_fsys_stat_path(full, &out_chk, &out_stamp, NULL) != 0 ||
                 out_chk != (uint64_t)out_sz) owrc = -31;
    }
    if (owrc != 0) {
        /* Original was truncated by 0x0e: put the saved original bytes back. */
        int rrc = 0;
        uint32_t rh = 0u;
        if (hdf_fsys_open(full, &rh, 0x0e) != 0) {
            rrc = -40;
        } else {
            uint32_t pos = 0u;
            while (pos < in_len) {
                uint32_t take = in_len - pos;
                if (take > 65536u) take = 65536u;
                if (hdf_fsys_write_all(rh, in_map + pos, take) != 0) {
                    rrc = -41;
                    break;
                }
                pos += take;
            }
            int rfl = hdf_fsys_flush(rh);
            int rcl = hdf_fsys_close(rh);
            if (rrc == 0 && (rfl != 0 || rcl != 0)) rrc = -42;
            uint64_t rs = 0u;
            uint32_t rst = 0u;
            if (rrc == 0 &&
                (hdf_fsys_stat_path(full, &rs, &rst, NULL) != 0 ||
                 rs != (uint64_t)in_len)) {
                rrc = -43;
            }
        }
        hdf_munmap_anon(in_map, map_len);
        s->frames_skip++;
        s->last_reason = (uint32_t)(-owrc);
        hlb_kv3(&lb, "hdf_owfail", rel, (uint32_t)(-owrc), out_sz, (uint32_t)(-rrc));
        hlb_flush(&lb);
        return;
    }
    s->frames_ok++;
    s->last_wh = (uint32_t)(enc_quality << 16) | (enc_strength << 8);
    s->last_in = in_len;
    s->last_out = out_sz;
    uint32_t ms = hdf_now_ms() - t0_mono;
    s->last_ms = ms;
    int k = 0;
    while (rel[k] && k < (int)sizeof(s->last_rel) - 1) { s->last_rel[k] = rel[k]; k++; }
    s->last_rel[k] = 0;
    uint64_t nsz = 0u; uint32_t nst = 0u;
    if (hdf_fsys_stat_path(full, &nsz, &nst, NULL) == 0) {
        s->last_mtime = (uint64_t)nst;
        s->last_size = nsz;
    } else {
        s->last_mtime = mt;
        s->last_size = (uint64_t)out_sz;
    }
    hlb_kv3(&lb, "hdf_ok", rel, in_len, out_sz, ms);
    hlb_flush(&lb);
    hdf_munmap_anon(in_map, map_len);
}

static void hdf_worker_loop(void *arg) {
    (void)arg;
    struct hdf_state *s = HDF_BSS;
#ifndef HDF_HOST_MOCK
    hdf_worker_demote(s);
#endif
    __atomic_store_n(&s->worker_alive, 1, __ATOMIC_RELEASE);
#ifndef HDF_HOST_MOCK
    uint32_t wtid = (uint32_t)sc3(224 /* gettid */, 0, 0, 0);
#else
    uint32_t wtid = 0u;
#endif
    hdf_log_kv3("hdf_wgo", "", wtid, s->pthread_base, 0u);
    for (;;) {
        if (__atomic_load_n(&s->active, __ATOMIC_ACQUIRE) == 0u) break;
        int w = __atomic_load_n(&s->wake, __ATOMIC_ACQUIRE);
        if (w != 0) {
            __atomic_store_n(&s->wake, 0, __ATOMIC_RELEASE);
            hdf_process_newest(s);
            continue;
        }
        hdf_futex_wait(&s->wake, 0);
    }
    __atomic_store_n(&s->worker_alive, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s->worker_exited, 0, __ATOMIC_RELEASE);
    hdf_futex_wake(&s->worker_alive, 1);
}

#ifndef HDF_HOST_MOCK
/* Drop-in replacement for the old raw-clone hdf_spawn_thread: same call shape, but the
 * worker is a real pthread with its own TLS/TCB and a 256 KiB stack.  Returns +pthread_t
 * (or 1) on success, negative error code on failure. */
int hdf_spawn_thread(void *stack_top, void (*fn)(void *), void *arg, uint32_t *ctid) {
    (void)stack_top; (void)ctid;
    struct hdf_state *s = HDF_BSS;
    int pr = hdf_pthread_resolve(s);
    if (pr != 0) return pr;
    uintptr_t base = (uintptr_t)s->pthread_base;
    hdf_pth_attr_init_fn attr_init = (hdf_pth_attr_init_fn)(base + HDF_PTH_OFF_ATTR_INIT);
    hdf_pth_setstack_fn setstack = (hdf_pth_setstack_fn)(base + HDF_PTH_OFF_SETSTACK);
    hdf_pth_setdetach_fn setdetach = (hdf_pth_setdetach_fn)(base + HDF_PTH_OFF_SETDETACH);
    hdf_pth_create_fn create = (hdf_pth_create_fn)(base + HDF_PTH_OFF_CREATE);
    uint8_t attr[64] __attribute__((aligned(8)));
    hdf_zero_bytes(attr, (uint32_t)sizeof(attr));
    int rc = attr_init(attr);
    if (rc != 0) return -40;
    rc = setstack(attr, HDF_WORKER_STACK);
    if (rc != 0) return -41;
    rc = setdetach(attr, 1 /* PTHREAD_CREATE_DETACHED */);
    if (rc != 0) return -42;
    uint32_t tid = 0u;
    rc = create(&tid, attr, (void *(*)(void *))(uintptr_t)fn, arg);
    if (rc != 0) return -rc;
    s->worker_tid = tid;
    return tid ? (int)tid : 1;
}
#endif /* !HDF_HOST_MOCK */

__attribute__((visibility("default"), used))
int hdf_hook_write_still(void *this_ptr, void *param, uint8_t *still_info, uint32_t flags) {
    /* Let the camera save the stock JPEG first. Never do image work here. */
    int rc = hdf_orig_write_still(this_ptr, param, still_info, flags);
    struct hdf_state *s = HDF_BSS;
    if (__atomic_load_n(&s->magic, __ATOMIC_ACQUIRE) == HDF_MAGIC &&
        __atomic_load_n(&s->active, __ATOMIC_ACQUIRE) != 0u) {
        __atomic_store_n(&s->wake, 1, __ATOMIC_RELEASE);
        hdf_futex_wake(&s->wake, 1);
    }
    return rc;
}

__attribute__((visibility("default"), used))
void hdf_on(int on) {
    (void)on;
    struct hdf_state *s = HDF_BSS;
    if (__atomic_load_n(&s->magic, __ATOMIC_ACQUIRE) != HDF_MAGIC) {
        s->strength = 2u;
        s->quality = (uint32_t)HDF_DEFAULT_Q;
        s->frames_ok = 0u;
        s->frames_skip = 0u;
        s->last_rel[0] = 0;
        s->last_mtime = 0u;
        s->last_size = 0u;
        __atomic_store_n(&s->magic, HDF_MAGIC, __ATOMIC_RELEASE);
    }
    int ir = hdf_fsys_init(s);
    if (s->fsys_ready) {
        hdf_load_cfg(s);
        hdf_scan_and_log(s);
    } else {
        hdf_log_kv3("hdf_initfail", "", (uint32_t)(-ir), 0u, 0u);
    }
    /* Mods-menu SMNU selection overrides HDF.cfg strength/quality (loader syncs before on()). */
    uint32_t ui_st = hdf_ui_strength(s);
    if (ui_st) s->strength = ui_st;
    uint32_t ui_q = hdf_ui_quality(s);
    if (ui_q) s->quality = ui_q;
    /* If a previous OFF timed out while the worker was still finishing, let it
     * exit now before deciding whether a new worker is needed. */
    if (__atomic_load_n(&s->worker_exited, __ATOMIC_ACQUIRE) != 0) {
        __atomic_store_n(&s->active, 0u, __ATOMIC_RELEASE);
        __atomic_store_n(&s->wake, 1, __ATOMIC_RELEASE);
        hdf_futex_wake(&s->wake, 1);
        for (int i = 0; i < 150 && __atomic_load_n(&s->worker_exited, __ATOMIC_ACQUIRE) != 0; ++i)
            hdf_nanosleep_ms(20u);
    }

    __atomic_store_n(&s->active, 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&s->wake, 0, __ATOMIC_RELEASE);

    if (__atomic_load_n(&s->worker_exited, __ATOMIC_ACQUIRE) == 0) {
        __atomic_store_n(&s->worker_alive, 0, __ATOMIC_RELEASE);
        int tid = hdf_spawn_thread(0, hdf_worker_loop, 0, (uint32_t *)&s->worker_exited);
        if (tid <= 0) {
            s->last_reason = (uint32_t)(-tid);
            hdf_log_kv3("hdf_spawnfail", "", (uint32_t)(-tid), s->pthread_base, 0u);
        } else {
            __atomic_store_n(&s->worker_exited, 1, __ATOMIC_RELEASE);
            s->worker_tid = (uint32_t)tid;
            hdf_log_kv3("hdf_spawned", "", (uint32_t)tid, s->pthread_base, 0u);
        }
    } else {
        hdf_log_kv3("hdf_workerbusy", "", 0u, 0u, 0u);
    }
    hdf_lbuf_t l;
    l.n = 0;
    hl_str(&l, "hdf_on st=");
    hl_hex(&l, s->strength, 2);
    hl_str(&l, " q=");
    hl_hex(&l, s->quality, 2);
    hl_str(&l, " root=");
    hl_str(&l, s->sd_root[0] ? s->sd_root : "none");
    hl_ch(&l, '\n');
    hdf_log(l.b, l.n);
}

/* Called by the Mods menu core as hdf_cfg(2) after it wrote new SMNU option indices
 * into HDF->ui_strength / HDF->ui_quality while the mod is enabled. */
__attribute__((visibility("default"), used))
int hdf_cfg(int reason) {
    if (reason != 2) return 0;
    struct hdf_state *s = HDF_BSS;
    if (__atomic_load_n(&s->magic, __ATOMIC_ACQUIRE) != HDF_MAGIC) return 0;
    uint32_t st = hdf_ui_strength(s);
    if (st) __atomic_store_n(&s->strength, st, __ATOMIC_RELEASE);
    uint32_t q = hdf_ui_quality(s);
    if (q) __atomic_store_n(&s->quality, q, __ATOMIC_RELEASE);
    hdf_lbuf_t l;
    l.n = 0;
    hl_str(&l, "hdf_ui st=");
    hl_hex(&l, s->strength, 2);
    hl_str(&l, " q=");
    hl_hex(&l, s->quality, 2);
    hl_ch(&l, '\n');
    hdf_log(l.b, l.n);
    return 0;
}

__attribute__((visibility("default"), used))
void hdf_off(int on) {
    (void)on;
    struct hdf_state *s = HDF_BSS;
    __atomic_store_n(&s->active, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&s->wake, 1, __ATOMIC_RELEASE);
    hdf_futex_wake(&s->wake, 1);
    int waited = 0;
    while (__atomic_load_n(&s->worker_exited, __ATOMIC_ACQUIRE) != 0 && waited < 5000) {
        hdf_nanosleep_ms(20u);
        waited += 20;
    }
    uint32_t alive = (uint32_t)__atomic_load_n(&s->worker_alive, __ATOMIC_ACQUIRE);
    uint32_t exited = (uint32_t)__atomic_load_n(&s->worker_exited, __ATOMIC_ACQUIRE);
    hdf_lbuf_t l;
    l.n = 0;
    hl_str(&l, "hdf_off ok=");
    hl_hex(&l, s->frames_ok, 4);
    hl_str(&l, " skip=");
    hl_hex(&l, s->frames_skip, 4);
    hl_str(&l, " wait=");
    hl_hex(&l, (uint32_t)waited, 4);
    hl_str(&l, " alive=");
    hl_hex(&l, alive, 2);
    hl_str(&l, " exiting=");
    hl_hex(&l, exited, 2);
    hl_ch(&l, '\n');
    hdf_log(l.b, l.n);
}
#endif /* !HDF_HOST_TEST */

#ifdef HDF_HOST_TEST
int main(int argc, char **argv) {
    if (argc >= 5 && strcmp(argv[1], "file") == 0) {
        int strength = atoi(argv[4]);
        if (strength < 1 || strength > 3) strength = 2;
        int quality = (argc > 5) ? atoi(argv[5]) : HDF_DEFAULT_Q;
        int infd = open(argv[2], O_RDONLY);
        if (infd < 0) { perror("open in"); return 1; }
        off_t sz = lseek(infd, 0, SEEK_END);
        if (sz <= 0 || sz > (off_t)HDF_MAX_BYTES) { close(infd); return 1; }
        lseek(infd, 0, SEEK_SET);
        uint8_t *buf = (uint8_t *)mmap(NULL, (size_t)sz, PROT_READ, MAP_PRIVATE, infd, 0);
        if (buf == MAP_FAILED) { perror("mmap"); close(infd); return 1; }
        int outfd = open(argv[3], O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (outfd < 0) { perror("open out"); munmap(buf, (size_t)sz); close(infd); return 1; }
        uint32_t t0 = hdf_now_ms();
        uint32_t out_sz = 0u;
        struct hdf_sink sk;
        sk.kind = 0; sk.fd = outfd; sk.fh = 0u;
        uint32_t prof[4] = { 0u, 0u, 0u, 0u };
        struct hdf_pipe_prof pprof;
        int rc = hdf_run_jpeg_to_fd(buf, (uint32_t)sz, &sk, &out_sz,
                                    &HDF_PRESETS[strength], quality, NULL, prof, &pprof);
        uint32_t dt = hdf_now_ms() - t0;
        close(outfd);
        munmap(buf, (size_t)sz);
        close(infd);
        fprintf(stderr, "rc=%d in=%ld out=%u ms=%u p1=%u fld=%u wr=%u wrcnt=%u blur=%u enc=%u\n",
                rc, (long)sz, out_sz, dt, prof[0], prof[1], prof[2], prof[3], g_blur_ms, g_enc_ms);
        fprintf(stderr, "io: p1=%u fld=%u join=%u wr=%u (ms)\n",
                pprof.p1_ms, pprof.fld_ms, pprof.join_us / 1000u, pprof.wr_us / 1000u);
        fprintf(stderr, "prod: wall=%u beg=%u dec=%u wait=%u wake=%u rows=%u s_ent=%u s_idct=%u s_blk=%u s_iblk=%u\n",
                pprof.prod_wall_us / 1000u, pprof.prod_begin_us / 1000u, pprof.prod_dec_us / 1000u,
                pprof.prod_wait_us / 1000u, pprof.prod_wake_us / 1000u,
                pprof.prod_rows, pprof.prod_s_ent_us, pprof.prod_s_idct_us,
                pprof.prod_s_blk, pprof.prod_s_iblk);
        for (int b = 0; b < HDF_ENC_BANDS; ++b) {
            const struct hdf_band_prof *bp = &pprof.b[b];
            fprintf(stderr, "w%d: wall=%u wait=%u idct=%u by=%u bc=%u enc=%u fin=%u rows=%u s_fdct=%u s_qh=%u s_blk=%u\n",
                    b, bp->wall_us / 1000u, bp->wait_us / 1000u, bp->idct_us / 1000u,
                    bp->blur_y_us / 1000u, bp->blur_c_us / 1000u, bp->enc_us / 1000u, bp->fin_us / 1000u,
                    bp->rows, bp->s_fdct_us, bp->s_qh_us, bp->s_blk);
        }
        return rc == 0 ? 0 : 1;
    }
    if (argc < 4) {
        fprintf(stderr, "usage: %s in.jpg out.jpg strength[1..3] [quality]\n", argv[0]);
        fprintf(stderr, "       %s file in.jpg out.jpg strength[1..3] [quality]\n", argv[0]);
        return 2;
    }
    int strength = atoi(argv[3]);
    if (strength < 1 || strength > 3) strength = 2;
    int quality = (argc > 4) ? atoi(argv[4]) : HDF_DEFAULT_Q;
    int tight = (argc > 5) ? atoi(argv[5]) : 0; /* 1 = cap == size, like the camera in-place case */

    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror("open in"); return 1; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return 1; }
    uint32_t cap = tight ? (uint32_t)sz : (uint32_t)sz * 3u;
    uint8_t *buf = (uint8_t *)malloc(cap);
    if (!buf) { fclose(f); return 1; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); free(buf); return 1; }
    fclose(f);

    uint32_t new_size = (uint32_t)sz;
    uint32_t t0 = hdf_now_ms();
    int rc = hdf_run_jpeg(buf, (uint32_t)sz, cap, &new_size, &HDF_PRESETS[strength], quality);
    uint32_t dt = hdf_now_ms() - t0;
    fprintf(stderr, "rc=%d in=%ld out=%u ms=%u\n", rc, sz, new_size, dt);
    if (rc != 0) { free(buf); return 1; }

    FILE *o = fopen(argv[2], "wb");
    if (!o) { perror("open out"); free(buf); return 1; }
    fwrite(buf, 1, new_size, o);
    fclose(o);
    free(buf);
    return 0;
}
#endif
