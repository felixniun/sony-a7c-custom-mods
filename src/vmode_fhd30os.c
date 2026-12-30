/* MIT License - See NOTICE in src/mods/vmode_fhd30os/
 * VModeFHD30OS.mod v12.2 -- Hardened RAM-only SMOD v2 action mod for Sony ILCE-7C FW 2.00.
 *
 * Strictly 30p (NTSC) / 25p (PAL) oversampled 1080p (FF 5K/6K & APS-C 4K) + H/V Balanced Luma Filter:
 *   - Removes 0x0393F182 (non-30p/24p branch 0x0393F11C hit by 60p/50p, which forced m26 29.97p and froze 60p!)
 *     and removes 0x0393EF44 (24p APS-C). Only 0x0393EF90 ([r3,#28]==2, 30p NTSC / 25p PAL) is patched.
 *   - Action mode (SMOD_V2_FLAG_ACTION, off_off=0, default OFF) + FSL1 live status bar (__smod_bss[0..63]).
 *   - Toggle state is derived purely from live RAM bytes (all_old -> patch ON, all_new -> restore OFF).
 *   - Strict fail-closed pure-RAM guard order (ZERO MMIO reads, works on both NTSC and PAL bodies):
 *       1. ORIL v4 header check (PA 0x035C6000).
 *       2. MODE_PA check (PA 0x0428DD24 in the 8 verified FF photo live-view IDs).
 *       3. RO probe of all 41 halfwords across the 2 av-cam pages (refuses partial/foreign bytes).
 *       4. RW 16-bit aligned write + dsb + full readback verification + rollback on mismatch.
 *   - Default build emits ZERO /tmp_bt or /tmp logs. Optional -DDEBUG_LOG writes strictly capped at 8 KiB
 *     under /tmp_bt/mods/vmode_fhd30os.log (never falls back to persistent eMMC /tmp).
 *   - Zero flash writes, zero Backup.bin writes, zero SMOD hooks, zero GOT slots.
 */
#include <stdint.h>

#ifndef A7C_TR
#ifdef A7C_LANG_EN
#define A7C_TR(zh, en) en
#else
#define A7C_TR(zh, en) zh
#endif
#endif

#define NR_WRITE   4
#define NR_OPEN    5
#define NR_CLOSE   6
#define NR_LSEEK   19
#define NR_MUNMAP  91
#define NR_MMAP2   192

#define SEEK_END              2
#define O_RDWR_SYNC           (2 | 0x101000)
#define O_WRONLY_CREAT_APPEND 0x441
#define PROT_R                1
#define PROT_RW               3
#define MAP_SHARED            1

#define PAGE_MASK_4K 0xFFFFF000u
#define PAGE_SIZE_4K 0x1000u

#define PA_AVCAM_HDR 0x035C6000u
#define PA_MODE      0x0428DD24u

#define HDR_0   0xEA00000Au
#define HDR_4   0x4C49524Fu /* "ORIL" */
#define HDR_8   0x00000004u
#define HDR_184 0x64587400u
#define HDR_188 0x000CA5C0u

#define NUM_PAGES       2u
#define NUM_PATCHES     41u
#define VM_FSL1_MAGIC   0x46534C31u /* "FSL1" */
#define VM_LOG_MAX_B    8192u

typedef struct {
    uint16_t off;
    uint8_t  page_id;
    uint8_t  size;
    uint16_t old_val;
    uint16_t new_val;
} Patch16;

struct vmode_bss {
    uint32_t status_magic;    /* +0x00: 0x46534C31 ("FSL1") */
    char     status_text[16]; /* +0x04..+0x13: UTF-8 <= 15 B + NUL */
    uint32_t active;          /* +0x14: diagnostic only */
    uint32_t log_capped;      /* +0x18: DEBUG_LOG 8 KiB cap flag */
    int32_t  last_rc;         /* +0x1C */
    uint32_t calls;           /* +0x20 */
    uint32_t reserved[7];     /* +0x24..+0x3F */
};
_Static_assert(sizeof(struct vmode_bss) == 64u, "vmode_bss must be 64 bytes");

extern uint8_t __smod_bss[] __attribute__((visibility("hidden")));
#define VM_BSS ((volatile struct vmode_bss *)__smod_bss)

static const uint32_t k_pages[NUM_PAGES] = {
    0x0393f000u, /* 0: ModeControl.cpp 0x0393EF90 (30p NTSC / 25p PAL ONLY) */
    0x0393c000u, /* 1: Movie sequence RCH+RCV filter init (0x0393c12a..0x0393c177) */
};

static const Patch16 k_patches[NUM_PATCHES] = {
    /* 0..1: ModeControl.cpp 0x0393EF90 ([r3,#28]==2: 30p NTSC / 25p PAL ONLY).
     * 0x0393EF44 (24p APS-C), 0x0393EF1E (24p FF), and 0x0393F182 (0x0393F11C default/60p/50p)
     * are ALL left 100% stock so 60p/50p/24p/120p/4K never hit a mismatched sensor mode! */
    { 0x00eu, 0u, 2u, 0xd10au, 0xbf00u }, /* 0x0393F00E: FF 30p->m26(5K) / PAL 25p->m27(6K) */
    { 0x056u, 0u, 2u, 0xd111u, 0xbf00u }, /* 0x0393F056: APS-C 30p/25p->m24(4K) */
    /* 2..40: Movie sequence filter init 0x0393c12a..0x0393c177 (78 bytes in-place):
     *   if (*(uint8_t*)(r4 + 335) <= 7) {           // 1080p (width <= 2047)
     *       *(uint32_t*)(r4 + 2140) = 0;            // filter_mode = AUTO
     *       *(int16_t*) (r4 + 2144) = -34;          // Y_H = -34 (+34% Luma H passband)
     *       *(int16_t*) (r4 + 2146) = -7;           // Y_V = -7  (+7%  Luma V passband)
     *       *(uint32_t*)(r4 + 2148) = 0;            // C_H = C_V = 0 (full Chroma LPF)
     *   } else {                                    // 4K (> 2047): 100% stock Sony logic
     *       ...
     *   }
     */
    { 0x12au, 1u, 2u, 0xb288u, 0xf604u },
    { 0x12cu, 1u, 2u, 0x280bu, 0x005cu },
    { 0x12eu, 1u, 2u, 0xd80fu, 0xf894u },
    { 0x130u, 1u, 2u, 0xb209u, 0x214fu },
    { 0x132u, 1u, 2u, 0xf640u, 0x2a07u },
    { 0x134u, 1u, 2u, 0x6009u, 0xd808u },
    { 0x136u, 1u, 2u, 0x408au, 0x6003u },
    { 0x138u, 1u, 2u, 0xea02u, 0x6083u },
    { 0x13au, 1u, 2u, 0x0000u, 0xf06fu },
    { 0x13cu, 1u, 2u, 0xb140u, 0x0221u },
    { 0x13eu, 1u, 2u, 0xf8c4u, 0x8082u },
    { 0x140u, 1u, 2u, 0x385cu, 0xf06fu },
    { 0x142u, 1u, 2u, 0xf8a4u, 0x0206u },
    { 0x144u, 1u, 2u, 0x3860u, 0x80c2u },
    { 0x146u, 1u, 2u, 0xf8a4u, 0xe017u },
    { 0x148u, 1u, 2u, 0x3862u, 0xb28au },
    { 0x14au, 1u, 2u, 0xf8a4u, 0x2a0bu },
    { 0x14cu, 1u, 2u, 0x3864u, 0xd80au },
    { 0x14eu, 1u, 2u, 0xe011u, 0xb209u },
    { 0x150u, 1u, 2u, 0x6cebu, 0x2201u },
    { 0x152u, 1u, 2u, 0x7e1au, 0x408au },
    { 0x154u, 1u, 2u, 0xf8b3u, 0xf640u },
    { 0x156u, 1u, 2u, 0xe012u, 0x6109u },
    { 0x158u, 1u, 2u, 0x3a00u, 0x420au },
    { 0x15au, 1u, 2u, 0x8a98u, 0xd003u },
    { 0x15cu, 1u, 2u, 0xbf18u, 0x6003u },
    { 0x15eu, 1u, 2u, 0x2201u, 0x6043u },
    { 0x160u, 1u, 2u, 0xf8c4u, 0x6083u },
    { 0x162u, 1u, 2u, 0x285cu, 0xe009u },
    { 0x164u, 1u, 2u, 0x8a1au, 0x6cebu },
    { 0x166u, 1u, 2u, 0x8adbu, 0x7e1au },
    { 0x168u, 1u, 2u, 0xf8a4u, 0x2a00u },
    { 0x16au, 1u, 2u, 0xe862u, 0xbf18u },
    { 0x16cu, 1u, 2u, 0xf8a4u, 0x2201u },
    { 0x16eu, 1u, 2u, 0x2860u, 0x6002u },
    { 0x170u, 1u, 2u, 0xf8a4u, 0x6919u },
    { 0x172u, 1u, 2u, 0x0864u, 0x695au },
    { 0x174u, 1u, 2u, 0xf8a4u, 0x6041u },
    { 0x176u, 1u, 2u, 0x3866u, 0x6082u },
};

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
    __asm__ volatile("svc #0" : "+r"(r0)
                     : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r7)
                     : "memory");
    return r0;
}

static int is_err(long r) { return (unsigned long)r >= 0xFFFFF001UL; }
static void dsb_sy(void) { __asm__ volatile("dsb" ::: "memory"); }

static volatile uint8_t *map_page(long fd, uint32_t pa, int rw) {
    long p = sc6(NR_MMAP2, 0, (long)PAGE_SIZE_4K, rw ? PROT_RW : PROT_R,
                 MAP_SHARED, fd, (long)(pa >> 12));
    return is_err(p) ? (volatile uint8_t *)0 : (volatile uint8_t *)p;
}

static void unmap_page(volatile uint8_t *p) {
    if (p) (void)sc3(NR_MUNMAP, (long)p, (long)PAGE_SIZE_4K, 0);
}

#ifdef DEBUG_LOG
static void log_line(const char *tag, uint32_t a, uint32_t b) {
    if (VM_BSS->log_capped) return;
    char buf[48];
    int n = 0;
    while (tag[n] && n < 16) { buf[n] = tag[n]; n++; }
    for (int w = 0; w < 2; w++) {
        uint32_t v = w ? b : a;
        buf[n++] = ' ';
        for (int sh = 28; sh >= 0; sh -= 4) {
            unsigned d = (v >> sh) & 0xfu;
            buf[n++] = (char)(d < 10u ? '0' + d : 'a' + d - 10u);
        }
    }
    buf[n++] = '\n';
    long fd = sc3(NR_OPEN, (long)"/tmp_bt/mods/vmode_fhd30os.log", O_WRONLY_CREAT_APPEND, 0644);
    if (!is_err(fd)) {
        long sz = sc3(NR_LSEEK, fd, 0, SEEK_END);
        if (sz < 0 || (uint32_t)sz > VM_LOG_MAX_B || (uint32_t)n > VM_LOG_MAX_B - (uint32_t)sz) {
            VM_BSS->log_capped = 1u;
        } else {
            (void)sc3(NR_WRITE, fd, (long)buf, n);
        }
        (void)sc3(NR_CLOSE, fd, 0, 0);
    }
}
#else
static void log_line(const char *tag, uint32_t a, uint32_t b) {
    (void)tag; (void)a; (void)b;
}
#endif

static uint32_t utf8_copy_bounded(char *dst, uint32_t cap, const char *src) {
    uint32_t pos = 0u, i = 0u;
    if (cap == 0u) return 0u;
    while (src[i]) {
        uint8_t b0 = (uint8_t)src[i];
        uint32_t clen = 0u;
        if (b0 < 0x80u) clen = 1u;
        else if (b0 >= 0xC2u && b0 <= 0xDFu) clen = 2u;
        else if (b0 >= 0xE0u && b0 <= 0xEFu) clen = 3u;
        else if (b0 >= 0xF0u && b0 <= 0xF4u) clen = 4u;
        else break;
        int valid = 1;
        for (uint32_t k = 1u; k < clen; k++) {
            uint8_t bk = (uint8_t)src[i + k];
            if ((bk & 0xC0u) != 0x80u) { valid = 0; break; }
        }
        if (!valid) break;
        if (pos + clen >= cap) break;
        for (uint32_t k = 0u; k < clen; k++) dst[pos++] = src[i + k];
        i += clen;
    }
    for (uint32_t k = pos; k < cap; k++) dst[k] = '\0';
    return pos;
}

static void set_status(const char *s) {
    char tmp[16];
    (void)utf8_copy_bounded(tmp, 16u, s);
    for (uint32_t i = 0u; i < 16u; i++) VM_BSS->status_text[i] = tmp[i];
    __asm__ volatile("" ::: "memory");
    VM_BSS->status_magic = VM_FSL1_MAGIC;
}

static char hex_nibble(uint32_t v) {
    v &= 0xFu;
    return (char)(v < 10u ? ('0' + v) : ('a' + (v - 10u)));
}

static void set_status_hex2(const char *prefix, uint32_t v) {
    char tmp[16];
    uint32_t i = 0u;
    while (prefix[i] && i < 13u) { tmp[i] = prefix[i]; i++; }
    tmp[i++] = hex_nibble(v >> 4);
    tmp[i++] = hex_nibble(v);
    tmp[i] = '\0';
    set_status(tmp);
}

static void set_status_val_err(uint32_t idx, uint32_t v) {
    char tmp[16];
    tmp[0] = 'V';
    tmp[1] = hex_nibble(idx >> 4);
    tmp[2] = hex_nibble(idx);
    tmp[3] = ' ';
    tmp[4] = hex_nibble(v >> 12);
    tmp[5] = hex_nibble(v >> 8);
    tmp[6] = hex_nibble(v >> 4);
    tmp[7] = hex_nibble(v);
    tmp[8] = '\0';
    set_status(tmp);
}

static uint16_t rd_u16(const volatile uint8_t *base, uint32_t off) {
    return *(const volatile uint16_t *)(base + off);
}

static void wr_u16(volatile uint8_t *base, uint32_t off, uint16_t v) {
    *(volatile uint16_t *)(base + off) = v;
}

static int is_ff_photo_mode(uint32_t m) {
    return m == 0x01u || m == 0x03u || m == 0x08u || m == 0x0au ||
           m == 0x12u || m == 0x55u || m == 0x66u || m == 0xa8u;
}

static int is_apsc_photo_mode(uint32_t m) {
    return m == 0x30u || m == 0x31u || m == 0x36u || m == 0x3fu ||
           m == 0x57u || m == 0x58u || m == 0x67u || m == 0xa9u;
}

static int header_ok(long fd) {
    volatile uint8_t *m = map_page(fd, PA_AVCAM_HDR, 0);
    if (!m) return 0;
    const volatile uint32_t *h = (const volatile uint32_t *)m;
    int ok = h[0] == HDR_0 && h[1] == HDR_4 && h[2] == HDR_8 &&
             h[184u / 4u] == HDR_184 && h[188u / 4u] == HDR_188;
    unmap_page(m);
    return ok;
}

static int mode_ok_fd(long fd, uint32_t *mode_out) {
    volatile uint8_t *m = map_page(fd, PA_MODE & PAGE_MASK_4K, 0);
    if (!m) return 0;
    *mode_out = *(const volatile uint32_t *)(m + (PA_MODE & 0xFFFu));
    unmap_page(m);
    return is_ff_photo_mode(*mode_out);
}

enum vm_state {
    VM_ST_STOCK = 0,
    VM_ST_PATCHED = 1,
    VM_ST_PARTIAL = 2,
    VM_ST_FOREIGN = 3
};

struct vm_probe {
    enum vm_state state;
    uint32_t bad_idx;
    uint32_t bad_val;
};

static int probe_ro(long fd, struct vm_probe *pr) {
    volatile uint8_t *maps[NUM_PAGES];
    for (uint32_t p = 0u; p < NUM_PAGES; p++) maps[p] = (volatile uint8_t *)0;

    for (uint32_t p = 0u; p < NUM_PAGES; p++) {
        maps[p] = map_page(fd, k_pages[p], 0);
        if (!maps[p]) {
            for (uint32_t q = 0u; q < p; q++) unmap_page(maps[q]);
            return -3;
        }
    }

    uint32_t all_old = 1u, all_new = 1u, has_foreign = 0u;
    pr->bad_idx = 0u;
    pr->bad_val = 0u;

    for (uint32_t i = 0u; i < NUM_PATCHES; i++) {
        uint16_t v = rd_u16(maps[k_patches[i].page_id], k_patches[i].off);
        if (v != k_patches[i].old_val && v != k_patches[i].new_val) {
            if (!has_foreign) {
                has_foreign = 1u;
                pr->bad_idx = i;
                pr->bad_val = v;
            }
            all_old = 0u;
            all_new = 0u;
        } else {
            if (v != k_patches[i].old_val) all_old = 0u;
            if (v != k_patches[i].new_val) all_new = 0u;
        }
    }

    for (uint32_t p = 0u; p < NUM_PAGES; p++) unmap_page(maps[p]);

    if (has_foreign) pr->state = VM_ST_FOREIGN;
    else if (all_old) pr->state = VM_ST_STOCK;
    else if (all_new) pr->state = VM_ST_PATCHED;
    else pr->state = VM_ST_PARTIAL;
    return 0;
}

static int apply_rw(long fd, int enable) {
    volatile uint8_t *maps[NUM_PAGES];
    uint16_t saved[NUM_PATCHES];
    for (uint32_t p = 0u; p < NUM_PAGES; p++) maps[p] = (volatile uint8_t *)0;

    for (uint32_t p = 0u; p < NUM_PAGES; p++) {
        maps[p] = map_page(fd, k_pages[p], 1);
        if (!maps[p]) {
            for (uint32_t q = 0u; q < p; q++) unmap_page(maps[q]);
            return -3;
        }
    }

    for (uint32_t i = 0u; i < NUM_PATCHES; i++) {
        uint16_t v = rd_u16(maps[k_patches[i].page_id], k_patches[i].off);
        saved[i] = v;
        if (v != k_patches[i].old_val && v != k_patches[i].new_val) {
            for (uint32_t p = 0u; p < NUM_PAGES; p++) unmap_page(maps[p]);
            return -6;
        }
    }

    for (uint32_t i = 0u; i < NUM_PATCHES; i++) {
        uint16_t want = enable ? k_patches[i].new_val : k_patches[i].old_val;
        wr_u16(maps[k_patches[i].page_id], k_patches[i].off, want);
    }
    dsb_sy();

    int ok = 1;
    for (uint32_t i = 0u; i < NUM_PATCHES; i++) {
        uint16_t want = enable ? k_patches[i].new_val : k_patches[i].old_val;
        if (rd_u16(maps[k_patches[i].page_id], k_patches[i].off) != want) {
            ok = 0;
            break;
        }
    }

    if (!ok) {
        for (uint32_t i = 0u; i < NUM_PATCHES; i++) {
            wr_u16(maps[k_patches[i].page_id], k_patches[i].off, saved[i]);
        }
        dsb_sy();
    }

    for (uint32_t p = 0u; p < NUM_PAGES; p++) unmap_page(maps[p]);
    return ok ? 0 : -8;
}

static int vmode_toggle_action(int req_on) {
    struct vm_probe pr;
    int rc = 0;

    long fd = sc3(NR_OPEN, (long)"/dev/mem", O_RDWR_SYNC, 0);
    if (is_err(fd)) {
        set_status(A7C_TR("系统错误", "Sys Err"));
        VM_BSS->last_rc = -1;
        VM_BSS->calls++;
        return -1;
    }

    /* 1. Pure RAM: verify av-cam ORIL header (zero MMIO). */
    if (!header_ok(fd)) {
        log_line("err_hdr", 0u, 0u);
        set_status(A7C_TR("固件不匹配", "FW Mismatch"));
        rc = -2;
        goto out;
    }

    /* 2. Pure RAM: verify FF photo live-view mode (PA 0x0428DD24). Works on both NTSC & PAL. */
    {
        uint32_t mv = 0u;
        if (!mode_ok_fd(fd, &mv)) {
            log_line("mode_ref", mv, 0u);
            if (probe_ro(fd, &pr) == 0) {
                if (pr.state == VM_ST_PATCHED)
                    set_status_hex2(A7C_TR("需P关 ", "PhotoOff "), mv);
                else if (pr.state == VM_ST_FOREIGN)
                    set_status_val_err(pr.bad_idx, pr.bad_val);
                else if (is_apsc_photo_mode(mv))
                    set_status_hex2(A7C_TR("需全幅 ", "Need FF "), mv);
                else
                    set_status_hex2(A7C_TR("需P档 ", "Need Photo "), mv);
            } else {
                set_status_hex2(A7C_TR("需P档 ", "Need Photo "), mv);
            }
            rc = -11;
            goto out;
        }
    }

    /* 3. Pure RAM: RO probe of all 41 halfwords to determine live state. */
    rc = probe_ro(fd, &pr);
    if (rc != 0) {
        set_status(A7C_TR("系统错误", "Sys Err"));
        goto out;
    }
    if (pr.state == VM_ST_FOREIGN) {
        log_line("foreign", pr.bad_idx, pr.bad_val);
        set_status_val_err(pr.bad_idx, pr.bad_val);
        rc = -9;
        goto out;
    }
    if (pr.state == VM_ST_PARTIAL) {
        log_line("partial", 0u, 0u);
        set_status(A7C_TR("部分冲突", "Partial"));
        rc = -10;
        goto out;
    }

    int want_enable = req_on ? 1 : 0;
    if ((want_enable && pr.state == VM_ST_PATCHED) || (!want_enable && pr.state == VM_ST_STOCK)) {
        VM_BSS->active = want_enable ? 1u : 0u;
        set_status(want_enable ? A7C_TR("30帧5K ON", "FHD30 OS") : "OFF");
        rc = 0;
        goto out;
    }

    /* 4. RW 16-bit write + readback verify + rollback on mismatch. */
    rc = apply_rw(fd, want_enable);
    if (rc == 0) {
        VM_BSS->active = want_enable ? 1u : 0u;
        set_status(want_enable ? A7C_TR("30帧5K ON", "FHD30 OS") : "OFF");
    } else if (rc == -6 || rc == -8) {
        set_status(A7C_TR("写入已回滚", "Rolled Back"));
    } else {
        set_status(A7C_TR("系统错误", "Sys Err"));
    }
    log_line("done", (uint32_t)want_enable, (uint32_t)rc);

out:
    VM_BSS->last_rc = rc;
    VM_BSS->calls++;
    (void)sc3(NR_CLOSE, fd, 0, 0);
    return rc;
}

__attribute__((section(".text.arri_life"), visibility("default"), used))
void vmode_life(int on) {
    (void)vmode_toggle_action(on ? 1 : 0);
}
