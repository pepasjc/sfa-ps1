/* sfa_port.c: Street Fighter Alpha 1 (PS1, SLUS_001.97) EX Options + Built-in Achievements port. */
#include "ex_ach.h"

#define ORIG_PUTDISPENV 0x8013A660u
#define ORIG_DRAWSYNC   0x80139E94u
#define PAD1_ADDR       0x8019279Eu  /* raw InitPAD buffer (~pad1, exact PAD_* bit order!) */
#define P1_HP_ADDR      0x8018710Cu
#define P2_HP_ADDR      0x801873D4u
#define P1_SUP_ADDR     0x8018717Eu
#define P2_SUP_ADDR     0x80187446u
#define P1_CHR_ADDR     0x801870F8u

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

void port_tick(uint8_t hidden_on, uint8_t inf_super_on, uint8_t ach_enabled) {
    volatile uint16_t *p1_hp  = (volatile uint16_t *)P1_HP_ADDR;
    volatile uint16_t *p2_hp  = (volatile uint16_t *)P2_HP_ADDR;
    volatile uint16_t *p1_sup = (volatile uint16_t *)P1_SUP_ADDR;
    volatile uint16_t *p2_sup = (volatile uint16_t *)P2_SUP_ADDR;
    uint16_t hp1 = *p1_hp;
    uint16_t hp2 = *p2_hp;
    int in_battle = (hp1 <= 144u && hp2 <= 144u && (hp1 > 0u || hp2 > 0u));

    /* Hidden Characters: hold SELECT=Akuma, L1=M.Bison, R1=Dan on char select */
    if (hidden_on && !in_battle) {
        uint16_t p = port_read_pad();
        if (p & PAD_SELECT)     *(volatile uint8_t *)P1_CHR_ADDR = 10u;
        else if (p & PAD_L1)    *(volatile uint8_t *)P1_CHR_ADDR = 9u;
        else if (p & PAD_R1)    *(volatile uint8_t *)P1_CHR_ADDR = 11u;
    }

    if (inf_super_on && in_battle) {
        *p1_sup = 144u;
        *p2_sup = 144u;
    }

    if (!ach_enabled || !in_battle) {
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
                {0,6},{1,7},{2,8},{12,8},{3,9},{4,10},{5,11},
                {7,12},{8,13},{13,14},{10,15},{9,16},{11,17}
            };
            for (unsigned i = 0; i < sizeof(cmap)/2; i++) {
                if (cmap[i][0] == cid) { ex_ach_unlock(cmap[i][1]); break; }
            }
        }
    }
    s_prev_p2_hp = hp2;
}
