/* MIT License - See NOTICE in src/mods/steady_rec/
 * SteadyRec.mod v1.2 -- Hardened Auto SteadyShot Toggle on Movie REC for Sony ILCE-7C FW 2.00.
 *
 * SMOD v2, flags=0x10 (ACTION, off_off=0, default OFF, no AUTO_ON) + FSL1 live status bar (__smod_bss+0).
 * Single-entry resident architecture:
 *   - First click loads code + __smod_bss once, resolves symbols/GetObjIf(8), installs 2 chain-safe
 *     GOT hooks, and activates ("REC SS OFF" / "录影关防抖 ON").
 *   - Subsequent clicks run directly on the resident mapping (core.bin never calls load_code() or
 *     memset() on __smod_bss again), eliminating OFF->ON GOT chain .bss wipe hazards with ZERO RWX pages.
 *   - Toggle OFF unlinks each GOT slot when at head (*slot == &hook) and quiesces via atomic in_hook
 *     refcount + bounded CLOCK_MONOTONIC/sched_yield wait (zero blocking sleep syscalls). If another mod
 *     chained ahead of SteadyRec, hooks stay safely resident in zero-cost pass-through mode.
 *
 * Backup.bin note (verified via ILCE-7C FW 2.00 libObj.so disassembly):
 *   - ObjCamera (0xa50000..0xbc0000) calls 0 Bkup_Write, but ModelMovieRec's completion/notify
 *     handler (0x64d9a0 -> 0x661374 -> 0x661314 -> BackupManager::Bkup_Write@0x109d68) persists
 *     the SteadyShot setting to /setting/Backup.bin on every REC start/stop.
 *   - Power loss during recording leaves SteadyShot OFF in Backup.bin until re-enabled in Sony menu.
 *   - Default OFF (optional mod); zero SD card writes; default build emits zero /tmp_bt logs.
 */
#include <stdint.h>

#ifndef A7C_TR
#ifdef A7C_LANG_EN
#define A7C_TR(zh, en) en
#else
#define A7C_TR(zh, en) zh
#endif
#endif

#define SYS_READ          3
#define SYS_WRITE         4
#define SYS_OPEN          5
#define SYS_CLOSE         6
#define SYS_LSEEK         19
#define SYS_SCHED_YIELD   158
#define SYS_CLOCK_GETTIME 263

#define O_RDONLY              0
#define O_WRONLY_CREAT_APPEND 0x441
#define SEEK_END              2
#define CLOCK_MONOTONIC       1

#define SR_FSL1_MAGIC        0x46534C31u /* "FSL1" */
#define SR_MAGIC             0x53524543u /* "SREC" */
#define SR_QUIESCE_MAX_MS    200u
#define SR_LOG_MAX_B         8192u

#define LIBDL_DLSYM_OFF      0x00000c49u
#define OFF_GET_OBJ_IF       0x0034d60cu /* void *GetObjIf(int id) in libObj.so */
#define GOT_MWF_ADDPARAM_OFF 0x00043b18u
#define GOT_OBJ_SETPARAM_OFF 0x013d09d8u

/* Verified empirically across ILCE-7C FW 2.00 captures & libObj.so disassembly. */
#define SS_CAT         0x3100u
#define SS_MID_MOVIE   0x7560u
#define SS_MID_STILL   0x755eu
#define SS_KEY_MOVIE   0x95d4u
#define SS_KEY_STILL   0x95d1u
#define SS_VAL_MOV_OFF 0x012du
#define SS_VAL_MOV_ON  0x012fu
#define SS_VAL_STL_OFF 0x012au
#define SS_VAL_STL_ON  0x012cu

typedef uint32_t (*fn_add_param_t)(void *self, uint32_t key, const void *param);
typedef int      (*fn_iss_async_t)(void *obj, void *cmd);
typedef uint32_t (*fn_get_u32_t)(const void *msg);
typedef void     (*fn_objmsg_ctor_t)(void *msg, uint32_t cat, uint32_t mid);
typedef void     (*fn_objmsg_dtor_t)(void *msg);
typedef void     (*fn_param_u32_ctor_t)(void *param, uint32_t val);
typedef void    *(*fn_dlsym_t)(void *handle, const char *sym);
typedef void    *(*fn_get_obj_if_t)(int id);

struct timespec_min { int32_t tv_sec; int32_t tv_nsec; };

struct sr_bss {
    uint32_t status_magic;        /* +0x00: 0x46534C31 ("FSL1") */
    char     status_text[16];     /* +0x04..+0x13: UTF-8 <= 15 B + NUL */
    uint32_t magic;               /* +0x14 */
    uint32_t inited;
    uint32_t enabled;
    uint32_t lock;
    uint32_t in_self;
    uint32_t in_hook;

    uint32_t is_rec;
    uint32_t user_ss_on;          /* 1=ON (default), 0=user turned OFF manually */
    uint32_t auto_disabled;       /* 1=we turned it OFF on REC start */
    uint32_t last_rec_ms;
    uint32_t last_shutter_ms;
    uint32_t last_auto_off_ms;
    uint32_t t0_ms;

    uint32_t ss_obj;
    uint32_t param_u32_ft;
    uint32_t off_cnt;
    uint32_t on_cnt;
    uint32_t ev_total;

    uint32_t obj_base;
    uint32_t mwf_base;
    uint32_t mwf_data_lo;
    uint32_t mwf_data_hi;
    uint32_t libdl_base;
    uint32_t err;
    uint32_t hook_mask;
    uint32_t log_capped;

    fn_add_param_t      *slot_mwf_add;
    fn_add_param_t      *slot_obj_set;
    fn_add_param_t       prev_mwf_add;
    fn_add_param_t       prev_obj_set;

    fn_add_param_t       sym_add_param;
    fn_iss_async_t       sym_iss_async;
    fn_get_u32_t         get_cat;
    fn_get_u32_t         get_mid;
    fn_objmsg_ctor_t     objmsg_ctor;
    fn_objmsg_dtor_t     objmsg_dtor;
    fn_param_u32_ctor_t  param_u32_ctor;

    char chunk[512];
    char line[384];
};
_Static_assert(sizeof(struct sr_bss) <= 2048u, "sr_bss must fit in --bss 2048");

extern uint8_t __smod_bss[] __attribute__((visibility("hidden")));
#define ST ((volatile struct sr_bss *)(void *)__smod_bss)

static inline int32_t sys1(int32_t n, uint32_t a) {
    register uint32_t r7 __asm__("r7") = (uint32_t)n;
    register uint32_t r0 __asm__("r0") = a;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7) : "memory");
    return (int32_t)r0;
}

static inline int32_t sys3(int32_t n, uint32_t a, uint32_t b, uint32_t c) {
    register uint32_t r7 __asm__("r7") = (uint32_t)n;
    register uint32_t r0 __asm__("r0") = a;
    register uint32_t r1 __asm__("r1") = b;
    register uint32_t r2 __asm__("r2") = c;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
    return (int32_t)r0;
}

static inline void dmb_ish(void) { __asm__ volatile("dmb ish" ::: "memory"); }
static inline void dsb_sy(void)  { __asm__ volatile("dsb"     ::: "memory"); }
static inline void isb_sy(void)  { __asm__ volatile("isb"     ::: "memory"); }

static uint32_t now_ms(void) {
    struct timespec_min ts = {0, 0};
    if (sys3(SYS_CLOCK_GETTIME, CLOCK_MONOTONIC, (uint32_t)(uintptr_t)&ts, 0u) != 0) return 0u;
    return (uint32_t)ts.tv_sec * 1000u + (uint32_t)ts.tv_nsec / 1000000u;
}

static void sr_quiesce(volatile struct sr_bss *st) {
    uint32_t t0 = now_ms();
    while (__atomic_load_n(&st->in_hook, __ATOMIC_ACQUIRE) != 0u) {
        if ((uint32_t)(now_ms() - t0) >= SR_QUIESCE_MAX_MS) {
            break;
        }
        (void)sys1(SYS_SCHED_YIELD, 0u);
    }
}

static void mem_zero(void *p, uint32_t n) {
    uint8_t *d = (uint8_t *)p;
    for (uint32_t i = 0; i < n; i++) d[i] = 0u;
}

static int sig_eq(const void *addr, const uint8_t *sig, uint32_t n) {
    const volatile uint8_t *p = (const volatile uint8_t *)addr;
    for (uint32_t i = 0; i < n; i++) {
        if (p[i] != sig[i]) return 0;
    }
    return 1;
}

static int str_contains(const char *s, uint32_t slen, const char *needle) {
    uint32_t nlen = 0u;
    while (needle[nlen]) nlen++;
    if (!nlen || slen < nlen) return 0;
    for (uint32_t i = 0u; i <= slen - nlen; i++) {
        uint32_t j = 0u;
        while (j < nlen && s[i + j] == needle[j]) j++;
        if (j == nlen) return 1;
    }
    return 0;
}

static uint32_t parse_hex(const char *s, uint32_t maxn, uint32_t *out) {
    uint32_t v = 0u, i = 0u;
    while (i < maxn) {
        char c = s[i];
        uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
        else break;
        v = (v << 4) | d;
        i++;
    }
    *out = v;
    return i;
}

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
    for (uint32_t i = 0u; i < 16u; i++) ST->status_text[i] = tmp[i];
    __asm__ volatile("" ::: "memory");
    ST->status_magic = SR_FSL1_MAGIC;
}

static void set_status_err(uint32_t code) {
    char tmp[16];
    const char *pfx = A7C_TR("错误 ", "Err ");
    uint32_t n = 0u;
    while (pfx[n] && n < 12u) { tmp[n] = pfx[n]; n++; }
    tmp[n++] = (char)('0' + (code % 10u));
    tmp[n] = '\0';
    set_status(tmp);
}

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
    int32_t fd = sys3(SYS_OPEN, (uint32_t)(uintptr_t)"/tmp_bt/mods/steady_rec.log", O_WRONLY_CREAT_APPEND, 0644u);
    if (fd >= 0) {
        int32_t sz = sys3(SYS_LSEEK, (uint32_t)fd, 0u, SEEK_END);
        if (sz < 0 || (uint32_t)sz > SR_LOG_MAX_B || (uint32_t)n > SR_LOG_MAX_B - (uint32_t)sz) {
            ST->log_capped = 1u;
        } else {
            (void)sys3(SYS_WRITE, (uint32_t)fd, (uint32_t)(uintptr_t)buf, (uint32_t)n);
        }
        (void)sys3(SYS_CLOSE, (uint32_t)fd, 0u, 0u);
    }
}
#else
static void log_line(const char *tag, uint32_t a, uint32_t b) {
    (void)tag; (void)a; (void)b;
}
#endif

static void process_map_line(volatile struct sr_bss *st, const char *line, uint32_t ll) {
    uint32_t start = 0u, end = 0u;
    uint32_t n = parse_hex(line, ll, &start);
    if (!n || n >= ll || line[n] != '-') return;
    uint32_t n2 = parse_hex(line + n + 1u, ll - n - 1u, &end);
    if (!n2 || n + 1u + n2 >= ll || line[n + 1u + n2] != ' ') return;
    if (end <= start) return;
    const char *perms = line + n + 1u + n2 + 1u;
    if (ll - (n + 1u + n2 + 1u) < 4u) return;

    if (st->mwf_base && !st->mwf_data_lo &&
        perms[0] == 'r' && perms[1] == 'w' && perms[3] == 'p' &&
        str_contains(line, ll, "libMWF.so")) {
        uint32_t slot = st->mwf_base + GOT_MWF_ADDPARAM_OFF;
        if (slot >= start && slot + 4u <= end) {
            st->mwf_data_lo = start;
            st->mwf_data_hi = end;
        }
    }
    if (perms[0] == 'r' && perms[2] == 'x' && perms[3] == 'p' &&
        str_contains(line, ll, " 00000000 ") && start >= 0x8000u) {
        const volatile uint32_t *hdr = (const volatile uint32_t *)(uintptr_t)start;
        if (*hdr != 0x464c457fu) return;
        if (!st->obj_base && str_contains(line, ll, "libObj.so")) st->obj_base = start;
        if (!st->mwf_base && str_contains(line, ll, "libMWF.so")) st->mwf_base = start;
        if (!st->libdl_base && (str_contains(line, ll, "libdl-2.11.2.so") ||
                                str_contains(line, ll, "libdl.so"))) st->libdl_base = start;
    }
}

static void scan_maps(volatile struct sr_bss *st) {
    st->obj_base = 0u; st->mwf_base = 0u; st->mwf_data_lo = 0u; st->mwf_data_hi = 0u; st->libdl_base = 0u;
    int32_t fd = sys3(SYS_OPEN, (uint32_t)(uintptr_t)"/proc/self/maps", O_RDONLY | 0x8000u, 0u);
    if (fd < 0) fd = sys3(SYS_OPEN, (uint32_t)(uintptr_t)"/proc/self/maps", O_RDONLY, 0u);
    if (fd < 0) return;
    char *chunk = (char *)st->chunk;
    char *line = (char *)st->line;
    uint32_t ll = 0u;
    for (;;) {
        int32_t r = sys3(SYS_READ, (uint32_t)fd, (uint32_t)(uintptr_t)chunk, sizeof(st->chunk));
        if (r <= 0) break;
        for (int32_t i = 0; i < r; i++) {
            char c = chunk[i];
            if (c == '\n') { line[ll] = '\0'; process_map_line(st, line, ll); ll = 0u; }
            else if (ll + 1u < sizeof(st->line)) line[ll++] = c;
        }
    }
    if (ll > 0u) { line[ll] = '\0'; process_map_line(st, line, ll); }
    (void)sys3(SYS_CLOSE, (uint32_t)fd, 0u, 0u);
}

static int send_ss_cmd(volatile struct sr_bss *st, void *obj, uint32_t mid, uint32_t key, uint32_t val, uint32_t pft) {
    uint8_t msg[32];
    uint32_t pval[8];
    mem_zero(msg, sizeof(msg));
    mem_zero(pval, sizeof(pval));

    st->objmsg_ctor(msg, SS_CAT, mid);
    if (st->param_u32_ctor) {
        st->param_u32_ctor(pval, val);
    } else {
        pval[0] = val;
        pval[1] = pft;
    }
    (void)st->sym_add_param(msg, key, pval);
    int rc = st->sym_iss_async(obj, msg);
    st->objmsg_dtor(msg);
    return rc;
}

static void apply_ss(volatile struct sr_bss *st, uint32_t turn_on) {
    void *obj = (void *)(uintptr_t)__atomic_load_n(&st->ss_obj, __ATOMIC_ACQUIRE);
    uint32_t pft = __atomic_load_n(&st->param_u32_ft, __ATOMIC_ACQUIRE);
    if ((uintptr_t)obj < 0x10000u || (!st->param_u32_ctor && pft < 0x10000u)) {
        log_line("no_obj", (uint32_t)(uintptr_t)obj, pft);
        return;
    }
    __atomic_store_n(&st->in_self, 1u, __ATOMIC_RELEASE);
    dmb_ish();
    int rc1 = send_ss_cmd(st, obj, SS_MID_MOVIE, SS_KEY_MOVIE, turn_on ? SS_VAL_MOV_ON : SS_VAL_MOV_OFF, pft);
    int rc2 = send_ss_cmd(st, obj, SS_MID_STILL, SS_KEY_STILL, turn_on ? SS_VAL_STL_ON : SS_VAL_STL_OFF, pft);
    dmb_ish();
    __atomic_store_n(&st->in_self, 0u, __ATOMIC_RELEASE);

    if (turn_on) {
        st->on_cnt++;
    } else {
        uint32_t t = now_ms();
        st->last_auto_off_ms = t ? t : 1u;
        st->off_cnt++;
    }
    log_line(turn_on ? "ss_on" : "ss_off", (uint32_t)rc1, (uint32_t)rc2);
}

/* ---------- Hook 1: track manual SteadyShot changes (libObj PLT AddParam, key 0x95d4) ---------- */
static uint32_t sr_obj_set_hook(void *self, uint32_t key, const void *param) {
    volatile struct sr_bss *st = ST;
    (void)__atomic_add_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);

    fn_add_param_t orig = st->prev_obj_set;
    uint32_t rc = orig ? orig(self, key, param) : 0u;

    if (__atomic_load_n(&st->inited, __ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&st->in_self, __ATOMIC_ACQUIRE) &&
        key == SS_KEY_MOVIE && (uintptr_t)param >= 0x10000u) {
        const uint32_t *pw = (const uint32_t *)param;
        uint32_t val = pw[0];
        if (!st->param_u32_ft && pw[1] >= 0x10000u) st->param_u32_ft = pw[1];
        if (val == SS_VAL_MOV_OFF) {
            uint32_t now = now_ms();
            int is_self_echo = st->auto_disabled &&
                (st->is_rec || (st->last_auto_off_ms != 0u && (now - st->last_auto_off_ms) < 2000u));
            if (!is_self_echo) {
                st->user_ss_on = 0u;
                st->auto_disabled = 0u;
                log_line("user_off", val, pw[1]);
            }
        } else if (val == SS_VAL_MOV_ON) {
            st->user_ss_on = 1u;
            st->auto_disabled = 0u;
            log_line("user_on", val, pw[1]);
        }
    }

    (void)__atomic_sub_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    return rc;
}

/* ---------- Hook 2: chain-safe libMWF.so ObjMsg::AddParam (REC start/stop state machine) ---------- */
static uint32_t sr_mwf_add_hook(void *self, uint32_t key, const void *param) {
    volatile struct sr_bss *st = ST;
    (void)__atomic_add_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);

    fn_add_param_t orig = st->prev_mwf_add;
    uint32_t rc = orig ? orig(self, key, param) : 0u;

    if (__atomic_load_n(&st->inited, __ATOMIC_ACQUIRE) &&
        __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&st->in_self, __ATOMIC_ACQUIRE) &&
        key == 0x1003u && (uintptr_t)self >= 0x10000u && (uintptr_t)param >= 0x10000u &&
        st->get_cat && st->get_mid && st->get_cat(self) == 0x2000u) {
        uint32_t action = 0u; /* 0=none, 1=turn OFF, 2=turn ON */
        uint32_t expected = 0u;
        if (__atomic_compare_exchange_n(&st->lock, &expected, 1u, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
            uint32_t pin = st->get_mid(self);
            uint32_t cat = st->get_cat(param);
            uint32_t mid = st->get_mid(param);
            uint32_t now = now_ms();
            st->ev_total++;

            if (cat == 0x200au && mid == 0x1026u) {
                st->last_shutter_ms = now ? now : 1u;
                if (st->is_rec) {
                    st->is_rec = 0u;
                    if (st->auto_disabled) { st->auto_disabled = 0u; action = 2u; }
                }
            } else if (cat == 0x2004u && mid == 0x1004u) {
                int recent_shutter = (st->last_shutter_ms != 0u && (now - st->last_shutter_ms) < 1000u);
                if (!recent_shutter && (st->last_rec_ms == 0u || (now - st->last_rec_ms) >= 300u)) {
                    st->last_rec_ms = now ? now : 1u;
                    if (!st->is_rec) {
                        st->is_rec = 1u;
                        if (st->user_ss_on && !st->auto_disabled) {
                            st->auto_disabled = 1u;
                            action = 1u;
                        }
                    } else {
                        st->is_rec = 0u;
                        if (st->auto_disabled) {
                            st->auto_disabled = 0u;
                            action = 2u;
                        }
                    }
                }
            } else if (cat == 0x2005u && mid == 0x1002u) {
                if (st->is_rec && (st->last_rec_ms == 0u || (now - st->last_rec_ms) >= 300u)) {
                    st->is_rec = 0u;
                    if (st->auto_disabled) { st->auto_disabled = 0u; action = 2u; }
                }
            } else if (cat == 0x2001u && mid == 0x1029u && pin == 0x2001u) {
                if (st->is_rec) {
                    st->is_rec = 0u;
                    if (st->auto_disabled) { st->auto_disabled = 0u; action = 2u; }
                }
            } else if (cat == 0x2009u || cat == 0x200cu) {
                if (st->is_rec) {
                    st->is_rec = 0u;
                    if (st->auto_disabled) { st->auto_disabled = 0u; action = 2u; }
                }
            }

            __atomic_store_n(&st->lock, 0u, __ATOMIC_RELEASE);
        }

        if (action == 1u) {
            apply_ss(st, 0u);
        } else if (action == 2u) {
            apply_ss(st, 1u);
        }
    }

    (void)__atomic_sub_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    return rc;
}

static void attach_got_hooks(volatile struct sr_bss *st) {
    uint32_t mask = st->hook_mask;
    if (!(mask & 1u) && st->slot_mwf_add && *st->slot_mwf_add != &sr_mwf_add_hook) {
        st->prev_mwf_add = *st->slot_mwf_add;
        dsb_sy();
        *st->slot_mwf_add = &sr_mwf_add_hook;
        mask |= 1u;
    }
    if (!(mask & 2u) && st->slot_obj_set && *st->slot_obj_set != &sr_obj_set_hook) {
        st->prev_obj_set = *st->slot_obj_set;
        dsb_sy();
        *st->slot_obj_set = &sr_obj_set_hook;
        mask |= 2u;
    }
    dsb_sy();
    isb_sy();
    st->hook_mask = mask;
}

static void detach_got_hooks_safe(volatile struct sr_bss *st) {
    uint32_t mask = st->hook_mask;
    if ((mask & 1u) && st->slot_mwf_add && *st->slot_mwf_add == &sr_mwf_add_hook && st->prev_mwf_add) {
        *st->slot_mwf_add = st->prev_mwf_add;
        mask &= ~1u;
    }
    if ((mask & 2u) && st->slot_obj_set && *st->slot_obj_set == &sr_obj_set_hook && st->prev_obj_set) {
        *st->slot_obj_set = st->prev_obj_set;
        mask &= ~2u;
    }
    dsb_sy();
    isb_sy();
    sr_quiesce(st);
    st->hook_mask = mask;
}

static int sr_init_once(volatile struct sr_bss *st) {
    st->magic = SR_MAGIC;
    st->lock = 0u;
    st->in_self = 0u;
    st->in_hook = 0u;
    st->err = 0u;
    st->hook_mask = 0u;
    st->is_rec = 0u;
    st->user_ss_on = 1u;
    st->auto_disabled = 0u;
    st->last_rec_ms = 0u;
    st->last_shutter_ms = 0u;
    st->last_auto_off_ms = 0u;
    st->ss_obj = 0u;
    st->param_u32_ft = 0u;
    st->off_cnt = 0u;
    st->on_cnt = 0u;
    st->ev_total = 0u;
    st->t0_ms = now_ms();

    scan_maps(st);
    if (!st->obj_base) { st->err = 1u; return -1; }
    if (!st->mwf_base || !st->mwf_data_lo || !st->mwf_data_hi) { st->err = 2u; return -2; }
    if (!st->libdl_base) { st->err = 3u; return -3; }

    fn_dlsym_t dlsym_fn = (fn_dlsym_t)(uintptr_t)(st->libdl_base + LIBDL_DLSYM_OFF);
    st->sym_add_param  = (fn_add_param_t)     dlsym_fn(0, "_ZN3MWF6ObjMsg8AddParamEjPKNS_5ParamE");
    st->sym_iss_async  = (fn_iss_async_t)     dlsym_fn(0, "_ZN3MWF5ObjIf17IssueCommandAsyncEPvPNS_6ObjMsgE");
    st->get_cat        = (fn_get_u32_t)       dlsym_fn(0, "_ZNK3MWF6ObjMsg13GetCategoryIdEv");
    st->get_mid        = (fn_get_u32_t)       dlsym_fn(0, "_ZNK3MWF6ObjMsg12GetMessageIdEv");
    st->objmsg_ctor    = (fn_objmsg_ctor_t)   dlsym_fn(0, "_ZN3MWF6ObjMsgC1Ejj");
    st->objmsg_dtor    = (fn_objmsg_dtor_t)   dlsym_fn(0, "_ZN3MWF6ObjMsgD1Ev");
    st->param_u32_ctor = (fn_param_u32_ctor_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIjLNS_5Param4TypeE8EEC1Ej");
    void *ft_sym       =                      dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIjLNS_5Param4TypeE8E9funcTableE");
    if (ft_sym) st->param_u32_ft = (uint32_t)(uintptr_t)ft_sym;

    if (!st->sym_add_param || !st->sym_iss_async || !st->get_cat || !st->get_mid ||
        !st->objmsg_ctor || !st->objmsg_dtor) {
        st->err = 4u;
        return -4;
    }

    /* Acquire ObjCamera (ObjIf 8) directly on UI thread via signature-verified GetObjIf(8). */
    static const uint8_t sig_objif[6] = {0x80u, 0xb5u, 0x00u, 0xafu, 0xbdu, 0xe8u};
    if (sig_eq((const void *)(uintptr_t)(st->obj_base + OFF_GET_OBJ_IF), sig_objif, 6u)) {
        fn_get_obj_if_t get_obj_if = (fn_get_obj_if_t)(uintptr_t)(st->obj_base + OFF_GET_OBJ_IF + 1u);
        void *o8 = get_obj_if(8);
        if ((uintptr_t)o8 >= 0x10000u) {
            __atomic_store_n(&st->ss_obj, (uint32_t)(uintptr_t)o8, __ATOMIC_RELEASE);
        }
    }
    if (__atomic_load_n(&st->ss_obj, __ATOMIC_ACQUIRE) < 0x10000u) {
        st->err = 5u;
        return -5;
    }

    st->slot_mwf_add = (fn_add_param_t *)(uintptr_t)(st->mwf_base + GOT_MWF_ADDPARAM_OFF);
    st->slot_obj_set = (fn_add_param_t *)(uintptr_t)(st->obj_base + GOT_OBJ_SETPARAM_OFF);
    if (!*st->slot_mwf_add || !*st->slot_obj_set) {
        st->err = 6u;
        return -6;
    }

    __atomic_store_n(&st->inited, 1u, __ATOMIC_RELEASE);
    return 0;
}

/* Single-entry --action toggle (flags=0x10, off_off=0):
 * core.bin loads once and calls sr_life(1) on every subsequent click without wiping __smod_bss. */
__attribute__((section(".text.arri_life"), visibility("default"), used))
int sr_life(int enable) {
    volatile struct sr_bss *st = ST;

    if (!enable) {
        if (!__atomic_load_n(&st->inited, __ATOMIC_ACQUIRE)) return 0;
        __atomic_store_n(&st->enabled, 0u, __ATOMIC_RELEASE);
        dmb_ish();
        if (__atomic_exchange_n(&st->auto_disabled, 0u, __ATOMIC_ACQ_REL)) {
            __atomic_store_n(&st->is_rec, 0u, __ATOMIC_RELEASE);
            apply_ss(st, 1u);
        } else {
            __atomic_store_n(&st->is_rec, 0u, __ATOMIC_RELEASE);
        }
        detach_got_hooks_safe(st);
        set_status("OFF");
        log_line("off", st->hook_mask, st->off_cnt);
        return 0;
    }

    if (!__atomic_load_n(&st->inited, __ATOMIC_ACQUIRE)) {
        if (sr_init_once(st) != 0) {
            set_status_err(st->err);
            log_line("init_err", st->err, 0u);
            return -1;
        }
    }

    __atomic_store_n(&st->enabled, 1u, __ATOMIC_RELEASE);
    dmb_ish();
    attach_got_hooks(st);
    set_status(A7C_TR("关防抖 ON", "REC SS OFF"));
    log_line("on", st->hook_mask, st->ss_obj);
    return 0;
}
