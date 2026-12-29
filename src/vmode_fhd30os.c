#include <stdint.h>

/* Sony A7C (ILCE-7C) FW 2.00 — Oversampled 1080p 30p (5K) & APS-C (4K) + H/V Balanced Filter v12 (Auto-ON)
 *
 * SMOD v2, flags=0x08 (AUTO_ON=1, ACTION=0, off_fn=on_off):
 *   - Automatically enables on first MENU press after boot (core.bin calls on_off(1)).
 *   - Appears as standard ON/OFF toggle in Mods menu (Page 7); user can toggle OFF anytime.
 * Pure RAM, zero flash/eMMC writes; cold reboot restores stock 100%.
 *
 * v12 (H/V asymmetric balanced RCH/RCV hardware Luma filter):
 *   - Hardware MTF measurements (v7 0/0 -> H=68.4%, V=88.9%; v11 -20/-20 -> H=82.6%, V=125.6%)
 *     proved Sony's horizontal RCH filter rolls off faster than vertical RCV.
 *   - Tunes 1080p Luma passband asymmetrically: Y_H = -34 (+34% H passband, targeting ~95%+)
 *     and Y_V = -7 (+7% V passband, pulling V back from 125% to ~101% with zero overshoot),
 *     keeping C_H = C_V = 0 (full Chroma LPF -> zero color moire).
 *   - Keeps 24p FF (0x0393EF1E), 4K (>2047), 1080p 60p/120p, and Photo 100% stock.
 */

#define SYS_WRITE  4
#define SYS_OPEN   5
#define SYS_CLOSE  6
#define SYS_MUNMAP 91
#define SYS_MMAP2  192

#define O_WRONLY 1
#define O_RDWR   2
#define O_CREAT  0x40
#define O_TRUNC  0x200
#define O_SYNC   0x101000

#define PROT_READ  1
#define PROT_WRITE 2
#define MAP_SHARED 1

#define PAGE_MASK_4K 0xFFFFF000u
#define PAGE_SIZE_4K 0x1000u

#define PA_AVCAM_HDR 0x035C6000u
#define PA_BSS_MODE  0x0428DD24u
#define PA_BSS_PIPE  0x0428DFD8u
#define PA_MMIO_DFE  0xFC0A7068u

#define HDR_0   0xEA00000Au
#define HDR_4   0x4C49524Fu
#define HDR_8   0x00000004u
#define HDR_184 0x64587400u
#define HDR_188 0x000CA5C0u

#define NUM_PAGES   3u
#define NUM_PATCHES 43u
#define LOG_CAP     1024u

typedef struct {
    uint16_t off;
    uint8_t  page_id;
    uint8_t  size;
    uint16_t old_val;
    uint16_t new_val;
} Patch16;

typedef struct {
    uint8_t magic[4];
    char    text[16];
} FslStatus;

static FslStatus g_fsl __attribute__((section(".bss.fsl"), used));

static const uint32_t k_pages[NUM_PAGES] = {
    0x0393e000u, /* 0: ModeControl.cpp (24p APS-C) */
    0x0393f000u, /* 1: ModeControl.cpp (30p FF + 30p APS-C) */
    0x0393c000u, /* 2: Movie sequence RCH+RCV filter init (0x0393c12a..0x0393c177) */
};

static const Patch16 k_patches[NUM_PATCHES] = {
    /* 0..3: ModeControl.cpp 30p FF + APS-C 30/24p oversampling (24p FF left 100% stock!) */
    { 0xf44u, 0u, 2u, 0xd111u, 0xbf00u }, /* 0x0393EF44: 24p APS-C -> m25 (4K) */
    { 0x00eu, 1u, 2u, 0xd10au, 0xbf00u }, /* 0x0393F00E: 30p FF -> m26 (5K) */
    { 0x056u, 1u, 2u, 0xd111u, 0xbf00u }, /* 0x0393F056: 30p APS-C -> m24 (4K) */
    { 0x182u, 1u, 2u, 0xd126u, 0xbf00u }, /* 0x0393F182: 30p FF fallback -> m26 (5K) */
    /* 4..42: Movie sequence filter init 0x0393c12a..0x0393c177 (78 bytes in-place):
     *   if (*(uint8_t*)(r4 + 335) <= 7) {           // 1080p (width <= 2047)
     *       *(uint32_t*)(r4 + 2140) = 0;            // filter_mode = AUTO
     *       *(int16_t*) (r4 + 2144) = -34;          // Y_H = -34 (+34% Luma H passband)
     *       *(int16_t*) (r4 + 2146) = -7;           // Y_V = -7  (+7%  Luma V passband)
     *       *(uint32_t*)(r4 + 2148) = 0;            // C_H = C_V = 0 (full Chroma LPF)
     *   } else {                                    // 4K (> 2047): 100% stock Sony logic
     *       ...
     *   }
     */
    { 0x12au, 2u, 2u, 0xb288u, 0xf604u },
    { 0x12cu, 2u, 2u, 0x280bu, 0x005cu },
    { 0x12eu, 2u, 2u, 0xd80fu, 0xf894u },
    { 0x130u, 2u, 2u, 0xb209u, 0x214fu },
    { 0x132u, 2u, 2u, 0xf640u, 0x2a07u },
    { 0x134u, 2u, 2u, 0x6009u, 0xd808u },
    { 0x136u, 2u, 2u, 0x408au, 0x6003u },
    { 0x138u, 2u, 2u, 0xea02u, 0x6083u },
    { 0x13au, 2u, 2u, 0x0000u, 0xf06fu },
    { 0x13cu, 2u, 2u, 0xb140u, 0x0221u },
    { 0x13eu, 2u, 2u, 0xf8c4u, 0x8082u },
    { 0x140u, 2u, 2u, 0x385cu, 0xf06fu },
    { 0x142u, 2u, 2u, 0xf8a4u, 0x0206u },
    { 0x144u, 2u, 2u, 0x3860u, 0x80c2u },
    { 0x146u, 2u, 2u, 0xf8a4u, 0xe017u },
    { 0x148u, 2u, 2u, 0x3862u, 0xb28au },
    { 0x14au, 2u, 2u, 0xf8a4u, 0x2a0bu },
    { 0x14cu, 2u, 2u, 0x3864u, 0xd80au },
    { 0x14eu, 2u, 2u, 0xe011u, 0xb209u },
    { 0x150u, 2u, 2u, 0x6cebu, 0x2201u },
    { 0x152u, 2u, 2u, 0x7e1au, 0x408au },
    { 0x154u, 2u, 2u, 0xf8b3u, 0xf640u },
    { 0x156u, 2u, 2u, 0xe012u, 0x6109u },
    { 0x158u, 2u, 2u, 0x3a00u, 0x420au },
    { 0x15au, 2u, 2u, 0x8a98u, 0xd003u },
    { 0x15cu, 2u, 2u, 0xbf18u, 0x6003u },
    { 0x15eu, 2u, 2u, 0x2201u, 0x6043u },
    { 0x160u, 2u, 2u, 0xf8c4u, 0x6083u },
    { 0x162u, 2u, 2u, 0x285cu, 0xe009u },
    { 0x164u, 2u, 2u, 0x8a1au, 0x6cebu },
    { 0x166u, 2u, 2u, 0x8adbu, 0x7e1au },
    { 0x168u, 2u, 2u, 0xf8a4u, 0x2a00u },
    { 0x16au, 2u, 2u, 0xe862u, 0xbf18u },
    { 0x16cu, 2u, 2u, 0xf8a4u, 0x2201u },
    { 0x16eu, 2u, 2u, 0x2860u, 0x6002u },
    { 0x170u, 2u, 2u, 0xf8a4u, 0x6919u },
    { 0x172u, 2u, 2u, 0x0864u, 0x695au },
    { 0x174u, 2u, 2u, 0xf8a4u, 0x6041u },
    { 0x176u, 2u, 2u, 0x3866u, 0x6082u },
};

static volatile uint32_t g_active;
static uint32_t g_toggle_cnt;
static uint32_t g_maps[NUM_PAGES];
static uint16_t g_saved[NUM_PATCHES];
static char g_log_buf[LOG_CAP];

static inline int32_t sc3(uint32_t nr, uint32_t a, uint32_t b, uint32_t c) {
    register uint32_t r7 __asm__("r7") = nr;
    register uint32_t r0 __asm__("r0") = a;
    register uint32_t r1 __asm__("r1") = b;
    register uint32_t r2 __asm__("r2") = c;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
    return (int32_t)r0;
}

static inline int32_t sc6(uint32_t nr, uint32_t a, uint32_t b, uint32_t c,
                          uint32_t d, uint32_t e, uint32_t f) {
    register uint32_t r7 __asm__("r7") = nr;
    register uint32_t r0 __asm__("r0") = a;
    register uint32_t r1 __asm__("r1") = b;
    register uint32_t r2 __asm__("r2") = c;
    register uint32_t r3 __asm__("r3") = d;
    register uint32_t r4 __asm__("r4") = e;
    register uint32_t r5 __asm__("r5") = f;
    __asm__ volatile("svc #0" : "+r"(r0)
                     : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5)
                     : "memory");
    return (int32_t)r0;
}

static inline int32_t sys_open(const char *path, uint32_t flags, uint32_t mode) {
    return sc3(SYS_OPEN, (uint32_t)path, flags, mode);
}
static inline void sys_close(int32_t fd) {
    if (fd >= 0) (void)sc3(SYS_CLOSE, (uint32_t)fd, 0, 0);
}
static inline void sys_write_all(int32_t fd, const char *p, uint32_t n) {
    if (fd >= 0 && n > 0) (void)sc3(SYS_WRITE, (uint32_t)fd, (uint32_t)p, n);
}
static inline uint32_t sys_mmap2(uint32_t pa, uint32_t len, uint32_t prot, uint32_t flags, int32_t fd) {
    return (uint32_t)sc6(SYS_MMAP2, 0, len, prot, flags, (uint32_t)fd, pa >> 12);
}
static inline void sys_munmap(uint32_t addr, uint32_t len) {
    if (addr == 0 || addr >= 0xFFFFF000u) return;
    (void)sc3(SYS_MUNMAP, addr, len, 0);
}
static inline int mmap_failed(uint32_t v) { return v == 0 || v >= 0xFFFFF000u; }
static inline void dsb_sy(void) { __asm__ volatile("dsb sy" ::: "memory"); }

static inline uint32_t rd_mmio32(uint32_t base, uint32_t off) {
    return *(const volatile uint32_t *)(base + off);
}
static inline uint32_t rd_u32(uint32_t base, uint32_t off) {
    const volatile uint8_t *p = (const volatile uint8_t *)(base + off);
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint16_t rd_u16(uint32_t base, uint32_t off) {
    const volatile uint8_t *p = (const volatile uint8_t *)(base + off);
    return (uint16_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8));
}
static inline void wr_u16(uint32_t base, uint32_t off, uint16_t v) {
    volatile uint8_t *p = (volatile uint8_t *)(base + off);
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static char hex_nibble(uint32_t v) {
    v &= 0xFu;
    return (char)(v < 10u ? ('0' + v) : ('a' + (v - 10u)));
}

static void set_fsl_str(const char *s) {
    uint32_t i = 0;
    while (i < 15u && s[i]) { g_fsl.text[i] = s[i]; i++; }
    while (i < 16u) g_fsl.text[i++] = 0;
    g_fsl.magic[0] = '1'; g_fsl.magic[1] = 'L'; g_fsl.magic[2] = 'S'; g_fsl.magic[3] = 'F';
}

static void set_fsl_hex2(const char *prefix, uint32_t v) {
    char tmp[16]; uint32_t i = 0;
    while (prefix[i] && i < 12u) { tmp[i] = prefix[i]; i++; }
    tmp[i++] = hex_nibble(v >> 4); tmp[i++] = hex_nibble(v); tmp[i] = 0;
    set_fsl_str(tmp);
}

static void set_fsl_val_err(uint32_t idx, uint32_t v) {
    char tmp[16];
    tmp[0] = 'V';
    tmp[1] = hex_nibble(idx >> 4);
    tmp[2] = hex_nibble(idx);
    tmp[3] = ' ';
    tmp[4] = hex_nibble(v >> 12);
    tmp[5] = hex_nibble(v >> 8);
    tmp[6] = hex_nibble(v >> 4);
    tmp[7] = hex_nibble(v);
    tmp[8] = 0;
    set_fsl_str(tmp);
}

static uint32_t ap_str(char *buf, uint32_t pos, const char *s) {
    while (*s && pos + 1u < LOG_CAP) buf[pos++] = *s++;
    return pos;
}
static uint32_t ap_u32(char *buf, uint32_t pos, uint32_t v) {
    char tmp[12]; int n = 0;
    if (v == 0) { if (pos + 1u < LOG_CAP) buf[pos++] = '0'; return pos; }
    while (v && n < 10) { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; }
    while (n > 0 && pos + 1u < LOG_CAP) buf[pos++] = tmp[--n];
    return pos;
}

static void write_log(const char *buf, uint32_t len) {
    int32_t fd = sys_open("/tmp_bt/vmode_fhd30os.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) fd = sys_open("/tmp/vmode_fhd30os.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) { sys_write_all(fd, buf, len); sys_close(fd); }
}

__attribute__((section(".text.entry"), used))
uint32_t on_off(uint32_t enable) {
    uint32_t pos = 0, i;
    int32_t fd;
    uint32_t m_hdr = 0, m_guard = 0, m_mmio = 0;
    uint32_t mode_id, pipe_busy, dfe_hw;
    uint32_t all_old = 1u, all_new = 1u;
    uint32_t verify_ok = 1u;

    g_toggle_cnt++;
    pos = ap_str(g_log_buf, pos, "MOD=VModeFHD30OS_v12_AUTO arg=");
    pos = ap_u32(g_log_buf, pos, enable);
    pos = ap_str(g_log_buf, pos, " cnt=");
    pos = ap_u32(g_log_buf, pos, g_toggle_cnt);
    pos = ap_str(g_log_buf, pos, "\n");

    for (i = 0; i < NUM_PAGES; i++) g_maps[i] = 0u;

    fd = sys_open("/dev/mem", O_RDWR | O_SYNC, 0);
    if (fd < 0) { set_fsl_str("Sys Err"); write_log(g_log_buf, pos); return 0; }

    m_hdr   = sys_mmap2(PA_AVCAM_HDR & PAGE_MASK_4K, PAGE_SIZE_4K, PROT_READ, MAP_SHARED, fd);
    m_guard = sys_mmap2(PA_BSS_MODE  & PAGE_MASK_4K, PAGE_SIZE_4K, PROT_READ, MAP_SHARED, fd);
    m_mmio  = sys_mmap2(PA_MMIO_DFE  & PAGE_MASK_4K, PAGE_SIZE_4K, PROT_READ, MAP_SHARED, fd);
    for (i = 0; i < NUM_PAGES; i++) {
        g_maps[i] = sys_mmap2(k_pages[i], PAGE_SIZE_4K, PROT_READ | PROT_WRITE, MAP_SHARED, fd);
    }
    if (mmap_failed(m_hdr) || mmap_failed(m_guard) || mmap_failed(m_mmio)) {
        set_fsl_str("Sys Err"); goto out;
    }
    for (i = 0; i < NUM_PAGES; i++) {
        if (mmap_failed(g_maps[i])) { set_fsl_str("Sys Err"); goto out; }
    }

    if (rd_u32(m_hdr, 0u) != HDR_0 || rd_u32(m_hdr, 4u) != HDR_4 || rd_u32(m_hdr, 8u) != HDR_8 ||
        rd_u32(m_hdr, 184u) != HDR_184 || rd_u32(m_hdr, 188u) != HDR_188) {
        set_fsl_str("FW Mismatch"); goto out;
    }

    mode_id   = rd_u32(m_guard, PA_BSS_MODE & 0xFFFu);
    pipe_busy = *(const volatile uint8_t *)(m_guard + (PA_BSS_PIPE & 0xFFFu));
    dfe_hw    = rd_mmio32(m_mmio, PA_MMIO_DFE & 0xFFFu);
    pos = ap_str(g_log_buf, pos, "GUARD mode=");
    pos = ap_u32(g_log_buf, pos, mode_id);
    pos = ap_str(g_log_buf, pos, " pipe=");
    pos = ap_u32(g_log_buf, pos, pipe_busy);
    pos = ap_str(g_log_buf, pos, " dfe_hw=");
    pos = ap_u32(g_log_buf, pos, dfe_hw);
    pos = ap_str(g_log_buf, pos, "\n");

    /* Only refuse if recording pipeline is actively busy; safe to patch in MENU from any dial mode */
    if (pipe_busy != 0u) { set_fsl_hex2("Pipe ", pipe_busy); goto out; }

    for (i = 0; i < NUM_PATCHES; i++) {
        uint16_t v = rd_u16(g_maps[k_patches[i].page_id], k_patches[i].off);
        g_saved[i] = v;
        if (v != k_patches[i].old_val && v != k_patches[i].new_val) {
            set_fsl_val_err(i, v);
            pos = ap_str(g_log_buf, pos, "ERR=VALUE_GUARD_FAIL idx=");
            pos = ap_u32(g_log_buf, pos, i);
            pos = ap_str(g_log_buf, pos, " val=");
            pos = ap_u32(g_log_buf, pos, v);
            pos = ap_str(g_log_buf, pos, "\n");
            goto out;
        }
        if (v != k_patches[i].old_val) all_old = 0u;
        if (v != k_patches[i].new_val) all_new = 0u;
    }

    if (!all_old && !all_new) {
        set_fsl_str("Partial");
        pos = ap_str(g_log_buf, pos, "STATE=PARTIAL_REFUSED\n");
        goto out;
    }

    if (enable != 0u) {
        if (all_new) {
            g_active = 1u;
            set_fsl_str("FHD OS v12 ON");
            pos = ap_str(g_log_buf, pos, "STATE=ALREADY_ON\n");
            goto out;
        }
        for (i = 0; i < NUM_PATCHES; i++) {
            wr_u16(g_maps[k_patches[i].page_id], k_patches[i].off, k_patches[i].new_val);
        }
        dsb_sy();
        for (i = 0; i < NUM_PATCHES; i++) {
            if (rd_u16(g_maps[k_patches[i].page_id], k_patches[i].off) != k_patches[i].new_val) {
                verify_ok = 0u;
            }
        }
        if (!verify_ok) {
            for (i = 0; i < NUM_PATCHES; i++) {
                wr_u16(g_maps[k_patches[i].page_id], k_patches[i].off, g_saved[i]);
            }
            dsb_sy();
            g_active = 0u;
            set_fsl_str("Rolled Back");
            pos = ap_str(g_log_buf, pos, "STATE=VERIFY_FAIL_ROLLED_BACK\n");
            goto out;
        }
        g_active = 1u;
        set_fsl_str("FHD OS v12 ON");
        pos = ap_str(g_log_buf, pos, "STATE=PATCHED_43_OK\n");
    } else {
        if (all_old) {
            g_active = 0u;
            set_fsl_str("OFF");
            pos = ap_str(g_log_buf, pos, "STATE=ALREADY_OFF\n");
            goto out;
        }
        for (i = 0; i < NUM_PATCHES; i++) {
            wr_u16(g_maps[k_patches[i].page_id], k_patches[i].off, k_patches[i].old_val);
        }
        dsb_sy();
        for (i = 0; i < NUM_PATCHES; i++) {
            if (rd_u16(g_maps[k_patches[i].page_id], k_patches[i].off) != k_patches[i].old_val) {
                verify_ok = 0u;
            }
        }
        g_active = verify_ok ? 0u : 1u;
        set_fsl_str(verify_ok ? "OFF" : "Restore Err");
        pos = ap_str(g_log_buf, pos, verify_ok ? "STATE=RESTORED_STOCK\n" : "STATE=RESTORE_ERR\n");
    }

out:
    for (i = 0; i < NUM_PAGES; i++) sys_munmap(g_maps[i], PAGE_SIZE_4K);
    sys_munmap(m_mmio,  PAGE_SIZE_4K);
    sys_munmap(m_guard, PAGE_SIZE_4K);
    sys_munmap(m_hdr,   PAGE_SIZE_4K);
    sys_close(fd);
    write_log(g_log_buf, pos);
    return g_active;
}
