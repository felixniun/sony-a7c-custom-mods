#include <stdint.h>

/* Sony A7C (ILCE-7C) FW 2.00 — Standalone Recording Tally Frame Plugin (RecFrame.mod v4.0)
 *
 * SMOD v2, flags=0x08 (AUTO_ON=1, ACTION=0, RLC1=0, hook_count=0 — headless boot auto-start).
 * Both hdr[14] (on_fn) and hdr[15] (off_fn) point to on_off(int enable), matching MenuTouchFull.mod!
 *
 * ZERO-CONFLICT ARCHITECTURE:
 *  - Leaves libObj.so + 0x013d0264 (ObjPin::Send) 100% UNTOUCHED for ShutterSound.mod!
 *  - Hooks libMWF.so + 0x043b18 (MWF::ObjMsg::AddParam(uint, const Param*)) which is called
 *    directly by MWF::ObjPin::Send(this, pin, msg) at libMWF.so+0x2e0b4 (BEFORE locking any mutex)
 *    with wrapper ObjMsg(cat=0x2000, mid=pin), key=0x1003, param=msg!
 *  - Verifies param vtable == wrapper vtable before reading msg->GetCategoryId/GetMessageId.
 *  - Safe ON/OFF toggle: on_off(0) restores libMWF.so GOT slot, sleeps 40ms, hides & removes layer
 *    before returning, so core.bin reloading .text/.bss on next ON never crashes or reboots!
 *
 * User-locked look:
 *  - Crisp solid Sony 4th-gen tally red (#E51A1A), thickness=6px, opacity=100%, top tint=OFF.
 *  - Seamless closed frame: full-width top/bottom + full-height left/right overlapping corners,
 *    matching fill + border color (zero seam/split on scaled LCD/EVF).
 *  - Auto-hides in MENU (exact pin=0x2000/0x2001) and Playback; adapts to LCD & EVF dimensions.
 *  - Optional 8.3 config override: A:/RECFRAME.CFG ("thick=6 alpha=255 tint=0 demo=0").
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

/* Verified from /usr/lib/libMWF.so ELF (.rel.plt[669] + PLT stub 0x1d9e0 called by ObjPin::Send @ 0x2e0b4). */
#define GOT_MWF_ADDPARAM_OFF  0x00043b18u /* libMWF.so GOT for _ZN3MWF6ObjMsg8AddParamEjPKNS_5ParamE */
#define GOT_OBJPIN_SEND_OFF   0x013d0264u /* libObj.so GOT — DO NOT MODIFY (owned by ShutterSound.mod) */
#define LIBDL_DLSYM_OFF       0x00000c49u
#define LIBOBJ_PREF_BASE      0x05d00000u

/* libObj.so preferred addresses (verified from AspectCrop.mod RLC1 + core.dis). */
#define OFF_GET_ROOT       (0x0631ca71u - LIBOBJ_PREF_BASE)
#define OFF_MAKE_LAYER_ID  (0x0636d49du - LIBOBJ_PREF_BASE)
#define OFF_LAYER_EXISTS   (0x0631e791u - LIBOBJ_PREF_BASE)
#define OFF_LAYER_REMOVE   (0x0631e7afu - LIBOBJ_PREF_BASE)
#define OFF_CREATE_LAYER   (0x0631cc89u - LIBOBJ_PREF_BASE)
#define OFF_SET_LAYER_VIS  (0x0631ae6fu - LIBOBJ_PREF_BASE)
#define OFF_SET_LAYER_MODE (0x0631ae99u - LIBOBJ_PREF_BASE)
#define OFF_SET_BOUNDS     (0x0631b525u - LIBOBJ_PREF_BASE)
#define OFF_RECT_CTOR      (0x06135ff9u - LIBOBJ_PREF_BASE)
#define OFF_RECT_ATTACH    (0x0631924du - LIBOBJ_PREF_BASE)
#define OFF_RECT_SET_POS   (0x0631919du - LIBOBJ_PREF_BASE)
#define OFF_RECT_SET_SIZE  (0x0613643bu - LIBOBJ_PREF_BASE)
#define OFF_RECT_SET_FILL  (0x06135f31u - LIBOBJ_PREF_BASE)
#define OFF_RECT_SET_BORD  (0x06135efbu - LIBOBJ_PREF_BASE)
#define OFF_RECT_SET_ALPHA (0x0613641fu - LIBOBJ_PREF_BASE)
#define OFF_GET_DISP       (0x06317d29u - LIBOBJ_PREF_BASE)
#define OFF_GET_DISP_W     (0x06317d41u - LIBOBJ_PREF_BASE)
#define OFF_GET_DISP_H     (0x06317d4du - LIBOBJ_PREF_BASE)

#define NUM_RECTS    5
#define NODE_BYTES   0x200
#define MAX_RX_SEGS  4
#define MAX_TRACE    64
#define LOG_CAP      8192

#define F32_ONE 0x3f800000u

typedef uint32_t (*fn_add_param_t)(void *self, uint32_t key, const void *param);
typedef uint32_t (*fn_get_u32_t)(const void *msg);
typedef void    *(*fn_dlsym_t)(void *handle, const char *sym);

typedef void    *(*fn_get_root_t)(void);
typedef uint32_t (*fn_make_id_t)(const char *name);
typedef int      (*fn_layer_id_op_t)(void *root, uint32_t *id_ptr);
typedef void    *(*fn_create_layer_t)(void *root, uint32_t *id_ptr);
typedef void     (*fn_set_u32_t)(void *obj, uint32_t val);
typedef void     (*fn_set_bounds_t)(void *widget, uint32_t x, uint32_t y, uint32_t w, uint32_t h);
typedef void     (*fn_rect_ctor_t)(void *node);
typedef void     (*fn_rect_attach_t)(void *node, uint32_t *layer_id_ptr);
typedef void     (*fn_rect_pos_t)(void *node, const uint32_t *xy_f32);
typedef void     (*fn_rect_size_t)(void *node, uint32_t w_f32, uint32_t h_f32);
typedef void     (*fn_rect_col_t)(void *node, const uint8_t *rgba);
typedef void     (*fn_rect_alpha_t)(void *node, uint32_t a1_f32, uint32_t a2_f32);
typedef void    *(*fn_get_disp_t)(void);
typedef uint32_t (*fn_disp_dim_t)(void *disp);

typedef uint32_t (*fn_fsys_status_t)(void);
typedef int      (*fn_fsys_open_t)(const char *path, uint32_t *fd_out, uint32_t flags);
typedef int      (*fn_fsys_read_t)(uint32_t fd, void *buf, uint32_t len);
typedef int      (*fn_fsys_write_t)(uint32_t fd, const void *buf, uint32_t len);
typedef int      (*fn_fsys_close_t)(uint32_t fd);
typedef int      (*fn_fsys_unlink_t)(const char *path);

struct rx_seg {
    uint32_t lo;
    uint32_t hi;
};

struct trace_ev {
    uint32_t dt_ms;
    uint32_t pin;
    uint32_t cat;
    uint32_t mid;
    uint32_t flags; /* bit0=rec, bit1=menu, bit2=pb, bit3=shown */
};

struct timespec_min {
    int32_t tv_sec;
    int32_t tv_nsec;
};

struct preset_def {
    uint8_t enabled;
    uint8_t demo;
    uint8_t thick;
    uint8_t alpha;
    uint8_t tint_alpha;
};

/* ---------- BSS state (zeroed by core.bin loader) ---------- */
static volatile uint32_t g_inited;
static volatile uint32_t g_hook_ok;
static volatile uint32_t g_ui_ok;
static volatile uint32_t g_lock;

static volatile uint32_t g_preset;
static volatile uint32_t g_enabled;
static volatile uint32_t g_demo;
static volatile uint32_t g_thick;
static volatile uint32_t g_alpha;
static volatile uint32_t g_tint_alpha;
static volatile uint32_t g_cfg_loaded;

static volatile uint32_t g_is_rec;
static volatile uint32_t g_in_menu;
static volatile uint32_t g_in_pb;
static volatile uint32_t g_shown;
static volatile uint32_t g_last_rec_ms;
static volatile uint32_t g_last_shutter_ms;
static volatile uint32_t g_t0_ms;

static uint32_t g_last_w;
static uint32_t g_last_h;
static uint32_t g_err;
static uint32_t g_ev_count;

static uint32_t g_obj_base;
static uint32_t g_obj_rx_cnt;
static struct rx_seg g_obj_rx[MAX_RX_SEGS];

static uint32_t g_mwf_base;
static uint32_t g_mwf_data_lo;
static uint32_t g_mwf_data_hi;
static uint32_t g_mwf_rx_cnt;
static struct rx_seg g_mwf_rx[MAX_RX_SEGS];

static uint32_t g_libdl_base;
static uint32_t g_fsys_base;

static fn_add_param_t *g_got_slot;
static fn_add_param_t  g_orig_add_param;
static fn_add_param_t  g_sym_add_param;
static uint32_t        g_prev_slot_val;
static uint32_t        g_send_slot_val;
static fn_get_u32_t    g_get_cat;
static fn_get_u32_t    g_get_mid;

static fn_get_root_t     g_fn_get_root;
static fn_make_id_t      g_fn_make_id;
static fn_layer_id_op_t  g_fn_layer_exists;
static fn_layer_id_op_t  g_fn_layer_remove;
static fn_create_layer_t g_fn_create_layer;
static fn_set_u32_t      g_fn_set_vis;
static fn_set_u32_t      g_fn_set_mode;
static fn_set_bounds_t   g_fn_set_bounds;
static fn_rect_ctor_t    g_fn_rect_ctor;
static fn_rect_attach_t  g_fn_rect_attach;
static fn_rect_pos_t     g_fn_rect_pos;
static fn_rect_size_t    g_fn_rect_size;
static fn_rect_col_t     g_fn_rect_fill;
static fn_rect_col_t     g_fn_rect_bord;
static fn_rect_alpha_t   g_fn_rect_alpha;
static fn_get_disp_t     g_fn_get_disp;
static fn_disp_dim_t     g_fn_get_disp_w;
static fn_disp_dim_t     g_fn_get_disp_h;

static uint32_t         g_fsys_ok;
static fn_fsys_status_t g_fsys_status;
static fn_fsys_open_t   g_fsys_open;
static fn_fsys_read_t   g_fsys_read;
static fn_fsys_write_t  g_fsys_write;
static fn_fsys_close_t  g_fsys_close;
static fn_fsys_unlink_t g_fsys_unlink;

static void    *g_root;
static void    *g_layer;
static uint32_t g_layer_id;
static uint8_t  g_rects[NUM_RECTS][NODE_BYTES] __attribute__((aligned(16)));

static uint32_t        g_trace_cnt;
static struct trace_ev g_trace[MAX_TRACE];

static uint32_t g_log_len;
static char     g_log[LOG_CAP];
static char     g_chunk[512];
static char     g_line[384];
static char     g_cfg_buf[128];

/* ---------- Freestanding helpers ---------- */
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
    struct timespec_min req;
    req.tv_sec = (int32_t)(ms / 1000u);
    req.tv_nsec = (int32_t)((ms % 1000u) * 1000000u);
    sys3(SYS_NANOSLEEP, (uint32_t)&req, 0, 0);
}

static uint32_t now_ms(void) {
    struct timespec_min ts = {0, 0};
    if (sys3(SYS_CLOCK_GETTIME, CLOCK_MONOTONIC, (uint32_t)&ts, 0) != 0) return 0;
    return (uint32_t)ts.tv_sec * 1000u + (uint32_t)ts.tv_nsec / 1000000u;
}

/* Pure integer uint32 -> IEEE-754 float32 bits (zero VFP/SIMD/libgcc). */
static uint32_t u32_to_f32(uint32_t v) {
    if (v == 0) return 0u;
    int32_t msb = 31;
    while (msb > 0 && ((v >> msb) & 1u) == 0) msb--;
    uint32_t exp = (uint32_t)(127 + msb);
    uint32_t mant;
    if (msb <= 23) {
        mant = (v << (23 - msb)) & 0x007fffffu;
    } else {
        mant = (v >> (msb - 23)) & 0x007fffffu;
    }
    return (exp << 23) | mant;
}

static void mem_zero(void *p, uint32_t n) {
    uint8_t *d = (uint8_t *)p;
    for (uint32_t i = 0; i < n; i++) d[i] = 0;
}

static int sig_eq8(const void *a, const uint8_t *b) {
    const uint8_t *x = (const uint8_t *)a;
    for (int i = 0; i < 8; i++) if (x[i] != b[i]) return 0;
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

static int parse_kv_u32(const char *buf, uint32_t len, const char *key, uint32_t *out) {
    uint32_t klen = 0;
    while (key[klen]) klen++;
    for (uint32_t i = 0; i + klen < len; i++) {
        uint32_t j = 0;
        while (j < klen && buf[i + j] == key[j]) j++;
        if (j == klen && buf[i + j] == '=') {
            uint32_t p = i + j + 1;
            if (p >= len || buf[p] < '0' || buf[p] > '9') return 0;
            uint32_t v = 0;
            while (p < len && buf[p] >= '0' && buf[p] <= '9') {
                v = v * 10u + (uint32_t)(buf[p] - '0');
                p++;
            }
            *out = v;
            return 1;
        }
    }
    return 0;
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
    char b[12];
    int n = 0;
    if (!v) { log_ch('0'); return; }
    while (v) { b[n++] = (char)('0' + (v % 10u)); v /= 10u; }
    while (n > 0) log_ch(b[--n]);
}

static void write_linux_log(void) {
    int32_t fd = sys3(SYS_OPEN, (uint32_t)"/tmp_bt/mods/rec_frame.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    uint32_t off = 0;
    while (off < g_log_len) {
        int32_t w = sys3(SYS_WRITE, (uint32_t)fd, (uint32_t)(g_log + off), g_log_len - off);
        if (w <= 0) break;
        off += (uint32_t)w;
    }
    sys3(SYS_CLOSE, (uint32_t)fd, 0, 0);
}

static void write_fsys_log(void) {
    if (!g_fsys_ok) return;
    if ((g_fsys_status() & 2u) == 0) return;
    uint32_t fd = 0;
    int rc = g_fsys_open("A:/RECFRAME.LOG", &fd, 0x0eu);
    if (rc != 0) {
        g_fsys_unlink("A:/RECFRAME.LOG");
        fd = 0;
        rc = g_fsys_open("A:/RECFRAME.LOG", &fd, 0x06u);
        if (rc != 0) return;
    }
    uint32_t off = 0;
    while (off < g_log_len) {
        uint32_t c = g_log_len - off;
        if (c > 4096u) c = 4096u;
        int w = g_fsys_write(fd, g_log + off, c);
        if (w <= 0) break;
        off += (uint32_t)w;
    }
    g_fsys_close(fd);
}

static void format_log(void) {
    log_reset();
    log_str("RECFRAME p4.2-mwf\n");
    log_str("preset="); log_u32(g_preset);
    log_str(" en="); log_u32(g_enabled);
    log_str(" demo="); log_u32(g_demo);
    log_str(" thick="); log_u32(g_thick);
    log_str(" alpha="); log_u32(g_alpha);
    log_str(" tint="); log_u32(g_tint_alpha);
    log_str("\nhook="); log_u32(g_hook_ok);
    log_str(" ui="); log_u32(g_ui_ok);
    log_str(" err="); log_u32(g_err);
    log_str(" rec="); log_u32(g_is_rec);
    log_str(" menu="); log_u32(g_in_menu);
    log_str(" pb="); log_u32(g_in_pb);
    log_str(" shown="); log_u32(g_shown);
    log_str(" disp="); log_u32(g_last_w); log_ch('x'); log_u32(g_last_h);
    log_str("\nlibObj=0x"); log_hex8(g_obj_base);
    log_str(" libMWF=0x"); log_hex8(g_mwf_base);
    log_str(" mwf_rw=0x"); log_hex8(g_mwf_data_lo);
    log_str("-0x"); log_hex8(g_mwf_data_hi);
    log_str(" layer=0x"); log_hex8((uint32_t)g_layer);
    log_str("\nsend_slot=0x"); log_hex8(g_send_slot_val);
    log_str(" prev_slot=0x"); log_hex8(g_prev_slot_val);
    log_str(" sym_add=0x"); log_hex8((uint32_t)g_sym_add_param);
    log_str(" ev_total="); log_u32(g_ev_count);
    log_str("\n[TRACE dt_ms pin cat mid flags]\n");
    uint32_t n = g_trace_cnt;
    if (n > MAX_TRACE) n = MAX_TRACE;
    for (uint32_t i = 0; i < n; i++) {
        log_u32(g_trace[i].dt_ms); log_ch(' ');
        log_hex8(g_trace[i].pin); log_ch(' ');
        log_hex8(g_trace[i].cat); log_ch(' ');
        log_hex8(g_trace[i].mid); log_ch(' ');
        log_hex8(g_trace[i].flags); log_ch('\n');
    }
    log_str("END\n");
}

static void dump_log(void) {
    format_log();
    write_linux_log();
    write_fsys_log();
}

/* ---------- Streaming /proc/self/maps scanner ---------- */
static void process_map_line(const char *line, uint32_t ll) {
    uint32_t start = 0, end = 0;
    uint32_t n = parse_hex(line, ll, &start);
    if (!n || n >= ll || line[n] != '-') return;
    uint32_t n2 = parse_hex(line + n + 1, ll - n - 1, &end);
    if (!n2 || n + 1 + n2 >= ll || line[n + 1 + n2] != ' ') return;
    if (end <= start) return;

    const char *perms = line + n + 1 + n2 + 1;
    if (ll - (n + 1 + n2 + 1) < 4) return;

    int is_libobj_name = str_contains(line, ll, "libObj.so");
    int is_libmwf_name = str_contains(line, ll, "libMWF.so");

    if (is_libobj_name && perms[0] == 'r' && perms[2] == 'x' && perms[3] == 'p') {
        if (g_obj_rx_cnt < MAX_RX_SEGS) {
            g_obj_rx[g_obj_rx_cnt].lo = start;
            g_obj_rx[g_obj_rx_cnt].hi = end;
            g_obj_rx_cnt++;
        }
        if (!g_obj_base && str_contains(line, ll, " 00000000 ") &&
            start >= 0x8000u && (end - start) >= 0x1000u) {
            if (*(const uint32_t *)start == 0x464c457fu) g_obj_base = start;
        }
    }

    if (is_libmwf_name && perms[0] == 'r' && perms[2] == 'x' && perms[3] == 'p') {
        if (g_mwf_rx_cnt < MAX_RX_SEGS) {
            g_mwf_rx[g_mwf_rx_cnt].lo = start;
            g_mwf_rx[g_mwf_rx_cnt].hi = end;
            g_mwf_rx_cnt++;
        }
        if (!g_mwf_base && str_contains(line, ll, " 00000000 ") &&
            start >= 0x8000u && (end - start) >= 0x1000u) {
            if (*(const uint32_t *)start == 0x464c457fu) g_mwf_base = start;
        }
    }

    if (g_mwf_base && !g_mwf_data_lo && is_libmwf_name &&
        perms[0] == 'r' && perms[1] == 'w' && perms[3] == 'p') {
        uint32_t slot = g_mwf_base + GOT_MWF_ADDPARAM_OFF;
        if (slot >= start && slot + 4 <= end) {
            g_mwf_data_lo = start;
            g_mwf_data_hi = end;
        }
    }

    if (perms[0] == 'r' && perms[2] == 'x' && perms[3] == 'p' &&
        str_contains(line, ll, " 00000000 ") &&
        start >= 0x8000u && (end - start) >= 0x1000u) {
        if (!g_libdl_base && (str_contains(line, ll, "libdl-2.11.2.so") ||
                              str_contains(line, ll, "libdl.so"))) {
            if (*(const uint32_t *)start == 0x464c457fu) g_libdl_base = start;
        }
        if (!g_fsys_base && str_contains(line, ll, "libInfraFsys.so")) {
            if (*(const uint32_t *)start == 0x464c457fu) g_fsys_base = start;
        }
    }
}

static void scan_maps(void) {
    g_obj_base = 0;
    g_obj_rx_cnt = 0;
    g_mwf_base = 0;
    g_mwf_data_lo = 0;
    g_mwf_data_hi = 0;
    g_mwf_rx_cnt = 0;
    g_libdl_base = 0;
    g_fsys_base = 0;

    int32_t fd = sys3(SYS_OPEN, (uint32_t)"/proc/self/maps", O_RDONLY | 0x8000u, 0);
    if (fd < 0) fd = sys3(SYS_OPEN, (uint32_t)"/proc/self/maps", O_RDONLY, 0);
    if (fd < 0) return;

    uint32_t ll = 0;
    for (;;) {
        int32_t r = sys3(SYS_READ, (uint32_t)fd, (uint32_t)g_chunk, sizeof(g_chunk));
        if (r <= 0) break;
        for (int32_t i = 0; i < r; i++) {
            char c = g_chunk[i];
            if (c == '\n') {
                g_line[ll] = 0;
                process_map_line(g_line, ll);
                ll = 0;
            } else if (ll + 1 < sizeof(g_line)) {
                g_line[ll++] = c;
            }
        }
    }
    if (ll > 0) {
        g_line[ll] = 0;
        process_map_line(g_line, ll);
    }
    sys3(SYS_CLOSE, (uint32_t)fd, 0, 0);
}

static int in_rx_segs(const struct rx_seg *segs, uint32_t cnt, uint32_t fn_addr) {
    uint32_t a = fn_addr & ~1u;
    for (uint32_t i = 0; i < cnt; i++) {
        if (a >= segs[i].lo && a < segs[i].hi) return 1;
    }
    return 0;
}

static uint32_t resolve_obj(uint32_t off) {
    uint32_t addr = g_obj_base + off;
    return in_rx_segs(g_obj_rx, g_obj_rx_cnt, addr) ? addr : 0u;
}

static void init_fsys(void) {
    static const uint8_t sig_status[8] = {0x26,0x49,0x01,0x20,0xf8,0xb5,0x79,0x44};
    static const uint8_t sig_close[8]  = {0x2c,0x49,0xf0,0xb5,0x04,0x46,0x83,0xb0};
    static const uint8_t sig_read[8]   = {0x2d,0xe9,0xf0,0x4f,0x0e,0x46,0x7f,0x49};
    static const uint8_t sig_write[8]  = {0x2d,0xe9,0xf0,0x43,0x0e,0x46,0x37,0x49};
    static const uint8_t sig_unlink[8] = {0xf0,0xb5,0xad,0xf5,0x8a,0x6d,0x73,0x49};
    static const uint8_t sig_open[8]   = {0x2d,0xe9,0xf0,0x43,0x0d,0x46,0x39,0x49};

    g_fsys_ok = 0;
    if (!g_fsys_base) return;
    uint32_t b = g_fsys_base;
    if (!sig_eq8((const void *)(b + 0x188a0u), sig_status)) return;
    if (!sig_eq8((const void *)(b + 0x18e54u), sig_close))  return;
    if (!sig_eq8((const void *)(b + 0x18f1cu), sig_read))   return;
    if (!sig_eq8((const void *)(b + 0x19138u), sig_write))  return;
    if (!sig_eq8((const void *)(b + 0x1a070u), sig_unlink)) return;
    if (!sig_eq8((const void *)(b + 0x1e410u), sig_open))   return;

    g_fsys_status = (fn_fsys_status_t)(b + 0x188a1u);
    g_fsys_close  = (fn_fsys_close_t) (b + 0x18e55u);
    g_fsys_read   = (fn_fsys_read_t)  (b + 0x18f1du);
    g_fsys_write  = (fn_fsys_write_t) (b + 0x19139u);
    g_fsys_unlink = (fn_fsys_unlink_t)(b + 0x1a071u);
    g_fsys_open   = (fn_fsys_open_t)  (b + 0x1e411u);
    g_fsys_ok = 1;
}

static void try_load_cfg(void) {
    if (!g_fsys_ok) return;
    if ((g_fsys_status() & 2u) == 0) return;
    uint32_t fd = 0;
    if (g_fsys_open("A:/RECFRAME.CFG", &fd, 0x01u) != 0) return;
    int r = g_fsys_read(fd, g_cfg_buf, sizeof(g_cfg_buf) - 1);
    g_fsys_close(fd);
    if (r <= 0) return;
    g_cfg_buf[r] = 0;
    uint32_t v = 0;
    if (parse_kv_u32(g_cfg_buf, (uint32_t)r, "thick", &v) && v >= 2u && v <= 24u) g_thick = v;
    if (parse_kv_u32(g_cfg_buf, (uint32_t)r, "alpha", &v) && v <= 255u) g_alpha = v;
    if (parse_kv_u32(g_cfg_buf, (uint32_t)r, "tint",  &v) && v <= 180u) g_tint_alpha = v;
    if (parse_kv_u32(g_cfg_buf, (uint32_t)r, "demo",  &v)) g_demo = v ? 1u : 0u;
    g_cfg_loaded = 1;
}

/* ---------- Overlay helpers ---------- */
static void get_disp_dims(uint32_t *w_out, uint32_t *h_out) {
    uint32_t w = 640u, h = 480u;
    if (g_fn_get_disp && g_fn_get_disp_w && g_fn_get_disp_h) {
        void *d = g_fn_get_disp();
        if ((uint32_t)d >= 0x10000u) {
            uint32_t dw = g_fn_get_disp_w(d);
            uint32_t dh = g_fn_get_disp_h(d);
            if (dw >= 640u && dw <= 1920u) w = dw;
            if (dh >= 480u && dh <= 1200u) h = dh;
        }
    }
    *w_out = w;
    *h_out = h;
}

static void set_rect(int idx, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                     uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    uint8_t *node = g_rects[idx];
    uint32_t xy[2];
    uint8_t fill[4];

    xy[0] = u32_to_f32(x);
    xy[1] = u32_to_f32(y);
    fill[0] = r; fill[1] = g; fill[2] = b; fill[3] = a;

    g_fn_rect_pos(node, xy);
    g_fn_rect_size(node, u32_to_f32(w), u32_to_f32(h));
    g_fn_rect_fill(node, fill);
    g_fn_rect_alpha(node, F32_ONE, F32_ONE);
    /* Match border color to fill so no seam/split appears at edges or corners. */
    g_fn_rect_bord(node, fill);
}

static void layout_frame(uint32_t w, uint32_t h) {
    if (!g_ui_ok || !g_layer) return;
    uint32_t t = g_thick;
    if (t < 2u) t = 2u;
    if (t > 24u) t = 24u;
    if (w < 64u || h < 64u) return;

    uint32_t widget = *(uint32_t *)((uint8_t *)g_layer + 0x34);
    if (widget >= 0x10000u) {
        g_fn_set_bounds((void *)widget, 0, 0, w, h);
    }

    uint8_t a = (uint8_t)g_alpha;
    /* Sony 4th-gen solid tally red #E51A1A: full-width top/bottom + full-height left/right
     * overlap all 4 corners cleanly — zero split/gap on LCD or EVF! */
    set_rect(0, 0,     0,     w, t, 0xE5, 0x1A, 0x1A, a); /* Top    full width  */
    set_rect(1, 0,     h - t, w, t, 0xE5, 0x1A, 0x1A, a); /* Bottom full width  */
    set_rect(2, 0,     0,     t, h, 0xE5, 0x1A, 0x1A, a); /* Left   full height */
    set_rect(3, w - t, 0,     t, h, 0xE5, 0x1A, 0x1A, a); /* Right  full height */

    uint8_t ta = (uint8_t)g_tint_alpha;
    if (ta > 0) {
        uint32_t bar_h = (h * 9u) / 100u;
        if (bar_h < 28u) bar_h = 28u;
        set_rect(4, t, t, w - 2u * t, bar_h, 0xD0, 0x14, 0x14, ta);
    } else {
        set_rect(4, 0, 0, 0, 0, 0, 0, 0, 0);
    }

    g_last_w = w;
    g_last_h = h;
}

static void apply_visibility(uint32_t force_layout) {
    if (!g_ui_ok || !g_layer) return;
    uint32_t want = (g_enabled && (g_is_rec || g_demo) && !g_in_menu && !g_in_pb) ? 1u : 0u;
    if (want) {
        uint32_t w = 640u, h = 480u;
        get_disp_dims(&w, &h);
        if (force_layout || w != g_last_w || h != g_last_h) {
            layout_frame(w, h);
        }
    }
    if (want != g_shown || force_layout) {
        g_fn_set_vis(g_layer, want);
        g_shown = want;
    }
}

static int init_overlay_ui(void) {
    g_ui_ok = 0;

    g_fn_get_root     = (fn_get_root_t)    resolve_obj(OFF_GET_ROOT);
    g_fn_make_id      = (fn_make_id_t)     resolve_obj(OFF_MAKE_LAYER_ID);
    g_fn_layer_exists = (fn_layer_id_op_t) resolve_obj(OFF_LAYER_EXISTS);
    g_fn_layer_remove = (fn_layer_id_op_t) resolve_obj(OFF_LAYER_REMOVE);
    g_fn_create_layer = (fn_create_layer_t)resolve_obj(OFF_CREATE_LAYER);
    g_fn_set_vis      = (fn_set_u32_t)     resolve_obj(OFF_SET_LAYER_VIS);
    g_fn_set_mode     = (fn_set_u32_t)     resolve_obj(OFF_SET_LAYER_MODE);
    g_fn_set_bounds   = (fn_set_bounds_t)  resolve_obj(OFF_SET_BOUNDS);
    g_fn_rect_ctor    = (fn_rect_ctor_t)   resolve_obj(OFF_RECT_CTOR);
    g_fn_rect_attach  = (fn_rect_attach_t) resolve_obj(OFF_RECT_ATTACH);
    g_fn_rect_pos     = (fn_rect_pos_t)    resolve_obj(OFF_RECT_SET_POS);
    g_fn_rect_size    = (fn_rect_size_t)   resolve_obj(OFF_RECT_SET_SIZE);
    g_fn_rect_fill    = (fn_rect_col_t)    resolve_obj(OFF_RECT_SET_FILL);
    g_fn_rect_bord    = (fn_rect_col_t)    resolve_obj(OFF_RECT_SET_BORD);
    g_fn_rect_alpha   = (fn_rect_alpha_t)  resolve_obj(OFF_RECT_SET_ALPHA);
    g_fn_get_disp     = (fn_get_disp_t)    resolve_obj(OFF_GET_DISP);
    g_fn_get_disp_w   = (fn_disp_dim_t)    resolve_obj(OFF_GET_DISP_W);
    g_fn_get_disp_h   = (fn_disp_dim_t)    resolve_obj(OFF_GET_DISP_H);

    if (!g_fn_get_root || !g_fn_make_id || !g_fn_layer_exists || !g_fn_layer_remove ||
        !g_fn_create_layer || !g_fn_set_vis || !g_fn_set_mode || !g_fn_set_bounds ||
        !g_fn_rect_ctor || !g_fn_rect_attach || !g_fn_rect_pos || !g_fn_rect_size ||
        !g_fn_rect_fill || !g_fn_rect_bord || !g_fn_rect_alpha ||
        !g_fn_get_disp || !g_fn_get_disp_w || !g_fn_get_disp_h) {
        g_err = 10;
        return 0;
    }

    g_root = g_fn_get_root();
    if ((uint32_t)g_root < 0x10000u) {
        g_err = 11;
        return 0;
    }

    g_layer_id = g_fn_make_id("A7C_RECFRAME_MASK_V1");
    if (g_fn_layer_exists(g_root, &g_layer_id)) {
        g_fn_layer_remove(g_root, &g_layer_id);
    }

    g_layer = g_fn_create_layer(g_root, &g_layer_id);
    if (!g_layer) {
        g_err = 12;
        return 0;
    }

    g_fn_set_vis(g_layer, 0);
    g_fn_set_mode(g_layer, 0); /* pass-through: never blocks touch or keys */

    for (int i = 0; i < NUM_RECTS; i++) {
        mem_zero(g_rects[i], NODE_BYTES);
        g_fn_rect_ctor(g_rects[i]);
        uint32_t lid = g_layer_id;
        g_fn_rect_attach(g_rects[i], &lid);
    }

    g_ui_ok = 1;
    g_shown = 0;
    g_last_w = 0;
    g_last_h = 0;
    return 1;
}

/* ---------- Zero-conflict libMWF.so ObjMsg::AddParam hook ----------
 * Called directly by MWF::ObjPin::Send(this, pin, msg) at libMWF.so+0x2e0b4
 * BEFORE locking any mutex:
 *   self  = &wrapper_msg  (category=0x2000, messageId=pin)
 *   key   = 0x1003
 *   param = msg           (exact MWF::ObjMsg* sent through ObjPin::Send!)
 */
static uint32_t rf_add_param_hook(void *self, uint32_t key, const void *param) {
    fn_add_param_t orig = g_orig_add_param;
    uint32_t rc = orig ? orig(self, key, param) : 0u;

    /* Ultra-fast reject for non-ObjPin::Send AddParam calls. */
    if (key != 0x1003u || (uint32_t)self < 0x10000u || (uint32_t)param < 0x10000u) return rc;
    if (!g_inited || !g_get_cat || !g_get_mid) return rc;
    /* Verify wrapper category == 0x2000 (ObjPin::Send wrapper; ObjMsg has no vtable at +0). */
    if (g_get_cat(self) != 0x2000u) return rc;

    uint32_t was_locked = 1, strex_fail = 1;
    __asm__ volatile(
        "ldrex %0, [%2]\n"
        "strex %1, %3, [%2]\n"
        : "=&r"(was_locked), "=&r"(strex_fail)
        : "r"(&g_lock), "r"(1u)
        : "cc", "memory");
    dmb_ish();
    if (was_locked == 0 && strex_fail == 0) {
        uint32_t pin = g_get_mid(self);
        uint32_t cat = g_get_cat(param);
        uint32_t mid = g_get_mid(param);
        uint32_t now = now_ms();
        uint32_t changed = 0;
        uint32_t interesting = 0;

        g_ev_count++;

        /* Still photo shutter release (200a:1026 — verified from ShutterSound.mod 0x490):
         * Cannot occur during movie recording on A7C; suppresses any paired 2004:1004 and clears g_is_rec. */
        if (cat == 0x200au && mid == 0x1026u) {
            interesting = 1;
            g_last_shutter_ms = now ? now : 1u;
            if (g_is_rec) {
                g_is_rec = 0u;
                changed = 1;
            }
        }
        /* Recording start/stop event verified by RecProbe v5 (t=2684ms & t=8707ms). */
        else if (cat == 0x2004u && mid == 0x1004u) {
            interesting = 1;
            int recent_shutter = (g_last_shutter_ms != 0u && (now - g_last_shutter_ms) < 1000u);
            if (!recent_shutter && (g_last_rec_ms == 0u || (now - g_last_rec_ms) >= 300u)) {
                g_last_rec_ms = now ? now : 1u;
                g_is_rec = g_is_rec ? 0u : 1u;
                g_in_menu = 0u;
                g_in_pb = 0u;
                changed = 1;
            }
        }
        /* Secondary REC STOP safety guard (2005:1002 fired at RecProbe v5 t=8708ms REC stop, never during REC). */
        else if (cat == 0x2005u && mid == 0x1002u) {
            interesting = 1;
            if (g_is_rec && (g_last_rec_ms == 0u || (now - g_last_rec_ms) >= 300u)) {
                g_is_rec = 0u;
                changed = 1;
            }
        }
        /* Exact Menu exit (pin=0x2000) / enter (pin=0x2001) on 2001:1029 (verified by RecProbe v5 & v2). */
        else if (cat == 0x2001u && mid == 0x1029u) {
            interesting = 1;
            if (pin == 0x2000u) {
                if (g_in_menu || g_in_pb) {
                    g_in_menu = 0u;
                    g_in_pb = 0u;
                    changed = 1;
                }
            } else if (pin == 0x2001u) {
                /* A7C disables MENU while recording, so entering MENU also guarantees not recording. */
                if (!g_in_menu || g_is_rec) {
                    g_in_menu = 1u;
                    g_is_rec = 0u;
                    changed = 1;
                }
            }
        }
        else if ((cat == 0x2001u && mid == 0x1020u) || (cat == 0x2004u && mid == 0x1011u)) {
            interesting = 1;
            if (g_in_menu || g_in_pb) {
                g_in_menu = 0u;
                g_in_pb = 0u;
                changed = 1;
            }
        }
        /* Playback / USB transitions verified by RecProbe v5 (t=19873..19926ms); cannot occur during REC. */
        else if (cat == 0x2009u || cat == 0x200cu) {
            if (!g_in_pb || g_is_rec) {
                g_in_pb = 1u;
                g_is_rec = 0u;
                changed = 1;
                interesting = 1;
            }
        }
        else if (cat == 0x2001u && mid == 0x1012u) {
            interesting = 1;
        }

        if (changed) {
            apply_visibility(0);
        }

        if (interesting && g_trace_cnt < MAX_TRACE) {
            uint32_t k = g_trace_cnt++;
            g_trace[k].dt_ms = now - g_t0_ms;
            g_trace[k].pin = pin;
            g_trace[k].cat = cat;
            g_trace[k].mid = mid;
            g_trace[k].flags = (g_is_rec ? 1u : 0u) |
                               (g_in_menu ? 2u : 0u) |
                               (g_in_pb ? 4u : 0u) |
                               (g_shown ? 8u : 0u);
        }

        if (changed || g_ev_count == 1u || g_ev_count == 16u) {
            format_log();
            write_linux_log();
        }

        dmb_ish();
        g_lock = 0;
    }

    return rc;
}

static void apply_preset(uint32_t p) {
    static const struct preset_def P[6] = {
        { 1, 0,  6, 255,  0 }, /* 0: 6px, 100%, top tint off  (USER LOCKED DEFAULT) */
        { 1, 0,  8, 255, 52 }, /* 1: 8px, 100%, top tint weak */
        { 1, 0, 10, 255, 96 }, /* 2: 10px, 100%, top tint med */
        { 1, 0, 12, 216, 52 }, /* 3: 12px, 85%, top tint weak */
        { 1, 1,  6, 255,  0 }, /* 4: DEMO always-on */
        { 0, 0,  6, 255,  0 }, /* 5: OFF */
    };
    p %= 6u;
    g_preset = p;
    g_enabled = P[p].enabled;
    g_demo = P[p].demo;
    g_thick = P[p].thick;
    g_alpha = P[p].alpha;
    g_tint_alpha = P[p].tint_alpha;
}

/* ---------- Entry point called by core.bin: enable=1 (ON / AUTO_ON), enable=0 (OFF via hdr[15]) ---------- */
__attribute__((section(".text.entry"), used, visibility("default")))
int on_off(int enable) {
    if (!enable) {
        /* Clean teardown before core.bin marks OFF (and before any future reload zeroes .bss). */
        g_inited = 0;
        g_enabled = 0;
        dmb_ish();
        if (g_got_slot && g_sym_add_param && *g_got_slot == &rf_add_param_hook) {
            *g_got_slot = g_sym_add_param;
            dsb_sy();
            isb_sy();
        }
        /* Wait for any in-flight rf_add_param_hook call on another thread to finish. */
        sleep_ms(40);

        if (g_ui_ok && g_layer && g_fn_set_vis) {
            g_fn_set_vis(g_layer, 0);
            g_shown = 0;
        }
        /* Detach layer while g_rects[] is still intact (prevents crash if core.bin zeroes .bss on re-ON). */
        if (g_root && g_layer_id && g_fn_layer_exists && g_fn_layer_remove) {
            uint32_t lid = g_layer_id;
            if (g_fn_layer_exists(g_root, &lid)) {
                g_fn_layer_remove(g_root, &lid);
            }
        }
        g_layer = 0;
        g_ui_ok = 0;
        g_hook_ok = 0;
        dump_log();
        return 0;
    }

    if (g_inited) {
        g_enabled = 1;
        apply_visibility(1);
        dump_log();
        return 0;
    }

    g_lock = 0;
    g_err = 0;
    g_is_rec = 0;
    g_in_menu = 0;
    g_in_pb = 0;
    g_shown = 0;
    g_last_rec_ms = 0;
    g_last_shutter_ms = 0;
    g_ev_count = 0;
    g_trace_cnt = 0;
    g_t0_ms = now_ms();

    scan_maps();
    init_fsys();

    apply_preset(0);
    try_load_cfg();

    if (!g_obj_base) { g_err = 1; dump_log(); return 0; }
    if (!g_mwf_base || !g_mwf_data_lo || !g_mwf_data_hi) { g_err = 2; dump_log(); return 0; }
    if (!g_libdl_base) { g_err = 3; dump_log(); return 0; }

    fn_dlsym_t dlsym_fn = (fn_dlsym_t)(g_libdl_base + LIBDL_DLSYM_OFF);
    g_sym_add_param = (fn_add_param_t)dlsym_fn(0, "_ZN3MWF6ObjMsg8AddParamEjPKNS_5ParamE");
    g_get_cat = (fn_get_u32_t)dlsym_fn(0, "_ZNK3MWF6ObjMsg13GetCategoryIdEv");
    g_get_mid = (fn_get_u32_t)dlsym_fn(0, "_ZNK3MWF6ObjMsg12GetMessageIdEv");
    if (!g_sym_add_param || !g_get_cat || !g_get_mid) { g_err = 4; dump_log(); return 0; }

    /* Diagnostic read-only check of ShutterSound's slot (we NEVER write to it). */
    g_send_slot_val = *(uint32_t *)(g_obj_base + GOT_OBJPIN_SEND_OFF);

    g_got_slot = (fn_add_param_t *)(g_mwf_base + GOT_MWF_ADDPARAM_OFF);
    fn_add_param_t cur = *g_got_slot;
    g_prev_slot_val = (uint32_t)cur;
    if (!cur) { g_err = 5; dump_log(); return 0; }
    /* Accept resolved symbol, lazy PLT stub inside libMWF.so RX, or our own hook. */
    if (cur != g_sym_add_param &&
        cur != &rf_add_param_hook &&
        !in_rx_segs(g_mwf_rx, g_mwf_rx_cnt, (uint32_t)cur)) {
        g_err = 6;
        dump_log();
        return 0;
    }

    if (!init_overlay_ui()) {
        dump_log();
        return 0;
    }

    /* Always chain to the resolved dlsym symbol (never to a lazy PLT[0] stub). */
    g_orig_add_param = g_sym_add_param;
    dsb_sy();
    if (*g_got_slot != &rf_add_param_hook) {
        *g_got_slot = &rf_add_param_hook;
        dsb_sy();
        isb_sy();
    }

    g_hook_ok = 1;
    g_inited = 1;
    apply_visibility(1);
    dump_log();
    return 0;
}
