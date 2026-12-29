#include <stdint.h>
#include "video_pp_common.h"

/* Sony A7C (ILCE-7C) FW 2.00 — Auto PP & LookPicker Switcher (VideoPP.mod v1.7)
 *
 * SMOD v2, flags=0x08 (AUTO_ON=1, ACTION=0, RLC1=0, hook_count=0).
 * Displays as "Auto PP" in the 7th tab (Mods), auto-starts ON at boot, and can be
 * toggled ON/OFF by tapping it in Mods.
 * Named "VideoPP.mod" ('V' > 'S' > 'R') so it loads alphabetically AFTER RecFrame.mod
 * and SteadyRec.mod for 100% chain-safe GOT hooking.
 *
 * Thread-Safe Architecture (v1.1):
 *  - All viewUnified2.so singleton lookups, BackupManager reads, and App2Obj table
 *    conversions happen ONLY in on_off(1) (Appframework UI thread) and cache the
 *    44 converted ObjMsg values for PP0(OFF), PP8, PP9, PP10 in BSS (704 bytes).
 *  - Runtime hooks on worker threads NEVER call viewUnified2.so C++ methods or
 *    BackupManager: dial state is read lock-free from cached [g_big_inst + 0xd78]
 *    and [g_tree_inst + 0x1] (verified single-instruction loads in viewUnified2.so),
 *    and send_pp_cmd() uses pure libMWF.so + IssueCommandAsync (same safety level
 *    as SteadyRec.mod) + 1-syscall zvc_fl4.ko write(0x7e58, 0, 0 / 0xf).
 *
 * ZERO-CONFLICT ARCHITECTURE:
 *  - Leaves libObj.so + 0x013d0264 (ObjPin::Send) 100% UNTOUCHED for ShutterSound.mod.
 *  - Chain-hooks:
 *      1) libMWF.so + 0x043b18 (MWF::ObjMsg::AddParam) after RecFrame -> SteadyRec
 *      2) libObj.so + 0x013cf434 (MWF::ObjIf::IssueCommandAsync) after SteadyRec
 *      3) libObj.so + 0x013d09d8 (libObj PLT MWF::ObjMsg::AddParam) after SteadyRec
 *  - ZERO Backup.bin writes (CommonRelayParam(1) = 0x666600FF skips all Bkup_Write).
 *  - ZERO SD card writes (optional read-only A:/PPREC.CFG via libInfraFsys.so).
 *
 * Pure Thumb-2 soft-float (-mthumb -mfloat-abi=soft), zero SIMD/VFP, zero UND, zero .data.
 */

#define LIBDL_DLSYM_OFF      0x00000c49u
#define GOT_MWF_ADDPARAM_OFF 0x00043b18u
#define GOT_OBJ_ASYNC_OFF    0x013cf434u
#define GOT_OBJ_SETPARAM_OFF 0x013d09d8u

/* Verified ILCE-7C FW 2.00 libObj.so offsets (signature-checked at runtime). */
#define OFF_GET_OBJ_IF       0x0034d60cu /* void *GetObjIf(int id) */
#define OFF_PP_TABLE_INIT    0x004915dcu /* void init_pp_tables(void *buf_0x1ad4) */
#define OFF_PP_APP2OBJ       0x004a4384u /* int pvt_ChangePictureProfileParamApp2Obj(this, idx, app, *obj) */

/* Verified viewUnified2.so field offsets:
 *  - CmnViewBigModelUtil + 0xd78: uint32_t cached hardware dial code (0x453cd8: ldr r0, [r4, #0xd78])
 *  - CmnModelAndTreeId   + 0x001: uint8_t  isModeMR flag            (0x54c386: ldrb r0, [r0, #1]) */
#define OFF_BIGUTIL_DIAL     0x00000d78u
#define OFF_TREEID_IS_MR     0x00000001u

/* Picture Profile, Mode & Recording Command IDs (ILCE-7C FW 2.00 disassembly-verified). */
#define PP_CAT               0x3100u
#define PP_CAT_CMP           0x3130u
#define PP_MID_SET_CMD       0x75aeu /* MSGID_SET_PICTURE_PROFILE_CMD */
#define PP_MID_SET_CMP       0x75afu /* MSGID_SET_PICTURE_PROFILE_CMP */
#define PP_BKUP_NO_KEY       0x0107031cu
#define SQ_BKUP_SEL_KEY      0x0107156au
#define PP_RELAY_OSD_HI      0x77770000u /* hi!=1 skips 44-param Bkup_Write; lo=pp_no updates native PP10/9/8 OSD! */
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

#define REC_MID_START        0xa000u /* CamUser::SequenceMovieRecStart */
#define REC_MID_STOP         0xa001u /* CamUser::SequenceMovieRecStop */

/* zvc_fl4.ko magic FD for non-destructive 4-stage ISP LUT mask (0=bypass, 0xf=full) */
#define ZVC_FD_MASK          0x7e58u

#define DIAL_CODE_MOVIE      0x0au

#define MAX_TRACE            64u
#define LOG_CAP              8192u

/* ARM EABI struct stat64 (Linux 3.0.27) */
struct linux_stat64 {
    uint64_t st_dev;
    uint32_t __pad1;
    uint32_t __st_ino;
    uint32_t st_mode;
    uint32_t st_nlink;
    uint32_t st_uid;
    uint32_t st_gid;
    uint64_t st_rdev;
    uint32_t __pad2;
    int64_t  st_size;
    uint32_t st_blksize;
    uint64_t st_blocks;
    uint32_t st_atime;
    uint32_t st_atime_nsec;
    uint32_t st_mtime;
    uint32_t st_mtime_nsec;
    uint32_t st_ctime;
    uint32_t st_ctime_nsec;
    uint64_t st_ino;
};

struct timespec_min { int32_t tv_sec; int32_t tv_nsec; };

struct trace_ev {
    uint32_t dt_ms;
    uint32_t act;
    /* 1=ENTER_BOOT_MOV, 2=ENTER_DIAL_MOV, 3=ENTER_PRE_REC, 4=ENTER_FALLBACK_REC,
     * 5=LEAVE_DIAL_OUT, 6=LEAVE_REC_STOP, 7=USER_PP_CHG, 8=LP_MANUAL_UNMASK,
     * 9=SLOT_LIVE_APPLY, 10=SKIP_USER_PP_ON, 11=ERR_SEND_PP */
    uint32_t cat;
    uint32_t mid;
    uint32_t arg1;
    uint32_t arg2;
};

typedef uint32_t (*fn_add_param_t)(void *self, uint32_t key, const void *param);
typedef int      (*fn_iss_async_t)(void *obj, void *cmd);
typedef uint32_t (*fn_get_u32_t)(const void *msg);
typedef void     (*fn_objmsg_ctor_t)(void *msg, uint32_t cat, uint32_t mid);
typedef void     (*fn_objmsg_dtor_t)(void *msg);
typedef int      (*fn_set_relay_t)(void *msg, uint32_t key, const void *param);
typedef const void *(*fn_get_relay_t)(const void *msg, uint32_t key);
typedef void    *(*fn_dlsym_t)(void *handle, const char *sym);

typedef void     (*fn_ctor_i8_t)(void *p, int8_t v);
typedef void     (*fn_ctor_u8_t)(void *p, uint8_t v);
typedef void     (*fn_ctor_i16_t)(void *p, int16_t v);
typedef void     (*fn_ctor_u16_t)(void *p, uint16_t v);
typedef void     (*fn_ctor_i32_t)(void *p, int32_t v);
typedef void     (*fn_ctor_u32_t)(void *p, uint32_t v);
typedef void     (*fn_dtor_p_t)(void *p);

typedef int      (*fn_bkup_read_t)(int key, void *dst);
typedef int      (*fn_bkup_size_t)(int key);
typedef void    *(*fn_get_obj_if_t)(int id);
typedef void     (*fn_pp_tbl_init_t)(void *buf);
typedef int      (*fn_pp_app2obj_t)(void *dummy_this, uint32_t idx, uint32_t app_val, uint32_t *out_obj);

typedef void    *(*fn_get_inst_t)(void);
typedef uint32_t (*fn_get_dial_t)(void *self, uint32_t force_hw);

typedef uint32_t (*fn_fsys_status_t)(void);
typedef int      (*fn_fsys_open_t)(const char *path, uint32_t *fd_out, uint32_t flags);
typedef int      (*fn_fsys_read_t)(uint32_t fd, void *buf, uint32_t len);
typedef int      (*fn_fsys_close_t)(uint32_t fd);

/* ---------- BSS (zeroed by core.bin on load; g_fsl MUST be at .bss+0!) ---------- */
static FslStatus g_fsl __attribute__((section(".bss.fsl"), used));
static volatile uint32_t g_inited;
static volatile uint32_t g_enabled;
static volatile uint32_t g_lock;
static volatile uint32_t g_busy;
static volatile uint32_t g_in_self;

static volatile uint32_t g_in_movie_dial;
static volatile uint32_t g_pre_rec;
static volatile uint32_t g_is_rec;
static volatile uint32_t g_auto_pp_active;
static volatile uint32_t g_lut_suspended;
static volatile uint32_t g_lp_manual_in_movie;
static volatile uint32_t g_applied_pp;
static volatile uint32_t g_user_pp_no;
static volatile uint32_t g_sq_submode;
static volatile uint32_t g_ee_type;
static volatile uint32_t g_is_mr_flag;
static volatile uint32_t g_mwf_lazy_done;
static volatile uint32_t g_mwf_attach_lock;
static volatile uint32_t g_ui_tid;

static volatile uint32_t g_last_dial_code;
static volatile uint32_t g_last_dial_poll_ms;
static volatile uint32_t g_last_pre_rec_ms;
static volatile uint32_t g_last_rec_ms;
static volatile uint32_t g_last_shutter_ms;
static volatile uint32_t g_last_lp_sig;
static volatile uint32_t g_t0_ms;

static volatile uint32_t g_ss_obj;
static volatile uint32_t g_ss_obj_from_getif;
static volatile uint32_t g_pp_on_cnt;
static volatile uint32_t g_pp_off_cnt;
static volatile uint32_t g_lut_off_cnt;
static volatile uint32_t g_lut_on_cnt;
static volatile uint32_t g_ev_total;
static volatile uint32_t g_trace_cnt;
static volatile uint32_t g_cmp_ok_cnt;
static volatile uint32_t g_cmp_err_cnt;
static volatile uint32_t g_last_cmp_res;
static volatile uint32_t g_cache_bkup_fail;
static volatile uint32_t g_cache_a2o_fail;
static volatile uint32_t g_cache_fail_lo;
static volatile uint32_t g_cache_fail_hi;
static volatile uint32_t g_ctor_mask;
static volatile int32_t  g_last_lut_rc;
static volatile int32_t  g_last_pp_rc;
static volatile uint32_t g_last_pp_mode_ov;
static volatile uint32_t g_last_pp_gamma_ov;
static volatile uint32_t g_last_pp_color_ov;
static volatile uint32_t g_cfg_loaded;

static uint32_t g_obj_base;
static uint32_t g_mwf_base;
static uint32_t g_mwf_data_lo;
static uint32_t g_mwf_data_hi;
static uint32_t g_view_base;
static uint32_t g_libdl_base;
static uint32_t g_fsys_base;
static uint32_t g_err;
static uint32_t g_hook_mask;
static uint32_t g_diag_flags; /* bit0=tbl, bit1=cache, bit2=objif, bit3=dial, bit4=bkup, bit5=fsys */

static VideoPPShm *g_shm;

/* Cached UI-thread singleton pointers (read-only lock-free field access at runtime!) */
static void *g_big_inst;
static void *g_tree_inst;

static fn_add_param_t *g_slot_mwf_add;
static fn_iss_async_t *g_slot_obj_async;
static fn_add_param_t *g_slot_obj_set;

static fn_add_param_t  g_prev_mwf_add;
static fn_iss_async_t  g_prev_obj_async;
static fn_add_param_t  g_prev_obj_set;

static fn_add_param_t   g_sym_add_param;
static fn_iss_async_t   g_sym_iss_async;
static fn_get_u32_t     g_get_cat;
static fn_get_u32_t     g_get_mid;
static fn_objmsg_ctor_t g_objmsg_ctor;
static fn_objmsg_dtor_t g_objmsg_dtor;
static fn_set_relay_t   g_set_relay;
static fn_get_relay_t   g_get_relay;

static fn_ctor_i8_t  g_ctor_i8;
static fn_ctor_u8_t  g_ctor_u8;
static fn_ctor_i16_t g_ctor_i16;
static fn_ctor_u16_t g_ctor_u16;
static fn_ctor_i32_t g_ctor_i32;
static fn_ctor_u32_t g_ctor_u32;
static fn_dtor_p_t   g_dtor_i8;
static fn_dtor_p_t   g_dtor_u8;
static fn_dtor_p_t   g_dtor_i16;
static fn_dtor_p_t   g_dtor_u16;
static fn_dtor_p_t   g_dtor_i32;
static fn_dtor_p_t   g_dtor_u32;

static fn_bkup_read_t   g_bkup_read;
static fn_bkup_size_t   g_bkup_size;
static fn_get_obj_if_t  g_fn_get_obj_if;
static fn_pp_tbl_init_t g_fn_pp_tbl_init;
static fn_pp_app2obj_t  g_fn_pp_app2obj;

static fn_get_inst_t g_fn_big_inst;
static fn_get_dial_t g_fn_get_dial;
static fn_get_inst_t g_fn_tree_inst;

static fn_fsys_status_t g_fsys_status;
static fn_fsys_open_t   g_fsys_open;
static fn_fsys_read_t   g_fsys_read;
static fn_fsys_close_t  g_fsys_close;

static uint8_t  g_pp_tbl[0x1ae0u] __attribute__((aligned(16)));
static uint32_t g_dummy_this[16];

/* Pre-converted 44-param cache: [0]=PP0(OFF), [1]=PP8, [2]=PP9, [3]=PP10 */
static uint32_t g_pp_cache[4][44];
static uint32_t g_pp_cache_ready;

static struct trace_ev g_trace[MAX_TRACE];
static uint32_t g_log_len;
static char g_log[LOG_CAP];
static char g_chunk[512];
static char g_line[384];
static char g_cfg_buf[128];

/* ---------- Freestanding helpers ---------- */
static void sleep_ms(uint32_t ms) {
    struct timespec_min req = { (int32_t)(ms / 1000u), (int32_t)((ms % 1000u) * 1000000u) };
    (void)vpp_sys3(SYS_NANOSLEEP, (uint32_t)&req, 0u, 0u);
}

static uint32_t now_ms(void) {
    struct timespec_min ts = {0, 0};
    if (vpp_sys3(SYS_CLOCK_GETTIME, CLOCK_MONOTONIC, (uint32_t)&ts, 0u) != 0) return 0u;
    return (uint32_t)ts.tv_sec * 1000u + (uint32_t)ts.tv_nsec / 1000000u;
}

static void mem_zero(void *p, uint32_t n) {
    uint8_t *d = (uint8_t *)p;
    for (uint32_t i = 0; i < n; i++) d[i] = 0;
}

static int sig_eq(const void *addr, const uint8_t *sig, uint32_t n) {
    const uint8_t *p = (const uint8_t *)addr;
    for (uint32_t i = 0; i < n; i++) {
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

static int parse_kv_u32(const char *s, uint32_t slen, const char *key, uint32_t *out) {
    uint32_t klen = 0;
    while (key[klen]) klen++;
    if (!klen || slen < klen + 2u) return 0;
    for (uint32_t i = 0; i + klen + 1u < slen; i++) {
        if (i > 0) {
            char prev = s[i - 1u];
            if ((prev >= 'a' && prev <= 'z') || (prev >= 'A' && prev <= 'Z') ||
                (prev >= '0' && prev <= '9') || prev == '_') continue;
        }
        uint32_t j = 0;
        while (j < klen && s[i + j] == key[j]) j++;
        if (j == klen && s[i + klen] == '=') {
            uint32_t p = i + klen + 1u;
            uint32_t v = 0, got = 0;
            while (p < slen && s[p] >= '0' && s[p] <= '9') {
                v = v * 10u + (uint32_t)(s[p] - '0');
                p++; got = 1;
            }
            if (got) { *out = v; return 1; }
        }
    }
    return 0;
}

/* ---------- Logging (RAM tmpfs /tmp_bt only, zero SD writes) ---------- */
static void log_reset(void) { g_log_len = 0; }
static void log_ch(char c) { if (g_log_len + 1u < LOG_CAP) g_log[g_log_len++] = c; }
static void log_str(const char *s) { while (*s) log_ch(*s++); }
static void log_hex8(uint32_t v) {
    static const char H[] = "0123456789abcdef";
    for (int s = 28; s >= 0; s -= 4) log_ch(H[(v >> s) & 0xfu]);
}
static void log_u32(uint32_t v) {
    char b[12]; int n = 0;
    if (!v) { log_ch('0'); return; }
    while (v) { b[n++] = (char)('0' + (v % 10u)); v /= 10u; }
    while (n > 0) log_ch(b[--n]);
}
static void log_i32(int32_t v) {
    if (v < 0) { log_ch('-'); log_u32((uint32_t)(-v)); }
    else log_u32((uint32_t)v);
}

static void sync_shm_state(void) {
    if (!g_shm) return;
    uint32_t tgt = vpp_sanitize_pp(g_shm->target_pp);
    g_shm->enabled        = g_enabled;
    g_shm->auto_pp_active = g_auto_pp_active;
    g_shm->lut_suspended  = g_lut_suspended;
    g_shm->in_movie_dial  = g_in_movie_dial;
    g_shm->is_rec         = g_is_rec;
    g_shm->applied_pp     = g_applied_pp;
    g_shm->user_pp_no     = g_user_pp_no;
    if (g_enabled) {
        vpp_write_fsl_pp(&g_fsl, 1, tgt);
    }
    vpp_dmb_ish();
}

static void write_log(void) {
    sync_shm_state();
    uint32_t tgt = g_shm ? vpp_sanitize_pp(g_shm->target_pp) : VPP_DEFAULT_PP;

    log_reset();
    log_str("VIDEOPP v1.7\nen="); log_u32(g_enabled);
    log_str(" err="); log_u32(g_err);
    log_str(" hooks=0x"); log_hex8(g_hook_mask);
    log_str(" diag=0x"); log_hex8(g_diag_flags);
    log_str(" ctors=0x"); log_hex8(g_ctor_mask);
    log_str(" cfg="); log_u32(g_cfg_loaded);
    log_str(" tid="); log_u32(g_ui_tid);
    log_str(" tramp=0x"); log_hex8(g_shm ? g_shm->tramp_va : 0u);
    log_str("\ntarget=PP"); log_u32(tgt);
    log_str(" dial=0x"); log_hex8(g_last_dial_code);
    log_str(" ee=0x"); log_hex8(g_ee_type);
    log_str(" sq="); log_u32(g_sq_submode);
    log_str(" mr="); log_u32(g_is_mr_flag);
    log_str(" mov="); log_u32(g_in_movie_dial);
    log_str(" pre="); log_u32(g_pre_rec);
    log_str(" rec="); log_u32(g_is_rec);
    log_str(" user_pp="); log_u32(g_user_pp_no);
    log_str(" auto_pp="); log_u32(g_auto_pp_active);
    log_str(" applied="); log_u32(g_applied_pp);
    log_str(" lut_sus="); log_u32(g_lut_suspended);
    log_str(" lp_man="); log_u32(g_lp_manual_in_movie);
    log_str("\npp_on="); log_u32(g_pp_on_cnt);
    log_str(" pp_off="); log_u32(g_pp_off_cnt);
    log_str(" lut_off="); log_u32(g_lut_off_cnt);
    log_str(" lut_on="); log_u32(g_lut_on_cnt);
    log_str(" cmp_ok="); log_u32(g_cmp_ok_cnt);
    log_str(" cmp_err="); log_u32(g_cmp_err_cnt);
    log_str(" cmp_res=0x"); log_hex8(g_last_cmp_res);
    log_str(" ev="); log_u32(g_ev_total);
    log_str("\nss_obj=0x"); log_hex8(g_ss_obj);
    log_str(" last_pp_rc="); log_i32(g_last_pp_rc);
    log_str(" last_lut_rc="); log_i32(g_last_lut_rc);
    log_str(" mode_ov=0x"); log_hex8(g_last_pp_mode_ov);
    log_str(" gamma_ov=0x"); log_hex8(g_last_pp_gamma_ov);
    log_str(" color_ov=0x"); log_hex8(g_last_pp_color_ov);
    log_str("\ncache_fail bkup="); log_u32(g_cache_bkup_fail);
    log_str(" a2o="); log_u32(g_cache_a2o_fail);
    log_str(" mask=0x"); log_hex8(g_cache_fail_hi); log_hex8(g_cache_fail_lo);
    log_str("\ncache_gamma: PP0=0x"); log_hex8(g_pp_cache[0][7]);
    log_str(" PP8=0x"); log_hex8(g_pp_cache[1][7]);
    log_str(" PP9=0x"); log_hex8(g_pp_cache[2][7]);
    log_str(" PP10=0x"); log_hex8(g_pp_cache[3][7]);
    log_str("\n[TRACE dt_ms act cat mid arg1 arg2]\n");
    uint32_t n = g_trace_cnt;
    if (n > MAX_TRACE) n = MAX_TRACE;
    for (uint32_t i = 0; i < n; i++) {
        log_u32(g_trace[i].dt_ms); log_ch(' ');
        log_u32(g_trace[i].act);   log_ch(' ');
        log_hex8(g_trace[i].cat);  log_ch(' ');
        log_hex8(g_trace[i].mid);  log_ch(' ');
        log_hex8(g_trace[i].arg1); log_ch(' ');
        log_hex8(g_trace[i].arg2); log_ch('\n');
    }
    log_str("END\n");

    int32_t fd = vpp_sys3(SYS_OPEN, (uint32_t)"/tmp_bt/mods/video_pp.log",
                          O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    uint32_t off = 0;
    while (off < g_log_len) {
        int32_t w = vpp_sys3(SYS_WRITE, (uint32_t)fd, (uint32_t)(g_log + off), g_log_len - off);
        if (w <= 0) break;
        off += (uint32_t)w;
    }
    (void)vpp_sys3(SYS_CLOSE, (uint32_t)fd, 0u, 0u);
}

static void add_trace(uint32_t act, uint32_t cat, uint32_t mid, uint32_t a1, uint32_t a2) {
    uint32_t k = g_trace_cnt;
    if (k < MAX_TRACE) {
        g_trace[k].dt_ms = now_ms() - g_t0_ms;
        g_trace[k].act   = act;
        g_trace[k].cat   = cat;
        g_trace[k].mid   = mid;
        g_trace[k].arg1  = a1;
        g_trace[k].arg2  = a2;
        g_trace_cnt = k + 1u;
    }
}

/* ---------- /proc/self/maps scanner ---------- */
static void process_map_line(const char *line, uint32_t ll) {
    uint32_t start = 0, end = 0;
    uint32_t n = parse_hex(line, ll, &start);
    if (!n || n >= ll || line[n] != '-') return;
    uint32_t n2 = parse_hex(line + n + 1u, ll - n - 1u, &end);
    if (!n2 || n + 1u + n2 >= ll || line[n + 1u + n2] != ' ') return;
    if (end <= start) return;
    const char *perms = line + n + 1u + n2 + 1u;
    if (ll - (n + 1u + n2 + 1u) < 4u) return;

    if (g_mwf_base && !g_mwf_data_lo &&
        perms[0] == 'r' && perms[1] == 'w' && perms[3] == 'p' &&
        str_contains(line, ll, "libMWF.so")) {
        uint32_t slot = g_mwf_base + GOT_MWF_ADDPARAM_OFF;
        if (slot >= start && slot + 4u <= end) {
            g_mwf_data_lo = start;
            g_mwf_data_hi = end;
        }
    }
    if (perms[0] == 'r' && perms[2] == 'x' && perms[3] == 'p' &&
        str_contains(line, ll, " 00000000 ") && start >= 0x8000u) {
        const uint32_t *hdr = (const uint32_t *)start;
        if (*hdr != 0x464c457fu) return;
        if (!g_obj_base  && str_contains(line, ll, "libObj.so"))       g_obj_base  = start;
        if (!g_mwf_base  && str_contains(line, ll, "libMWF.so"))       g_mwf_base  = start;
        if (!g_view_base && str_contains(line, ll, "viewUnified2.so")) g_view_base = start;
        if (!g_fsys_base && str_contains(line, ll, "libInfraFsys.so")) g_fsys_base = start;
        if (!g_libdl_base && (str_contains(line, ll, "libdl-2.11.2.so") ||
                              str_contains(line, ll, "libdl.so")))     g_libdl_base = start;
    }
}

static void scan_maps(void) {
    g_obj_base = 0; g_mwf_base = 0; g_mwf_data_lo = 0; g_mwf_data_hi = 0;
    g_view_base = 0; g_libdl_base = 0; g_fsys_base = 0;
    int32_t fd = vpp_sys3(SYS_OPEN, (uint32_t)"/proc/self/maps", O_RDONLY | 0x8000u, 0u);
    if (fd < 0) fd = vpp_sys3(SYS_OPEN, (uint32_t)"/proc/self/maps", O_RDONLY, 0u);
    if (fd < 0) return;
    uint32_t ll = 0;
    for (;;) {
        int32_t r = vpp_sys3(SYS_READ, (uint32_t)fd, (uint32_t)g_chunk, sizeof(g_chunk));
        if (r <= 0) break;
        for (int32_t i = 0; i < r; i++) {
            char c = g_chunk[i];
            if (c == '\n') { g_line[ll] = 0; process_map_line(g_line, ll); ll = 0; }
            else if (ll + 1u < sizeof(g_line)) g_line[ll++] = c;
        }
    }
    if (ll > 0) { g_line[ll] = 0; process_map_line(g_line, ll); }
    (void)vpp_sys3(SYS_CLOSE, (uint32_t)fd, 0u, 0u);
}

/* ---------- Read-only optional SD config (A:/PPREC.CFG) ---------- */
static void init_fsys_ro(void) {
    static const uint8_t sig_status[8] = {0x26,0x49,0x01,0x20,0xf8,0xb5,0x79,0x44};
    static const uint8_t sig_close[8]  = {0x2c,0x49,0xf0,0xb5,0x04,0x46,0x83,0xb0};
    static const uint8_t sig_read[8]   = {0x2d,0xe9,0xf0,0x4f,0x0e,0x46,0x7f,0x49};
    static const uint8_t sig_open[8]   = {0x2d,0xe9,0xf0,0x43,0x0d,0x46,0x39,0x49};

    if (!g_fsys_base) return;
    uint32_t b = g_fsys_base;
    if (!sig_eq((const void *)(b + 0x188a0u), sig_status, 8u)) return;
    if (!sig_eq((const void *)(b + 0x18e54u), sig_close,  8u)) return;
    if (!sig_eq((const void *)(b + 0x18f1cu), sig_read,   8u)) return;
    if (!sig_eq((const void *)(b + 0x1e410u), sig_open,   8u)) return;

    g_fsys_status = (fn_fsys_status_t)(b + 0x188a1u);
    g_fsys_close  = (fn_fsys_close_t) (b + 0x18e55u);
    g_fsys_read   = (fn_fsys_read_t)  (b + 0x18f1du);
    g_fsys_open   = (fn_fsys_open_t)  (b + 0x1e411u);
    g_diag_flags |= 0x20u;
}

static void try_load_cfg(uint32_t *out_enable) {
    if (!(g_diag_flags & 0x20u)) return;
    if ((g_fsys_status() & 2u) == 0u) return;
    uint32_t fd = 0;
    if (g_fsys_open("A:/PPREC.CFG", &fd, 0x01u) != 0) return;
    int r = g_fsys_read(fd, g_cfg_buf, sizeof(g_cfg_buf) - 1u);
    (void)g_fsys_close(fd);
    if (r <= 0) return;
    g_cfg_buf[r] = 0;

    uint32_t v = 0;
    if (parse_kv_u32(g_cfg_buf, (uint32_t)r, "pp", &v)) {
        if (v == 10u || v == 9u || v == 8u) {
            if (g_shm && g_shm->slot_seq == 0u) g_shm->target_pp = v;
        }
    }
    if (out_enable && parse_kv_u32(g_cfg_buf, (uint32_t)r, "enable", &v)) {
        *out_enable = v ? 1u : 0u;
    }
    g_cfg_loaded = 1u;
}

/* ---------- BackupManager signed reader (ONLY called on UI thread in on_off(1)!) ---------- */
static int bkup_read_signed(uint32_t key, int32_t *out_val) {
    if (!g_bkup_read || !g_bkup_size) return 0;
    int sz = g_bkup_size((int)key);
    if (sz == 1) {
        int8_t v = 0;
        if (g_bkup_read((int)key, &v) != 0) return 0;
        *out_val = (int32_t)v;
        return 1;
    } else if (sz == 2) {
        int16_t v = 0;
        if (g_bkup_read((int)key, &v) != 0) return 0;
        *out_val = (int32_t)v;
        return 1;
    } else if (sz == 4) {
        int32_t v = 0;
        if (g_bkup_read((int)key, &v) != 0) return 0;
        *out_val = v;
        return 1;
    }
    return 0;
}

static uint32_t pp_no_to_cache_idx(uint32_t pp_no) {
    if (pp_no == 0u)  return 0u;
    if (pp_no == 8u)  return 1u;
    if (pp_no == 9u)  return 2u;
    if (pp_no == 10u) return 3u;
    return 3u;
}

/* Pre-load & convert all 44 params for PP0, PP8, PP9, PP10 (called on UI thread). */
static void load_pp_caches_ui(void) {
    static const uint32_t k_pp_nos[4] = { 0u, 8u, 9u, 10u };
    const uint32_t *msg_ids = (const uint32_t *)(g_pp_tbl + 0x0b0u);

    g_cache_bkup_fail = 0u;
    g_cache_a2o_fail = 0u;
    g_cache_fail_lo = 0u;
    g_cache_fail_hi = 0u;

    for (uint32_t s = 0; s < 4u; s++) {
        uint32_t pp_no = k_pp_nos[s];
        const uint32_t *bkup_keys = (const uint32_t *)(g_pp_tbl + 0x420u + pp_no * 0xb0u);
        for (uint32_t i = 0; i < 44u; i++) {
            int32_t app_val = 0;
            int bok = bkup_read_signed(bkup_keys[i], &app_val);
            if (!bok) {
                g_cache_bkup_fail++;
                if (i < 32u) g_cache_fail_lo |= (1u << i);
                else g_cache_fail_hi |= (1u << (i - 32u));
            }
            uint32_t ov = 0u;
            int ok = g_fn_pp_app2obj(g_dummy_this, i, (uint32_t)app_val, &ov);
            if (!ok) {
                g_cache_a2o_fail++;
                if (i < 32u) g_cache_fail_lo |= (1u << i);
                else g_cache_fail_hi |= (1u << (i - 32u));
            }
            g_pp_cache[s][i] = ok ? ov : (uint32_t)app_val;
            if (msg_ids[i] == PP_PARAM_MODE_KEY) {
                g_pp_cache[s][i] = (pp_no == 0u) ? PP_VAL_MODE_OFF : PP_VAL_MODE_ON;
            }
        }
    }
    vpp_dmb_ish();
    g_pp_cache_ready = 1u;
    g_diag_flags |= 0x02u;
}

/* ---------- Mode Dial query (100% pure lock-free RAM read — NEVER calls IPC in hooks!) ---------- */
static uint32_t query_is_standard_movie_fast(uint32_t *dial_out) {
    uint32_t dial = 0u;
    if ((uint32_t)g_big_inst >= 0x10000u) {
        /* Pure lock-free atomic 32-bit load: avoids ANY synchronous InputService IPC
         * inside MWF/ObjPin hooks (which previously deadlocked the UI thread on MENU close). */
        dial = *(volatile uint32_t *)((const uint8_t *)g_big_inst + OFF_BIGUTIL_DIAL);
    }
    if (dial_out) *dial_out = dial;
    g_last_dial_code = dial;

    /* Exclude MR (1/2/3): single byte load [g_tree_inst + 1] or dial code */
    uint32_t is_mr = 0u;
    if ((uint32_t)g_tree_inst >= 0x10000u) {
        is_mr = (uint32_t)(*(volatile uint8_t *)((const uint8_t *)g_tree_inst + OFF_TREEID_IS_MR));
    }
    if (dial == 0x07u || dial == 0x13u || dial == 0x14u) is_mr = 1u;
    g_is_mr_flag = is_mr;
    if (is_mr != 0u) return 0u;

    /* Exclude S&Q (dedicated dial 0x15, S&Q param 0x9b1d==ON, or high-speed EE type) */
    if (g_sq_submode != 0u || dial == 0x15u ||
        g_ee_type == VAL_EE_HSMOVIE || g_ee_type == VAL_EE_SHSMOVIE) {
        return 0u;
    }

    /* Standard Movie active if hardware dial == 0x0a OR live EE_TYPE == MOVIE (0x0003) */
    if (dial == DIAL_CODE_MOVIE) return 1u;
    if (g_ee_type == VAL_EE_MOVIE && dial != 0x01u && dial != 0x03u &&
        dial != 0x04u && dial != 0x05u && dial != 0x06u) {
        return 1u;
    }
    return 0u;
}

/* ---------- Persistent ARMv7 RWX Trampoline (survives core.bin mod_off munmap!) ---------- */
static int ensure_tramp_page(void) {
    if (!g_shm) return 0;
    if (g_shm->tramp_va >= 0x10000u) return 1;
    int32_t m = vpp_sys6(SYS_MMAP2, 0u, 4096u, PROT_READ | PROT_WRITE | PROT_EXEC,
                         MAP_PRIVATE | MAP_ANONYMOUS, 0xffffffffu, 0u);
    if ((uint32_t)m >= 0xfffff000u || m == 0) return 0;
    volatile uint32_t *w = (volatile uint32_t *)(uint32_t)m;
    for (uint32_t i = 0; i < 3u; i++) {
        w[i * 4u + 0u] = 0xe51ff004u; /* ARM: ldr pc, [pc, #-4] -> [slot+4] with Thumb interworking */
        w[i * 4u + 1u] = 0u;
    }
    vpp_dsb_sy();
    (void)vpp_sys3((int32_t)SYS_ARM_CACHEFLUSH, (uint32_t)m, (uint32_t)m + 64u, 0u);
    vpp_isb_sy();
    g_shm->tramp_va = (uint32_t)m;
    vpp_dmb_ish();
    return 1;
}

static uint32_t tramp_entry_addr(uint32_t slot) {
    return g_shm ? (g_shm->tramp_va + slot * 16u) : 0u; /* even ARM address */
}

static void tramp_set_target(uint32_t slot, uint32_t fn_addr) {
    if (!g_shm || g_shm->tramp_va < 0x10000u) return;
    volatile uint32_t *target = (volatile uint32_t *)(g_shm->tramp_va + slot * 16u + 4u);
    *target = fn_addr;
    vpp_dsb_sy();
    vpp_isb_sy();
}

/* Forward declaration for lazy libMWF chain-hook after all auto_on mods finish */
static uint32_t vpp_mwf_add_hook(void *self, uint32_t key, const void *param);

static void maybe_attach_mwf_hook_lazy(void) {
    if (g_mwf_lazy_done || !g_inited || !g_enabled || !g_shm || g_shm->tramp_va < 0x10000u) return;
    uint32_t now = now_ms();
    if ((now - g_t0_ms) < 2000u) return;
    uint32_t was = 1u, fail = 1u;
    __asm__ volatile("ldrex %0, [%2]\nstrex %1, %3, [%2]\n"
                     : "=&r"(was), "=&r"(fail)
                     : "r"(&g_mwf_attach_lock), "r"(1u)
                     : "cc", "memory");
    vpp_dmb_ish();
    if (was != 0u || fail != 0u) return;
    if (!g_mwf_lazy_done && g_slot_mwf_add) {
        uint32_t te = tramp_entry_addr(0u);
        if (g_shm->orig_mwf_add >= 0x10000u) {
            g_prev_mwf_add = (fn_add_param_t)g_shm->orig_mwf_add;
            tramp_set_target(0u, (uint32_t)&vpp_mwf_add_hook);
            g_hook_mask |= 1u;
        } else {
            fn_add_param_t cur = *g_slot_mwf_add;
            if (cur && (uint32_t)cur != te && cur != &vpp_mwf_add_hook) {
                g_prev_mwf_add = cur;
                g_shm->orig_mwf_add = (uint32_t)cur;
                tramp_set_target(0u, (uint32_t)&vpp_mwf_add_hook);
                *g_slot_mwf_add = (fn_add_param_t)te;
                vpp_dsb_sy();
                vpp_isb_sy();
                g_hook_mask |= 1u;
            }
        }
        g_mwf_lazy_done = 1u;
    }
    vpp_dmb_ish();
    g_mwf_attach_lock = 0u;
}

/* ---------- zvc_fl4.ko LUT suspend/restore & LookPicker manual-open detector ---------- */
static uint32_t stat_look_picker_sig(void) {
    struct linux_stat64 st;
    mem_zero(&st, sizeof(st));
    if (vpp_sys3(SYS_STAT64, (uint32_t)"/tmp_bt/mods/look_picker.log", (uint32_t)&st, 0u) != 0) {
        return 0u;
    }
    uint32_t sz = (uint32_t)st.st_size;
    return (sz ^ (st.st_mtime << 12) ^ (st.st_mtime_nsec >> 8)) | 1u;
}

static void set_lut_mask(uint32_t mask) {
    int32_t rc = vpp_sys3(SYS_WRITE, ZVC_FD_MASK, 0u, mask);
    g_last_lut_rc = rc;
    if (mask == 0u) {
        g_lut_suspended = 1u;
        g_lut_off_cnt++;
    } else {
        g_lut_suspended = 0u;
        g_lut_on_cnt++;
    }
}

/* ---------- Pure-MWF Zero-Backup.bin Picture Profile sender (100% thread-safe!) ---------- */
static int send_pp_cmd(uint32_t pp_no) {
    if (!g_pp_cache_ready) {
        g_last_pp_rc = -2;
        return -2;
    }
    void *obj = (void *)g_ss_obj;
    if ((uint32_t)obj < 0x10000u) {
        g_last_pp_rc = -3;
        return -3;
    }

    uint32_t sidx = pp_no_to_cache_idx(pp_no);
    const uint32_t *msg_ids   = (const uint32_t *)(g_pp_tbl + 0x0b0u);
    const uint32_t *param_typ = (const uint32_t *)(g_pp_tbl + 0x2c0u);
    const uint32_t *obj_vals  = g_pp_cache[sidx];

    g_last_pp_color_ov = obj_vals[0];
    g_last_pp_gamma_ov = obj_vals[7];
    g_last_pp_mode_ov  = obj_vals[43];

    uint8_t msg[32];
    mem_zero(msg, sizeof(msg));
    g_objmsg_ctor(msg, PP_CAT, PP_MID_SET_CMD);

    /* CommonRelayParam(1) = 0x77770000 | pp_no (hi=0x7777 != 1, lo=0..10):
     *   - Skips ALL 44 parameter Bkup_Writes in pvt_ActionSetPictureProfileCmp
     *   - Updates ModelCamera RAM InfoData + [ModelCamera+0x2d8] + fires Notify(0x49/0x4a)
     *     so Sony's native PP10/PP9/PP8 OSD badge, min ISO & Gamma Display Assist all sync!
     *   - Uniquely tags our own commands (hi == 0x7777) for 100% accurate echo filtering. */
    if (g_set_relay && g_ctor_u32) {
        uint32_t rp[4];
        mem_zero(rp, sizeof(rp));
        g_ctor_u32(rp, PP_RELAY_OSD_HI | (pp_no & 0xffffu));
        (void)g_set_relay(msg, 1u, rp);
        if (g_dtor_u32) g_dtor_u32(rp);
    }

    for (uint32_t i = 0; i < 44u; i++) {
        uint32_t p[4];
        mem_zero(p, sizeof(p));
        uint32_t t = param_typ[i];
        uint32_t v = obj_vals[i];
        if (t == 0u && g_ctor_i8) {
            g_ctor_i8(p, (int8_t)(v & 0xffu));
            (void)g_sym_add_param(msg, msg_ids[i], p);
            if (g_dtor_i8) g_dtor_i8(p);
        } else if (t == 1u && g_ctor_u8) {
            g_ctor_u8(p, (uint8_t)(v & 0xffu));
            (void)g_sym_add_param(msg, msg_ids[i], p);
            if (g_dtor_u8) g_dtor_u8(p);
        } else if (t == 2u && g_ctor_i32) {
            g_ctor_i32(p, (int32_t)v);
            (void)g_sym_add_param(msg, msg_ids[i], p);
            if (g_dtor_i32) g_dtor_i32(p);
        } else if (t == 5u && g_ctor_u16) {
            g_ctor_u16(p, (uint16_t)(v & 0xffffu));
            (void)g_sym_add_param(msg, msg_ids[i], p);
            if (g_dtor_u16) g_dtor_u16(p);
        } else if (t == 4u && g_ctor_i16) {
            g_ctor_i16(p, (int16_t)(v & 0xffffu));
            (void)g_sym_add_param(msg, msg_ids[i], p);
            if (g_dtor_i16) g_dtor_i16(p);
        } else if (g_ctor_u32) {
            g_ctor_u32(p, v);
            (void)g_sym_add_param(msg, msg_ids[i], p);
            if (g_dtor_u32) g_dtor_u32(p);
        }
    }

    g_in_self = 1u;
    vpp_dmb_ish();
    int rc = g_sym_iss_async(obj, msg);
    vpp_dmb_ish();
    g_in_self = 0u;

    g_objmsg_dtor(msg);
    g_last_pp_rc = rc;
    return rc;
}

static int try_lock_busy(void) {
    uint32_t was = 1u, fail = 1u;
    __asm__ volatile("ldrex %0, [%2]\nstrex %1, %3, [%2]\n"
                     : "=&r"(was), "=&r"(fail)
                     : "r"(&g_busy), "r"(1u)
                     : "cc", "memory");
    vpp_dmb_ish();
    return (was == 0u && fail == 0u);
}

static void unlock_busy(void) {
    vpp_dmb_ish();
    g_busy = 0u;
}

/* ---------- Core Hybrid State Actions ---------- */
static void enter_video_state(uint32_t act, uint32_t cat, uint32_t mid) {
    if (!try_lock_busy()) return;
    /* 1. Suspend LookPicker LUT immediately (1 syscall, non-destructive) */
    if (!g_lut_suspended) {
        set_lut_mask(0u);
    }
    g_lp_manual_in_movie = 0u;
    g_last_lp_sig = stat_look_picker_sig();

    /* 2. Smart PP ON: only if user didn't already have PP manually ON */
    if (!g_auto_pp_active) {
        if (g_user_pp_no == 0u) {
            uint32_t tgt = g_shm ? vpp_sanitize_pp(g_shm->target_pp) : VPP_DEFAULT_PP;
            int rc = send_pp_cmd(tgt);
            if (rc == 0) {
                g_auto_pp_active = 1u;
                g_applied_pp = tgt;
                g_pp_on_cnt++;
                add_trace(act, cat, mid, tgt, (uint32_t)rc);
            } else {
                add_trace(11u, cat, mid, tgt, (uint32_t)rc);
            }
        } else {
            add_trace(10u, cat, mid, g_user_pp_no, 0u);
        }
    } else {
        add_trace(act, cat, mid, g_applied_pp, 0u);
    }
    write_log();
    unlock_busy();
}

static void leave_video_state(uint32_t act, uint32_t cat, uint32_t mid) {
    if (!try_lock_busy()) return;
    uint32_t did_pp = 0u;
    int32_t rc = 0;

    if (g_auto_pp_active) {
        rc = send_pp_cmd(0u);
        g_auto_pp_active = 0u;
        g_applied_pp = 0u;
        g_user_pp_no = 0u;
        g_pp_off_cnt++;
        did_pp = 1u;
    }

    if (g_lut_suspended) {
        set_lut_mask(0xfu);
    }
    g_lp_manual_in_movie = 0u;

    add_trace(act, cat, mid, did_pp, (uint32_t)rc);
    write_log();
    unlock_busy();
}

static void check_pending_updates(uint32_t trig_cat, uint32_t trig_mid, int force_dial_check, int allow_pp_send) {
    if (!g_inited || !g_enabled || g_in_self) return;

    uint32_t now = now_ms();

    /* 0. Timeout guard for aborted Pre-REC (2004:1011 without 2004:1004 within 3.5s) */
    if (allow_pp_send && g_pre_rec && !g_is_rec && g_last_pre_rec_ms != 0u && (now - g_last_pre_rec_ms) >= 3500u) {
        g_pre_rec = 0u;
        if (!g_in_movie_dial) {
            leave_video_state(6u, 0x2004u, 0x1011u);
        }
    }

    /* 1. Check if Auto PP Slot changed target PP while we are holding PP ON in Movie mode.
     *    Only run on worker threads (allow_pp_send=1) — NEVER mid-teardown on UI thread MENU close! */
    if (allow_pp_send && g_shm && g_shm->apply_req) {
        if (try_lock_busy()) {
            g_shm->apply_req = 0u;
            vpp_dmb_ish();
            if (g_auto_pp_active && g_in_movie_dial && !g_is_rec && !g_pre_rec) {
                uint32_t tgt = vpp_sanitize_pp(g_shm->target_pp);
                if (tgt != g_applied_pp) {
                    int rc = send_pp_cmd(tgt);
                    if (rc == 0) {
                        g_applied_pp = tgt;
                        g_pp_on_cnt++;
                    }
                    add_trace(9u, trig_cat, trig_mid, tgt, (uint32_t)rc);
                    write_log();
                }
            }
            unlock_busy();
        }
    }

    /* 2. Check if user manually opened/picked a look in LookPicker while in Movie mode */
    if (g_in_movie_dial && g_lut_suspended && !g_lp_manual_in_movie) {
        uint32_t sig = stat_look_picker_sig();
        if (sig != 0u && sig != g_last_lp_sig) {
            if (try_lock_busy()) {
                g_last_lp_sig = sig;
                g_lp_manual_in_movie = 1u;
                set_lut_mask(0xfu);
                add_trace(8u, trig_cat, trig_mid, sig, 0u);
                write_log();
                unlock_busy();
            }
        }
    }

    /* 3. Lock-free Mode Dial check (rate-limited to 80ms unless forced) */
    if (allow_pp_send && (force_dial_check || g_last_dial_poll_ms == 0u || (now - g_last_dial_poll_ms) >= 80u)) {
        g_last_dial_poll_ms = now ? now : 1u;
        uint32_t dial = 0u;
        uint32_t now_mov = query_is_standard_movie_fast(&dial);
        if (now_mov && !g_in_movie_dial) {
            g_in_movie_dial = 1u;
            if (!g_is_rec && !g_pre_rec) {
                enter_video_state(2u, trig_cat, trig_mid);
            }
        } else if (!now_mov && g_in_movie_dial) {
            g_in_movie_dial = 0u;
            if (!g_is_rec && !g_pre_rec) {
                leave_video_state(5u, trig_cat, trig_mid);
            }
        }
    }
}

/* ---------- Hook 1: IssueCommandAsync (Pre-REC 0xa000, Stop 0xa001, Manual PP 0x75ae) ---------- */
static int vpp_obj_async_hook(void *obj, void *cmd) {
    fn_iss_async_t orig = g_prev_obj_async;

    if (g_inited && g_enabled && !g_in_self &&
        (uint32_t)obj >= 0x10000u && (uint32_t)cmd >= 0x10000u &&
        g_get_cat && g_get_mid) {
        maybe_attach_mwf_hook_lazy();
        uint32_t cat = g_get_cat(cmd);
        uint32_t mid = g_get_mid(cmd);

        /* Only capture g_ss_obj as fallback if GetObjIf(8) wasn't available.
         * Never overwrite a verified GetObjIf(8) ObjCamera pointer with unrelated cat=0x3100 objects! */
        if (!g_ss_obj_from_getif && cat == PP_CAT && g_ss_obj != (uint32_t)obj) {
            g_ss_obj = (uint32_t)obj;
        }

        /* Pre-REC intercept: runs BEFORE CamUser/LIRO starts recording! */
        if (mid == REC_MID_START) {
            uint32_t now = now_ms();
            if (!g_is_rec && !g_pre_rec) {
                g_is_rec = 1u;
                g_last_rec_ms = now ? now : 1u;
                if (!g_in_movie_dial) {
                    enter_video_state(3u, cat, mid);
                }
            }
            return orig ? orig(obj, cmd) : 0;
        }

        /* Explicit REC stop command */
        if (mid == REC_MID_STOP) {
            int rc = orig ? orig(obj, cmd) : 0;
            if (g_is_rec || g_pre_rec) {
                g_is_rec = 0u;
                g_pre_rec = 0u;
                if (!g_in_movie_dial) {
                    leave_video_state(6u, cat, mid);
                }
            }
            return rc;
        }

        /* Track manual user Picture Profile changes (hi != 0x7777 and lo in 0..10) */
        if (cat == PP_CAT && mid == PP_MID_SET_CMD && g_get_relay) {
            const void *rp = g_get_relay(cmd, 1u);
            if ((uint32_t)rp >= 0x10000u) {
                uint32_t rv = *(const uint32_t *)rp;
                uint32_t hi = rv >> 16;
                uint32_t lo = rv & 0xffffu;
                if (hi != 0x7777u && lo <= 10u) {
                    g_user_pp_no = lo;
                    if (!g_in_movie_dial && !g_is_rec && !g_pre_rec) {
                        g_auto_pp_active = 0u;
                        g_applied_pp = 0u;
                    }
                    if (try_lock_busy()) {
                        add_trace(7u, cat, mid, lo, rv);
                        write_log();
                        unlock_busy();
                    }
                }
            }
        }

        int is_mode_cmd = (cat == PP_CAT && (mid == 0x751bu || mid == 0x8513u));
        int rc = orig ? orig(obj, cmd) : 0;
        if (is_mode_cmd) {
            check_pending_updates(cat, mid, 1, 1);
        }
        return rc;
    }

    return orig ? orig(obj, cmd) : 0;
}

/* ---------- Hook 2: libObj PLT ObjMsg::AddParam (observe Mode/S&Q & 0x75af CMP result!) ---------- */
static uint32_t vpp_obj_set_hook(void *self, uint32_t key, const void *param) {
    fn_add_param_t orig = g_prev_obj_set;
    uint32_t rc = orig ? orig(self, key, param) : 0u;

    if (g_inited && g_enabled && !g_in_self) {
        maybe_attach_mwf_hook_lazy();
        if (key == PARAM_EE_TYPE && (uint32_t)param >= 0x10000u) {
            uint32_t raw = *(const uint32_t *)param;
            uint32_t val = raw & 0xffffu;
            /* Capture 0x75af SetPictureProfile CMP result (0xf000=OK, 0xf001=ERR)! */
            if ((uint32_t)self >= 0x10000u && g_get_mid && g_get_mid(self) == PP_MID_SET_CMP) {
                g_last_cmp_res = val;
                if (val == 0xf000u) g_cmp_ok_cnt++;
                else g_cmp_err_cnt++;
                if (try_lock_busy()) {
                    add_trace(13u, g_get_cat ? g_get_cat(self) : 0u, PP_MID_SET_CMP, val, raw);
                    write_log();
                    unlock_busy();
                }
            } else if (val == VAL_EE_MOVIE || val == VAL_EE_STILL ||
                       val == VAL_EE_HSMOVIE || val == VAL_EE_SHSMOVIE) {
                uint32_t prev = g_ee_type;
                g_ee_type = val;
                if (val != prev && try_lock_busy()) {
                    add_trace(12u, 0x9502u, val, raw, g_last_dial_code);
                    write_log();
                    unlock_busy();
                }
                check_pending_updates(0x9500u, val, 1, 1);
            } else {
                check_pending_updates(0x9500u, val, 0, 1);
            }
        } else if (key == PARAM_SQ_MODE && (uint32_t)param >= 0x10000u) {
            uint32_t raw = *(const uint32_t *)param;
            uint32_t val = raw & 0xffffu;
            uint32_t prev_sq = g_sq_submode;
            if (val == VAL_SQ_ON)       g_sq_submode = 1u;
            else if (val == VAL_SQ_OFF) g_sq_submode = 0u;
            if (g_sq_submode != prev_sq && try_lock_busy()) {
                add_trace(12u, 0x9b1du, val, raw, g_sq_submode);
                write_log();
                unlock_busy();
            }
            check_pending_updates(0x9b00u, val, 1, 1);
        } else if (key == PARAM_EXP_MODE) {
            check_pending_updates(0x9500u, key, 1, 1);
        }
    }
    return rc;
}

/* ---------- Hook 3: Chain-safe libMWF.so ObjMsg::AddParam (ObjPin::Send events) ---------- */
static uint32_t vpp_mwf_add_hook(void *self, uint32_t key, const void *param) {
    fn_add_param_t orig = g_prev_mwf_add;
    uint32_t rc = orig ? orig(self, key, param) : 0u;

    if (!g_inited || !g_enabled || g_in_self) return rc;
    if (key != 0x1003u || (uint32_t)self < 0x10000u || (uint32_t)param < 0x10000u) return rc;
    if (!g_get_cat || !g_get_mid || g_get_cat(self) != 0x2000u) return rc;

    /* 1=pre-REC (2004:1011), 2=fallback REC start, 3=REC stop, 4=safe check updates */
    uint32_t action = 0u;
    uint32_t trig_cat = 0u, trig_mid = 0u;

    uint32_t was_locked = 1u, strex_fail = 1u;
    __asm__ volatile("ldrex %0, [%2]\nstrex %1, %3, [%2]\n"
                     : "=&r"(was_locked), "=&r"(strex_fail)
                     : "r"(&g_lock), "r"(1u)
                     : "cc", "memory");
    vpp_dmb_ish();
    if (was_locked == 0u && strex_fail == 0u) {
        uint32_t pin = g_get_mid(self);
        uint32_t cat = g_get_cat(param);
        uint32_t mid = g_get_mid(param);
        uint32_t now = now_ms();
        g_ev_total++;
        trig_cat = cat;
        trig_mid = mid;

        if (cat == 0x200au && mid == 0x1026u) {
            g_last_shutter_ms = now ? now : 1u;
            if (g_is_rec || g_pre_rec) {
                g_is_rec = 0u;
                g_pre_rec = 0u;
                if (!g_in_movie_dial) action = 3u;
            }
        } else if (cat == 0x2004u && mid == 0x1011u) {
            /* Pre-REC preparation (fires 475-700ms BEFORE 2004:1004, while PP is still unlocked!) */
            if (!g_is_rec && !g_pre_rec) {
                g_pre_rec = 1u;
                g_last_pre_rec_ms = now ? now : 1u;
                if (!g_in_movie_dial) action = 1u;
            }
        } else if (cat == 0x2004u && mid == 0x1004u) {
            int recent_shutter = (g_last_shutter_ms != 0u && (now - g_last_shutter_ms) < 1000u);
            if (!recent_shutter && (g_last_rec_ms == 0u || (now - g_last_rec_ms) >= 300u)) {
                g_last_rec_ms = now ? now : 1u;
                if (g_pre_rec) {
                    /* Confirm Pre-REC transitioned into real recording without double-toggling */
                    g_pre_rec = 0u;
                    g_is_rec = 1u;
                } else if (!g_is_rec) {
                    g_is_rec = 1u;
                    if (!g_in_movie_dial) action = 2u;
                } else {
                    g_is_rec = 0u;
                    if (!g_in_movie_dial) action = 3u;
                }
            }
        } else if (cat == 0x2005u && mid == 0x1002u) {
            if ((g_is_rec || g_pre_rec) && (g_last_rec_ms == 0u || (now - g_last_rec_ms) >= 300u)) {
                g_is_rec = 0u;
                g_pre_rec = 0u;
                if (!g_in_movie_dial) action = 3u;
            }
        } else if (cat == 0x2001u && mid == 0x1029u && pin == 0x2001u) {
            if (g_is_rec || g_pre_rec) {
                g_is_rec = 0u;
                g_pre_rec = 0u;
                if (!g_in_movie_dial) action = 3u;
            }
        } else if (cat == 0x2001u && mid == 0x1029u && pin == 0x2000u) {
            /* MENU close on UI thread: NEVER call send_pp_cmd or IPC here (prevents freeze)! */
            action = 0u;
        } else if (cat == 0x2009u || cat == 0x200cu) {
            if (g_is_rec || g_pre_rec) {
                g_is_rec = 0u;
                g_pre_rec = 0u;
                if (!g_in_movie_dial) action = 3u;
            }
        } else {
            action = 4u;
        }

        vpp_dmb_ish();
        g_lock = 0u;
    }

    if (action == 1u) {
        enter_video_state(3u, trig_cat, trig_mid);
    } else if (action == 2u) {
        enter_video_state(4u, trig_cat, trig_mid);
    } else if (action == 3u) {
        leave_video_state(6u, trig_cat, trig_mid);
    } else if (action == 4u) {
        /* Only allow PP send from non-UI worker threads inside ObjPin::Send */
        uint32_t cur_tid = (uint32_t)vpp_sys3(SYS_GETTID, 0u, 0u, 0u);
        check_pending_updates(trig_cat, trig_mid, 0, (cur_tid != g_ui_tid) ? 1 : 0);
    }
    return rc;
}

/* ---------- SMOD v2 Entry Point (flags=0x08 AUTO_ON, runs on Appframework UI thread) ---------- */
__attribute__((section(".text.entry"), used, visibility("default")))
int on_off(int enable) {
    if (!enable) {
        /* User turned OFF "Auto PP": keep current PP/LUT untouched and stop auto-switching!
         * Safely redirect persistent trampolines back to original targets so chained mods
         * (e.g. SteadyRec) never see a dangling pointer after core.bin munmaps this mod. */
        g_inited = 0u;
        g_enabled = 0u;
        if (g_shm) g_shm->vpp_fsl_va = 0u;
        vpp_dmb_ish();
        if (g_shm && g_shm->tramp_va >= 0x10000u) {
            if (g_shm->orig_mwf_add   >= 0x10000u) tramp_set_target(0u, g_shm->orig_mwf_add);
            if (g_shm->orig_obj_async >= 0x10000u) tramp_set_target(1u, g_shm->orig_obj_async);
            if (g_shm->orig_obj_set   >= 0x10000u) tramp_set_target(2u, g_shm->orig_obj_set);
        }
        vpp_dsb_sy();
        vpp_isb_sy();
        sleep_ms(40u);
        g_hook_mask = 0u;
        g_mwf_lazy_done = 0u;
        write_log();
        return 0;
    }

    if (g_inited) {
        /* Re-enabled from Mods menu (UI thread): refresh PP caches in case user edited PP! */
        load_pp_caches_ui();
        if (!g_auto_pp_active) {
            int32_t cur_u = 0;
            if (bkup_read_signed(PP_BKUP_NO_KEY, &cur_u) && cur_u >= 0 && cur_u <= 10) {
                g_user_pp_no = (uint32_t)cur_u;
            }
        }
        g_enabled = 1u;
        check_pending_updates(0u, 0u, 1, 1);
        write_log();
        return 0;
    }

    g_lock = 0u; g_busy = 0u; g_in_self = 0u; g_err = 0u; g_hook_mask = 0u; g_diag_flags = 0u;
    g_in_movie_dial = 0u; g_pre_rec = 0u; g_is_rec = 0u; g_auto_pp_active = 0u;
    g_lut_suspended = 0u; g_lp_manual_in_movie = 0u; g_applied_pp = 0u;
    g_user_pp_no = 0u; g_sq_submode = 0u; g_ee_type = 0u; g_is_mr_flag = 0u;
    g_mwf_lazy_done = 0u; g_mwf_attach_lock = 0u; g_pp_cache_ready = 0u;
    g_ui_tid = (uint32_t)vpp_sys3(SYS_GETTID, 0u, 0u, 0u);
    g_big_inst = (void *)0; g_tree_inst = (void *)0;
    g_last_dial_code = 0u; g_last_dial_poll_ms = 0u; g_last_pre_rec_ms = 0u; g_last_rec_ms = 0u; g_last_shutter_ms = 0u;
    g_last_lp_sig = 0u; g_ss_obj = 0u; g_ss_obj_from_getif = 0u;
    g_pp_on_cnt = 0u; g_pp_off_cnt = 0u; g_lut_off_cnt = 0u; g_lut_on_cnt = 0u;
    g_ev_total = 0u; g_trace_cnt = 0u; g_cfg_loaded = 0u;
    g_cmp_ok_cnt = 0u; g_cmp_err_cnt = 0u; g_last_cmp_res = 0u;
    g_cache_bkup_fail = 0u; g_cache_a2o_fail = 0u; g_cache_fail_lo = 0u; g_cache_fail_hi = 0u;
    g_ctor_mask = 0u;
    g_last_lut_rc = 0; g_last_pp_rc = 0;
    g_last_pp_mode_ov = 0u; g_last_pp_gamma_ov = 0u; g_last_pp_color_ov = 0u;
    g_t0_ms = now_ms();
    mem_zero(g_trace, sizeof(g_trace));
    mem_zero(g_pp_tbl, sizeof(g_pp_tbl));
    mem_zero(g_pp_cache, sizeof(g_pp_cache));
    mem_zero(g_dummy_this, sizeof(g_dummy_this));

    g_shm = vpp_shm_map();
    if (g_shm) {
        g_shm->vpp_fsl_va = (uint32_t)&g_fsl;
        vpp_write_fsl_pp(&g_fsl, 1, g_shm->target_pp);
    } else {
        vpp_write_fsl_pp(&g_fsl, 1, VPP_DEFAULT_PP);
    }

    scan_maps();
    if (!g_obj_base)                                     { g_err = 1u; write_log(); return 0; }
    if (!g_mwf_base || !g_mwf_data_lo || !g_mwf_data_hi) { g_err = 2u; write_log(); return 0; }
    if (!g_libdl_base)                                   { g_err = 3u; write_log(); return 0; }

    /* Optional read-only SD:/PPREC.CFG override */
    if (g_shm && g_fsys_base) g_shm->fsys_base = g_fsys_base;
    init_fsys_ro();
    uint32_t cfg_en = 1u;
    try_load_cfg(&cfg_en);
    if (!cfg_en) {
        g_enabled = 0u;
        write_log();
        return 0;
    }

    fn_dlsym_t dlsym_fn = (fn_dlsym_t)(g_libdl_base + LIBDL_DLSYM_OFF);
    g_sym_add_param = (fn_add_param_t)  dlsym_fn(0, "_ZN3MWF6ObjMsg8AddParamEjPKNS_5ParamE");
    g_sym_iss_async = (fn_iss_async_t)  dlsym_fn(0, "_ZN3MWF5ObjIf17IssueCommandAsyncEPvPNS_6ObjMsgE");
    g_get_cat       = (fn_get_u32_t)    dlsym_fn(0, "_ZNK3MWF6ObjMsg13GetCategoryIdEv");
    g_get_mid       = (fn_get_u32_t)    dlsym_fn(0, "_ZNK3MWF6ObjMsg12GetMessageIdEv");
    g_objmsg_ctor   = (fn_objmsg_ctor_t)dlsym_fn(0, "_ZN3MWF6ObjMsgC1Ejj");
    g_objmsg_dtor   = (fn_objmsg_dtor_t)dlsym_fn(0, "_ZN3MWF6ObjMsgD1Ev");
    g_set_relay     = (fn_set_relay_t)  dlsym_fn(0, "_ZN3MWF6ObjMsg19SetCommonRelayParamEjPKNS_5ParamE");
    g_get_relay     = (fn_get_relay_t)  dlsym_fn(0, "_ZN3MWF6ObjMsg19GetCommonRelayParamEj");

    g_ctor_i8  = (fn_ctor_i8_t) dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIaLNS_5Param4TypeE3EEC1Ea");
    g_ctor_u8  = (fn_ctor_u8_t) dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIhLNS_5Param4TypeE4EEC1Eh");
    g_ctor_i16 = (fn_ctor_i16_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIsLNS_5Param4TypeE5EEC1Es");
    g_ctor_u16 = (fn_ctor_u16_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateItLNS_5Param4TypeE6EEC1Et");
    g_ctor_i32 = (fn_ctor_i32_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIiLNS_5Param4TypeE7EEC1Ei");
    g_ctor_u32 = (fn_ctor_u32_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIjLNS_5Param4TypeE8EEC1Ej");

    g_dtor_i8  = (fn_dtor_p_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIaLNS_5Param4TypeE3EED1Ev");
    g_dtor_u8  = (fn_dtor_p_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIhLNS_5Param4TypeE4EED1Ev");
    g_dtor_i16 = (fn_dtor_p_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIsLNS_5Param4TypeE5EED1Ev");
    g_dtor_u16 = (fn_dtor_p_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateItLNS_5Param4TypeE6EED1Ev");
    g_dtor_i32 = (fn_dtor_p_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIiLNS_5Param4TypeE7EED1Ev");
    g_dtor_u32 = (fn_dtor_p_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIjLNS_5Param4TypeE8EED1Ev");

    g_bkup_read = (fn_bkup_read_t)dlsym_fn(0, "_ZN13BackupManager9Bkup_ReadEiPv");
    g_bkup_size = (fn_bkup_size_t)dlsym_fn(0, "_ZN13BackupManager16Bkup_GetDataSizeEi");
    if (g_bkup_read && g_bkup_size) g_diag_flags |= 0x10u;

    g_fn_big_inst  = (fn_get_inst_t)dlsym_fn(0, "_ZN19CmnViewBigModelUtil11getInstanceEv");
    g_fn_get_dial  = (fn_get_dial_t)dlsym_fn(0, "_ZN19CmnViewBigModelUtil18getRecViewFromDialEb");
    g_fn_tree_inst = (fn_get_inst_t)dlsym_fn(0, "_ZN17CmnModelAndTreeId11getInstanceEv");

    if (g_ctor_i8)   g_ctor_mask |= 0x01u;
    if (g_ctor_u8)   g_ctor_mask |= 0x02u;
    if (g_ctor_i16)  g_ctor_mask |= 0x04u;
    if (g_ctor_u16)  g_ctor_mask |= 0x08u;
    if (g_ctor_i32)  g_ctor_mask |= 0x10u;
    if (g_ctor_u32)  g_ctor_mask |= 0x20u;
    if (g_set_relay) g_ctor_mask |= 0x40u;
    if (g_get_relay) g_ctor_mask |= 0x80u;

    if (!g_sym_add_param || !g_sym_iss_async || !g_get_cat || !g_get_mid ||
        !g_objmsg_ctor || !g_objmsg_dtor || !g_ctor_u32) {
        g_err = 4u; write_log(); return 0;
    }

    /* Acquire UI singletons ONCE on UI thread for lock-free runtime field reads */
    if (g_fn_big_inst) {
        void *bi = g_fn_big_inst();
        if ((uint32_t)bi >= 0x10000u) {
            g_big_inst = bi;
            g_diag_flags |= 0x08u;
            /* Seed cached dial field at boot if unset */
            if (g_fn_get_dial) {
                uint32_t d = *(volatile uint32_t *)((const uint8_t *)bi + OFF_BIGUTIL_DIAL);
                if (d == 0u || d == 0x7fffffffu) {
                    (void)g_fn_get_dial(bi, 1u);
                }
            }
        }
    }
    if (g_fn_tree_inst) {
        void *ti = g_fn_tree_inst();
        if ((uint32_t)ti >= 0x10000u) g_tree_inst = ti;
    }

    /* Verify GetObjIf(8) prologue and fetch obj_if_8 immediately */
    static const uint8_t sig_objif[6] = {0x80,0xb5,0x00,0xaf,0xbd,0xe8};
    if (sig_eq((const void *)(g_obj_base + OFF_GET_OBJ_IF), sig_objif, 6u)) {
        g_fn_get_obj_if = (fn_get_obj_if_t)(g_obj_base + OFF_GET_OBJ_IF + 1u);
        g_diag_flags |= 0x04u;
        void *o8 = g_fn_get_obj_if(8);
        if ((uint32_t)o8 >= 0x10000u) {
            g_ss_obj = (uint32_t)o8;
            g_ss_obj_from_getif = 1u;
        }
    }

    /* Initialize 44-param PP tables and pre-cache PP0, PP8, PP9, PP10 on UI thread */
    g_fn_pp_tbl_init = (fn_pp_tbl_init_t)(g_obj_base + OFF_PP_TABLE_INIT + 1u);
    g_fn_pp_app2obj  = (fn_pp_app2obj_t) (g_obj_base + OFF_PP_APP2OBJ + 1u);
    g_fn_pp_tbl_init(g_pp_tbl);
    const uint32_t *chk_ids = (const uint32_t *)(g_pp_tbl + 0x0b0u);
    const uint32_t *chk_no  = (const uint32_t *)(g_pp_tbl + 0x1ad0u);
    if (chk_ids[0] == 0x9673u && *chk_no == PP_BKUP_NO_KEY) {
        g_diag_flags |= 0x01u;
    } else {
        g_err = 6u; write_log(); return 0;
    }

    if (g_bkup_read && g_bkup_size) {
        load_pp_caches_ui();
        int32_t v = 0;
        if (bkup_read_signed(PP_BKUP_NO_KEY, &v) && v >= 0 && v <= 10) g_user_pp_no = (uint32_t)v;
        if (bkup_read_signed(SQ_BKUP_SEL_KEY, &v) && v == 1) g_sq_submode = 1u;
    }

    g_slot_mwf_add   = (fn_add_param_t *)(g_mwf_base + GOT_MWF_ADDPARAM_OFF);
    g_slot_obj_async = (fn_iss_async_t *)(g_obj_base + GOT_OBJ_ASYNC_OFF);
    g_slot_obj_set   = (fn_add_param_t *)(g_obj_base + GOT_OBJ_SETPARAM_OFF);

    if (!ensure_tramp_page()) {
        g_err = 7u; write_log(); return 0;
    }

    if (g_shm->orig_obj_async >= 0x10000u) {
        g_prev_obj_async = (fn_iss_async_t)g_shm->orig_obj_async;
    } else {
        g_prev_obj_async = *g_slot_obj_async;
        if (!g_prev_obj_async) { g_err = 5u; write_log(); return 0; }
        g_shm->orig_obj_async = (uint32_t)g_prev_obj_async;
    }

    if (g_shm->orig_obj_set >= 0x10000u) {
        g_prev_obj_set = (fn_add_param_t)g_shm->orig_obj_set;
    } else {
        g_prev_obj_set = *g_slot_obj_set;
        if (!g_prev_obj_set) { g_err = 5u; write_log(); return 0; }
        g_shm->orig_obj_set = (uint32_t)g_prev_obj_set;
    }

    g_last_lp_sig = stat_look_picker_sig();

    g_enabled = 1u;
    g_inited = 1u;
    if (g_shm) {
        g_shm->vpp_fsl_va = (uint32_t)&g_fsl;
        vpp_write_fsl_pp(&g_fsl, 1, g_shm->target_pp);
    }
    vpp_dsb_sy();
    /* IMPORTANT: Do NOT hook libMWF.so + 0x043b18 during boot auto_on so RecFrame.mod
     * ALWAYS sees unmodified sym_add regardless of filesystem readdir() order!
     * libMWF.so + 0x043b18 is chain-hooked lazily 2s later via maybe_attach_mwf_hook_lazy(). */
    tramp_set_target(1u, (uint32_t)&vpp_obj_async_hook);
    if ((uint32_t)*g_slot_obj_async != tramp_entry_addr(1u) && g_shm->orig_obj_async == (uint32_t)*g_slot_obj_async) {
        *g_slot_obj_async = (fn_iss_async_t)tramp_entry_addr(1u);
    }
    g_hook_mask |= 2u;

    tramp_set_target(2u, (uint32_t)&vpp_obj_set_hook);
    if ((uint32_t)*g_slot_obj_set != tramp_entry_addr(2u) && g_shm->orig_obj_set == (uint32_t)*g_slot_obj_set) {
        *g_slot_obj_set = (fn_add_param_t)tramp_entry_addr(2u);
    }
    g_hook_mask |= 4u;

    /* If re-enabling after a previous toggle OFF (slot 0 already installed), re-activate slot 0 immediately */
    if (g_shm->orig_mwf_add >= 0x10000u) {
        g_prev_mwf_add = (fn_add_param_t)g_shm->orig_mwf_add;
        tramp_set_target(0u, (uint32_t)&vpp_mwf_add_hook);
        g_hook_mask |= 1u;
        g_mwf_lazy_done = 1u;
    }
    vpp_dsb_sy();
    vpp_isb_sy();

    /* Cold boot check: if dial is already on standard Movie mode, activate immediately! */
    uint32_t dial = 0u;
    if (query_is_standard_movie_fast(&dial)) {
        g_in_movie_dial = 1u;
        enter_video_state(1u, 0u, dial);
    } else {
        write_log();
    }
    return 0;
}
