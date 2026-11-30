/* sfa_port.c: Street Fighter Alpha 1 (PS1, SLUS_001.97) EX Options + Built-in Achievements port.
 * Uses SFA1's own native Capcom tilemap font renderers (16x16 brush, 8x16 option, 8x8 arcade)
 * for MODE SELECT, EX OPTIONS, ACHIEVEMENTS, and Character Select hidden-character hints!
 */
#include "ex_ach.h"

#define ORIG_PUTDISPENV    0x8013A660u
#define ORIG_DRAWSYNC      0x80139E94u
#define SFA_SFX_FN         0x80148DCCu
#define PAD1_ADDR          0x8019279Eu  /* raw InitPAD buffer (~pad1, exact PAD_* bit order!) */
#define PAD1_PLUG_ADDR     0x8019279Cu  /* 0 = plugged in, 0xFF = disconnected */
#define PAD2_PLUG_ADDR     0x801927A0u

/* Native SFA1 48x28 tilemap text renderers (permanent in SLUS_001.97) */
#define SFA_CLEAR_FN       0x8014DD20u  /* void(int pos, int w, int h) */
#define SFA_TXT_8X8_FN     0x8014FBC8u  /* void(int pos, const uint16_t *str, int pal) */
#define SFA_TXT_8X16_FN    0x8014FC48u  /* void(int pos, const uint16_t *str, int pal) */
#define SFA_TXT_16X16_FN   0x8014FE4Cu  /* void(int pos, const uint16_t *str, int pal) */
#define SFA_TILEMAP_ADDR   0x80187A08u  /* 48 cols x 28 rows of uint16_t */

/* Native SFA1 Mode Select / Option palette attributes */
#define PAL_GOLD           0x0000u      /* bright orange-gold (selected item) */
#define PAL_SILVER         0x0800u      /* crisp silver-white (unselected / active value) */
#define PAL_GREEN          0x2000u      /* bright Capcom green (headers / unlocked) */
#define PAL_YELLOW         0xC800u      /* bright yellow-cyan (descriptions / totals) */
#define PAL_GRAY           0xF800u      /* muted dark gray (inactive / disabled / locked) */

/* Verified SFA1 battle & mode state addresses (SLUS_001.97) */
#define DEMO_FLAG_ADDR     0x8018705Du  /* 0 = real gameplay, 1 = attract/demo/title/menu */
#define GAME_ACTIVE_ADDR   0x80187085u  /* 1 = active game mode (Arcade/Versus/Training/Dramatic) */
#define BATTLE_ACTIVE_ADDR 0x8018708Au  /* 1 = in active battle (0 in attract/menu/charsel) */
#define TRAINING_FLAG_ADDR 0x8018709Cu  /* 1 = Training Mode */
#define P1_HP_ADDR         0x8018710Cu
#define P2_HP_ADDR         0x801873D4u
#define P1_SUP_ADDR        0x8018717Eu
#define P2_SUP_ADDR        0x80187446u
#define P1_CHR_ADDR        0x80187162u  /* 0=Ryu,1=Ken,2=Akuma,3=Charlie,4=Chun,5=Guy,6=Sodom,7=Adon,8=Birdie,9=Rose,10=Bison,11=Sagat,12=Dan */

/* Native SFA1 scratchpad hidden-character unlock flags (checked by BIN/SELECT.BIN!) */
#define UNLOCK_BISON_ADDR  0x1F800240u
#define UNLOCK_AKUMA_ADDR  0x1F800241u
#define UNLOCK_DAN_ADDR    0x1F800242u

/* SELECT.BIN overlay signature & hidden roster count */
#define SEL_SIG_ADDR       0x801E26FCu
#define SEL_SIG_VAL        0x3C028016u
#define SEL_HCNT_ADDR      0x801EB2A8u

/* Mode Select overlay (BIN/DEMO.BIN) state table & helpers */
#define MS_TBL_0           0x800F79B4u  /* state 0: 0x800EE9F4 (init) */
#define MS_TBL_1           0x800F79B8u  /* state 1: 0x800EEA68 (active input loop) */
#define MS_INIT_FN         0x800EE9F4u
#define MS_INPUT_FN        0x800EEA68u
#define MS_STATE_MAIN_ADDR 0x80195876u
#define MS_STATE_SUB_ADDR  0x80195878u
#define MS_CURSOR_ADDR     0x80102354u  /* native Mode Select cursor (0..5) */
#define MS_WHO_ADDR        0x80102355u  /* 0 = P1 confirmed, 1 = P2 confirmed */
#define MS_VS_STATUS_ADDR  0x80102357u  /* 0x01 = enabled, 0x80 = greyed out (no 2P pad) */
#define MS_P1_EDGE_ADDR    0x8018F12Au  /* SFA1 edge-triggered pad (bswap16 of PAD_*) */
#define MS_P2_EDGE_ADDR    0x8018F136u

/* Edge-triggered pad bits at MS_P1_EDGE_ADDR / MS_P2_EDGE_ADDR */
#define EDGE_UP            0x1000u
#define EDGE_RIGHT         0x2000u
#define EDGE_DOWN          0x4000u
#define EDGE_LEFT          0x8000u
#define EDGE_START         0x0800u
#define EDGE_CROSS         0x0040u
#define EDGE_CIR           0x0020u
#define EDGE_TRI           0x0010u

const char port_game_title[] = "SFA1 FAST-LOAD";
const char port_card_file[]  = "bu00:BASLUS-00197ACH";

const ach_def_t port_achs[] = {
    { "FIRST BLOOD",    "LAND A HIT IN BATTLE",       5  },
    { "ALPHA SUPER",    "REACH LV3 SUPER GAUGE",      10 },
    { "WARRIOR DREAM",  "DEAL 50+ DMG IN A ROUND",    5  },
    { "KNOCKOUT!",      "KO AN OPPONENT",             10 },
    { "PERFECT ROUND",  "WIN WITH FULL 144 HP",       15 },
    { "COMEBACK KID",   "WIN WITH UNDER 25 HP",       15 },
    { "HADOUKEN!",      "WIN AS RYU",                 10 },
    { "SHORYUKEN!",     "WIN AS KEN",                 10 },
    { "SPINNING BIRD",  "WIN AS CHUN-LI",             10 },
    { "SONIC BOOM",     "WIN AS CHARLIE",             10 },
    { "JAGUAR KICK",    "WIN AS ADON",                10 },
    { "BULL HEAD",      "WIN AS BIRDIE",              10 },
    { "BUSHINRYU",      "WIN AS GUY",                 10 },
    { "SOUL POWER",     "WIN AS ROSE",                10 },
    { "TIGER EMPEROR",  "WIN AS SAGAT",               10 },
    { "RAGING DEMON",   "WIN AS AKUMA",               15 },
    { "PSYCHO CRUSH",   "WIN AS M. BISON",            15 },
    { "SAIKYO MASTER",  "WIN AS DAN",                 15 },
};
const uint8_t port_ach_count = (uint8_t)(sizeof(port_achs) / sizeof(port_achs[0]));

static uint32_t s_vblanks;
static uint16_t s_prev_p2_hp;
static uint8_t  s_in_round;

/* Native Mode Select + EX Options + Achievements UI state */
static uint8_t  s_modesel_alive;  /* >0 while Mode Select screen is active */
static uint8_t  s_ms_sub;         /* 0 = MODE SELECT, 1 = EX OPTIONS, 2 = ACHIEVEMENTS */
static uint8_t  s_ms_sel;         /* 0..6 on MODE SELECT */
static uint8_t  s_ms_drawn;       /* 1 once our 7-row MODE SELECT has been drawn */
static uint8_t  s_ms_vs_dis;      /* cached VERSUS MODE disabled flag */
static uint8_t  s_ex_sel;         /* 0..5 on EX OPTIONS */
static uint8_t  s_ach_sel;        /* 0..port_ach_count-1 on ACHIEVEMENTS */
static uint8_t  s_ach_scroll;     /* top visible row on ACHIEVEMENTS */
static uint8_t  s_ach_direct;     /* 1 = entered ACHIEVEMENTS directly from MODE SELECT */
static uint8_t  s_hint_drawn;     /* 1 = Character Select hidden-chars hint drawn */

/* ---------------- Native SFA1 tilemap helpers ---------------- */

static void sfa_sfx(int id) {
    ((void (*)(int, int, int))SFA_SFX_FN)(0, id, 0);
}

static void sfa_clear(int row, int col, int w, int h) {
    ((void (*)(int, int, int))SFA_CLEAR_FN)(row * 48 + col, w, h);
}

static void sfa_draw_str(uint32_t fn, int row, int col, const char *s, uint16_t pal) {
    uint16_t buf[48];
    int i = 0;
    while (s[i] && i < 47) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 32u);
        buf[i] = (c >= 0x20u && c <= 0x5Fu) ? (uint16_t)(c - 0x20u) : 0u;
        i++;
    }
    buf[i] = 0x8000u;
    ((void (*)(int, const uint16_t *, int))fn)(row * 48 + col, buf, (int)pal);
}

static char *append_str(char *dst, const char *src) {
    while (*src) *dst++ = *src++;
    *dst = 0;
    return dst;
}

static int str_len(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}

/* ---------------- 1. Native 7-row MODE SELECT (16x16 brush font) ---------------- */

static void sfa_draw_modesel(void) {
    static const char *const labels[7] = {
        "ARCADE MODE",
        "VERSUS MODE",
        "TRAINING MODE",
        "ACHIEVEMENTS",
        "EX OPTIONS",
        "OPTION",
        "BACKUP"
    };
    static const uint8_t rows[7] = { 6, 9, 12, 15, 18, 21, 24 };
    static const uint8_t cols[7] = { 13, 13, 11, 12, 14, 18, 18 };

    sfa_clear(0, 0, 48, 28);
    sfa_draw_str(SFA_TXT_16X16_FN, 2, 13, "MODE SELECT", PAL_GREEN);

    for (uint8_t i = 0; i < 7u; i++) {
        uint16_t pal = PAL_SILVER;
        if (i == 1u && s_ms_vs_dis) {
            pal = PAL_GRAY;
        } else if (i == s_ms_sel) {
            pal = PAL_GOLD;
        }
        sfa_draw_str(SFA_TXT_16X16_FN, rows[i], cols[i], labels[i], pal);
    }
    s_ms_drawn = 1u;
}

/* ---------------- 2. Native EX OPTIONS page (MAIN OPTION aesthetic!) ---------------- */

static void sfa_draw_ex_page(void) {
    static const char *const labels[6] = {
        "HIDDEN CHARS",
        "INFINITE SUPER",
        "ACHIEVEMENT POP",
        "FPS METER",
        "ACHIEVEMENTS",
        "EXIT"
    };
    static const char *const descs[6] = {
        "BISON/AKUMA/DAN: PRESS DOWN ON ?",
        "MAX LV3 SUPER GAUGE (PAUSES ACH)",
        "SHOW IN-GAME ACHIEVEMENT BANNER",
        "SHOW LIVE FRAME RATE COUNTER",
        "VIEW ALL 18 BUILT-IN ACHIEVEMENTS",
        "RETURN TO MODE SELECT"
    };
    static const uint8_t rows[6] = { 6, 9, 12, 15, 18, 21 };

    sfa_clear(0, 0, 48, 28);
    sfa_draw_str(SFA_TXT_16X16_FN, 2, 14, "EX OPTIONS", PAL_GREEN);

    uint8_t h_on   = ex_ach_get_opt(EX_OPT_HIDDEN);
    uint8_t sup_on = ex_ach_get_opt(EX_OPT_INFSUPER);
    uint8_t pop_on = ex_ach_get_opt(EX_OPT_POPUPS);
    uint8_t fps_on = ex_ach_get_opt(EX_OPT_FPS);

    for (uint8_t i = 0; i < 6u; i++) {
        int sel = (i == s_ex_sel);
        uint16_t lpal = sel ? PAL_GOLD : PAL_SILVER;
        uint16_t on_p, off_p;
        sfa_draw_str(SFA_TXT_8X16_FN, rows[i], 6, labels[i], lpal);

        if (i == 0u || i == 2u) {
            uint8_t v = (i == 0u) ? h_on : pop_on;
            on_p  = v ? (sel ? PAL_GOLD : PAL_SILVER) : PAL_GRAY;
            off_p = v ? PAL_GRAY : (sel ? PAL_GOLD : PAL_SILVER);
            sfa_draw_str(SFA_TXT_8X16_FN, rows[i], 27, "ON",  on_p);
            sfa_draw_str(SFA_TXT_8X16_FN, rows[i], 33, "OFF", off_p);
        } else if (i == 1u || i == 3u) {
            uint8_t v = (i == 1u) ? sup_on : fps_on;
            off_p = v ? PAL_GRAY : (sel ? PAL_GOLD : PAL_SILVER);
            on_p  = v ? (sel ? PAL_GOLD : PAL_SILVER) : PAL_GRAY;
            sfa_draw_str(SFA_TXT_8X16_FN, rows[i], 27, "OFF", off_p);
            sfa_draw_str(SFA_TXT_8X16_FN, rows[i], 33, "ON",  on_p);
        } else if (i == 4u) {
            uint32_t cnt, pts, mpts;
            char buf[24], *p;
            ex_ach_get_totals(&cnt, &pts, &mpts);
            p = osd_u32(buf, cnt);
            p = append_str(p, "/");
            p = osd_u32(p, port_ach_count);
            p = append_str(p, " (");
            p = osd_u32(p, pts);
            append_str(p, "P)");
            sfa_draw_str(SFA_TXT_8X16_FN, rows[i], 27, buf, sel ? PAL_YELLOW : PAL_SILVER);
        }
    }

    const char *d = descs[s_ex_sel];
    int dc = (48 - str_len(d)) / 2;
    if (dc < 2) dc = 2;
    sfa_draw_str(SFA_TXT_8X8_FN, 24, dc, d, PAL_YELLOW);
    sfa_draw_str(SFA_TXT_8X8_FN, 26, 8, "L/R:CHANGE   X:SELECT   TRI:BACK", PAL_GRAY);
}

/* ---------------- 3. Native ACHIEVEMENTS page (Capcom SFA1 typography!) ---------------- */

static void sfa_draw_ach_page(void) {
    uint32_t cnt, pts, mpts;
    char buf[40], *p;

    sfa_clear(0, 0, 48, 28);
    sfa_draw_str(SFA_TXT_16X16_FN, 1, 12, "ACHIEVEMENTS", PAL_GREEN);

    ex_ach_get_totals(&cnt, &pts, &mpts);
    p = append_str(buf, "UNLOCKED ");
    p = osd_u32(p, cnt);
    p = append_str(p, "/");
    osd_u32(p, port_ach_count);
    sfa_draw_str(SFA_TXT_8X8_FN, 4, 5, buf, PAL_YELLOW);

    p = append_str(buf, "SCORE ");
    p = osd_u32(p, pts);
    p = append_str(p, "/");
    p = osd_u32(p, mpts);
    append_str(p, " PTS");
    sfa_draw_str(SFA_TXT_8X8_FN, 4, 26, buf, PAL_YELLOW);

    for (uint8_t r = 0; r < 8u; r++) {
        uint8_t idx = (uint8_t)(s_ach_scroll + r);
        if (idx >= port_ach_count) break;
        int row = 6 + r * 2;
        int unl = ex_ach_is_unlocked(idx);
        int sel = (idx == s_ach_sel);

        if (sel) sfa_draw_str(SFA_TXT_8X8_FN, row, 4, ">", PAL_GOLD);
        sfa_draw_str(SFA_TXT_8X8_FN, row, 6, unl ? "*" : "-", unl ? PAL_GREEN : PAL_GRAY);
        sfa_draw_str(SFA_TXT_8X8_FN, row, 8, port_achs[idx].title,
                     sel ? PAL_GOLD : (unl ? PAL_SILVER : PAL_GRAY));

        p = osd_u32(buf, port_achs[idx].pts);
        append_str(p, "P");
        sfa_draw_str(SFA_TXT_8X8_FN, row, 34, buf, unl ? PAL_GREEN : PAL_GRAY);
        sfa_draw_str(SFA_TXT_8X8_FN, row, 39, unl ? "OK" : "--", unl ? PAL_GREEN : PAL_GRAY);
    }

    if (s_ach_sel < port_ach_count) {
        int unl = ex_ach_is_unlocked(s_ach_sel);
        sfa_draw_str(SFA_TXT_8X8_FN, 22, 5, port_achs[s_ach_sel].title, PAL_YELLOW);
        sfa_draw_str(SFA_TXT_8X8_FN, 22, 34, unl ? "UNLOCKED" : "LOCKED",
                     unl ? PAL_GREEN : PAL_GRAY);
        sfa_draw_str(SFA_TXT_8X8_FN, 24, 5, port_achs[s_ach_sel].desc, PAL_SILVER);
    }

    sfa_draw_str(SFA_TXT_8X8_FN, 26, 5, "U/D:MOVE  L/R:PAGE  TRI:BACK", PAL_GRAY);
    p = osd_u32(buf, (uint32_t)(s_ach_sel + 1u));
    p = append_str(p, "/");
    osd_u32(p, port_ach_count);
    sfa_draw_str(SFA_TXT_8X8_FN, 26, 38, buf, PAL_SILVER);
}

/* ---------------- Mode Select state hooks (MS_TBL_0 & MS_TBL_1) ---------------- */

static uint8_t native_to_ms_sel(uint8_t ncur) {
    if (ncur == 4u) return 5u; /* OPTION */
    if (ncur == 5u) return 6u; /* BACKUP */
    if (ncur <= 2u) return ncur;
    return 0u;
}

static uint8_t ms_sel_to_native(uint8_t sel) {
    if (sel == 5u) return 4u;  /* OPTION */
    if (sel == 6u) return 5u;  /* BACKUP */
    return sel;                /* 0=ARCADE, 1=VERSUS, 2=TRAINING */
}

static void sfa_update_vs_plug(void) {
    uint8_t p1 = *(volatile uint8_t *)PAD1_PLUG_ADDR;
    uint8_t p2 = *(volatile uint8_t *)PAD2_PLUG_ADDR;
    uint8_t dis = (p1 != 0u || p2 != 0u) ? 1u : 0u;
    *(volatile uint8_t *)MS_VS_STATUS_ADDR = dis ? 0x80u : 0x01u;
    if (dis != s_ms_vs_dis) {
        s_ms_vs_dis = dis;
        if (dis && s_ms_sel == 1u) s_ms_sel = 0u;
        if (s_ms_sub == 0u && s_ms_drawn) sfa_draw_modesel();
    }
}

static void sfa_modesel_init_hook(void) {
    ((void (*)(void))MS_INIT_FN)();
    if (*(volatile uint16_t *)MS_STATE_SUB_ADDR == 1u) {
        s_modesel_alive = 2u;
        s_ms_sub = 0u;
        s_ms_sel = native_to_ms_sel(*(volatile uint8_t *)MS_CURSOR_ADDR);
        s_ms_vs_dis = (*(volatile uint8_t *)PAD1_PLUG_ADDR != 0u ||
                       *(volatile uint8_t *)PAD2_PLUG_ADDR != 0u) ? 1u : 0u;
        if (s_ms_vs_dis && s_ms_sel == 1u) s_ms_sel = 0u;
        sfa_draw_modesel();
    }
}

static void sfa_modesel_hook(void) {
    s_modesel_alive = 2u;

    uint16_t e1   = *(volatile uint16_t *)MS_P1_EDGE_ADDR;
    uint16_t e2   = *(volatile uint16_t *)MS_P2_EDGE_ADDR;
    uint16_t edge = (uint16_t)(e1 | e2);

    if (s_ms_sub == 0u) {
        sfa_update_vs_plug();
        if (!s_ms_drawn) {
            s_ms_sel = native_to_ms_sel(*(volatile uint8_t *)MS_CURSOR_ADDR);
            sfa_draw_modesel();
        }

        if (edge & (EDGE_START | EDGE_CROSS)) {
            if (s_ms_sel == 3u) {
                /* ACHIEVEMENTS */
                sfa_sfx(0x82);
                s_ms_sub = 2u;
                s_ach_direct = 1u;
                s_ach_sel = 0u;
                s_ach_scroll = 0u;
                sfa_draw_ach_page();
                return;
            }
            if (s_ms_sel == 4u) {
                /* EX OPTIONS */
                sfa_sfx(0x82);
                s_ms_sub = 1u;
                s_ex_sel = 0u;
                sfa_draw_ex_page();
                return;
            }
            /* Native mode: ARCADE (0), VERSUS (1), TRAINING (2), OPTION (5->4), BACKUP (6->5) */
            *(volatile uint8_t *)MS_CURSOR_ADDR = ms_sel_to_native(s_ms_sel);
            *(volatile uint8_t *)MS_WHO_ADDR = ((e1 & (EDGE_START | EDGE_CROSS)) != 0u) ? 0u : 1u;
            sfa_sfx(0x82);
            *(volatile uint16_t *)MS_STATE_SUB_ADDR = 0u;
            *(volatile uint16_t *)MS_STATE_MAIN_ADDR =
                (uint16_t)(*(volatile uint16_t *)MS_STATE_MAIN_ADDR + 1u);
            s_ms_drawn = 0u;
            return;
        }

        if (edge & EDGE_DOWN) {
            s_ms_sel = (s_ms_sel >= 6u) ? 0u : (uint8_t)(s_ms_sel + 1u);
            if (s_ms_sel == 1u && s_ms_vs_dis) s_ms_sel = 2u;
            sfa_draw_modesel();
            sfa_sfx(0x32);
        } else if (edge & EDGE_UP) {
            s_ms_sel = (s_ms_sel == 0u) ? 6u : (uint8_t)(s_ms_sel - 1u);
            if (s_ms_sel == 1u && s_ms_vs_dis) s_ms_sel = 0u;
            sfa_draw_modesel();
            sfa_sfx(0x32);
        }
        return;
    }

    if (s_ms_sub == 1u) {
        /* EX OPTIONS native page */
        if (edge & (EDGE_TRI | EDGE_CIR)) {
            sfa_sfx(0x32);
            s_ms_sub = 0u;
            sfa_draw_modesel();
            return;
        }
        if (edge & EDGE_UP) {
            s_ex_sel = (s_ex_sel == 0u) ? 5u : (uint8_t)(s_ex_sel - 1u);
            sfa_sfx(0x32);
            sfa_draw_ex_page();
            return;
        }
        if (edge & EDGE_DOWN) {
            s_ex_sel = (s_ex_sel >= 5u) ? 0u : (uint8_t)(s_ex_sel + 1u);
            sfa_sfx(0x32);
            sfa_draw_ex_page();
            return;
        }
        if (edge & (EDGE_LEFT | EDGE_RIGHT | EDGE_CROSS | EDGE_START)) {
            if (s_ex_sel <= 3u) {
                ex_ach_set_opt(s_ex_sel, (uint8_t)(ex_ach_get_opt(s_ex_sel) ^ 1u));
                sfa_sfx(0x32);
                sfa_draw_ex_page();
            } else if (s_ex_sel == 4u && (edge & (EDGE_CROSS | EDGE_START | EDGE_RIGHT))) {
                sfa_sfx(0x82);
                s_ach_direct = 0u;
                s_ms_sub = 2u;
                s_ach_sel = 0u;
                s_ach_scroll = 0u;
                sfa_draw_ach_page();
            } else if (s_ex_sel == 5u && (edge & (EDGE_CROSS | EDGE_START))) {
                sfa_sfx(0x82);
                s_ms_sub = 0u;
                sfa_draw_modesel();
            }
        }
        return;
    }

    if (s_ms_sub == 2u) {
        /* ACHIEVEMENTS native page */
        if (edge & (EDGE_TRI | EDGE_CIR)) {
            sfa_sfx(0x32);
            if (s_ach_direct) {
                s_ms_sub = 0u;
                sfa_draw_modesel();
            } else {
                s_ms_sub = 1u;
                sfa_draw_ex_page();
            }
            return;
        }
        if (port_ach_count == 0u) return;
        uint8_t old_sel = s_ach_sel;
        if (edge & EDGE_UP) {
            s_ach_sel = (s_ach_sel == 0u) ? (uint8_t)(port_ach_count - 1u) : (uint8_t)(s_ach_sel - 1u);
        } else if (edge & EDGE_DOWN) {
            s_ach_sel = (uint8_t)((s_ach_sel + 1u) % port_ach_count);
        } else if (edge & EDGE_LEFT) {
            s_ach_sel = (s_ach_sel >= 8u) ? (uint8_t)(s_ach_sel - 8u) : 0u;
        } else if (edge & EDGE_RIGHT) {
            s_ach_sel = (uint8_t)(s_ach_sel + 8u);
            if (s_ach_sel >= port_ach_count) s_ach_sel = (uint8_t)(port_ach_count - 1u);
        }
        if (s_ach_sel != old_sel) {
            if (s_ach_sel < s_ach_scroll) s_ach_scroll = s_ach_sel;
            if (s_ach_sel >= s_ach_scroll + 8u) s_ach_scroll = (uint8_t)(s_ach_sel - 7u);
            sfa_sfx(0x32);
            sfa_draw_ach_page();
        }
    }
}

/* ---------------- ex_ach.h port contract ---------------- */

void port_orig_putdispenv(psx_dispenv_t *env) {
    ((void (*)(psx_dispenv_t *))ORIG_PUTDISPENV)(env);
}

void port_orig_drawsync(int mode) {
    ((void (*)(int))ORIG_DRAWSYNC)(mode);
}

uint32_t port_vblank_count(void) {
    return ++s_vblanks;
}

uint16_t port_read_pad(void) {
    return (uint16_t)(~(*(volatile uint16_t *)PAD1_ADDR));
}

uint8_t port_in_native_menu(void) {
    return (s_modesel_alive > 0u) ? 1u : 0u;
}

uint8_t port_need_osd(void) {
    return 0u;
}

void port_draw_osd(int dw, int dh) {
    (void)dw; (void)dh;
}

void port_tick(uint8_t hidden_on, uint8_t inf_super_on, uint8_t ach_enabled) {
    /* Dynamically install Mode Select init + loop hooks (pure data-table writes, zero I-cache hazard) */
    if (*(volatile uint32_t *)MS_TBL_0 == MS_INIT_FN &&
        *(volatile uint32_t *)MS_TBL_1 == MS_INPUT_FN) {
        *(volatile uint32_t *)MS_TBL_0 = (uint32_t)sfa_modesel_init_hook;
        *(volatile uint32_t *)MS_TBL_1 = (uint32_t)sfa_modesel_hook;
    }
    if (s_modesel_alive > 0u) {
        s_modesel_alive--;
        if (s_modesel_alive == 0u) {
            s_ms_sub = 0u;
            s_ms_drawn = 0u;
        }
    }

    /* Native SFA1 hidden-character unlock flags (M. Bison, Akuma, Dan in Arcade, Versus & Training!) */
    uint8_t uval = hidden_on ? 1u : 0u;
    *(volatile uint8_t *)UNLOCK_BISON_ADDR = uval;
    *(volatile uint8_t *)UNLOCK_AKUMA_ADDR = uval;
    *(volatile uint8_t *)UNLOCK_DAN_ADDR   = uval;

    uint8_t demo          = *(volatile uint8_t *)DEMO_FLAG_ADDR;
    uint8_t game_active   = *(volatile uint8_t *)GAME_ACTIVE_ADDR;
    uint8_t battle_active = *(volatile uint8_t *)BATTLE_ACTIVE_ADDR;
    uint8_t training      = *(volatile uint8_t *)TRAINING_FLAG_ADDR;

    volatile uint16_t *p1_hp  = (volatile uint16_t *)P1_HP_ADDR;
    volatile uint16_t *p2_hp  = (volatile uint16_t *)P2_HP_ADDR;
    volatile uint16_t *p1_sup = (volatile uint16_t *)P1_SUP_ADDR;
    volatile uint16_t *p2_sup = (volatile uint16_t *)P2_SUP_ADDR;
    uint16_t hp1 = *p1_hp;
    uint16_t hp2 = *p2_hp;

    /* STRICT real-gameplay gate: NEVER fires during attract/demo, title, or menu! */
    int real_game   = (demo == 0u && game_active == 1u);
    int real_battle = (real_game && battle_active == 1u &&
                       hp1 <= 144u && hp2 <= 144u && (hp1 > 0u || hp2 > 0u));

    /* Native 8x8 Character Select hint when hidden characters are unlocked */
    int charsel_vis = (real_game && battle_active == 0u && training == 0u &&
                       *(volatile uint32_t *)SEL_SIG_ADDR == SEL_SIG_VAL &&
                       *(volatile uint32_t *)SEL_HCNT_ADDR > 0u &&
                       *(volatile uint16_t *)(SFA_TILEMAP_ADDR + (12u * 48u + 15u) * 2u) != 0u);
    if (hidden_on && charsel_vis) {
        if (!s_hint_drawn) {
            sfa_draw_str(SFA_TXT_8X8_FN, 27, 15, "DOWN ON ?: BISON/AKUMA/DAN", PAL_GOLD);
            s_hint_drawn = 1u;
        }
    } else {
        s_hint_drawn = 0u;
    }

    if (inf_super_on && real_battle) {
        *p1_sup = 144u;
        *p2_sup = 144u;
    }

    /* Achievements: strictly gated on real non-training battle (ZERO attract/demo unlocks!) */
    if (!ach_enabled || !real_battle || training != 0u) {
        s_in_round = 0u;
        s_prev_p2_hp = hp2;
        return;
    }

    if (hp1 == 144u && hp2 == 144u) s_in_round = 1u;

    if (s_in_round) {
        if (hp2 < s_prev_p2_hp && s_prev_p2_hp <= 144u) ex_ach_unlock(0);
        if (*p1_sup >= 144u) ex_ach_unlock(1);
        if (hp2 <= 94u) ex_ach_unlock(2);
        if (hp2 == 0u && s_prev_p2_hp > 0u && hp1 > 0u) {
            s_in_round = 0u;
            ex_ach_unlock(3);
            if (hp1 == 144u) ex_ach_unlock(4);
            if (hp1 < 25u)   ex_ach_unlock(5);
            uint8_t cid = *(volatile uint8_t *)P1_CHR_ADDR;
            static const uint8_t cmap[][2] = {
                {0,6},{1,7},{4,8},{3,9},{7,10},{8,11},
                {5,12},{9,13},{11,14},{2,15},{10,16},{12,17}
            };
            for (unsigned i = 0; i < sizeof(cmap)/2; i++) {
                if (cmap[i][0] == cid) { ex_ach_unlock(cmap[i][1]); break; }
            }
        }
    }
    s_prev_p2_hp = hp2;
}
