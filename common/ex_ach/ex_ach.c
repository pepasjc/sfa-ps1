/* ex_ach.c: Universal PS1 EX Options + Built-in Achievements + Dedicated Memory Card runtime. */
#include "ex_ach.h"

#define COL_CYAN   0xFFE860u   /* BGR: bright cyan */
#define COL_GREEN  0x60FF60u   /* BGR: bright green */

#define POP_FRAMES 210u        /* 3.5 seconds at 60 FPS */
#define MAX_ACHS   32u
#define POP_QSIZE  8u

/* Contiguous runtime state (single base-register access on MIPS -G0) */
static struct {
    uint32_t last_vb;
    uint32_t ach_bits;
    uint16_t pop_timer;
    uint16_t fps_frames;
    uint8_t  init;
    uint8_t  opts[4];          /* 0:hidden, 1:infsuper(0), 2:popups, 3:fps */
    uint8_t  pop_q[POP_QSIZE];
    uint8_t  pop_head, pop_tail, pop_active, pop_idx, pop_first, fps_val;
    uint8_t  mc_wait, mc_recheck, mc_idle_seen;
} g_st;

static char g_pop_body[40];

static char *str_cat(char *dst, const char *src) {
    while (*src) *dst++ = *src++;
    *dst = 0;
    return dst;
}

/* ================================================================ Dedicated PS1 Memory Card Slot */
#define MC_BLK_MAGIC 0x56484341u   /* "ACHV" */
#define MC_BLK_OFF   0x200u        /* 5th sector (offset 512) of dedicated 1-block save */

typedef struct {
    uint32_t magic;
    uint16_t n;
    uint16_t version;
    uint8_t  bits[8];
    uint8_t  opts[4];              /* 0:hidden, 1:infsuper(0), 2:popups, 3:fps */
    uint8_t  opts_valid;
    uint8_t  pad[3];
    uint32_t sum;
} mc_block_t;

struct ps_dirent {
    char  name[20];
    int   attr;
    int   size;
    void *next;
    int   head;
    char  sys[4];
};

typedef struct {
    int16_t  port;                 /* -1 unlocated, -2 no card/full, 0x00 slot 1, 0x10 slot 2 */
    int16_t  sector;               /* physical sector (d.head + 4) */
    int16_t  last_res;             /* last bios_card_write return value */
    uint8_t  state;                /* 0=init, 1=saved, 2=no card, 3=card full */
    uint8_t  loaded;
    uint8_t  pending;
    uint8_t  tries;
    uint8_t  pad[2];
} mc_dbg_t;

/* Exported for emulator diagnostics / automated persistence tests */
mc_dbg_t g_mc_dbg;

static uint8_t          g_mc_buf[MC_BLK_OFF + 0x80u] __attribute__((aligned(4)));
static struct ps_dirent g_mc_dir;
static char             g_mc_file[24];

static char *mc_path(int slot) {
    if (!g_mc_file[0]) str_cat(g_mc_file, port_card_file);
    g_mc_file[2] = slot ? '1' : '0';
    return g_mc_file;
}

static uint32_t mc_block_sum(const mc_block_t *b) {
    const uint8_t *p = (const uint8_t *)b;
    uint32_t s = 0x01234567u;
    for (uint32_t i = 0u; i < sizeof(*b) - 4u; i++) {
        s = ((s << 5) | (s >> 27)) + p[i];
    }
    return s;
}

static void mc_make_block(void *buf) {
    mc_block_t *b = (mc_block_t *)buf;
    ex_zero(buf, 0x80u);
    b->magic = MC_BLK_MAGIC;
    b->n = port_ach_count;
    b->version = 1u;
    *(uint32_t *)b->bits = g_st.ach_bits;
    for (uint32_t i = 0u; i < 4u; i++) b->opts[i] = g_st.opts[i];
    b->opts[EX_OPT_INFSUPER] = 0u; /* never persist cheat mode across boots */
    b->opts_valid = 1u;
    b->sum = mc_block_sum(b);
}

static void mc_mark_dirty(void) {
    g_mc_dbg.pending = 1u;
    g_mc_dbg.tries = 0u;
}

static void mc_locate(void) {
    g_mc_dbg.port = -1;
    for (int k = 0; k < 2; k++) {
        char *p = mc_path(k);
        ex_zero(&g_mc_dir, sizeof(g_mc_dir));
        bios_firstfile(p, &g_mc_dir);
        const char *fn = p + 5;
        int i = 0;
        while (fn[i] && g_mc_dir.name[i] == fn[i]) i++;
        if (fn[i] || g_mc_dir.name[i] || ((uint32_t)g_mc_dir.head - 64u) >= 960u || (g_mc_dir.head & 63)) continue;
        g_mc_dbg.port = (int16_t)(k ? 0x10 : 0x00);
        g_mc_dbg.sector = (int16_t)(g_mc_dir.head + (int)(MC_BLK_OFF / 0x80u));
        return;
    }
}

__attribute__((noinline))
static void mc_create(void) {
    char *p = 0;
    int fd = -1;
    for (int k = 0; k < 2 && fd < 0; k++) {
        p = mc_path(k);
        fd = bios_open(p, (1 << 16) | 0x200); /* create, 1 block (8 KB) */
    }
    if (fd < 0) return;
    bios_close(fd);

    ex_zero(g_mc_buf, sizeof(g_mc_buf));
    *(uint32_t *)g_mc_buf = 0x01114353u; /* 'S','C', 0x11 (1 icon frame), 0x01 (1 block) */
    uint8_t *tp = g_mc_buf + 4u;
    for (const char *s = port_card_title; *s; s++) {
        uint8_t c = (uint8_t)*s;
        *tp++ = (c == ' ') ? 0x81u : 0x82u;
        *tp++ = (c == ' ') ? 0x40u : (uint8_t)(c + 0x1Fu);
    }
    for (uint32_t i = 0u; i < 4u; i++) ((uint16_t *)(g_mc_buf + 0x60u))[i] = port_card_pal4[i];
    uint8_t *ic = g_mc_buf + 0x80u;
    for (uint32_t i = 0u; i < 64u; i++) {
        uint8_t b = port_card_icon_2bpp[i];
        *ic++ = (uint8_t)((b & 3u) | ((b & 0x0Cu) << 2));
        *ic++ = (uint8_t)(((b >> 4) & 3u) | ((b & 0xC0u) >> 2));
    }
    mc_make_block(g_mc_buf + MC_BLK_OFF);

    fd = bios_open(p, 2);
    if (fd >= 0) {
        bios_write(fd, g_mc_buf, (int)sizeof(g_mc_buf));
        bios_close(fd);
    }
}

static void mc_status_update(void) {
    if (g_mc_dbg.port >= 0) { g_mc_dbg.state = 1u; return; }
    g_mc_dbg.state = 2u;
    for (int k = 0; k < 2; k++) {
        ex_zero(&g_mc_dir, sizeof(g_mc_dir));
        if (bios_firstfile(k ? "bu10:*" : "bu00:*", &g_mc_dir)) g_mc_dbg.state = 3u;
    }
    if (g_st.ach_bits) g_mc_dbg.pending = 1u;
}

static void mc_refresh(void) {
    mc_locate();
    if (g_mc_dbg.port < 0 && (g_mc_dbg.pending || port_in_native_menu())) {
        mc_create();
        mc_locate();
    }
    mc_status_update();
    g_mc_dbg.tries = 0u;
}

__attribute__((noinline))
static void mc_load(void) {
    int found = 0, got_opts = 0;
    for (int k = 0; k < 2; k++) {
        int fd = bios_open(mc_path(k), 1);
        if (fd < 0) continue;
        found++;
        if (bios_read(fd, g_mc_buf, (int)sizeof(g_mc_buf)) == (int)sizeof(g_mc_buf)) {
            const mc_block_t *b = (const mc_block_t *)(g_mc_buf + MC_BLK_OFF);
            if (b->magic == MC_BLK_MAGIC && b->sum == mc_block_sum(b) &&
                b->n == port_ach_count && b->version == 1u) {
                g_st.ach_bits |= *(const uint32_t *)b->bits;
                if (!got_opts && b->opts_valid == 1u) {
                    for (uint32_t i = 0u; i < 4u; i++) g_st.opts[i] = b->opts[i] & 1u;
                    g_st.opts[EX_OPT_INFSUPER] = 0u;
                    got_opts = 1;
                }
            }
        }
        bios_close(fd);
    }
    if (!found) mc_create();
    mc_locate();
    if (g_mc_dbg.port < 0) g_mc_dbg.port = -2;
    else if (found > 1) g_mc_dbg.pending = 1u;
    mc_status_update();
    g_mc_dbg.loaded = 1u;
    g_mc_dbg.tries = 0u;
}

static __attribute__((noinline)) void mc_card_tick(void) {
    uint8_t mode = port_card_mode();
    if (mode >= 2u) {
        if (!g_st.mc_idle_seen) {
            g_st.mc_idle_seen = 1u;
            if (!g_mc_dbg.loaded) mc_load();
            else mc_refresh();
        } else if (g_mc_dbg.loaded && ++g_st.mc_recheck >= 240u) {
            g_st.mc_recheck = 0u;
            mc_refresh();
        }
    } else {
        g_st.mc_idle_seen = 0u;
    }

    if (g_st.mc_wait) { g_st.mc_wait--; return; }
    if (!g_mc_dbg.pending || g_mc_dbg.port < 0 || g_mc_dbg.tries >= 3u || !mode) return;
    mc_make_block(g_mc_buf + MC_BLK_OFF);
    g_mc_dbg.last_res = (int16_t)bios_card_write(g_mc_dbg.port, g_mc_dbg.sector, g_mc_buf + MC_BLK_OFF);
    if (g_mc_dbg.last_res == 1) { g_mc_dbg.pending = 0u; g_st.mc_wait = 120u; }
    else { g_st.mc_wait = 60u; g_mc_dbg.tries++; }
}

uint8_t ex_mc_state(void) {
    return g_mc_dbg.state;
}

const char *ex_mc_text(void) {
    static char saved[] = "SAVED: MEMORY CARD 1";
    static const char *const err[2] = { "NO MEMORY CARD", "MEMORY CARD FULL" };
    if (g_mc_dbg.state == 1u) {
        saved[19] = g_mc_dbg.port ? '2' : '1';
        return saved;
    }
    return (g_mc_dbg.state >= 2u) ? err[g_mc_dbg.state - 2u] : "";
}

/* ================================================================ Achievements & Options API */

uint8_t ex_ach_is_unlocked(uint8_t idx) {
    if (idx >= port_ach_count || idx >= MAX_ACHS) return 0u;
    return (uint8_t)((g_st.ach_bits >> idx) & 1u);
}

uint8_t ex_ach_get_opt(uint8_t opt_id) {
    return (opt_id < 4u) ? g_st.opts[opt_id] : 0u;
}

void ex_ach_set_opt(uint8_t opt_id, uint8_t val) {
    if (opt_id >= 4u) return;
    g_st.opts[opt_id] = (val != 0u) ? 1u : 0u;
    if (opt_id != EX_OPT_INFSUPER) mc_mark_dirty();
}

void ex_ach_unlock(uint8_t idx) {
    if (idx >= port_ach_count || idx >= MAX_ACHS) return;
    uint32_t mask = 1u << idx;
    if (g_st.ach_bits & mask) return;
    g_st.ach_bits |= mask;
    mc_mark_dirty();
    if (g_st.opts[EX_OPT_POPUPS]) {
        uint8_t next = (uint8_t)((g_st.pop_tail + 1u) % POP_QSIZE);
        if (next != g_st.pop_head) {
            g_st.pop_q[g_st.pop_tail] = idx;
            g_st.pop_tail = next;
        }
    }
}

void ex_ach_open(uint8_t mode) { (void)mode; }
uint8_t ex_ach_is_open(void)   { return 0u; }

void ex_ach_get_totals(uint32_t *out_cnt, uint32_t *out_pts, uint32_t *out_max_pts) {
    uint32_t c = 0, p = 0, mp = 0;
    for (uint8_t i = 0; i < port_ach_count; i++) {
        mp += port_achs[i].pts;
        if (ex_ach_is_unlocked(i)) { c++; p += port_achs[i].pts; }
    }
    *out_cnt = c;
    *out_pts = p;
    *out_max_pts = mp;
}

__attribute__((weak)) uint8_t port_in_native_menu(void) { return 0u; }
__attribute__((weak)) uint8_t port_native_popup(uint8_t active, const char *head, const char *body, uint8_t first) {
    (void)active; (void)head; (void)body; (void)first;
    return 0u;
}

static void popup_step(void) {
    if (!g_st.opts[EX_OPT_POPUPS] || port_in_native_menu()) {
        if (g_st.pop_active) {
            g_st.pop_active = 0u;
            port_native_popup(0u, 0, 0, 0u);
        }
        if (!g_st.opts[EX_OPT_POPUPS]) g_st.pop_head = g_st.pop_tail;
        return;
    }
    if (!g_st.pop_active && g_st.pop_head != g_st.pop_tail) {
        g_st.pop_idx = g_st.pop_q[g_st.pop_head];
        g_st.pop_head = (uint8_t)((g_st.pop_head + 1u) % POP_QSIZE);
        g_st.pop_active = 1u;
        g_st.pop_first = 1u;
        g_st.pop_timer = POP_FRAMES;
        char *p = str_cat(g_pop_body, port_achs[g_st.pop_idx].title);
        p = str_cat(p, " (");
        p = osd_u32(p, port_achs[g_st.pop_idx].pts);
        str_cat(p, ")");
    }
    if (!g_st.pop_active) return;

    const char *head = (g_mc_dbg.state >= 2u) ? "UNLOCKED (NOT SAVED)" : "ACHIEVEMENT UNLOCKED";
    if (port_native_popup(1u, head, g_pop_body, g_st.pop_first)) {
        g_st.pop_first = 0u;
        if (--g_st.pop_timer == 0u) {
            g_st.pop_active = 0u;
            port_native_popup(0u, 0, 0, 0u);
        }
    }
}

void ex_ach_putdispenv(psx_dispenv_t *env) {
    if (!g_st.init) {
        g_st.init = 1u;
        g_st.opts[EX_OPT_HIDDEN] = 1u;
        g_st.opts[EX_OPT_POPUPS] = 1u;
        g_st.last_vb = port_vblank_count();
        g_st.fps_val = 60u;
        g_mc_dbg.port = -1;
    }

    g_st.fps_frames++;
    uint32_t vb = port_vblank_count();
    if ((vb - g_st.last_vb) >= 60u) {
        g_st.fps_val = (g_st.fps_frames > 60u) ? 60u : (uint8_t)g_st.fps_frames;
        g_st.fps_frames = 0u;
        g_st.last_vb = vb;
    }

    port_tick(g_st.opts[EX_OPT_HIDDEN], g_st.opts[EX_OPT_INFSUPER],
              (uint8_t)(g_st.opts[EX_OPT_INFSUPER] == 0u));

    mc_card_tick();
    popup_step();

    if (g_st.opts[EX_OPT_FPS] && env) {
        port_orig_drawsync(0);
        osd_begin(env);
        int dw = (env->disp.w > 0) ? env->disp.w : 320;
        char buf[16], *p = osd_u32(buf, g_st.fps_val);
        str_cat(p, " FPS");
        osd_box(dw - 64, 6, 48, 13, COL_CYAN);
        osd_text(dw - 59, 9, buf, COL_GREEN);
        osd_end();
    }

    port_orig_putdispenv(env);
}
