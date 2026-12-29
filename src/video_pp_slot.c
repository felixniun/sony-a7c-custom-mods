#include <stdint.h>
#include "video_pp_common.h"

/* Sony A7C (ILCE-7C) FW 2.00 — Auto PP Slot Selector (VideoPPSlot.mod v1.2)
 *
 * SMOD v2, flags=0x10 (ACTION), off_fn=0, FSL1 live status bar at .bss+0.
 * Displays as "Auto PP Slot" in the 7th tab (Mods), right next to "Auto PP".
 * Each tap cycles the target Picture Profile in RAM-only shared state:
 *     PP10 -> PP9 -> PP8 -> PP10
 * Updates BOTH its own FSL1 status ("PP10" / "PP9" / "PP8") AND VideoPP's FSL1
 * status ("ON PP10" / "ON PP9" / "ON PP8") instantaneously!
 * Pure RAM, ZERO SD writes, ZERO Backup.bin writes.
 *
 * Note: Intentionally ignores `enable` and always returns 1 (matching VMode4K30FF.mod)
 * so core.bin never unmaps this mod or wipes its FSL1 tail text on subsequent taps.
 *
 * Pure Thumb-2 soft-float (-mthumb -mfloat-abi=soft), zero SIMD/VFP, zero UND, zero .data.
 */

static FslStatus g_fsl __attribute__((section(".bss.fsl"), used));
static VideoPPShm *g_shm;
static uint8_t g_bss_pad[224];

static void write_slot_log(uint32_t pp, uint32_t seq) {
    char buf[96];
    uint32_t n = 0;
    const char *p = "VPP_SLOT v1.2 target=PP";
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
    g_bss_pad[0] = 1u;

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

    write_slot_log(nxt, g_shm->slot_seq);
    return 1;
}
