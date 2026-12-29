#include <stdint.h>
#include "video_pp_common.h"

/* Sony A7C (ILCE-7C) FW 2.00 — Auto PP Slot Selector (VideoPPSlot.mod v1.3)
 *
 * SMOD v2, flags=0x10 (ACTION), off_fn=0, FSL1 live status bar at .bss+0.
 * Displays as "Auto PP Slot" in the 7th tab (Mods), right next to "Auto PP".
 * Each tap cycles the target Picture Profile in RAM shared state:
 *     PP10 -> PP9 -> PP8 -> PP10
 * Updates BOTH its own FSL1 status ("PP10" / "PP9" / "PP8") AND VideoPP's FSL1
 * status ("ON PP10" / "ON PP9" / "ON PP8") instantaneously, AND persists the
 * selected PP to SD:/PPREC.CFG (8.3 FAT file via libInfraFsys.so) so the choice
 * survives power-off / battery pull and is restored automatically on next boot.
 * ZERO camera flash / eMMC / Backup.bin writes.
 *
 * Note: Intentionally ignores `enable` and always returns 1 (matching VMode4K30FF.mod)
 * so core.bin never unmaps this mod or wipes its FSL1 tail text on subsequent taps.
 *
 * Pure Thumb-2 soft-float (-mthumb -mfloat-abi=soft), zero SIMD/VFP, zero UND, zero .data.
 */

typedef uint32_t (*fn_fsys_status_t)(void);
typedef int      (*fn_fsys_open_t)(const char *path, uint32_t *fd_out, uint32_t flags);
typedef int      (*fn_fsys_write_t)(uint32_t fd, const void *buf, uint32_t len);
typedef int      (*fn_fsys_close_t)(uint32_t fd);
typedef int      (*fn_fsys_unlink_t)(const char *path);

static FslStatus g_fsl __attribute__((section(".bss.fsl"), used));
static VideoPPShm *g_shm;

static uint32_t         g_fsys_base;
static uint32_t         g_fsys_ok;
static fn_fsys_status_t g_fsys_status;
static fn_fsys_open_t   g_fsys_open;
static fn_fsys_write_t  g_fsys_write;
static fn_fsys_close_t  g_fsys_close;
static fn_fsys_unlink_t g_fsys_unlink;

static char g_chunk[256];
static char g_line[256];

static int sig_eq8(const void *addr, const uint8_t *sig) {
    const uint8_t *p = (const uint8_t *)addr;
    for (uint32_t i = 0; i < 8u; i++) {
        if (p[i] != sig[i]) return 0;
    }
    return 1;
}

static int str_contains(const char *s, uint32_t slen, const char *needle) {
    uint32_t nlen = 0;
    while (needle[nlen]) nlen++;
    if (!nlen || slen < nlen) return 0;
    for (uint32_t i = 0; i <= slen - nlen; i++) {
        uint32_t j = 0;
        while (j < nlen && s[i + j] == needle[j]) j++;
        if (j == nlen) return 1;
    }
    return 0;
}

static uint32_t parse_hex(const char *s, uint32_t maxn, uint32_t *out) {
    uint32_t v = 0, i = 0;
    while (i < maxn) {
        char c = s[i]; uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
        else break;
        v = (v << 4) | d; i++;
    }
    *out = v; return i;
}

static uint32_t find_fsys_base_maps(void) {
    int32_t fd = vpp_sys3(SYS_OPEN, (uint32_t)"/proc/self/maps", O_RDONLY | 0x8000u, 0u);
    if (fd < 0) fd = vpp_sys3(SYS_OPEN, (uint32_t)"/proc/self/maps", O_RDONLY, 0u);
    if (fd < 0) return 0u;
    uint32_t ll = 0, found = 0;
    for (;;) {
        int32_t r = vpp_sys3(SYS_READ, (uint32_t)fd, (uint32_t)g_chunk, sizeof(g_chunk));
        if (r <= 0) break;
        for (int32_t i = 0; i < r && !found; i++) {
            char c = g_chunk[i];
            if (c == '\n') {
                g_line[ll] = 0;
                uint32_t start = 0, end = 0;
                uint32_t n = parse_hex(g_line, ll, &start);
                if (n && n < ll && g_line[n] == '-') {
                    uint32_t n2 = parse_hex(g_line + n + 1u, ll - n - 1u, &end);
                    if (n2 && n + 1u + n2 < ll && g_line[n + 1u + n2] == ' ' && end > start) {
                        const char *perms = g_line + n + 1u + n2 + 1u;
                        if (ll - (n + 1u + n2 + 1u) >= 4u &&
                            perms[0] == 'r' && perms[2] == 'x' && perms[3] == 'p' &&
                            str_contains(g_line, ll, " 00000000 ") &&
                            str_contains(g_line, ll, "libInfraFsys.so") &&
                            start >= 0x8000u && *(const uint32_t *)start == 0x464c457fu) {
                            found = start;
                        }
                    }
                }
                ll = 0;
            } else if (ll + 1u < sizeof(g_line)) {
                g_line[ll++] = c;
            }
        }
        if (found) break;
    }
    (void)vpp_sys3(SYS_CLOSE, (uint32_t)fd, 0u, 0u);
    return found;
}

static void init_fsys_rw(void) {
    static const uint8_t sig_status[8] = {0x26,0x49,0x01,0x20,0xf8,0xb5,0x79,0x44};
    static const uint8_t sig_close[8]  = {0x2c,0x49,0xf0,0xb5,0x04,0x46,0x83,0xb0};
    static const uint8_t sig_write[8]  = {0x2d,0xe9,0xf0,0x43,0x0e,0x46,0x37,0x49};
    static const uint8_t sig_unlink[8] = {0xf0,0xb5,0xad,0xf5,0x8a,0x6d,0x73,0x49};
    static const uint8_t sig_open[8]   = {0x2d,0xe9,0xf0,0x43,0x0d,0x46,0x39,0x49};

    if (g_fsys_ok) return;
    if (!g_fsys_base && g_shm && g_shm->fsys_base >= 0x10000u) {
        g_fsys_base = g_shm->fsys_base;
    }
    if (!g_fsys_base) {
        g_fsys_base = find_fsys_base_maps();
    }
    if (!g_fsys_base) return;

    uint32_t b = g_fsys_base;
    if (!sig_eq8((const void *)(b + 0x188a0u), sig_status)) return;
    if (!sig_eq8((const void *)(b + 0x18e54u), sig_close))  return;
    if (!sig_eq8((const void *)(b + 0x19138u), sig_write))  return;
    if (!sig_eq8((const void *)(b + 0x1a070u), sig_unlink)) return;
    if (!sig_eq8((const void *)(b + 0x1e410u), sig_open))   return;

    g_fsys_status = (fn_fsys_status_t)(b + 0x188a1u);
    g_fsys_close  = (fn_fsys_close_t) (b + 0x18e55u);
    g_fsys_write  = (fn_fsys_write_t) (b + 0x19139u);
    g_fsys_unlink = (fn_fsys_unlink_t)(b + 0x1a071u);
    g_fsys_open   = (fn_fsys_open_t)  (b + 0x1e411u);
    g_fsys_ok = 1u;
}

/* Persist chosen PP slot to SD:/PPREC.CFG (read automatically by VideoPP.mod on cold boot).
 * Returns 0 on success, negative error code if SD card not ready or write failed. */
static int save_pp_cfg_sd(uint32_t pp) {
    init_fsys_rw();
    if (!g_fsys_ok) return -1;
    if ((g_fsys_status() & 2u) == 0u) return -2;

    char cfg[16];
    uint32_t n = 0;
    cfg[n++] = 'p'; cfg[n++] = 'p'; cfg[n++] = '=';
    if (pp == 10u) {
        cfg[n++] = '1'; cfg[n++] = '0';
    } else if (pp == 9u) {
        cfg[n++] = '9';
    } else {
        cfg[n++] = '8';
    }
    cfg[n++] = '\n';

    uint32_t fd = 0;
    int rc = g_fsys_open("A:/PPREC.CFG", &fd, 0x0eu);
    if (rc != 0) {
        (void)g_fsys_unlink("A:/PPREC.CFG");
        fd = 0;
        rc = g_fsys_open("A:/PPREC.CFG", &fd, 0x06u);
        if (rc != 0) return -3;
    }
    int w = g_fsys_write(fd, cfg, n);
    (void)g_fsys_close(fd);
    return (w == (int)n) ? 0 : -4;
}

static void write_slot_log(uint32_t pp, uint32_t seq, int save_rc) {
    char buf[128];
    uint32_t n = 0;
    const char *p = "VPP_SLOT v1.3 target=PP";
    while (*p) buf[n++] = *p++;
    if (pp == 10u) {
        buf[n++] = '1'; buf[n++] = '0';
    } else {
        buf[n++] = (char)('0' + (pp % 10u));
    }
    p = " seq=";
    while (*p) buf[n++] = *p++;
    if (seq == 0u) {
        buf[n++] = '0';
    } else {
        char d[12]; int dn = 0;
        uint32_t v = seq;
        while (v) { d[dn++] = (char)('0' + (v % 10u)); v /= 10u; }
        while (dn > 0) buf[n++] = d[--dn];
    }
    p = " save_rc=";
    while (*p) buf[n++] = *p++;
    if (save_rc < 0) {
        buf[n++] = '-';
        buf[n++] = (char)('0' + (uint32_t)(-save_rc));
    } else {
        buf[n++] = (char)('0' + (uint32_t)save_rc);
    }
    buf[n++] = '\n';

    int32_t fd = vpp_sys3(SYS_OPEN, (uint32_t)"/tmp_bt/mods/video_pp_slot.log",
                          O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    (void)vpp_sys3(SYS_WRITE, (uint32_t)fd, (uint32_t)buf, n);
    (void)vpp_sys3(SYS_CLOSE, (uint32_t)fd, 0u, 0u);
}

__attribute__((section(".text.entry"), used, visibility("default")))
int on_off(int enable) {
    (void)enable;

    if (!g_shm) {
        g_shm = vpp_shm_map();
    }
    if (!g_shm) {
        vpp_write_fsl_pp(&g_fsl, 0, VPP_DEFAULT_PP);
        return 1;
    }

    uint32_t cur = vpp_sanitize_pp(g_shm->target_pp);
    uint32_t nxt = vpp_next_pp(cur);
    g_shm->target_pp = nxt;
    g_shm->slot_seq++;
    g_shm->apply_req = 1u;
    vpp_dmb_ish();

    /* Update our own Auto PP Slot FSL1 tail ("PP10" / "PP9" / "PP8") */
    vpp_write_fsl_pp(&g_fsl, 0, nxt);

    /* Also update Auto PP's live FSL1 tail ("ON PP10" / "ON PP9" / "ON PP8") right away */
    uint32_t vpp_fsl = g_shm->vpp_fsl_va;
    if (vpp_fsl >= 0x10000u && g_shm->enabled) {
        vpp_write_fsl_pp((FslStatus *)vpp_fsl, 1, nxt);
    }

    /* Persist to SD:/PPREC.CFG so next cold boot starts directly on the chosen PP */
    int save_rc = save_pp_cfg_sd(nxt);

    write_slot_log(nxt, g_shm->slot_seq, save_rc);
    return 1;
}
