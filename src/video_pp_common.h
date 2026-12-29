#ifndef VIDEO_PP_COMMON_H
#define VIDEO_PP_COMMON_H

#include <stdint.h>

/* Shared RAM-only state between VideoPP.mod ("Auto PP") and VideoPPSlot.mod ("Auto PP Slot").
 * Mapped via MAP_SHARED on /tmp_bt/mods/video_pp.shm (tmpfs in RAM — ZERO SD card writes).
 */

#define VPP_SHM_MAGIC 0x56505031u /* "VPP1" */
#define VPP_SHM_VER   2u
#define VPP_SHM_SIZE  4096u
#define VPP_SHM_PATH  "/tmp_bt/mods/video_pp.shm"

#define VPP_DEFAULT_PP 10u /* PP10 (HLG) */

#define SYS_READ          3
#define SYS_WRITE         4
#define SYS_OPEN          5
#define SYS_CLOSE         6
#define SYS_MUNMAP        91
#define SYS_NANOSLEEP     162
#define SYS_MMAP2         192
#define SYS_STAT64        195
#define SYS_GETTID        224
#define SYS_CLOCK_GETTIME 263
#define SYS_ARM_CACHEFLUSH 0x0f0002u

#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR   2
#define O_CREAT  0x40
#define O_TRUNC  0x200

#define PROT_READ  1
#define PROT_WRITE 2
#define PROT_EXEC  4
#define MAP_SHARED    1
#define MAP_PRIVATE   2
#define MAP_ANONYMOUS 0x20

#define CLOCK_MONOTONIC 1

typedef struct {
    uint8_t magic[4];
    char    text[16];
} FslStatus;

typedef struct {
    volatile uint32_t magic;
    volatile uint32_t ver;
    volatile uint32_t target_pp;      /* 10, 9, or 8 */
    volatile uint32_t slot_seq;       /* bumped on each Auto PP Slot tap */
    volatile uint32_t apply_req;      /* 1 = ask VideoPP to re-apply new PP if active */
    volatile uint32_t enabled;        /* 1 = Auto PP active */
    volatile uint32_t auto_pp_active; /* 1 = plugin applied PP ON */
    volatile uint32_t lut_suspended;  /* 1 = plugin set zvc_fl4 mask=0 */
    volatile uint32_t in_movie_dial;  /* 1 = standard Movie dial active */
    volatile uint32_t is_rec;         /* 1 = movie recording active */
    volatile uint32_t applied_pp;     /* currently applied PP (0, 8, 9, 10) */
    volatile uint32_t user_pp_no;     /* last known user persisted PP (0..10) */
    volatile uint32_t tramp_va;       /* persistent RWX trampoline page (survives mod_off munmap!) */
    volatile uint32_t orig_mwf_add;   /* saved original libMWF AddParam target */
    volatile uint32_t orig_obj_async; /* saved original libObj IssueCommandAsync target */
    volatile uint32_t orig_obj_set;   /* saved original libObj AddParam target */
    volatile uint32_t vpp_fsl_va;     /* VideoPP.mod g_fsl address (0 when unloaded) */
    volatile uint32_t fsys_base;      /* libInfraFsys.so base VA (cached by VideoPP.mod) */
} VideoPPShm;

static inline int32_t vpp_sys3(int32_t n, uint32_t a, uint32_t b, uint32_t c) {
    register uint32_t r7 __asm__("r7") = (uint32_t)n;
    register uint32_t r0 __asm__("r0") = a;
    register uint32_t r1 __asm__("r1") = b;
    register uint32_t r2 __asm__("r2") = c;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
    return (int32_t)r0;
}

static inline int32_t vpp_sys6(int32_t n, uint32_t a, uint32_t b, uint32_t c,
                               uint32_t d, uint32_t e, uint32_t f) {
    register uint32_t r7 __asm__("r7") = (uint32_t)n;
    register uint32_t r0 __asm__("r0") = a;
    register uint32_t r1 __asm__("r1") = b;
    register uint32_t r2 __asm__("r2") = c;
    register uint32_t r3 __asm__("r3") = d;
    register uint32_t r4 __asm__("r4") = e;
    register uint32_t r5 __asm__("r5") = f;
    __asm__ volatile("svc #0"
                     : "+r"(r0)
                     : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5)
                     : "memory");
    return (int32_t)r0;
}

static inline void vpp_dmb_ish(void) { __asm__ volatile("dmb ish" ::: "memory"); }
static inline void vpp_dsb_sy(void)  { __asm__ volatile("dsb sy"  ::: "memory"); }
static inline void vpp_isb_sy(void)  { __asm__ volatile("isb sy"  ::: "memory"); }

static inline uint32_t vpp_sanitize_pp(uint32_t pp) {
    if (pp == 10u || pp == 9u || pp == 8u) return pp;
    return VPP_DEFAULT_PP;
}

static inline uint32_t vpp_next_pp(uint32_t pp) {
    if (pp == 10u) return 9u;
    if (pp == 9u)  return 8u;
    return 10u;
}

static inline void vpp_write_fsl_pp(FslStatus *fsl, int with_on, uint32_t pp) {
    if (!fsl) return;
    pp = vpp_sanitize_pp(pp);
    for (uint32_t i = 0; i < 16u; i++) fsl->text[i] = 0;
    uint32_t n = 0u;
    if (with_on) {
        fsl->text[n++] = 'O';
        fsl->text[n++] = 'N';
        fsl->text[n++] = ' ';
    }
    fsl->text[n++] = 'P';
    fsl->text[n++] = 'P';
    if (pp == 10u) {
        fsl->text[n++] = '1';
        fsl->text[n++] = '0';
    } else if (pp == 9u) {
        fsl->text[n++] = '9';
    } else {
        fsl->text[n++] = '8';
    }
    vpp_dmb_ish();
    /* Little-endian 0x46534C31 ("1LSF") for core.bin live Mods menu status */
    fsl->magic[0] = '1';
    fsl->magic[1] = 'L';
    fsl->magic[2] = 'S';
    fsl->magic[3] = 'F';
    vpp_dmb_ish();
}

static inline VideoPPShm *vpp_shm_map(void) {
    int32_t fd = vpp_sys3(SYS_OPEN, (uint32_t)VPP_SHM_PATH, O_RDWR | O_CREAT, 0666);
    if (fd < 0) return (VideoPPShm *)0;

    /* Ensure backing file is at least 4096 bytes without needing ftruncate */
    uint32_t probe = 0;
    int32_t r = vpp_sys3(SYS_READ, (uint32_t)fd, (uint32_t)&probe, sizeof(probe));
    if (r < (int32_t)sizeof(probe)) {
        uint8_t z[128];
        for (uint32_t i = 0; i < sizeof(z); i++) z[i] = 0;
        uint32_t rem = VPP_SHM_SIZE;
        while (rem > 0) {
            uint32_t chunk = rem > sizeof(z) ? sizeof(z) : rem;
            int32_t w = vpp_sys3(SYS_WRITE, (uint32_t)fd, (uint32_t)z, chunk);
            if (w <= 0) break;
            rem -= (uint32_t)w;
        }
    }

    int32_t mapped = vpp_sys6(SYS_MMAP2, 0u, VPP_SHM_SIZE, PROT_READ | PROT_WRITE,
                              MAP_SHARED, (uint32_t)fd, 0u);
    vpp_sys3(SYS_CLOSE, (uint32_t)fd, 0u, 0u);
    if ((uint32_t)mapped >= 0xfffff000u || mapped == 0) {
        return (VideoPPShm *)0;
    }

    VideoPPShm *shm = (VideoPPShm *)(uint32_t)mapped;
    if (shm->magic != VPP_SHM_MAGIC || shm->ver != VPP_SHM_VER) {
        uint8_t *p = (uint8_t *)shm;
        for (uint32_t i = 0; i < sizeof(VideoPPShm); i++) p[i] = 0;
        shm->target_pp = VPP_DEFAULT_PP;
        shm->ver = VPP_SHM_VER;
        vpp_dmb_ish();
        shm->magic = VPP_SHM_MAGIC;
        vpp_dmb_ish();
    } else {
        shm->target_pp = vpp_sanitize_pp(shm->target_pp);
    }
    return shm;
}

#endif /* VIDEO_PP_COMMON_H */
