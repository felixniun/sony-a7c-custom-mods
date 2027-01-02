/* MIT License - See NOTICE in src/mods/video_pp/
 * VideoPP.mod v2.0 -- Unified SMNU Auto Picture Profile & LookPicker Sync for Sony ILCE-7C FW 2.00.
 *
 * SMOD v2 + SMNU (flags=0x20, default OFF, no AUTO_ON):
 *   - Merges former VideoPP.mod + VideoPPSlot.mod into a single SMNU module (saves 1 mod slot,
 *     eliminates /tmp_bt/mods/video_pp.shm and cross-mod .bss writes, and avoids closing MENU
 *     on every option change).
 *   - Submenu items (__smod_bss + 0):
 *       cfg[0]: Target PP  (0 = PP10, 1 = PP9, 2 = PP8)
 *     (LookPicker LUT is automatically paused in Movie/REC and restored on exit.)
 *   - Thread-Safe Architecture:
 *       All viewUnified2.so singleton lookups, BackupManager reads, and 44-param App2Obj table
 *       conversions run ONLY in vpp_on() on the Appframework UI thread and cache PP0/PP8/PP9/PP10
 *       in __smod_bss. Runtime hooks on worker threads never call viewUnified2.so C++ methods or
 *       BackupManager; dial state is read lock-free from cached [big_inst + 0xd78] and
 *       [tree_inst + 0x1], and send_pp_cmd() uses pure libMWF + IssueCommandAsync.
 *   - Hardened Lifecycle (WP-1..WP-7 compliant):
 *       * ZERO runtime RWX mmap2 allocations (no PROT_EXEC, no cacheflush).
 *       * ZERO blocking sleep syscalls (atomic in_hook refcount + CLOCK_MONOTONIC + sched_yield).
 *       * ZERO LookPicker log polling (always auto-pauses LookPicker LUT in Movie/REC and restores on exit).
 *       * ZERO Backup.bin writes (CommonRelayParam(1) = 0x77770000 | pp_no skips Bkup_Write).
 *       * Default build emits ZERO /tmp_bt or /tmp logs (-DDEBUG_LOG capped at 8 KiB).
 */
#include <stdint.h>

#define SYS_READ          3
#define SYS_WRITE         4
#define SYS_OPEN          5
#define SYS_CLOSE         6
#define SYS_LSEEK         19
#define SYS_SCHED_YIELD   158
#define SYS_GETTID        224
#define SYS_CLOCK_GETTIME 263

#define O_RDONLY              0
#define O_WRONLY_CREAT_APPEND 0x441
#define SEEK_END              2
#define CLOCK_MONOTONIC       1

#define VPP_MAGIC            0x56505032u /* "VPP2" */
#define VPP_QUIESCE_MAX_MS   200u
#define VPP_LOG_MAX_B        8192u

#define LIBDL_DLSYM_OFF      0x00000c49u
#define GOT_MWF_ADDPARAM_OFF 0x00043b18u
#define GOT_OBJ_ASYNC_OFF    0x013cf434u
#define GOT_OBJ_SETPARAM_OFF 0x013d09d8u

/* Verified ILCE-7C FW 2.00 libObj.so offsets. */
#define OFF_GET_OBJ_IF       0x0034d60cu /* void *GetObjIf(int id) */
#define OFF_PP_TABLE_INIT    0x004915dcu /* void init_pp_tables(void *buf_0x1ad4) */
#define OFF_PP_APP2OBJ       0x004a4384u /* int pvt_ChangePictureProfileParamApp2Obj(this, idx, app, *obj) */

/* Verified viewUnified2.so field offsets. */
#define OFF_BIGUTIL_DIAL     0x00000d78u
#define OFF_TREEID_IS_MR     0x00000001u

/* Picture Profile, Mode & Recording Command IDs (ILCE-7C FW 2.00 disassembly-verified). */
#define PP_CAT               0x3100u
#define PP_MID_SET_CMD       0x75aeu
#define PP_MID_SET_CMP       0x75afu
#define PP_BKUP_NO_KEY       0x0107031cu
#define SQ_BKUP_SEL_KEY      0x0107156au
#define PP_RELAY_OSD_HI      0x77770000u
#define PP_PARAM_MODE_KEY    0x9a53u
#define PP_VAL_MODE_OFF      0x050cu
#define PP_VAL_MODE_ON       0x050du

#define PARAM_EE_TYPE        0x9502u
#define VAL_EE_MOVIE         0x0003u
#define VAL_EE_STILL         0x0004u
#define VAL_EE_HSMOVIE       0x0005u
#define VAL_EE_SHSMOVIE      0x03a6u
#define PARAM_EXP_MODE       0x95c7u
#define PARAM_SQ_MODE        0x9b1du
#define VAL_SQ_OFF           0x05a6u
#define VAL_SQ_ON            0x05a7u

#define REC_MID_START        0xa000u
#define REC_MID_STOP         0xa001u

/* zvc_fl4.ko magic FD for non-destructive 4-stage ISP LUT mask (0=bypass, 0xf=full). */
#define ZVC_FD_MASK          0x7e58u
#define DIAL_CODE_MOVIE      0x0au

struct timespec_min { int32_t tv_sec; int32_t tv_nsec; };

typedef uint32_t (*fn_add_param_t)(void *self, uint32_t key, const void *param);
typedef int      (*fn_iss_async_t)(void *obj, void *cmd);
typedef uint32_t (*fn_get_u32_t)(const void *msg);
typedef void     (*fn_objmsg_ctor_t)(void *msg, uint32_t cat, uint32_t mid);
typedef void     (*fn_objmsg_dtor_t)(void *msg);
typedef int      (*fn_set_relay_t)(void *msg, uint32_t idx, const void *param);
typedef const void *(*fn_get_relay_t)(const void *msg, uint32_t idx);
typedef void    *(*fn_dlsym_t)(void *handle, const char *sym);

typedef void (*fn_ctor_i8_t) (void *p, int8_t   v);
typedef void (*fn_ctor_u8_t) (void *p, uint8_t  v);
typedef void (*fn_ctor_i16_t)(void *p, int16_t  v);
typedef void (*fn_ctor_u16_t)(void *p, uint16_t v);
typedef void (*fn_ctor_i32_t)(void *p, int32_t  v);
typedef void (*fn_ctor_u32_t)(void *p, uint32_t v);
typedef void (*fn_dtor_p_t)  (void *p);

typedef int  (*fn_bkup_read_t)(int key, void *buf);
typedef int  (*fn_bkup_size_t)(int key);
typedef void *(*fn_get_obj_if_t)(int id);
typedef void (*fn_pp_tbl_init_t)(void *buf);
typedef int  (*fn_pp_app2obj_t)(void *self, uint32_t idx, uint32_t app_val, uint32_t *obj_val);
typedef void *(*fn_get_inst_t)(void);
typedef uint32_t (*fn_get_dial_t)(void *self, uint32_t flag);

struct vpp_bss {
    uint8_t  cfg[8];          /* +0x00: SMNU cfg[0]=Target PP (0=PP10,1=PP9,2=PP8) */
    uint32_t magic;
    uint32_t inited;
    uint32_t enabled;
    uint32_t lock;
    uint32_t busy;
    uint32_t in_self;
    uint32_t in_hook;
    uint32_t apply_req;
    uint32_t ui_tid;

    uint32_t in_movie_dial;
    uint32_t pre_rec;
    uint32_t is_rec;
    uint32_t auto_pp_active;
    uint32_t lut_suspended;
    uint32_t applied_pp;
    uint32_t user_pp_no;
    uint32_t sq_submode;
    uint32_t ee_type;
    uint32_t is_mr_flag;

    uint32_t last_dial_code;
    uint32_t last_dial_poll_ms;
    uint32_t last_pre_rec_ms;
    uint32_t last_rec_ms;
    uint32_t last_shutter_ms;
    uint32_t t0_ms;

    uint32_t ss_obj;
    uint32_t ss_obj_from_getif;
    uint32_t pp_on_cnt;
    uint32_t pp_off_cnt;
    uint32_t lut_off_cnt;
    uint32_t lut_on_cnt;
    uint32_t cmp_ok_cnt;
    uint32_t cmp_err_cnt;
    uint32_t last_cmp_res;
    int32_t  last_lut_rc;
    int32_t  last_pp_rc;
    uint32_t ev_total;
    uint32_t log_capped;

    uint32_t obj_base;
    uint32_t mwf_base;
    uint32_t mwf_data_lo;
    uint32_t mwf_data_hi;
    uint32_t libdl_base;
    uint32_t err;
    uint32_t hook_mask;
    uint32_t diag_flags;
    uint32_t pp_cache_ready;
    uint32_t unlinked_clean;

    void *big_inst;
    void *tree_inst;

    fn_add_param_t *slot_mwf_add;
    fn_iss_async_t *slot_obj_async;
    fn_add_param_t *slot_obj_set;

    fn_add_param_t  prev_mwf_add;
    fn_iss_async_t  prev_obj_async;
    fn_add_param_t  prev_obj_set;

    fn_add_param_t   sym_add_param;
    fn_iss_async_t   sym_iss_async;
    fn_get_u32_t     get_cat;
    fn_get_u32_t     get_mid;
    fn_objmsg_ctor_t objmsg_ctor;
    fn_objmsg_dtor_t objmsg_dtor;
    fn_set_relay_t   set_relay;
    fn_get_relay_t   get_relay;

    fn_ctor_i8_t  ctor_i8;
    fn_ctor_u8_t  ctor_u8;
    fn_ctor_i16_t ctor_i16;
    fn_ctor_u16_t ctor_u16;
    fn_ctor_i32_t ctor_i32;
    fn_ctor_u32_t ctor_u32;

    fn_dtor_p_t   dtor_i8;
    fn_dtor_p_t   dtor_u8;
    fn_dtor_p_t   dtor_i16;
    fn_dtor_p_t   dtor_u16;
    fn_dtor_p_t   dtor_i32;
    fn_dtor_p_t   dtor_u32;

    fn_bkup_read_t   bkup_read;
    fn_bkup_size_t   bkup_size;
    fn_get_obj_if_t  fn_get_obj_if;
    fn_pp_tbl_init_t fn_pp_tbl_init;
    fn_pp_app2obj_t  fn_pp_app2obj;
    fn_get_inst_t    fn_big_inst;
    fn_get_dial_t    fn_get_dial;
    fn_get_inst_t    fn_tree_inst;

    uint32_t dummy_this[16];
    uint32_t pp_cache[4][44]; /* [0]=PP0(OFF), [1]=PP8, [2]=PP9, [3]=PP10 */
    uint8_t  pp_tbl[0x1ae0u] __attribute__((aligned(16)));
    char     chunk[512];
    char     line[384];
};
_Static_assert(sizeof(struct vpp_bss) <= 12288u, "vpp_bss must fit in --bss 12288");

extern uint8_t __smod_bss[] __attribute__((visibility("hidden")));
#define ST ((volatile struct vpp_bss *)(void *)__smod_bss)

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

static void vpp_quiesce(volatile struct vpp_bss *st) {
    uint32_t t0 = now_ms();
    while (__atomic_load_n(&st->in_hook, __ATOMIC_ACQUIRE) != 0u) {
        if ((uint32_t)(now_ms() - t0) >= VPP_QUIESCE_MAX_MS) {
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

#ifdef DEBUG_LOG
static void log_line(volatile struct vpp_bss *st, const char *tag, uint32_t a, uint32_t b) {
    if (st->log_capped) return;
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
    int32_t fd = sys3(SYS_OPEN, (uint32_t)(uintptr_t)"/tmp_bt/mods/video_pp.log", O_WRONLY_CREAT_APPEND, 0644u);
    if (fd >= 0) {
        int32_t sz = sys3(SYS_LSEEK, (uint32_t)fd, 0u, SEEK_END);
        if (sz < 0 || (uint32_t)sz > VPP_LOG_MAX_B || (uint32_t)n > VPP_LOG_MAX_B - (uint32_t)sz) {
            st->log_capped = 1u;
        } else {
            (void)sys3(SYS_WRITE, (uint32_t)fd, (uint32_t)(uintptr_t)buf, (uint32_t)n);
        }
        (void)sys3(SYS_CLOSE, (uint32_t)fd, 0u, 0u);
    }
}
#else
static void log_line(volatile struct vpp_bss *st, const char *tag, uint32_t a, uint32_t b) {
    (void)st; (void)tag; (void)a; (void)b;
}
#endif

static uint32_t target_pp_from_cfg(volatile struct vpp_bss *st) {
    uint8_t sel = st->cfg[0];
    if (sel == 1u) return 9u;
    if (sel == 2u) return 8u;
    return 10u;
}

static int lut_keep_on(volatile struct vpp_bss *st) {
    (void)st;
    return 0; /* Always auto-pause LookPicker LUT in Movie/REC and restore on exit. */
}

static uint32_t pp_no_to_cache_idx(uint32_t pp_no) {
    if (pp_no == 0u)  return 0u;
    if (pp_no == 8u)  return 1u;
    if (pp_no == 9u)  return 2u;
    if (pp_no == 10u) return 3u;
    return 3u;
}

static void process_map_line(volatile struct vpp_bss *st, const char *line, uint32_t ll) {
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

static void scan_maps(volatile struct vpp_bss *st) {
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

static int bkup_read_signed(volatile struct vpp_bss *st, uint32_t key, int32_t *out_val) {
    if (!st->bkup_read || !st->bkup_size) return 0;
    int sz = st->bkup_size((int)key);
    if (sz == 1) {
        int8_t v = 0;
        if (st->bkup_read((int)key, &v) != 0) return 0;
        *out_val = (int32_t)v;
        return 1;
    } else if (sz == 2) {
        int16_t v = 0;
        if (st->bkup_read((int)key, &v) != 0) return 0;
        *out_val = (int32_t)v;
        return 1;
    } else if (sz == 4) {
        int32_t v = 0;
        if (st->bkup_read((int)key, &v) != 0) return 0;
        *out_val = v;
        return 1;
    }
    return 0;
}

static void load_pp_caches_ui(volatile struct vpp_bss *st) {
    static const uint32_t k_pp_nos[4] = { 0u, 8u, 9u, 10u };
    const uint32_t *msg_ids = (const uint32_t *)(const void *)(st->pp_tbl + 0x0b0u);

    for (uint32_t s = 0u; s < 4u; s++) {
        uint32_t pp_no = k_pp_nos[s];
        const uint32_t *bkup_keys = (const uint32_t *)(const void *)(st->pp_tbl + 0x420u + pp_no * 0xb0u);
        for (uint32_t i = 0u; i < 44u; i++) {
            int32_t app_val = 0;
            (void)bkup_read_signed(st, bkup_keys[i], &app_val);
            uint32_t ov = 0u;
            int ok = st->fn_pp_app2obj((void *)st->dummy_this, i, (uint32_t)app_val, &ov);
            st->pp_cache[s][i] = ok ? ov : (uint32_t)app_val;
            if (msg_ids[i] == PP_PARAM_MODE_KEY) {
                st->pp_cache[s][i] = (pp_no == 0u) ? PP_VAL_MODE_OFF : PP_VAL_MODE_ON;
            }
        }
    }
    dmb_ish();
    st->pp_cache_ready = 1u;
    st->diag_flags |= 0x02u;
}

static uint32_t query_is_standard_movie_fast(volatile struct vpp_bss *st, uint32_t *dial_out) {
    uint32_t dial = 0u;
    if ((uintptr_t)st->big_inst >= 0x10000u) {
        dial = *(const volatile uint32_t *)((const uint8_t *)st->big_inst + OFF_BIGUTIL_DIAL);
    }
    if (dial_out) *dial_out = dial;
    st->last_dial_code = dial;

    uint32_t is_mr = 0u;
    if ((uintptr_t)st->tree_inst >= 0x10000u) {
        is_mr = (uint32_t)(*(const volatile uint8_t *)((const uint8_t *)st->tree_inst + OFF_TREEID_IS_MR));
    }
    if (dial == 0x07u || dial == 0x13u || dial == 0x14u) is_mr = 1u;
    st->is_mr_flag = is_mr;
    if (is_mr != 0u) return 0u;

    if (st->sq_submode != 0u || dial == 0x15u ||
        st->ee_type == VAL_EE_HSMOVIE || st->ee_type == VAL_EE_SHSMOVIE) {
        return 0u;
    }

    if (dial == DIAL_CODE_MOVIE) return 1u;
    if (st->ee_type == VAL_EE_MOVIE && dial != 0x01u && dial != 0x03u &&
        dial != 0x04u && dial != 0x05u && dial != 0x06u) {
        return 1u;
    }
    return 0u;
}

static void set_lut_mask(volatile struct vpp_bss *st, uint32_t mask) {
    int32_t rc = sys3(SYS_WRITE, ZVC_FD_MASK, 0u, mask);
    st->last_lut_rc = rc;
    if (mask == 0u) {
        st->lut_suspended = 1u;
        st->lut_off_cnt++;
    } else {
        st->lut_suspended = 0u;
        st->lut_on_cnt++;
    }
}

static int send_pp_cmd(volatile struct vpp_bss *st, uint32_t pp_no) {
    if (!st->pp_cache_ready) { st->last_pp_rc = -2; return -2; }
    void *obj = (void *)(uintptr_t)__atomic_load_n(&st->ss_obj, __ATOMIC_ACQUIRE);
    if ((uintptr_t)obj < 0x10000u) { st->last_pp_rc = -3; return -3; }

    uint32_t sidx = pp_no_to_cache_idx(pp_no);
    const uint32_t *msg_ids   = (const uint32_t *)(const void *)(st->pp_tbl + 0x0b0u);
    const uint32_t *param_typ = (const uint32_t *)(const void *)(st->pp_tbl + 0x2c0u);
    const volatile uint32_t *obj_vals = st->pp_cache[sidx];

    uint8_t msg[32];
    mem_zero(msg, sizeof(msg));
    st->objmsg_ctor(msg, PP_CAT, PP_MID_SET_CMD);

    __atomic_store_n(&st->in_self, 1u, __ATOMIC_RELEASE);
    dmb_ish();

    if (st->set_relay && st->ctor_u32) {
        uint32_t rp[4];
        mem_zero(rp, sizeof(rp));
        st->ctor_u32(rp, PP_RELAY_OSD_HI | (pp_no & 0xffffu));
        (void)st->set_relay(msg, 1u, rp);
        if (st->dtor_u32) st->dtor_u32(rp);
    }

    for (uint32_t i = 0u; i < 44u; i++) {
        uint32_t p[4];
        mem_zero(p, sizeof(p));
        uint32_t t = param_typ[i];
        uint32_t v = obj_vals[i];
        if (t == 0u && st->ctor_i8) {
            st->ctor_i8(p, (int8_t)(v & 0xffu));
            (void)st->sym_add_param(msg, msg_ids[i], p);
            if (st->dtor_i8) st->dtor_i8(p);
        } else if (t == 1u && st->ctor_u8) {
            st->ctor_u8(p, (uint8_t)(v & 0xffu));
            (void)st->sym_add_param(msg, msg_ids[i], p);
            if (st->dtor_u8) st->dtor_u8(p);
        } else if (t == 2u && st->ctor_i32) {
            st->ctor_i32(p, (int32_t)v);
            (void)st->sym_add_param(msg, msg_ids[i], p);
            if (st->dtor_i32) st->dtor_i32(p);
        } else if (t == 5u && st->ctor_u16) {
            st->ctor_u16(p, (uint16_t)(v & 0xffffu));
            (void)st->sym_add_param(msg, msg_ids[i], p);
            if (st->dtor_u16) st->dtor_u16(p);
        } else if (t == 4u && st->ctor_i16) {
            st->ctor_i16(p, (int16_t)(v & 0xffffu));
            (void)st->sym_add_param(msg, msg_ids[i], p);
            if (st->dtor_i16) st->dtor_i16(p);
        } else if (st->ctor_u32) {
            st->ctor_u32(p, v);
            (void)st->sym_add_param(msg, msg_ids[i], p);
            if (st->dtor_u32) st->dtor_u32(p);
        }
    }

    int rc = st->sym_iss_async(obj, msg);

    st->objmsg_dtor(msg);
    dmb_ish();
    __atomic_store_n(&st->in_self, 0u, __ATOMIC_RELEASE);
    st->last_pp_rc = rc;
    return rc;
}

static int try_lock_busy(volatile struct vpp_bss *st) {
    uint32_t expected = 0u;
    return __atomic_compare_exchange_n(&st->busy, &expected, 1u, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
}

static void unlock_busy(volatile struct vpp_bss *st) {
    __atomic_store_n(&st->busy, 0u, __ATOMIC_RELEASE);
}

static void enter_video_state(volatile struct vpp_bss *st, uint32_t act) {
    if (!try_lock_busy(st)) return;

    if (!lut_keep_on(st) && !st->lut_suspended) {
        set_lut_mask(st, 0u);
    }

    if (!st->auto_pp_active) {
        if (st->user_pp_no == 0u) {
            uint32_t tgt = target_pp_from_cfg(st);
            int rc = send_pp_cmd(st, tgt);
            if (rc == 0) {
                st->auto_pp_active = 1u;
                st->applied_pp = tgt;
                st->pp_on_cnt++;
                log_line(st, "enter_pp", act, tgt);
            }
        }
    }
    unlock_busy(st);
}

static void leave_video_state(volatile struct vpp_bss *st, uint32_t act) {
    if (!try_lock_busy(st)) return;
    if (st->auto_pp_active) {
        (void)send_pp_cmd(st, 0u);
        st->auto_pp_active = 0u;
        st->applied_pp = 0u;
        st->user_pp_no = 0u;
        st->pp_off_cnt++;
        log_line(st, "leave_pp", act, 0u);
    }
    if (st->lut_suspended) {
        set_lut_mask(st, 0xfu);
    }
    unlock_busy(st);
}

static void check_pending_updates(volatile struct vpp_bss *st, int force_dial_check, int allow_pp_send) {
    if (!__atomic_load_n(&st->inited, __ATOMIC_ACQUIRE) ||
        !__atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE) ||
        __atomic_load_n(&st->in_self, __ATOMIC_ACQUIRE)) {
        return;
    }

    uint32_t now = now_ms();

    /* 0. Timeout guard for aborted Pre-REC (2004:1011 without 2004:1004 within 3.5s) */
    if (allow_pp_send && st->pre_rec && !st->is_rec &&
        st->last_pre_rec_ms != 0u && (now - st->last_pre_rec_ms) >= 3500u) {
        st->pre_rec = 0u;
        if (!st->in_movie_dial) {
            leave_video_state(st, 6u);
        }
    }

    /* 1. Apply pending SMNU config changes (Target PP or LUT Sync) on worker thread */
    if (allow_pp_send && __atomic_load_n(&st->apply_req, __ATOMIC_ACQUIRE)) {
        if (try_lock_busy(st)) {
            __atomic_store_n(&st->apply_req, 0u, __ATOMIC_RELEASE);
            if (st->in_movie_dial || st->is_rec || st->pre_rec) {
                if (lut_keep_on(st) && st->lut_suspended) {
                    set_lut_mask(st, 0xfu);
                } else if (!lut_keep_on(st) && !st->lut_suspended) {
                    set_lut_mask(st, 0u);
                }
            }
            if (st->auto_pp_active && st->in_movie_dial && !st->is_rec && !st->pre_rec) {
                uint32_t tgt = target_pp_from_cfg(st);
                if (tgt != st->applied_pp) {
                    int rc = send_pp_cmd(st, tgt);
                    if (rc == 0) {
                        st->applied_pp = tgt;
                        st->pp_on_cnt++;
                        log_line(st, "cfg_pp", tgt, 0u);
                    }
                }
            }
            unlock_busy(st);
        }
    }

    /* 2. Lock-free Mode Dial check (rate-limited to 80 ms unless forced) */
    if (allow_pp_send && (force_dial_check || st->last_dial_poll_ms == 0u || (now - st->last_dial_poll_ms) >= 80u)) {
        st->last_dial_poll_ms = now ? now : 1u;
        uint32_t dial = 0u;
        uint32_t now_mov = query_is_standard_movie_fast(st, &dial);
        if (now_mov && !st->in_movie_dial) {
            st->in_movie_dial = 1u;
            if (!st->is_rec && !st->pre_rec) {
                enter_video_state(st, 2u);
            }
        } else if (!now_mov && st->in_movie_dial) {
            st->in_movie_dial = 0u;
            if (!st->is_rec && !st->pre_rec) {
                leave_video_state(st, 5u);
            }
        }
    }
}

/* ---------- Hook 1: IssueCommandAsync (Pre-REC 0xa000, Stop 0xa001, Manual PP 0x75ae) ---------- */
static int vpp_obj_async_hook(void *obj, void *cmd) {
    volatile struct vpp_bss *st = ST;
    (void)__atomic_add_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);

    fn_iss_async_t orig = st->prev_obj_async;
    int rc = 0;

    if (__atomic_load_n(&st->inited, __ATOMIC_ACQUIRE) &&
        __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&st->in_self, __ATOMIC_ACQUIRE) &&
        (uintptr_t)obj >= 0x10000u && (uintptr_t)cmd >= 0x10000u &&
        st->get_cat && st->get_mid) {
        uint32_t cat = st->get_cat(cmd);
        uint32_t mid = st->get_mid(cmd);

        if (!st->ss_obj_from_getif && cat == PP_CAT && st->ss_obj != (uint32_t)(uintptr_t)obj) {
            __atomic_store_n(&st->ss_obj, (uint32_t)(uintptr_t)obj, __ATOMIC_RELEASE);
        }

        if (mid == REC_MID_START) {
            uint32_t now = now_ms();
            if (!st->is_rec && !st->pre_rec) {
                st->is_rec = 1u;
                st->last_rec_ms = now ? now : 1u;
                if (!st->in_movie_dial) {
                    enter_video_state(st, 3u);
                }
            }
            rc = orig ? orig(obj, cmd) : 0;
            (void)__atomic_sub_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
            return rc;
        }

        if (mid == REC_MID_STOP) {
            rc = orig ? orig(obj, cmd) : 0;
            if (st->is_rec || st->pre_rec) {
                st->is_rec = 0u;
                st->pre_rec = 0u;
                if (!st->in_movie_dial) {
                    leave_video_state(st, 6u);
                }
            }
            (void)__atomic_sub_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
            return rc;
        }

        if (cat == PP_CAT && mid == PP_MID_SET_CMD && st->get_relay) {
            const void *rp = st->get_relay(cmd, 1u);
            if ((uintptr_t)rp >= 0x10000u) {
                uint32_t rv = *(const uint32_t *)rp;
                uint32_t hi = rv >> 16;
                uint32_t lo = rv & 0xffffu;
                if (hi != 0x7777u && lo <= 10u) {
                    st->user_pp_no = lo;
                    if (!st->in_movie_dial && !st->is_rec && !st->pre_rec) {
                        st->auto_pp_active = 0u;
                        st->applied_pp = 0u;
                    }
                    log_line(st, "user_pp", lo, rv);
                }
            }
        }

        int is_mode_cmd = (cat == PP_CAT && (mid == 0x751bu || mid == 0x8513u));
        rc = orig ? orig(obj, cmd) : 0;
        if (is_mode_cmd) {
            uint32_t cur_tid = (uint32_t)sys3(SYS_GETTID, 0u, 0u, 0u);
            check_pending_updates(st, 1, (cur_tid != st->ui_tid) ? 1 : 0);
        }
        (void)__atomic_sub_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
        return rc;
    }

    rc = orig ? orig(obj, cmd) : 0;
    (void)__atomic_sub_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    return rc;
}

/* ---------- Hook 2: libObj PLT ObjMsg::AddParam (Mode / S&Q / 0x75af CMP) ---------- */
static uint32_t vpp_obj_set_hook(void *self, uint32_t key, const void *param) {
    volatile struct vpp_bss *st = ST;
    (void)__atomic_add_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);

    fn_add_param_t orig = st->prev_obj_set;
    uint32_t rc = orig ? orig(self, key, param) : 0u;

    if (__atomic_load_n(&st->inited, __ATOMIC_ACQUIRE) &&
        __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&st->in_self, __ATOMIC_ACQUIRE)) {
        if (key == PARAM_EE_TYPE && (uintptr_t)param >= 0x10000u) {
            uint32_t raw = *(const uint32_t *)param;
            uint32_t val = raw & 0xffffu;
            if ((uintptr_t)self >= 0x10000u && st->get_mid && st->get_mid(self) == PP_MID_SET_CMP) {
                st->last_cmp_res = val;
                if (val == 0xf000u) st->cmp_ok_cnt++;
                else st->cmp_err_cnt++;
            } else if (val == VAL_EE_MOVIE || val == VAL_EE_STILL ||
                       val == VAL_EE_HSMOVIE || val == VAL_EE_SHSMOVIE) {
                st->ee_type = val;
                check_pending_updates(st, 1, 0);
            }
        } else if (key == PARAM_SQ_MODE && (uintptr_t)param >= 0x10000u) {
            uint32_t val = (*(const uint32_t *)param) & 0xffffu;
            if (val == VAL_SQ_ON)       st->sq_submode = 1u;
            else if (val == VAL_SQ_OFF) st->sq_submode = 0u;
            check_pending_updates(st, 1, 0);
        } else if (key == PARAM_EXP_MODE) {
            check_pending_updates(st, 1, 0);
        }
    }

    (void)__atomic_sub_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    return rc;
}

/* ---------- Hook 3: Chain-safe libMWF.so ObjMsg::AddParam (ObjPin::Send events) ---------- */
static uint32_t vpp_mwf_add_hook(void *self, uint32_t key, const void *param) {
    volatile struct vpp_bss *st = ST;
    (void)__atomic_add_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);

    fn_add_param_t orig = st->prev_mwf_add;
    uint32_t rc = orig ? orig(self, key, param) : 0u;

    if (__atomic_load_n(&st->inited, __ATOMIC_ACQUIRE) &&
        __atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&st->in_self, __ATOMIC_ACQUIRE) &&
        key == 0x1003u && (uintptr_t)self >= 0x10000u && (uintptr_t)param >= 0x10000u &&
        st->get_cat && st->get_mid && st->get_cat(self) == 0x2000u) {
        uint32_t action = 0u;
        uint32_t expected = 0u;
        if (__atomic_compare_exchange_n(&st->lock, &expected, 1u, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
            uint32_t pin = st->get_mid(self);
            uint32_t cat = st->get_cat(param);
            uint32_t mid = st->get_mid(param);
            uint32_t now = now_ms();
            st->ev_total++;

            if (cat == 0x200au && mid == 0x1026u) {
                st->last_shutter_ms = now ? now : 1u;
                if (st->is_rec || st->pre_rec) {
                    st->is_rec = 0u;
                    st->pre_rec = 0u;
                    if (!st->in_movie_dial) action = 3u;
                }
            } else if (cat == 0x2004u && mid == 0x1011u) {
                if (!st->is_rec && !st->pre_rec) {
                    st->pre_rec = 1u;
                    st->last_pre_rec_ms = now ? now : 1u;
                    if (!st->in_movie_dial) action = 1u;
                }
            } else if (cat == 0x2004u && mid == 0x1004u) {
                int recent_shutter = (st->last_shutter_ms != 0u && (now - st->last_shutter_ms) < 1000u);
                if (!recent_shutter && (st->last_rec_ms == 0u || (now - st->last_rec_ms) >= 300u)) {
                    st->last_rec_ms = now ? now : 1u;
                    if (st->pre_rec) {
                        st->pre_rec = 0u;
                        st->is_rec = 1u;
                    } else if (!st->is_rec) {
                        st->is_rec = 1u;
                        if (!st->in_movie_dial) action = 2u;
                    } else {
                        st->is_rec = 0u;
                        if (!st->in_movie_dial) action = 3u;
                    }
                }
            } else if (cat == 0x2005u && mid == 0x1002u) {
                if ((st->is_rec || st->pre_rec) && (st->last_rec_ms == 0u || (now - st->last_rec_ms) >= 300u)) {
                    st->is_rec = 0u;
                    st->pre_rec = 0u;
                    if (!st->in_movie_dial) action = 3u;
                }
            } else if (cat == 0x2001u && mid == 0x1029u && pin == 0x2001u) {
                if (st->is_rec || st->pre_rec) {
                    st->is_rec = 0u;
                    st->pre_rec = 0u;
                    if (!st->in_movie_dial) action = 3u;
                }
            } else if (cat == 0x2001u && mid == 0x1029u && pin == 0x2000u) {
                action = 0u;
            } else if (cat == 0x2009u || cat == 0x200cu) {
                if (st->is_rec || st->pre_rec) {
                    st->is_rec = 0u;
                    st->pre_rec = 0u;
                    if (!st->in_movie_dial) action = 3u;
                }
            } else {
                action = 4u;
            }

            __atomic_store_n(&st->lock, 0u, __ATOMIC_RELEASE);
        }

        if (action == 1u) {
            enter_video_state(st, 3u);
        } else if (action == 2u) {
            enter_video_state(st, 4u);
        } else if (action == 3u) {
            leave_video_state(st, 6u);
        } else if (action == 4u) {
            uint32_t cur_tid = (uint32_t)sys3(SYS_GETTID, 0u, 0u, 0u);
            check_pending_updates(st, 0, (cur_tid != st->ui_tid) ? 1 : 0);
        }
    }

    (void)__atomic_sub_fetch(&st->in_hook, 1u, __ATOMIC_ACQ_REL);
    return rc;
}

/* ---------- SMOD v2 + SMNU Lifecycle Entries ---------- */
__attribute__((section(".text.arri_life"), visibility("default"), used))
int vpp_on(int arg) {
    (void)arg;
    volatile struct vpp_bss *st = ST;

    if (__atomic_load_n(&st->inited, __ATOMIC_ACQUIRE)) {
        load_pp_caches_ui(st);
        __atomic_store_n(&st->enabled, 1u, __ATOMIC_RELEASE);
        check_pending_updates(st, 1, 1);
        return 0;
    }

    st->magic = VPP_MAGIC;
    st->ui_tid = (uint32_t)sys3(SYS_GETTID, 0u, 0u, 0u);
    st->t0_ms = now_ms();

    scan_maps(st);
    if (!st->obj_base)                                       { st->err = 1u; return -1; }
    if (!st->mwf_base || !st->mwf_data_lo || !st->mwf_data_hi) { st->err = 2u; return -2; }
    if (!st->libdl_base)                                     { st->err = 3u; return -3; }

    fn_dlsym_t dlsym_fn = (fn_dlsym_t)(uintptr_t)(st->libdl_base + LIBDL_DLSYM_OFF);
    st->sym_add_param = (fn_add_param_t)  dlsym_fn(0, "_ZN3MWF6ObjMsg8AddParamEjPKNS_5ParamE");
    st->sym_iss_async = (fn_iss_async_t)  dlsym_fn(0, "_ZN3MWF5ObjIf17IssueCommandAsyncEPvPNS_6ObjMsgE");
    st->get_cat       = (fn_get_u32_t)    dlsym_fn(0, "_ZNK3MWF6ObjMsg13GetCategoryIdEv");
    st->get_mid       = (fn_get_u32_t)    dlsym_fn(0, "_ZNK3MWF6ObjMsg12GetMessageIdEv");
    st->objmsg_ctor   = (fn_objmsg_ctor_t)dlsym_fn(0, "_ZN3MWF6ObjMsgC1Ejj");
    st->objmsg_dtor   = (fn_objmsg_dtor_t)dlsym_fn(0, "_ZN3MWF6ObjMsgD1Ev");
    st->set_relay     = (fn_set_relay_t)  dlsym_fn(0, "_ZN3MWF6ObjMsg19SetCommonRelayParamEjPKNS_5ParamE");
    st->get_relay     = (fn_get_relay_t)  dlsym_fn(0, "_ZN3MWF6ObjMsg19GetCommonRelayParamEj");

    st->ctor_i8  = (fn_ctor_i8_t) dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIaLNS_5Param4TypeE3EEC1Ea");
    st->ctor_u8  = (fn_ctor_u8_t) dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIhLNS_5Param4TypeE4EEC1Eh");
    st->ctor_i16 = (fn_ctor_i16_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIsLNS_5Param4TypeE5EEC1Es");
    st->ctor_u16 = (fn_ctor_u16_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateItLNS_5Param4TypeE6EEC1Et");
    st->ctor_i32 = (fn_ctor_i32_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIiLNS_5Param4TypeE7EEC1Ei");
    st->ctor_u32 = (fn_ctor_u32_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIjLNS_5Param4TypeE8EEC1Ej");

    st->dtor_i8  = (fn_dtor_p_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIaLNS_5Param4TypeE3EED1Ev");
    st->dtor_u8  = (fn_dtor_p_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIhLNS_5Param4TypeE4EED1Ev");
    st->dtor_i16 = (fn_dtor_p_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIsLNS_5Param4TypeE5EED1Ev");
    st->dtor_u16 = (fn_dtor_p_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateItLNS_5Param4TypeE6EED1Ev");
    st->dtor_i32 = (fn_dtor_p_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIiLNS_5Param4TypeE7EED1Ev");
    st->dtor_u32 = (fn_dtor_p_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIjLNS_5Param4TypeE8EED1Ev");

    st->bkup_read = (fn_bkup_read_t)dlsym_fn(0, "_ZN13BackupManager9Bkup_ReadEiPv");
    st->bkup_size = (fn_bkup_size_t)dlsym_fn(0, "_ZN13BackupManager16Bkup_GetDataSizeEi");
    if (st->bkup_read && st->bkup_size) st->diag_flags |= 0x10u;

    st->fn_big_inst  = (fn_get_inst_t)dlsym_fn(0, "_ZN19CmnViewBigModelUtil11getInstanceEv");
    st->fn_get_dial  = (fn_get_dial_t)dlsym_fn(0, "_ZN19CmnViewBigModelUtil18getRecViewFromDialEb");
    st->fn_tree_inst = (fn_get_inst_t)dlsym_fn(0, "_ZN17CmnModelAndTreeId11getInstanceEv");

    if (!st->sym_add_param || !st->sym_iss_async || !st->get_cat || !st->get_mid ||
        !st->objmsg_ctor || !st->objmsg_dtor || !st->ctor_u32) {
        st->err = 4u;
        return -4;
    }

    if (st->fn_big_inst) {
        void *bi = st->fn_big_inst();
        if ((uintptr_t)bi >= 0x10000u) {
            st->big_inst = bi;
            st->diag_flags |= 0x08u;
            if (st->fn_get_dial) {
                uint32_t d = *(const volatile uint32_t *)((const uint8_t *)bi + OFF_BIGUTIL_DIAL);
                if (d == 0u || d == 0x7fffffffu) {
                    (void)st->fn_get_dial(bi, 1u);
                }
            }
        }
    }
    if (st->fn_tree_inst) {
        void *ti = st->fn_tree_inst();
        if ((uintptr_t)ti >= 0x10000u) st->tree_inst = ti;
    }

    static const uint8_t sig_objif[6] = {0x80u, 0xb5u, 0x00u, 0xafu, 0xbdu, 0xe8u};
    if (sig_eq((const void *)(uintptr_t)(st->obj_base + OFF_GET_OBJ_IF), sig_objif, 6u)) {
        st->fn_get_obj_if = (fn_get_obj_if_t)(uintptr_t)(st->obj_base + OFF_GET_OBJ_IF + 1u);
        st->diag_flags |= 0x04u;
        void *o8 = st->fn_get_obj_if(8);
        if ((uintptr_t)o8 >= 0x10000u) {
            __atomic_store_n(&st->ss_obj, (uint32_t)(uintptr_t)o8, __ATOMIC_RELEASE);
            st->ss_obj_from_getif = 1u;
        }
    }

    static const uint8_t sig_tbl_init[6] = {0x4fu, 0xf4u, 0xfcu, 0x73u, 0x03u, 0x60u};
    static const uint8_t sig_app2obj[6]  = {0x2du, 0xe9u, 0xf0u, 0x41u, 0x0du, 0x46u};
    if (!sig_eq((const void *)(uintptr_t)(st->obj_base + OFF_PP_TABLE_INIT), sig_tbl_init, 6u) ||
        !sig_eq((const void *)(uintptr_t)(st->obj_base + OFF_PP_APP2OBJ), sig_app2obj, 6u)) {
        st->err = 6u;
        return -6;
    }
    st->fn_pp_tbl_init = (fn_pp_tbl_init_t)(uintptr_t)(st->obj_base + OFF_PP_TABLE_INIT + 1u);
    st->fn_pp_app2obj  = (fn_pp_app2obj_t)(uintptr_t)(st->obj_base + OFF_PP_APP2OBJ + 1u);
    st->fn_pp_tbl_init((void *)st->pp_tbl);
    const uint32_t *chk_ids = (const uint32_t *)(const void *)(st->pp_tbl + 0x0b0u);
    const uint32_t *chk_no  = (const uint32_t *)(const void *)(st->pp_tbl + 0x1ad0u);
    if (chk_ids[0] == 0x9673u && *chk_no == PP_BKUP_NO_KEY) {
        st->diag_flags |= 0x01u;
    } else {
        st->err = 6u;
        return -6;
    }

    if (st->bkup_read && st->bkup_size) {
        load_pp_caches_ui(st);
        int32_t v = 0;
        if (bkup_read_signed(st, PP_BKUP_NO_KEY, &v) && v >= 0 && v <= 10) st->user_pp_no = (uint32_t)v;
        if (bkup_read_signed(st, SQ_BKUP_SEL_KEY, &v) && v == 1) st->sq_submode = 1u;
    }

    st->slot_mwf_add   = (fn_add_param_t *)(uintptr_t)(st->mwf_base + GOT_MWF_ADDPARAM_OFF);
    st->slot_obj_async = (fn_iss_async_t *)(uintptr_t)(st->obj_base + GOT_OBJ_ASYNC_OFF);
    st->slot_obj_set   = (fn_add_param_t *)(uintptr_t)(st->obj_base + GOT_OBJ_SETPARAM_OFF);

    if (!*st->slot_mwf_add || !*st->slot_obj_async || !*st->slot_obj_set) {
        st->err = 5u;
        return -5;
    }

    if (*st->slot_mwf_add != &vpp_mwf_add_hook)     st->prev_mwf_add   = *st->slot_mwf_add;
    if (*st->slot_obj_async != &vpp_obj_async_hook) st->prev_obj_async = *st->slot_obj_async;
    if (*st->slot_obj_set != &vpp_obj_set_hook)     st->prev_obj_set   = *st->slot_obj_set;

    __atomic_store_n(&st->enabled, 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&st->inited, 1u, __ATOMIC_RELEASE);
    dsb_sy();

    if (*st->slot_obj_async != &vpp_obj_async_hook) { *st->slot_obj_async = &vpp_obj_async_hook; st->hook_mask |= 2u; }
    if (*st->slot_obj_set   != &vpp_obj_set_hook)   { *st->slot_obj_set   = &vpp_obj_set_hook;   st->hook_mask |= 4u; }
    if (*st->slot_mwf_add   != &vpp_mwf_add_hook)   { *st->slot_mwf_add   = &vpp_mwf_add_hook;   st->hook_mask |= 1u; }
    dsb_sy();
    isb_sy();

    uint32_t dial = 0u;
    if (query_is_standard_movie_fast(st, &dial)) {
        st->in_movie_dial = 1u;
        enter_video_state(st, 1u);
    }
    log_line(st, "on", st->hook_mask, target_pp_from_cfg(st));
    return 0;
}

__attribute__((visibility("default"), used))
int vpp_off(int arg) {
    (void)arg;
    volatile struct vpp_bss *st = ST;
    if (!__atomic_load_n(&st->inited, __ATOMIC_ACQUIRE)) {
        return 0;
    }

    __atomic_store_n(&st->enabled, 0u, __ATOMIC_RELEASE);
    dmb_ish();

    /* Restore active auto-PP back to PP0 so ISP does not retain PP8/PP9/PP10 after disabling. */
    if (st->auto_pp_active) {
        (void)send_pp_cmd(st, 0u);
        st->auto_pp_active = 0u;
        st->applied_pp = 0u;
        st->user_pp_no = 0u;
        st->pp_off_cnt++;
    }
    st->in_movie_dial = 0u;
    st->pre_rec = 0u;
    st->is_rec = 0u;

    /* Restore LookPicker LUT mask if currently suspended so user is never left muted. */
    if (st->lut_suspended) {
        set_lut_mask(st, 0xfu);
    }

    uint32_t remaining = 0u;
    if (st->slot_mwf_add && st->prev_mwf_add) {
        if (*st->slot_mwf_add == &vpp_mwf_add_hook) *st->slot_mwf_add = st->prev_mwf_add;
        else remaining |= 1u;
    }
    if (st->slot_obj_async && st->prev_obj_async) {
        if (*st->slot_obj_async == &vpp_obj_async_hook) *st->slot_obj_async = st->prev_obj_async;
        else remaining |= 2u;
    }
    if (st->slot_obj_set && st->prev_obj_set) {
        if (*st->slot_obj_set == &vpp_obj_set_hook) *st->slot_obj_set = st->prev_obj_set;
        else remaining |= 4u;
    }
    dsb_sy();
    isb_sy();
    vpp_quiesce(st);

    st->hook_mask = remaining;
    st->unlinked_clean = (remaining == 0u) ? 1u : 0u;
    if (remaining == 0u) {
        __atomic_store_n(&st->inited, 0u, __ATOMIC_RELEASE);
    }
    log_line(st, "off", remaining, st->pp_on_cnt);
    return 0;
}

__attribute__((visibility("default"), used))
void vpp_cfg(int reason) {
    volatile struct vpp_bss *st = ST;
    if (reason != 2 || !__atomic_load_n(&st->inited, __ATOMIC_ACQUIRE) ||
        !__atomic_load_n(&st->enabled, __ATOMIC_ACQUIRE)) {
        return;
    }
    /* Immediately sync LUT mask on UI thread (1 non-blocking kernel write syscall). */
    if (st->in_movie_dial || st->is_rec || st->pre_rec) {
        if (lut_keep_on(st) && st->lut_suspended) {
            set_lut_mask(st, 0xfu);
        } else if (!lut_keep_on(st) && !st->lut_suspended) {
            set_lut_mask(st, 0u);
        }
    }
    /* Defer PP command dispatch to worker thread hook so MENU UI thread never blocks on IPC. */
    __atomic_store_n(&st->apply_req, 1u, __ATOMIC_RELEASE);
    log_line(st, "cfg", target_pp_from_cfg(st), 0u);
}
