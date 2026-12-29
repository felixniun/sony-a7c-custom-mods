/* MIT License - See NOTICE in src/mods/fhd422/
 * FHD422.mod v1.1 -- Hardened RAM-only SMOD v2 + SMNU 1080p 10-bit 4:2:2 (~100 Mbps) plugin
 * for Sony ILCE-7C (a7C) FW 2.00 (ORIL v4, data_va=0x64587400, data_sz=0x000CA5C0).
 *
 * Designed to stack cleanly alongside VModeFHD30OS.mod (zero overlapping 4 KiB pages)
 * and enforce mutual exclusion with OpenGate32.mod via LP726 (PA 0x03E917C0).
 *
 * Strict 5-step fail-closed guard order (matching Cine10bTest / OpenGate32):
 *   1. Pure RAM RO: ORIL v4 header check (PA 0x035C6000).
 *   2. Pure RAM RO: MODE_PA check (PA 0x0428DD24 in the 8 verified FF photo live-view IDs).
 *      Works on both NTSC and PAL bodies (never inspects NTSC/PAL byte 0x0428DFD8).
 *      Refuses immediately in non-photo modes with ZERO MMIO mapping and ZERO writes.
 *   3. Pure RAM RO: OpenGate32 LP726 mutex check (PA 0x03E917C0 == 836 on ON/reconfig;
 *      OFF always allowed so user can cleanly restore stock).
 *   4. MMIO RO (ONLY after ORIL OK && FF photo live view): Mwrap width (PA 0xFC0A7068)
 *      must be 0 or 0x820 (fail-closed if movie pipe is active).
 *   5. Preflight + aligned 32/16-bit RW apply + dsb + readback verify + rollback on failure.
 *
 * Submenu (MENU -> Mods -> FHD 10b 4:2:2 >):
 *   - Mod Status: OFF (default, no AUTO_ON) | ON
 *   - Path (cfg[0]):
 *       0 = Raw UYVY  (APL0 bypass -> 0x2d9 uncompressed 4:2:2 UYVY, 9 pipeline sites + 5 HD rows)
 *       1 = Z90 DPCM  (PXW-Z90 native InputFormat=3 APL0 4:2:2, 5 HD rows only, 0 code/BSS patches)
 *   - GOP (cfg[1]):
 *       0 = Stock     (stock M=3, N=12/15/24/30)
 *       1 = Short no-B (IPPP M=1, N=6/12/15)
 *       2 = Short     (IBBP M=3, N=6/12/15)
 *
 * Default build emits ZERO /tmp_bt or /tmp logs. Optional -DDEBUG_LOG writes strictly capped
 * at 8 KiB under /tmp_bt/mods/fhd422.log (never falls back to persistent eMMC /tmp).
 */
#include <stdint.h>

#define FHD422_MAGIC    0x32323446u /* "F422" */
#define AVCAM_PA        0x035C6000u
#define ORIL_W0         0xEA00000Au
#define ORIL_W1         0x4C49524Fu /* "ORIL" */
#define ORIL_VER        4u
#define ORIL_DATA_VA    0x64587400u
#define ORIL_DATA_SZ    0x000CA5C0u

#define PA_MODE         0x0428DD24u
#define PA_MWRAP_W      0xFC0A7068u
#define MWRAP_W_PHOTO   0x820u
#define PA_OG_LP726     0x03E917C0u
#define OG_LP726_STOCK  836u
#define OG_LP726_ON     726u

#define ROW_BASE_PA     0x03EA52B8u /* config_start_param_avc row 0 (4K) */
#define CH_HD_BASE_PA   0x03EA9DE8u /* create_ch row 10 (HD 50M 60p) */
#define ROW_STRIDE      0x64u
#define CH_STRIDE       0x28u

#define OFF_MN          0x1Cu
#define OFF_IDR_SL      0x20u
#define OFF_PROF6       0x25u
#define OFF_TGT_V       0x38u
#define OFF_PEAK_S      0x3Cu
#define OFF_PEAK_V      0x40u
#define OFF_CPB_S       0x44u
#define OFF_CPB_V       0x48u

#define W100_TGT_V      0x00172068u
#define W100_PEAK_S     0x00000007u
#define W100_PEAK_V     0x00002FAEu
#define W100_CPB_S      0x00000005u
#define W100_CPB_V      0x00031974u

#define W50_TGT_V       0x000BEBC1u
#define W50_PEAK_S      0x00000006u
#define W50_PEAK_V      0x00003937u
#define W50_CPB_S       0x00000004u
#define W50_CPB_V       0x0003D08Fu

#define PAGE_SIZE_4K    0x1000u
#define PAGE_MASK_4K    0xFFFFF000u
#define F422_LOG_MAX_B  8192u

#define NR_WRITE        4
#define NR_OPEN         5
#define NR_CLOSE        6
#define NR_LSEEK        19
#define NR_MUNMAP       91
#define NR_MMAP2        192
#define SEEK_END        2

#define O_RDWR_SYNC     (2 | 0x101000)
#define O_WRONLY_APP    0x441
#define PROT_R          1
#define PROT_RW         3
#define MAP_SHARED      1

#define RAW_SITE_N      9u
#define RAW_IND_IDX     6u

typedef struct {
    uint8_t  row;
    uint8_t  n_short;
    uint8_t  is_l42;
    uint32_t mn_stock;
    uint32_t idr_stock;
} hd_row_t;

typedef struct {
    uint32_t pa;
    uint8_t  len;
    uint8_t  stock[26];
    uint8_t  patched[26];
} raw_site_t;

struct fhd422_state {
    uint8_t  cfg[8];         /* __smod_bss + 0: cfg[0]=Path (0 Raw UYVY, 1 Z90 DPCM), cfg[1]=GOP */
    uint32_t magic;
    volatile uint32_t active;
    uint32_t applied_path;
    uint32_t applied_gop;
    uint32_t apply_count;
    int32_t  last_err;
    uint32_t log_capped;
    uint32_t reserved[7];
};

_Static_assert(sizeof(struct fhd422_state) == 64u, "fhd422_state must be 64 bytes");

extern uint8_t __smod_bss[] __attribute__((visibility("hidden")));
#define ST ((struct fhd422_state *)__smod_bss)

static const uint8_t PROF_422_10B[6] = {0x7Au, 0x33u, 0x02u, 0x01u, 0x04u, 0x06u};
static const uint8_t PROF_HD_L42[6]  = {0x64u, 0x2Au, 0x01u, 0x00u, 0x05u, 0x07u};
static const uint8_t PROF_HD_L41[6]  = {0x64u, 0x29u, 0x01u, 0x00u, 0x05u, 0x07u};
static const uint8_t CH_422_10B[6]   = {0x01u, 0x02u, 0x01u, 0x03u, 0x04u, 0x06u};
static const uint8_t CH_STK[6]       = {0x00u, 0x01u, 0x01u, 0x03u, 0x05u, 0x07u};

static const hd_row_t HD_ROWS[5] = {
    {10u, 15u, 1u, 0x001E0003u, 0x0400003Cu}, /* 1080p 60p 50M */
    {11u, 12u, 1u, 0x00180003u, 0x04000030u}, /* 1080p 50p 50M */
    {12u,  6u, 0u, 0x000F0003u, 0x0400001Eu}, /* 1080p 30p 50M (pairs with VModeFHD30OS) */
    {13u,  6u, 0u, 0x000C0003u, 0x04000018u}, /* 1080p 25p 50M */
    {14u,  6u, 0u, 0x000C0003u, 0x04000018u}, /* 1080p 24p 50M */
};

/* 9 sites for Raw UYVY (APL0 bypass -> 0x2d9) on ILCE-7C FW 2.00:
 *   [0..5] SSYC YC mode table in .bss (r4 = PA 0x043E2A30, offsets +0xC8/CC, +0x110/114, +0x134/138)
 *   [6]    Sequence_Movie APL0 bypass (PA 0x0393BEAA)
 *   [7]    sfmc_enc_codec_video 14-byte auto-linked IMOLA chroma guard (PA 0x03691AB4):
 *            sets input_image_chroma=1 ONLY when [r4,#0x18] (compress)==0, keeping 4K chroma=0!
 *   [8]    IMOLA InputBufferWidth *= 2 when input_image_compress==0 (PA 0x03A10F90)
 */
static const raw_site_t RAW_SITES[RAW_SITE_N] = {
    {0x043E2AF8u, 4u, {0x95,0x02,0x00,0x00}, {0xD9,0x02,0x00,0x00}},
    {0x043E2AFCu, 4u, {0x01,0x00,0x00,0x00}, {0x00,0x00,0x00,0x00}},
    {0x043E2B40u, 4u, {0x95,0x02,0x00,0x00}, {0xD9,0x02,0x00,0x00}},
    {0x043E2B44u, 4u, {0x01,0x00,0x00,0x00}, {0x00,0x00,0x00,0x00}},
    {0x043E2B64u, 4u, {0x95,0x02,0x00,0x00}, {0xD9,0x02,0x00,0x00}},
    {0x043E2B68u, 4u, {0x01,0x00,0x00,0x00}, {0x00,0x00,0x00,0x00}},
    {0x0393BEAAu, 8u,
     {0x01,0x3B,0x04,0x2B,0x1A,0xD8,0xE5,0x4B},
     {0x00,0x2B,0x1B,0xD0,0x01,0x23,0x17,0xE0}},
    {0x03691AB4u, 14u,
     {0x91,0xF8,0x36,0x30,0x03,0xB1,0x01,0x23,0x63,0x61,0x00,0x23,0xE3,0x61},
     {0x00,0x23,0x63,0x61,0xA2,0x69,0x00,0x2A,0x08,0xBF,0x01,0x23,0xE3,0x61}},
    {0x03A10F90u, 26u,
     {0x84,0xF8,0x20,0x60,0x84,0xF8,0x21,0x60,0xE3,0x61,0x02,0x23,0x84,0xF8,0x22,0x60,0x84,0xF8,0x23,0x30,0xD5,0xF8,0xB0,0x77,0x00,0x2F},
     {0x26,0x62,0xD5,0xF8,0xB0,0x77,0x00,0x2F,0x08,0xBF,0x5B,0x00,0xE3,0x61,0x02,0x23,0x84,0xF8,0x23,0x30,0x00,0x2F,0x00,0xBF,0x00,0xBF}},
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
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r7) : "memory");
    return r0;
}

static int is_err(long r) { return (unsigned long)r >= 0xFFFFF001UL; }
static void dsb_sy(void) { __asm__ volatile("dsb" ::: "memory"); }

#ifdef DEBUG_LOG
static void log_line(const char *tag, uint32_t a, uint32_t b) {
    if (ST->log_capped) return;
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
    long fd = sc3(NR_OPEN, (long)"/tmp_bt/mods/fhd422.log", O_WRONLY_APP, 0644);
    if (!is_err(fd)) {
        long sz = sc3(NR_LSEEK, fd, 0, SEEK_END);
        if (sz < 0 || (uint32_t)sz > F422_LOG_MAX_B || (uint32_t)n > F422_LOG_MAX_B - (uint32_t)sz) {
            ST->log_capped = 1u;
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

static volatile uint8_t *map_page(long fd, uint32_t pa, int rw) {
    long p = sc6(NR_MMAP2, 0, (long)PAGE_SIZE_4K, rw ? PROT_RW : PROT_R,
                 MAP_SHARED, fd, (long)(pa >> 12));
    return is_err(p) ? (volatile uint8_t *)0 : (volatile uint8_t *)p;
}

static void unmap_page(const volatile void *p) {
    if (p) (void)sc3(NR_MUNMAP, (long)p, (long)PAGE_SIZE_4K, 0);
}

static int bytes_eq(const volatile uint8_t *a, const uint8_t *b, uint8_t len) {
    for (uint8_t i = 0; i < len; i++) {
        if (a[i] != b[i]) return 0;
    }
    return 1;
}

static int read_u32_pa(long fd, uint32_t pa, uint32_t *out) {
    const volatile uint8_t *m = map_page(fd, pa & PAGE_MASK_4K, 0);
    if (!m) return -1;
    const volatile uint8_t *p = m + (pa & 0xFFFu);
    *out = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    unmap_page(m);
    return 0;
}

static int write_u32_pa(long fd, uint32_t pa, uint32_t val) {
    volatile uint8_t *m = map_page(fd, pa & PAGE_MASK_4K, 1);
    if (!m) return -1;
    uint32_t off = pa & 0xFFFu;
    volatile uint32_t *p = (volatile uint32_t *)(m + off);
    if (*p == val) { unmap_page(m); return 0; }
    *p = val;
    dsb_sy();
    int ok = (*p == val);
    unmap_page(m);
    return ok ? 1 : -1;
}

static int write_bytes_pa(long fd, uint32_t pa, const uint8_t *want, uint8_t len) {
    uint32_t off = pa & 0xFFFu;
    if (off + len > PAGE_SIZE_4K) return -1;
    volatile uint8_t *m = map_page(fd, pa & PAGE_MASK_4K, 1);
    if (!m) return -1;
    volatile uint8_t *p = m + off;
    if (bytes_eq(p, want, len)) { unmap_page(m); return 0; }
    if (len == 4u && ((off & 3u) == 0u)) {
        uint32_t v = (uint32_t)want[0] | ((uint32_t)want[1] << 8) |
                     ((uint32_t)want[2] << 16) | ((uint32_t)want[3] << 24);
        *(volatile uint32_t *)p = v;
    } else if (((len & 1u) == 0u) && ((off & 1u) == 0u)) {
        volatile uint16_t *p16 = (volatile uint16_t *)p;
        for (uint8_t i = 0; i < len; i += 2u) {
            uint16_t v = (uint16_t)((uint16_t)want[i] | ((uint16_t)want[i + 1u] << 8));
            p16[i >> 1] = v;
        }
    } else {
        for (uint8_t i = 0; i < len; i++) p[i] = want[i];
    }
    dsb_sy();
    int ok = bytes_eq(p, want, len);
    unmap_page(m);
    return ok ? 1 : -1;
}

static int preflight_bytes(long fd, uint32_t pa, const uint8_t *a, const uint8_t *b, uint8_t len) {
    uint32_t off = pa & 0xFFFu;
    if (off + len > PAGE_SIZE_4K) return 0;
    const volatile uint8_t *m = map_page(fd, pa & PAGE_MASK_4K, 0);
    if (!m) return 0;
    int ok = bytes_eq(m + off, a, len) || bytes_eq(m + off, b, len);
    unmap_page(m);
    return ok;
}

static int is_ff_photo_mode(uint32_t m) {
    return m == 0x01u || m == 0x03u || m == 0x08u || m == 0x0au ||
           m == 0x12u || m == 0x55u || m == 0x66u || m == 0xa8u;
}

static int check_oril(long fd) {
    const volatile uint32_t *h = (const volatile uint32_t *)map_page(fd, AVCAM_PA, 0);
    if (!h) return 0;
    int ok = (h[0] == ORIL_W0 && h[1] == ORIL_W1 && h[2] == ORIL_VER &&
              h[0xB8u / 4u] == ORIL_DATA_VA && h[0xBCu / 4u] == ORIL_DATA_SZ);
    unmap_page(h);
    return ok;
}

static int check_mode_ff_photo(long fd, uint32_t *mode_out) {
    uint32_t mv = 0u;
    if (read_u32_pa(fd, PA_MODE, &mv) < 0) return -1;
    *mode_out = mv;
    return is_ff_photo_mode(mv) ? 1 : 0;
}

/* Returns 0 = OpenGate inactive (stock 836), 1 = OpenGate active/foreign, -1 = map error */
static int check_og_active(long fd, uint32_t *val_out) {
    uint32_t v = 0u;
    if (read_u32_pa(fd, PA_OG_LP726, &v) < 0) return -1;
    if (val_out) *val_out = v;
    return (v == OG_LP726_ON || v != OG_LP726_STOCK) ? 1 : 0;
}

/* MMIO check: MUST ONLY be called after check_oril() && check_mode_ff_photo() succeed. */
static int check_movie_pipe_active(long fd, uint32_t *w_out) {
    const volatile uint8_t *m = map_page(fd, PA_MWRAP_W & PAGE_MASK_4K, 0);
    if (!m) return 1; /* fail-closed */
    uint32_t w = *(const volatile uint32_t *)(m + (PA_MWRAP_W & 0xFFFu));
    unmap_page(m);
    if (w_out) *w_out = w;
    return !(w == 0u || w == MWRAP_W_PHOTO);
}

/* GOP mapping: 0 = Stock, 1 = Short no-B (M=1 IPPP), 2 = Short (M=3) */
static uint32_t gop_mn(uint32_t mn_stock, uint32_t n_short, uint8_t gop) {
    if (gop == 0u) return mn_stock;
    return (gop == 2u ? 3u : 1u) | (n_short << 16);
}

static uint32_t gop_idr(uint32_t idr_stock, uint32_t n_short, uint8_t gop) {
    if (gop == 0u) return idr_stock;
    return (idr_stock & 0xFFFF0000u) | ((n_short * 2u) & 0xFFFFu);
}

static int preflight_hd_rows(long fd) {
    for (uint32_t k = 0; k < 5u; k++) {
        const hd_row_t *h = &HD_ROWS[k];
        uint32_t rpa = ROW_BASE_PA + h->row * ROW_STRIDE;
        uint32_t cpa = CH_HD_BASE_PA + k * CH_STRIDE;
        const uint8_t *stk = h->is_l42 ? PROF_HD_L42 : PROF_HD_L41;
        if (!preflight_bytes(fd, rpa + OFF_PROF6, stk, PROF_422_10B, 6u)) return -10 - (int)k;
        if (!preflight_bytes(fd, cpa, CH_STK, CH_422_10B, 6u)) return -20 - (int)k;
        uint32_t tv = 0, ps = 0, pv = 0, cs = 0, cv = 0, mn = 0, idr = 0;
        if (read_u32_pa(fd, rpa + OFF_TGT_V, &tv) || read_u32_pa(fd, rpa + OFF_PEAK_S, &ps) ||
            read_u32_pa(fd, rpa + OFF_PEAK_V, &pv) || read_u32_pa(fd, rpa + OFF_CPB_S, &cs) ||
            read_u32_pa(fd, rpa + OFF_CPB_V, &cv) || read_u32_pa(fd, rpa + OFF_MN, &mn) ||
            read_u32_pa(fd, rpa + OFF_IDR_SL, &idr)) return -30 - (int)k;
        int ok_b = (tv == W50_TGT_V && ps == W50_PEAK_S && pv == W50_PEAK_V && cs == W50_CPB_S && cv == W50_CPB_V) ||
                   (tv == W100_TGT_V && ps == W100_PEAK_S && pv == W100_PEAK_V && cs == W100_CPB_S && cv == W100_CPB_V);
        int ok_g = 0;
        for (uint8_t g = 0; g < 3u; g++) {
            if (mn == gop_mn(h->mn_stock, h->n_short, g) && idr == gop_idr(h->idr_stock, h->n_short, g)) ok_g = 1;
        }
        if (!ok_b || !ok_g) return -40 - (int)k;
    }
    return 0;
}

static int raw_sites_active(long fd) {
    return !preflight_bytes(fd, RAW_SITES[RAW_IND_IDX].pa,
                            RAW_SITES[RAW_IND_IDX].stock,
                            RAW_SITES[RAW_IND_IDX].stock,
                            RAW_SITES[RAW_IND_IDX].len);
}

static int preflight_raw_sites(long fd) {
    for (uint32_t i = 0; i < RAW_SITE_N; i++) {
        if (!preflight_bytes(fd, RAW_SITES[i].pa, RAW_SITES[i].stock,
                             RAW_SITES[i].patched, RAW_SITES[i].len)) return -50 - (int)i;
    }
    return 0;
}

static int write_raw_sites(long fd, int enable_raw) {
    for (uint32_t i = 0; i < RAW_SITE_N; i++) {
        const uint8_t *want = enable_raw ? RAW_SITES[i].patched : RAW_SITES[i].stock;
        if (write_bytes_pa(fd, RAW_SITES[i].pa, want, RAW_SITES[i].len) < 0) return -60 - (int)i;
    }
    return 0;
}

static int write_hd_rows(long fd, int enable_422, uint8_t gop) {
    uint8_t use_gop = enable_422 ? (gop < 3u ? gop : 0u) : 0u;
    for (uint32_t k = 0; k < 5u; k++) {
        const hd_row_t *h = &HD_ROWS[k];
        uint32_t rpa = ROW_BASE_PA + h->row * ROW_STRIDE;
        uint32_t cpa = CH_HD_BASE_PA + k * CH_STRIDE;
        const uint8_t *stk = h->is_l42 ? PROF_HD_L42 : PROF_HD_L41;
        if (write_bytes_pa(fd, rpa + OFF_PROF6, enable_422 ? PROF_422_10B : stk, 6u) < 0) return -70 - (int)k;
        if (write_bytes_pa(fd, cpa, enable_422 ? CH_422_10B : CH_STK, 6u) < 0) return -80 - (int)k;
        if (write_u32_pa(fd, rpa + OFF_TGT_V,  enable_422 ? W100_TGT_V  : W50_TGT_V)  < 0) return -90 - (int)k;
        if (write_u32_pa(fd, rpa + OFF_PEAK_S, enable_422 ? W100_PEAK_S : W50_PEAK_S) < 0) return -90 - (int)k;
        if (write_u32_pa(fd, rpa + OFF_PEAK_V, enable_422 ? W100_PEAK_V : W50_PEAK_V) < 0) return -90 - (int)k;
        if (write_u32_pa(fd, rpa + OFF_CPB_S,  enable_422 ? W100_CPB_S  : W50_CPB_S)  < 0) return -90 - (int)k;
        if (write_u32_pa(fd, rpa + OFF_CPB_V,  enable_422 ? W100_CPB_V  : W50_CPB_V)  < 0) return -90 - (int)k;
        if (write_u32_pa(fd, rpa + OFF_MN,     gop_mn(h->mn_stock, h->n_short, use_gop)) < 0) return -90 - (int)k;
        if (write_u32_pa(fd, rpa + OFF_IDR_SL, gop_idr(h->idr_stock, h->n_short, use_gop)) < 0) return -90 - (int)k;
    }
    return 0;
}

static void init_state(void) {
    if (ST->magic != FHD422_MAGIC) {
        ST->magic = FHD422_MAGIC;
        ST->active = 0u;
        ST->applied_path = 0u;
        ST->applied_gop = 0u;
        ST->apply_count = 0u;
        ST->last_err = 0;
        ST->log_capped = 0u;
    }
}

static int fhd422_apply(int on, int reason) {
    init_state();

    uint8_t path = ST->cfg[0] < 2u ? ST->cfg[0] : 0u;
    uint8_t gop  = ST->cfg[1] < 3u ? ST->cfg[1] : 0u;
    int want_raw = (on && path == 0u);

    long fd = sc3(NR_OPEN, (long)"/dev/mem", O_RDWR_SYNC, 0);
    if (is_err(fd)) {
        ST->last_err = -1;
        log_line("err_open", (uint32_t)on, (uint32_t)reason);
        return -1;
    }

    int rc = 0;
    uint32_t mode_id = 0u, og_val = 0u, mwrap_w = 0u;

    /* 1. Pure RAM RO: verify av-cam ORIL v4 header. */
    if (!check_oril(fd)) {
        rc = -2;
        log_line("err_oril", 0u, 0u);
        goto out;
    }

    /* 2. Pure RAM RO: verify FF photo live-view mode before ANY MMIO access. */
    {
        int mok = check_mode_ff_photo(fd, &mode_id);
        if (mok < 0) {
            rc = -3;
            log_line("err_mmap", mode_id, 0u);
            goto out;
        }
        if (mok == 0) {
            rc = -11;
            log_line("mode_ref", mode_id, (uint32_t)on);
            goto out;
        }
    }

    /* 3. Pure RAM RO: OpenGate32 LP726 mutex on ON/reconfig (OFF always allowed). */
    if (on) {
        int og = check_og_active(fd, &og_val);
        if (og < 0) {
            rc = -3;
            goto out;
        }
        if (og > 0) {
            rc = -14;
            log_line("og_busy", og_val, (uint32_t)path);
            goto out;
        }
    }

    /* 4. MMIO RO (ONLY after ORIL OK && FF photo live view): verify movie pipe idle. */
    if (check_movie_pipe_active(fd, &mwrap_w)) {
        rc = -13;
        log_line("pipe_busy", mwrap_w, (uint32_t)on);
        goto out;
    }

    /* 5. Preflight and aligned RW apply with rollback on failure. */
    rc = preflight_hd_rows(fd);
    if (rc < 0) {
        log_line("pre_rows", (uint32_t)rc, 0u);
        goto out;
    }

    int raw_now = raw_sites_active(fd);
    int touch_raw = (want_raw || raw_now);
    if (touch_raw) {
        rc = preflight_raw_sites(fd);
        if (rc < 0) {
            log_line("pre_raw", (uint32_t)rc, 0u);
            goto out;
        }
    }

    if (touch_raw) {
        rc = write_raw_sites(fd, want_raw);
        if (rc < 0) {
            (void)write_raw_sites(fd, 0);
            (void)write_hd_rows(fd, 0, 0u);
            ST->active = 0u;
            log_line("wr_raw_rb", (uint32_t)rc, 0u);
            goto out;
        }
    }

    rc = write_hd_rows(fd, on ? 1 : 0, gop);
    if (rc < 0) {
        if (touch_raw) (void)write_raw_sites(fd, 0);
        (void)write_hd_rows(fd, 0, 0u);
        ST->active = 0u;
        log_line("wr_rows_rb", (uint32_t)rc, 0u);
        goto out;
    }

    ST->active = on ? 1u : 0u;
    ST->applied_path = on ? (uint32_t)path : 0u;
    ST->applied_gop = on ? (uint32_t)gop : 0u;
    ST->apply_count++;
    ST->last_err = 0;
    log_line("ok", ((uint32_t)on << 16) | ((uint32_t)path << 8) | gop, ST->apply_count);

out:
    if (rc < 0) ST->last_err = rc;
    (void)sc3(NR_CLOSE, fd, 0, 0);
    return rc;
}

__attribute__((section(".text.arri_life"), visibility("default"), used))
void fhd422_life(int on) {
    (void)fhd422_apply(on ? 1 : 0, on ? 1 : 0);
}

__attribute__((visibility("default"), used))
void fhd422_cfg(int reason) {
    init_state();
    if (reason != 2 || !ST->active) return;
    (void)fhd422_apply(1, reason);
}
