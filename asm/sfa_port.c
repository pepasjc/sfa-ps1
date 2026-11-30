/* sfa_port.c: Street Fighter Alpha 1 (PS1, SLUS_001.97) EX Options + Built-in Achievements port. */
#include "ex_ach.h"

#define ORIG_PUTDISPENV    0x8013A660u
#define ORIG_DRAWSYNC      0x80139E94u
#define SFA_SFX_FN         0x80148DCCu
#define PAD1_ADDR          0x8019279Eu  /* raw InitPAD buffer (~pad1, exact PAD_* bit order!) */

/* Verified SFA1 battle & mode state addresses (SLUS_001.97) */
#define DEMO_FLAG_ADDR     0x8018705Du  /* 0 = real gameplay, 1 = attract/demo/title/menu */
#define GAME_ACTIVE_ADDR   0x80187085u  /* 1 = active game mode (Arcade/Versus/Training/Dramatic) */
#define BATTLE_ACTIVE_ADDR 0x8018708Au  /* 1 = in active battle (0 in attract/menu/charsel) */
#define TRAINING_FLAG_ADDR 0x8018709Cu  /* 1 = Training Mode */
#define P1_HP_ADDR         0x8018710Cu
#define P2_HP_ADDR         0x801873D4u
#define P1_SUP_ADDR        0x8018717Eu
#define P2_SUP_ADDR        0x80187446u
#define P1_CHR_ADDR        0x80187162u  /* real P1 character ID (0=Ryu..9=Rose,10=Bison,11=Akuma,12=Dan) */

/* Mode Select overlay (DEMO.BIN) state table & helpers */
#define MS_TBL_0           0x800F79B4u  /* state 0: 0x800EE9F4 (init) */
#define MS_TBL_1           0x800F79B8u  /* state 1: 0x800EEA68 (active input loop) */
#define MS_INIT_FN         0x800EE9F4u
#define MS_INPUT_FN        0x800EEA68u
#define MS_REDRAW_FN       0x800EF238u  /* redraw(sel): 0..5 highlights row, 0xFF unhighlights all */
#define MS_CURSOR_ADDR     0x80102354u  /* native Mode Select cursor (0..5) */
#define MS_P1_EDGE_ADDR    0x8018F12Au  /* SFA1 edge-triggered pad: 0x1000=UP, 0x4000=DN, 0x0840=ST|X */
#define MS_P2_EDGE_ADDR    0x8018F136u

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

/* Mode Select integration state */
static uint8_t  s_modesel_alive;  /* >0 while Mode Select screen is active */
static uint8_t  s_ex_cursor;      /* 0 = native 0..5, 1 = EX OPTIONS, 2 = ACHIEVEMENTS */
static uint8_t  s_close_guard;    /* cooldown frames after closing EX/ACH overlay */

/* Safe SELECT-only hidden character state (never hijacks L1/R1!) */
static uint8_t  s_hidden_pick;    /* 0 = OFF, 1 = AKUMA (11), 2 = M.BISON (10), 3 = DAN (12) */
static uint8_t  s_sel_prev;       /* previous PAD_SELECT state for rising-edge detection */
static uint8_t  s_in_charsel;     /* 1 while on Character Select */

static void sfa_sfx(int id) {
    ((void (*)(int, int, int))SFA_SFX_FN)(0, id, 0);
}

static void sfa_modesel_redraw(int sel) {
    ((void (*)(int))MS_REDRAW_FN)(sel);
}

static void sfa_modesel_hook(void) {
    s_modesel_alive = 2u;

    if (ex_ach_is_open()) {
        s_close_guard = 6u;
        return;
    }
    if (s_close_guard > 0u) {
        s_close_guard--;
        return;
    }

    uint16_t edge = (uint16_t)(*(volatile uint16_t *)MS_P1_EDGE_ADDR |
                               *(volatile uint16_t *)MS_P2_EDGE_ADDR);
    volatile uint8_t *cur = (volatile uint8_t *)MS_CURSOR_ADDR;

    if (s_ex_cursor == 0u) {
        if ((edge & 0x4000u) && *cur == 2u) {
            /* DOWN from TRAINING MODE -> ACHIEVEMENTS */
            s_ex_cursor = 2u;
            sfa_modesel_redraw(0xFF);
            sfa_sfx(0x32);
            return;
        }
        if ((edge & 0x1000u) && *cur == 4u) {
            /* UP from OPTION -> EX OPTIONS */
            s_ex_cursor = 1u;
            sfa_modesel_redraw(0xFF);
            sfa_sfx(0x32);
            return;
        }
        ((void (*)(void))MS_INPUT_FN)();
        return;
    }

    /* Cursor is on ACHIEVEMENTS (2) or EX OPTIONS (1) */
    if (edge & 0x0840u) {
        /* START or CROSS -> open ACHIEVEMENTS (2) or EX OPTIONS (1) directly */
        sfa_sfx(0x82);
        ex_ach_open(s_ex_cursor);
        return;
    }
    if (edge & 0x4000u) {
        if (s_ex_cursor == 2u) {
            /* DOWN from ACHIEVEMENTS -> EX OPTIONS */
            s_ex_cursor = 1u;
            sfa_sfx(0x32);
        } else {
            /* DOWN from EX OPTIONS -> OPTION */
            s_ex_cursor = 0u;
            *cur = 4u;
            sfa_modesel_redraw(4);
            sfa_sfx(0x32);
        }
    } else if (edge & 0x1000u) {
        if (s_ex_cursor == 1u) {
            /* UP from EX OPTIONS -> ACHIEVEMENTS */
            s_ex_cursor = 2u;
            sfa_sfx(0x32);
        } else {
            /* UP from ACHIEVEMENTS -> TRAINING MODE */
            s_ex_cursor = 0u;
            *cur = 2u;
            sfa_modesel_redraw(2);
            sfa_sfx(0x32);
        }
    }
}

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

uint8_t port_need_osd(void) {
    return (s_modesel_alive > 0u) || (s_in_charsel && s_hidden_pick != 0u);
}

void port_draw_osd(int dw, int dh) {
    (void)dh;
    if (s_modesel_alive > 0u) {
        /* Draw ACHIEVEMENTS & EX OPTIONS in the gap between TRAINING MODE and OPTION */
        int cx = dw / 2 - 16;  /* align horizontally with SFA1 native Mode Select rows */
        int x_ach = cx - 36;   /* "ACHIEVEMENTS" = 12 chars * 6px = 72px */
        int x_ex  = cx - 30;   /* "EX OPTIONS"   = 10 chars * 6px = 60px */
        int y_ach = 135;       /* gap is y=129..161: 6px top, 8px row, 5px mid, 8px row, 6px bot */
        int y_ex  = 148;

        uint32_t c_ach = (s_ex_cursor == 2u) ? 0x30C8FFu : 0xB8B8C8u;
        uint32_t c_ex  = (s_ex_cursor == 1u) ? 0x30C8FFu : 0xB8B8C8u;

        if (s_ex_cursor == 2u) {
            osd_text(x_ach - 12, y_ach, ">", 0x40F0FFu);
            osd_text(x_ach + 78, y_ach, "<", 0x40F0FFu);
        }
        if (s_ex_cursor == 1u) {
            osd_text(x_ex - 12, y_ex, ">", 0x40F0FFu);
            osd_text(x_ex + 66, y_ex, "<", 0x40F0FFu);
        }
        osd_text(x_ach, y_ach, "ACHIEVEMENTS", c_ach);
        osd_text(x_ex,  y_ex,  "EX OPTIONS",   c_ex);
    } else if (s_in_charsel && s_hidden_pick != 0u) {
        static const char *const hnames[4] = {
            "", "HIDDEN: AKUMA (SEL)", "HIDDEN: M.BISON (SEL)", "HIDDEN: DAN (SEL)"
        };
        int bx = (dw - 144) / 2;
        if (bx < 4) bx = 4;
        osd_box(bx, 6, 144, 13, 0x30D0FFu);
        osd_text(bx + 8, 9, hnames[s_hidden_pick], 0x40F0FFu);
    }
}

void port_tick(uint8_t hidden_on, uint8_t inf_super_on, uint8_t ach_enabled) {
    /* Dynamically install Mode Select hook whenever DEMO.BIN is loaded */
    if (*(volatile uint32_t *)MS_TBL_0 == MS_INIT_FN &&
        *(volatile uint32_t *)MS_TBL_1 == MS_INPUT_FN) {
        *(volatile uint32_t *)MS_TBL_1 = (uint32_t)sfa_modesel_hook;
    }
    if (s_modesel_alive > 0u) {
        s_modesel_alive--;
        if (s_modesel_alive == 0u) s_ex_cursor = 0u;
    }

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
    s_in_charsel = (uint8_t)(real_game && battle_active == 0u);

    /* Safe SELECT-only hidden characters on Character Select (NO L1/R1 hijacking!) */
    if (hidden_on && s_in_charsel && !ex_ach_is_open()) {
        uint8_t sel_now = (uint8_t)((port_read_pad() & PAD_SELECT) != 0u);
        if (sel_now && !s_sel_prev) {
            s_hidden_pick = (uint8_t)((s_hidden_pick + 1u) & 3u);
        }
        s_sel_prev = sel_now;
        if (s_hidden_pick != 0u) {
            static const uint8_t hids[4] = { 0u, 2u, 10u, 12u }; /* Akuma=2, M.Bison=10, Dan=12 */
            *(volatile uint8_t *)P1_CHR_ADDR = hids[s_hidden_pick];
        }
    } else {
        s_sel_prev = 0u;
        if (!s_in_charsel) s_hidden_pick = 0u;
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
                {0,6},{1,7},{4,8},{3,9},{5,10},{8,11},
                {7,12},{9,13},{11,14},{2,15},{10,16},{12,17}
            };
            for (unsigned i = 0; i < sizeof(cmap)/2; i++) {
                if (cmap[i][0] == cid) { ex_ach_unlock(cmap[i][1]); break; }
            }
        }
    }
    s_prev_p2_hp = hp2;
}
