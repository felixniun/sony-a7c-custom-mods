#include <stdint.h>

/* Sony A7C (ILCE-7C) FW 2.00 — Standalone Auto SteadyShot Toggle on Movie REC (SteadyRec.mod v1.0)
 *
 * SMOD v2, flags=0x08 (AUTO_ON=1, ACTION=0, RLC1=0, hook_count=0 — headless boot auto-start).
 * Named "SteadyRec.mod" so it loads alphabetically AFTER "RecFrame.mod" ('S' > 'R').
 *
 * Behavior:
 *  - When movie recording starts (2004:1004, debounced, ignoring still shutter 200a:1026):
 *      If user had SteadyShot ON, sends Sony's native OFF commands:
 *        IssueCommandAsync(obj_if_8, ObjMsg(0x3100, 0x7560){ 0x95d4 = 0x012d })  [Movie SS OFF]
 *        IssueCommandAsync(obj_if_8, ObjMsg(0x3100, 0x755e){ 0x95d1 = 0x012a })  [Still SS OFF]
 *      and remembers g_auto_disabled = 1.
 *      If user already had SteadyShot OFF manually, leaves it OFF.
 *  - When movie recording stops (2004:1004 toggle off, 2005:1002 stop guard, MENU enter, or Playback/USB):
 *      If g_auto_disabled == 1, restores Sony's native ON commands:
 *        IssueCommandAsync(obj_if_8, ObjMsg(0x3100, 0x7560){ 0x95d4 = 0x012f })  [Movie SS ON]
 *        IssueCommandAsync(obj_if_8, ObjMsg(0x3100, 0x755e){ 0x95d1 = 0x012c })  [Still SS ON]
 *      and clears g_auto_disabled = 0.
 *  - Tracks manual SteadyShot changes via libObj.so + 0x013d09d8 (key 0x95d4: 0x012d=OFF, 0x012f=ON).
 *  - Dynamically captures obj_if_8 (0x0578fa38) from any cat=0x3100 IssueCommandAsync call.
 *
 * ZERO-CONFLICT ARCHITECTURE:
 *  - Leaves libObj.so + 0x013d0264 (ObjPin::Send) 100% untouched for ShutterSound.mod.
 *  - Chain-hooks libMWF.so + 0x043b18 (MWF::ObjMsg::AddParam) AFTER RecFrame.mod.
 *  - Hooks libObj.so + 0x013cf434 (IssueCommandAsync) and + 0x013d09d8 (ObjMsg::AddParam/SetParam).
 *
 * Pure Thumb-2 soft-float (-mthumb -mfloat-abi=soft), zero SIMD/VFP, zero UND, zero .data.
 */

#define SYS_READ          3
#define SYS_WRITE         4
#define SYS_OPEN          5
#define SYS_CLOSE         6
#define SYS_NANOSLEEP     162
#define SYS_CLOCK_GETTIME 263

#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT  0x40
#define O_TRUNC  0x200
#define CLOCK_MONOTONIC 1

#define LIBDL_DLSYM_OFF      0x00000c49u
#define GOT_MWF_ADDPARAM_OFF 0x00043b18u
#define GOT_OBJ_ASYNC_OFF    0x013cf434u
#define GOT_OBJ_SETPARAM_OFF 0x013d09d8u

/* Verified empirically across 2 independent A7C FW 2.00 captures (ss_param.log). */
#define SS_CAT         0x3100u
#define SS_MID_MOVIE   0x7560u
#define SS_MID_STILL   0x755eu
#define SS_KEY_MOVIE   0x95d4u
#define SS_KEY_STILL   0x95d1u
#define SS_VAL_MOV_OFF 0x012du
#define SS_VAL_MOV_ON  0x012fu
#define SS_VAL_STL_OFF 0x012au
#define SS_VAL_STL_ON  0x012cu

#define MAX_TRACE 64
#define LOG_CAP   8192

typedef uint32_t (*fn_add_param_t)(void *self, uint32_t key, const void *param);
typedef int      (*fn_iss_async_t)(void *obj, void *cmd);
typedef uint32_t (*fn_get_u32_t)(const void *msg);
typedef void     (*fn_objmsg_ctor_t)(void *msg, uint32_t cat, uint32_t mid);
typedef void     (*fn_objmsg_dtor_t)(void *msg);
typedef void     (*fn_param_u32_ctor_t)(void *param, uint32_t val);
typedef void    *(*fn_dlsym_t)(void *handle, const char *sym);

struct trace_ev {
    uint32_t dt_ms;
    uint32_t act;    /* 1=AUTO_OFF, 2=AUTO_ON, 3=USER_OFF, 4=USER_ON, 5=SKIP_NO_OBJ, 6=REC_NO_CHG */
    uint32_t cat;
    uint32_t mid;
    uint32_t rc1;
    uint32_t rc2;
};

struct timespec_min { int32_t tv_sec; int32_t tv_nsec; };

/* ---------- BSS ---------- */
static volatile uint32_t g_inited;
static volatile uint32_t g_enabled;
static volatile uint32_t g_lock;
static volatile uint32_t g_in_self;

static volatile uint32_t g_is_rec;
static volatile uint32_t g_user_ss_on;    /* 1=ON (default), 0=user turned OFF manually */
static volatile uint32_t g_auto_disabled; /* 1=we turned it OFF on REC start */
static volatile uint32_t g_last_rec_ms;
static volatile uint32_t g_last_shutter_ms;
static volatile uint32_t g_last_auto_off_ms;
static volatile uint32_t g_t0_ms;

static volatile uint32_t g_ss_obj;
static volatile uint32_t g_param_u32_ft;
static volatile uint32_t g_off_cnt;
static volatile uint32_t g_on_cnt;
static volatile uint32_t g_ev_total;
static volatile uint32_t g_trace_cnt;

static uint32_t g_obj_base;
static uint32_t g_mwf_base;
static uint32_t g_mwf_data_lo;
static uint32_t g_mwf_data_hi;
static uint32_t g_libdl_base;
static uint32_t g_err;
static uint32_t g_hook_mask;

static fn_add_param_t      *g_slot_mwf_add;
static fn_iss_async_t      *g_slot_obj_async;
static fn_add_param_t      *g_slot_obj_set;

static fn_add_param_t       g_prev_mwf_add;
static fn_iss_async_t       g_prev_obj_async;
static fn_add_param_t       g_prev_obj_set;

static fn_add_param_t       g_sym_add_param;
static fn_iss_async_t       g_sym_iss_async;
static fn_get_u32_t         g_get_cat;
static fn_get_u32_t         g_get_mid;
static fn_objmsg_ctor_t     g_objmsg_ctor;
static fn_objmsg_dtor_t     g_objmsg_dtor;
static fn_param_u32_ctor_t  g_param_u32_ctor;

static struct trace_ev g_trace[MAX_TRACE];
static uint32_t g_log_len;
static char g_log[LOG_CAP];
static char g_chunk[512];
static char g_line[384];

static inline int32_t sys3(int32_t n, uint32_t a, uint32_t b, uint32_t c) {
    register uint32_t r7 __asm__("r7") = (uint32_t)n;
    register uint32_t r0 __asm__("r0") = a;
    register uint32_t r1 __asm__("r1") = b;
    register uint32_t r2 __asm__("r2") = c;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
    return (int32_t)r0;
}
static inline void dmb_ish(void) { __asm__ volatile("dmb ish" ::: "memory"); }
static inline void dsb_sy(void)  { __asm__ volatile("dsb sy"  ::: "memory"); }
static inline void isb_sy(void)  { __asm__ volatile("isb sy"  ::: "memory"); }

static void sleep_ms(uint32_t ms) {
    struct timespec_min req = { (int32_t)(ms / 1000u), (int32_t)((ms % 1000u) * 1000000u) };
    (void)sys3(SYS_NANOSLEEP, (uint32_t)&req, 0, 0);
}
static uint32_t now_ms(void) {
    struct timespec_min ts = {0, 0};
    if (sys3(SYS_CLOCK_GETTIME, CLOCK_MONOTONIC, (uint32_t)&ts, 0) != 0) return 0;
    return (uint32_t)ts.tv_sec * 1000u + (uint32_t)ts.tv_nsec / 1000000u;
}
static void mem_zero(void *p, uint32_t n) {
    uint8_t *d = (uint8_t *)p;
    for (uint32_t i = 0; i < n; i++) d[i] = 0;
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

/* ---------- Logging ---------- */
static void log_reset(void) { g_log_len = 0; }
static void log_ch(char c) { if (g_log_len + 1 < LOG_CAP) g_log[g_log_len++] = c; }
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

static void write_log(void) {
    log_reset();
    log_str("STEADYREC v1.1\nen="); log_u32(g_enabled);
    log_str(" err="); log_u32(g_err);
    log_str(" hooks=0x"); log_hex8(g_hook_mask);
    log_str(" rec="); log_u32(g_is_rec);
    log_str(" user_on="); log_u32(g_user_ss_on);
    log_str(" auto_dis="); log_u32(g_auto_disabled);
    log_str(" off_cnt="); log_u32(g_off_cnt);
    log_str(" on_cnt="); log_u32(g_on_cnt);
    log_str(" ev="); log_u32(g_ev_total);
    log_str("\nss_obj=0x"); log_hex8(g_ss_obj);
    log_str(" param_ft=0x"); log_hex8(g_param_u32_ft);
    log_str(" prev_mwf=0x"); log_hex8((uint32_t)g_prev_mwf_add);
    log_str(" sym_add=0x"); log_hex8((uint32_t)g_sym_add_param);
    log_str(" sym_asy=0x"); log_hex8((uint32_t)g_sym_iss_async);
    log_str("\n[TRACE dt_ms act cat mid rc1 rc2]\n");
    uint32_t n = g_trace_cnt;
    if (n > MAX_TRACE) n = MAX_TRACE;
    for (uint32_t i = 0; i < n; i++) {
        log_u32(g_trace[i].dt_ms); log_ch(' ');
        log_u32(g_trace[i].act);   log_ch(' ');
        log_hex8(g_trace[i].cat);  log_ch(' ');
        log_hex8(g_trace[i].mid);  log_ch(' ');
        log_hex8(g_trace[i].rc1);  log_ch(' ');
        log_hex8(g_trace[i].rc2);  log_ch('\n');
    }
    log_str("END\n");

    int32_t fd = sys3(SYS_OPEN, (uint32_t)"/tmp_bt/mods/steady_rec.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    uint32_t off = 0;
    while (off < g_log_len) {
        int32_t w = sys3(SYS_WRITE, (uint32_t)fd, (uint32_t)(g_log + off), g_log_len - off);
        if (w <= 0) break;
        off += (uint32_t)w;
    }
    sys3(SYS_CLOSE, (uint32_t)fd, 0, 0);
}

static void add_trace(uint32_t act, uint32_t cat, uint32_t mid, uint32_t rc1, uint32_t rc2) {
    uint32_t k = g_trace_cnt;
    if (k < MAX_TRACE) {
        g_trace[k].dt_ms = now_ms() - g_t0_ms;
        g_trace[k].act = act;
        g_trace[k].cat = cat;
        g_trace[k].mid = mid;
        g_trace[k].rc1 = rc1;
        g_trace[k].rc2 = rc2;
        g_trace_cnt = k + 1;
    }
}

/* ---------- /proc/self/maps scanner ---------- */
static void process_map_line(const char *line, uint32_t ll) {
    uint32_t start = 0, end = 0;
    uint32_t n = parse_hex(line, ll, &start);
    if (!n || n >= ll || line[n] != '-') return;
    uint32_t n2 = parse_hex(line + n + 1, ll - n - 1, &end);
    if (!n2 || n + 1 + n2 >= ll || line[n + 1 + n2] != ' ') return;
    if (end <= start) return;
    const char *perms = line + n + 1 + n2 + 1;
    if (ll - (n + 1 + n2 + 1) < 4) return;

    if (g_mwf_base && !g_mwf_data_lo &&
        perms[0] == 'r' && perms[1] == 'w' && perms[3] == 'p' &&
        str_contains(line, ll, "libMWF.so")) {
        uint32_t slot = g_mwf_base + GOT_MWF_ADDPARAM_OFF;
        if (slot >= start && slot + 4 <= end) {
            g_mwf_data_lo = start;
            g_mwf_data_hi = end;
        }
    }
    if (perms[0] == 'r' && perms[2] == 'x' && perms[3] == 'p' &&
        str_contains(line, ll, " 00000000 ") && start >= 0x8000u) {
        const uint32_t *hdr = (const uint32_t *)start;
        if (*hdr != 0x464c457fu) return;
        if (!g_obj_base && str_contains(line, ll, "libObj.so")) g_obj_base = start;
        if (!g_mwf_base && str_contains(line, ll, "libMWF.so")) g_mwf_base = start;
        if (!g_libdl_base && (str_contains(line, ll, "libdl-2.11.2.so") ||
                              str_contains(line, ll, "libdl.so"))) g_libdl_base = start;
    }
}

static void scan_maps(void) {
    g_obj_base = 0; g_mwf_base = 0; g_mwf_data_lo = 0; g_mwf_data_hi = 0; g_libdl_base = 0;
    int32_t fd = sys3(SYS_OPEN, (uint32_t)"/proc/self/maps", O_RDONLY | 0x8000u, 0);
    if (fd < 0) fd = sys3(SYS_OPEN, (uint32_t)"/proc/self/maps", O_RDONLY, 0);
    if (fd < 0) return;
    uint32_t ll = 0;
    for (;;) {
        int32_t r = sys3(SYS_READ, (uint32_t)fd, (uint32_t)g_chunk, sizeof(g_chunk));
        if (r <= 0) break;
        for (int32_t i = 0; i < r; i++) {
            char c = g_chunk[i];
            if (c == '\n') { g_line[ll] = 0; process_map_line(g_line, ll); ll = 0; }
            else if (ll + 1 < sizeof(g_line)) g_line[ll++] = c;
        }
    }
    if (ll > 0) { g_line[ll] = 0; process_map_line(g_line, ll); }
    sys3(SYS_CLOSE, (uint32_t)fd, 0, 0);
}

/* ---------- Standalone race-free SteadyShot command sender ---------- */
static int send_ss_cmd(void *obj, uint32_t mid, uint32_t key, uint32_t val, uint32_t pft) {
    uint8_t msg[32];
    uint32_t pval[8];
    mem_zero(msg, sizeof(msg));
    mem_zero(pval, sizeof(pval));

    g_objmsg_ctor(msg, SS_CAT, mid);
    if (g_param_u32_ctor) {
        g_param_u32_ctor(pval, val);
    } else {
        pval[0] = val;
        pval[1] = pft;
    }
    (void)g_sym_add_param(msg, key, pval);
    int rc = g_sym_iss_async(obj, msg);
    g_objmsg_dtor(msg);
    return rc;
}

static void apply_ss(uint32_t turn_on, uint32_t trig_cat, uint32_t trig_mid) {
    void *obj = (void *)g_ss_obj;
    uint32_t pft = g_param_u32_ft;
    if ((uint32_t)obj < 0x10000u || (!g_param_u32_ctor && pft < 0x10000u)) {
        add_trace(5u, trig_cat, trig_mid, (uint32_t)obj, pft);
        write_log();
        return;
    }
    g_in_self = 1u;
    dmb_ish();
    int rc1 = send_ss_cmd(obj, SS_MID_MOVIE, SS_KEY_MOVIE, turn_on ? SS_VAL_MOV_ON : SS_VAL_MOV_OFF, pft);
    int rc2 = send_ss_cmd(obj, SS_MID_STILL, SS_KEY_STILL, turn_on ? SS_VAL_STL_ON : SS_VAL_STL_OFF, pft);
    dmb_ish();
    g_in_self = 0u;

    if (turn_on) {
        g_on_cnt++;
    } else {
        uint32_t t = now_ms();
        g_last_auto_off_ms = t ? t : 1u;
        g_off_cnt++;
    }
    add_trace(turn_on ? 2u : 1u, trig_cat, trig_mid, (uint32_t)rc1, (uint32_t)rc2);
    write_log();
}

/* ---------- Hook 1: capture obj_if_8 dynamically from any cat=0x3100 IssueCommandAsync ---------- */
static int sr_obj_async_hook(void *obj, void *cmd) {
    fn_iss_async_t orig = g_prev_obj_async;
    if (g_inited && !g_in_self && (uint32_t)obj >= 0x10000u && (uint32_t)cmd >= 0x10000u && g_get_cat) {
        if (g_get_cat(cmd) == SS_CAT) {
            if (g_ss_obj != (uint32_t)obj) {
                g_ss_obj = (uint32_t)obj;
            }
        }
    }
    return orig ? orig(obj, cmd) : 0;
}

/* ---------- Hook 2: track manual SteadyShot changes (key 0x95d4) ---------- */
static uint32_t sr_obj_set_hook(void *self, uint32_t key, const void *param) {
    fn_add_param_t orig = g_prev_obj_set;
    uint32_t rc = orig ? orig(self, key, param) : 0u;
    if (g_inited && !g_in_self && key == SS_KEY_MOVIE && (uint32_t)param >= 0x10000u) {
        const uint32_t *pw = (const uint32_t *)param;
        uint32_t val = pw[0];
        if (!g_param_u32_ft && pw[1] >= 0x10000u) g_param_u32_ft = pw[1];
        if (val == SS_VAL_MOV_OFF) {
            uint32_t now = now_ms();
            int is_self_echo = g_auto_disabled &&
                (g_is_rec || (g_last_auto_off_ms != 0u && (now - g_last_auto_off_ms) < 2000u));
            if (!is_self_echo) {
                g_user_ss_on = 0u;
                g_auto_disabled = 0u;
                add_trace(3u, SS_CAT, SS_MID_MOVIE, val, pw[1]);
                write_log();
            }
        } else if (val == SS_VAL_MOV_ON) {
            g_user_ss_on = 1u;
            g_auto_disabled = 0u;
            add_trace(4u, SS_CAT, SS_MID_MOVIE, val, pw[1]);
            write_log();
        }
    }
    return rc;
}

/* ---------- Hook 3: chain-safe libMWF.so ObjMsg::AddParam (REC start/stop state machine) ---------- */
static uint32_t sr_mwf_add_hook(void *self, uint32_t key, const void *param) {
    fn_add_param_t orig = g_prev_mwf_add;
    uint32_t rc = orig ? orig(self, key, param) : 0u;

    if (!g_inited || !g_enabled || g_in_self) return rc;
    if (key != 0x1003u || (uint32_t)self < 0x10000u || (uint32_t)param < 0x10000u) return rc;
    if (!g_get_cat || !g_get_mid || g_get_cat(self) != 0x2000u) return rc;

    uint32_t action = 0u; /* 0=none, 1=turn OFF, 2=turn ON */
    uint32_t trig_cat = 0u, trig_mid = 0u;

    uint32_t was_locked = 1, strex_fail = 1;
    __asm__ volatile("ldrex %0, [%2]\nstrex %1, %3, [%2]\n"
                     : "=&r"(was_locked), "=&r"(strex_fail)
                     : "r"(&g_lock), "r"(1u)
                     : "cc", "memory");
    dmb_ish();
    if (was_locked == 0 && strex_fail == 0) {
        uint32_t pin = g_get_mid(self);
        uint32_t cat = g_get_cat(param);
        uint32_t mid = g_get_mid(param);
        uint32_t now = now_ms();
        g_ev_total++;
        trig_cat = cat;
        trig_mid = mid;

        if (cat == 0x200au && mid == 0x1026u) {
            g_last_shutter_ms = now ? now : 1u;
            if (g_is_rec) {
                g_is_rec = 0u;
                if (g_auto_disabled) { g_auto_disabled = 0u; action = 2u; }
            }
        } else if (cat == 0x2004u && mid == 0x1004u) {
            int recent_shutter = (g_last_shutter_ms != 0u && (now - g_last_shutter_ms) < 1000u);
            if (!recent_shutter && (g_last_rec_ms == 0u || (now - g_last_rec_ms) >= 300u)) {
                g_last_rec_ms = now ? now : 1u;
                if (!g_is_rec) {
                    g_is_rec = 1u;
                    if (g_user_ss_on && !g_auto_disabled) {
                        g_auto_disabled = 1u;
                        action = 1u;
                    } else {
                        add_trace(6u, cat, mid, g_user_ss_on, g_auto_disabled);
                    }
                } else {
                    g_is_rec = 0u;
                    if (g_auto_disabled) {
                        g_auto_disabled = 0u;
                        action = 2u;
                    } else {
                        add_trace(6u, cat, mid, g_user_ss_on, g_auto_disabled);
                    }
                }
            }
        } else if (cat == 0x2005u && mid == 0x1002u) {
            if (g_is_rec && (g_last_rec_ms == 0u || (now - g_last_rec_ms) >= 300u)) {
                g_is_rec = 0u;
                if (g_auto_disabled) { g_auto_disabled = 0u; action = 2u; }
            }
        } else if (cat == 0x2001u && mid == 0x1029u && pin == 0x2001u) {
            if (g_is_rec) {
                g_is_rec = 0u;
                if (g_auto_disabled) { g_auto_disabled = 0u; action = 2u; }
            }
        } else if (cat == 0x2009u || cat == 0x200cu) {
            if (g_is_rec) {
                g_is_rec = 0u;
                if (g_auto_disabled) { g_auto_disabled = 0u; action = 2u; }
            }
        }

        dmb_ish();
        g_lock = 0;
    }

    if (action == 1u) {
        apply_ss(0u, trig_cat, trig_mid);
    } else if (action == 2u) {
        apply_ss(1u, trig_cat, trig_mid);
    }
    return rc;
}

__attribute__((section(".text.entry"), used, visibility("default")))
int on_off(int enable) {
    if (!enable) {
        g_inited = 0u;
        g_enabled = 0u;
        dmb_ish();
        if (g_slot_mwf_add   && *g_slot_mwf_add   == &sr_mwf_add_hook)   *g_slot_mwf_add   = g_prev_mwf_add;
        if (g_slot_obj_async && *g_slot_obj_async == &sr_obj_async_hook) *g_slot_obj_async = g_prev_obj_async;
        if (g_slot_obj_set   && *g_slot_obj_set   == &sr_obj_set_hook)   *g_slot_obj_set   = g_prev_obj_set;
        dsb_sy();
        isb_sy();
        sleep_ms(40);
        g_hook_mask = 0u;
        write_log();
        return 0;
    }

    if (g_inited) {
        g_enabled = 1u;
        write_log();
        return 0;
    }

    g_lock = 0u; g_in_self = 0u; g_err = 0u; g_hook_mask = 0u;
    g_is_rec = 0u; g_user_ss_on = 1u; g_auto_disabled = 0u;
    g_last_rec_ms = 0u; g_last_shutter_ms = 0u; g_last_auto_off_ms = 0u;
    g_ss_obj = 0u; g_param_u32_ft = 0u;
    g_off_cnt = 0u; g_on_cnt = 0u; g_ev_total = 0u; g_trace_cnt = 0u;
    g_t0_ms = now_ms();
    mem_zero(g_trace, sizeof(g_trace));

    scan_maps();
    if (!g_obj_base) { g_err = 1u; write_log(); return 0; }
    if (!g_mwf_base || !g_mwf_data_lo || !g_mwf_data_hi) { g_err = 2u; write_log(); return 0; }
    if (!g_libdl_base) { g_err = 3u; write_log(); return 0; }

    fn_dlsym_t dlsym_fn = (fn_dlsym_t)(g_libdl_base + LIBDL_DLSYM_OFF);
    g_sym_add_param  = (fn_add_param_t)     dlsym_fn(0, "_ZN3MWF6ObjMsg8AddParamEjPKNS_5ParamE");
    g_sym_iss_async  = (fn_iss_async_t)     dlsym_fn(0, "_ZN3MWF5ObjIf17IssueCommandAsyncEPvPNS_6ObjMsgE");
    g_get_cat        = (fn_get_u32_t)       dlsym_fn(0, "_ZNK3MWF6ObjMsg13GetCategoryIdEv");
    g_get_mid        = (fn_get_u32_t)       dlsym_fn(0, "_ZNK3MWF6ObjMsg12GetMessageIdEv");
    g_objmsg_ctor    = (fn_objmsg_ctor_t)   dlsym_fn(0, "_ZN3MWF6ObjMsgC1Ejj");
    g_objmsg_dtor    = (fn_objmsg_dtor_t)   dlsym_fn(0, "_ZN3MWF6ObjMsgD1Ev");
    g_param_u32_ctor = (fn_param_u32_ctor_t)dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIjLNS_5Param4TypeE8EEC1Ej");
    void *ft_sym     =                      dlsym_fn(0, "_ZN3MWF17ParamStd_TemplateIjLNS_5Param4TypeE8E9funcTableE");
    if (ft_sym) g_param_u32_ft = (uint32_t)ft_sym;

    if (!g_sym_add_param || !g_sym_iss_async || !g_get_cat || !g_get_mid ||
        !g_objmsg_ctor || !g_objmsg_dtor) {
        g_err = 4u; write_log(); return 0;
    }

    g_slot_mwf_add   = (fn_add_param_t *)(g_mwf_base + GOT_MWF_ADDPARAM_OFF);
    g_slot_obj_async = (fn_iss_async_t *)(g_obj_base + GOT_OBJ_ASYNC_OFF);
    g_slot_obj_set   = (fn_add_param_t *)(g_obj_base + GOT_OBJ_SETPARAM_OFF);

    g_prev_mwf_add   = *g_slot_mwf_add;
    g_prev_obj_async = *g_slot_obj_async;
    g_prev_obj_set   = *g_slot_obj_set;
    if (!g_prev_mwf_add || !g_prev_obj_async || !g_prev_obj_set) {
        g_err = 5u; write_log(); return 0;
    }

    g_enabled = 1u;
    g_inited = 1u;
    dsb_sy();
    if (*g_slot_mwf_add   != &sr_mwf_add_hook)   { *g_slot_mwf_add   = &sr_mwf_add_hook;   g_hook_mask |= 1u; }
    if (*g_slot_obj_async != &sr_obj_async_hook) { *g_slot_obj_async = &sr_obj_async_hook; g_hook_mask |= 2u; }
    if (*g_slot_obj_set   != &sr_obj_set_hook)   { *g_slot_obj_set   = &sr_obj_set_hook;   g_hook_mask |= 4u; }
    dsb_sy();
    isb_sy();

    write_log();
    return 0;
}
