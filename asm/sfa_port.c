/* sfa_port.c: Street Fighter Alpha 1 (PS1, SLUS_001.97) EX Options + Built-in Achievements port.
 * Uses SFA1's own native Capcom tilemap font renderers (16x16 brush, 8x16 option, 8x8 arcade)
 * for MODE SELECT, EX OPTIONS, ACHIEVEMENTS, and lightweight zero-DrawSync in-battle popups!
 */
#include "ex_ach.h"
/* psx_osd.h already provides stdint typedefs (unsigned int vs gcc's long unsigned int) */
#ifndef _GCC_STDINT_H
#define _GCC_STDINT_H
#endif
#ifndef _STDINT_H
#define _STDINT_H
#endif
#include "psx_ram8.h"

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

/* ---------------- 8 MB RAM Probe & 6 MB CD File Cache (0x80200000..0x807FFFFF) ---------------- */
#define STATIC_EXE_CODE_VA ORIG_DRAWSYNC /* Permanent unmodified SLUS_001.97 code (32 words) */

#define SFA_FTBL_ADDR      0x80156E8Cu  /* 430 entries x 12 B: { lba, size, first4 } */
#define SFA_FTBL_CNT       430u
#define SFA_CD_NOP_FN      0x80147CD0u  /* uint8_t(void): CdControlB(CdlNop) -> status */
#define SFA_CD_CMD_FN      0x80148B98u  /* int(int cmd, void *p, void *r): retry wrapper */
#define SFA_CD_MIX_FN      0x80148848u  /* void(int vol): set CD-DA mix volume */
#define SFA_CD_RCB_FN      0x80136A04u  /* uint32_t(uint32_t cb): CdReadyCallback */

#define SFA_CD_FILE_ID     0x801666ECu
#define SFA_CD_LBA         0x801666F0u
#define SFA_CD_DST         0x801666F4u
#define SFA_CD_REM         0x801666FCu
#define SFA_CD_CUR_PTR     0x80166700u
#define SFA_CD_EXP_FIRST4  0x80166704u
#define SFA_CD_STATUS      0x80166708u  /* 0 = idle/start, 1 = reading, 2 = done */
#define SFA_CD_MODE        0x8016670Cu  /* 1 = data, 3 = CD-DA */
#define SFA_CD_SHELL_ERR   0x80166724u
#define SFA_CD_CDDA_STATE  0x80166730u
#define SFA_CD_LAST_WORD   0x801666BCu
#define SFA_CD_BGM_PLAYING 0x80187754u
#define SFA_CD_FILE_SIZE   0x8018ADA4u

#define RAM8_HDR_VA        0x80200000u
#define RAM8_HDR_SIZE      0x00002000u /* 8 KB metadata header */
#define RAM8_RAW_SLOT0_VA  0x80202000u /* 1,245,184 B (max fighter PL09 = 1,232,128 B) */
#define RAM8_RAW_SLOT1_VA  0x80332000u /* 1,245,184 B */
#define RAM8_RAW_SLOT_SIZE 0x00130000u
#define RAM8_PIN_VA        0x80462000u /* 2,195,456 B pinned hot common files (NEVER evicted) */
#define RAM8_PIN_SIZE      0x00218000u
#define RAM8_DYN_VA        0x8067A000u /* 1,466,368 B dynamic ring/LRU cache (fighters + stages) */
#define RAM8_DYN_SIZE      0x00166000u
#define RAM8_ARENA_END     0x807E0000u /* 128 KB safety margin below 8 MB BIOS stack */
#define RAM8_MAGIC         0x53464138u /* 'SFA8' */
#define RAM8_RAW_MAGIC     0x52415738u /* '8WAR' */
#define RAM8_DSM_MAGIC     0x314D5344u /* 'DSM1' */
#define RAM8_MAX_SLOTS     128u
#define RAM8_MAX_FILE      0x140000u   /* never cache files > 1.25 MB (e.g. STR video) */
#define RAM8_FLAG_PIN      1u

#ifndef SFA_DSM_DEC_VA
#define SFA_DSM_DEC_VA     0x801D4000u
#endif

typedef void (*dsm_dec_fn)(const uint8_t *stream, uint8_t *dst, uint32_t nbytes, const uint8_t *model);

typedef struct {
    uint32_t lba;
    uint32_t size;
    uint32_t first4;
} sfa_ftbl_t;

typedef struct {
    uint32_t lba;        /* ISO LBA key (0 = empty) */
    uint32_t size;       /* exact byte size */
    uint32_t base_va;    /* RAM8_RAW_SLOT0_VA or RAM8_RAW_SLOT1_VA */
    uint32_t used_bytes; /* n_tiles * 128 */
    uint32_t last_dst;   /* lower-RAM CHR load address */
    uint32_t last_end;   /* lower-RAM CHR end address */
    uint32_t use_seq;    /* LRU sequence counter */
    uint32_t n_tiles;    /* total pre-decoded 128B tiles */
} ram8_raw_bank_t; /* 32 B */

typedef struct {
    uint32_t lba;       /* ISO LBA key (0 = empty) */
    uint32_t size;      /* exact byte size from file table */
    uint32_t first4;    /* expected first 4 bytes */
    uint32_t cksum;     /* 32-bit word checksum */
    uint32_t va;        /* absolute upper-RAM VA (4B aligned) */
    uint32_t alloc_len; /* 4B-aligned byte length */
    uint32_t seq;       /* monotonic insert/access sequence */
    uint32_t flags;     /* bit 0: pinned (never evicted) */
} ram8_slot_t; /* 32 B * 128 = 4096 B */

typedef struct {
    uint32_t magic;         /* +0x00: RAM8_MAGIC ('SFA8') */
    uint32_t pin_head;      /* +0x04: bump cursor in Pinned Zone [0..RAM8_PIN_SIZE) */
    uint32_t dyn_head;      /* +0x08: ring cursor in Dynamic Zone [0..RAM8_DYN_SIZE) */
    uint32_t seq;           /* +0x0C: monotonic sequence counter */
    uint32_t hits;          /* +0x10: total CD cache hits */
    uint32_t misses;        /* +0x14: total CD cache misses stored */
    uint32_t evictions;     /* +0x18: evicted dynamic slots */
    uint32_t cksum_fail;    /* +0x1C: checksum verification failures (must stay 0!) */
    uint32_t raw_hits;      /* +0x20: '8WAR' fast raw sprite blits (incremented by sfa_dsm.S) */
    uint32_t reserved_24;   /* +0x24: reserved */
    uint32_t raw_decodes;   /* +0x28: fighter CHRs freshly pre-decoded to raw */
    uint32_t raw_reuses;    /* +0x2C: fighter CHRs reused from raw slot (0 tile decodes!) */
    uint32_t raw_tiles_dec; /* +0x30: total 128B tiles pre-decoded into upper RAM */
    uint32_t bytes_hit;     /* +0x34: total CD bytes served from 8 MB RAM */
    uint32_t pin_hits;      /* +0x38: CD hits served from Pinned Zone */
    uint32_t dyn_hits;      /* +0x3C: CD hits served from Dynamic Zone */
    ram8_raw_bank_t raw_banks[2];
    ram8_slot_t     slots[RAM8_MAX_SLOTS];
} ram8_hdr_t; /* 64 + 64 + 4096 = 4224 B <= 8192 B */

/* Native SFA1 Mode Select / Option / Battle 8x8 palette attributes */
#define PAL_GOLD           0x0000u      /* bright gold (selected item / popup header) */
#define PAL_SILVER         0x0800u      /* crisp silver-white (unselected / popup title) */
#define PAL_GREEN          0x2000u      /* bright Capcom green (headers / unlocked) */
#define PAL_YELLOW         0xC800u      /* bright yellow-cyan (descriptions / totals) */
#define PAL_GRAY           0xF800u      /* muted dark gray (inactive / disabled / locked) */

/* Verified SFA1 battle, mode & Arcade progression addresses (SLUS_001.97) */
#define DEMO_FLAG_ADDR     0x8018705Du  /* 0 = real gameplay, 1 = attract/demo/title/menu */
#define GAME_ACTIVE_ADDR   0x80187085u  /* 1 = active game mode (Arcade/Versus/Training) */
#define BATTLE_ACTIVE_ADDR 0x8018708Au  /* 1 = 1P vs CPU battle, 3 = 1P vs 2P battle, 0 = none */
#define VERSUS_FLAG_ADDR   0x80187098u  /* 1 = Versus Mode, 0 = Arcade/Training */
#define TRAINING_FLAG_ADDR 0x8018709Cu  /* 1 = Training Mode */
#define P1_HP_ADDR         0x8018710Cu  /* int16_t: 144 full, <= 0 (-1 overkill) on KO */
#define P2_HP_ADDR         0x801873D4u
#define P1_CHR_ADDR        0x80187162u  /* 0=Ryu,1=Ken,2=Akuma,3=Charlie,4=Chun,5=Guy,6=Sodom,7=Adon,8=Birdie,9=Rose,10=Bison,11=Sagat,12=Dan */
#define P2_CHR_ADDR        0x8018742Au
#define P1_SCORE_ADDR      0x80187170u  /* uint32_t binary Arcade score */
#define P1_SUP_ADDR        0x8018717Eu  /* uint16_t Super gauge (0..144; 48/96/144 = Lv1/2/3) */
#define P2_SUP_ADDR        0x80187446u
#define P1_ROUNDS_ADDR     0x80187186u  /* uint8_t P1 rounds won in current match */
#define P2_ROUNDS_ADDR     0x8018744Eu  /* uint8_t P2 rounds won in current match */
#define P1_COMBO_ADDR      0x801871FAu  /* uint8_t live P1 combo hit counter */
#define P1_SUPER_KO_ADDR   0x80187233u  /* uint8_t 1 on P1 Super Combo Finish KO */
#define P1_SUPER_LV_ADDR   0x80187261u  /* uint8_t Super Combo level (0=Lv1, 1=Lv2, 2=Lv3) */
#define ARC_STAGE_ADDR     0x8019429Eu  /* uint16_t Arcade stage (0..7 = Stages 1..8; 8 = Clear!) */
#define OVL_SIG_ADDR       0x801DCE00u  /* Overlay load base (SELECT / ENDING / RANK / BACKUP) */
#define OVL_ENDING_SIG     0x801DDF14u  /* Unique first word of BIN/ENDING.BIN */

/* Native SFA1 scratchpad hidden-character unlock flags (checked by BIN/SELECT.BIN!) */
#define UNLOCK_BISON_ADDR  0x1F800240u
#define UNLOCK_AKUMA_ADDR  0x1F800241u
#define UNLOCK_DAN_ADDR    0x1F800242u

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

/* P1 battle callout tilemap signatures on row 8 ("ALPHA COUNTER" at cols 1..13) */
#define TM_P1_R8_C1        (SFA_TILEMAP_ADDR + (8u * 48u + 1u) * 2u)
#define TM_P1_R8_C2        (SFA_TILEMAP_ADDR + (8u * 48u + 2u) * 2u)
#define TM_P1_R8_C7        (SFA_TILEMAP_ADDR + (8u * 48u + 7u) * 2u)

const char port_game_title[] = "SFA1 FAST-LOAD";
const char port_card_file[]  = "bu00:BASLUS-00197ACH";
const char port_card_title[] = "SFA1 ACHIEVEMENTS";
const uint16_t port_card_pal4[4] = { 0x0000u, 0x033Fu, 0x6BFFu, 0x2108u };
const uint8_t port_card_icon_2bpp[64] = {
    0x00u, 0x00u, 0x00u, 0x00u, 0x50u, 0x55u, 0x55u, 0x05u, 0x94u, 0x55u, 0x55u, 0x15u, 0x45u, 0x56u, 0x55u, 0x51u,
    0x41u, 0x56u, 0x55u, 0x41u, 0x41u, 0x56u, 0x55u, 0x41u, 0x14u, 0x59u, 0x55u, 0x14u, 0x40u, 0x59u, 0x55u, 0x01u,
    0x00u, 0x55u, 0x55u, 0x00u, 0x00u, 0x54u, 0x15u, 0x00u, 0x00u, 0x50u, 0x05u, 0x00u, 0x00u, 0x70u, 0x0Du, 0x00u,
    0x00u, 0x5Cu, 0x35u, 0x00u, 0x00u, 0xFFu, 0xFFu, 0x00u, 0xC0u, 0xFFu, 0xFFu, 0x03u, 0xC0u, 0xFFu, 0xFFu, 0x03u,
};

/* 30-Achievement RetroAchievements SFA1 Arcade-Grade Set (400 Points total) */
const ach_def_t port_achs[] = {
    /* Combat, Combos & Mechanics (0..9: 120P) */
    { "FIRST ATTACK",        "LAND THE FIRST HIT OF A ROUND",        5  },
    { "ALPHA COUNTER",       "PERFORM AN ALPHA COUNTER",             5  },
    { "5-HIT CHAIN COMBO",   "LAND A 5-HIT COMBO IN BATTLE",        10  },
    { "10-HIT ALPHA COMBO",  "LAND A 10-HIT COMBO IN BATTLE",       15  },
    { "SUPER COMBO FINISH",  "KO AN OPPONENT WITH A SUPER COMBO",   10  },
    { "LV3 SUPER FINISH",    "KO WITH A LV3 SUPER COMBO",           15  },
    { "PERFECT VICTORY",     "WIN A ROUND WITH FULL 144 HP",        10  },
    { "CLUTCH COMEBACK",     "WIN A ROUND WITH UNDER 20 HP",        15  },
    { "STRAIGHT VICTORY",    "WIN AN ARCADE MATCH 2-0",             10  },
    { "DOUBLE PERFECT",      "WIN AN ARCADE MATCH WITH 2 PERFECTS", 25  },
    /* Arcade Milestones, Bosses & Mastery (10..16: 135P) */
    { "RISING CHALLENGER",   "SCORE 500,000 PTS IN ARCADE",          5  },
    { "ALPHA FIGHTER",       "SCORE 1,000,000 PTS IN ARCADE",       15  },
    { "WARRIOR'S DREAM",     "REACH STAGE 5 IN ARCADE MODE",        10  },
    { "PSYCHO FALL",         "DEFEAT M. BISON IN ARCADE MODE",      15  },
    { "SATSUI NO HADO",      "DEFEAT SECRET CHALLENGER AKUMA",      25  },
    { "ARCADE CHAMPION",     "CLEAR ARCADE MODE WITH ANY FIGHTER",  15  },
    { "TRUE ALPHA MASTER",   "CLEAR ARCADE MODE WITH NO CONTINUES", 50  },
    /* All 13 Character Arcade Clears (17..29: 145P) */
    { "WANDERING WARRIOR",   "CLEAR ARCADE MODE AS RYU",            10  },
    { "GOODBYE!",            "CLEAR ARCADE MODE AS KEN",            10  },
    { "FATHER!",             "CLEAR ARCADE MODE AS CHUN-LI",        10  },
    { "SHADOWLAW'S DEMISE",  "CLEAR ARCADE MODE AS CHARLIE",        10  },
    { "BUSHIN MASTER",       "CLEAR ARCADE MODE AS GUY",            10  },
    { "AMERICAN DREAM",      "CLEAR ARCADE MODE AS SODOM",          10  },
    { "JAGUAR'S FANG",       "CLEAR ARCADE MODE AS ADON",           10  },
    { "CHAIN GANG",          "CLEAR ARCADE MODE AS BIRDIE",         10  },
    { "SOUL ILLUSION",       "CLEAR ARCADE MODE AS ROSE",           10  },
    { "EMPEROR'S PRIDE",     "CLEAR ARCADE MODE AS SAGAT",          10  },
    { "MASTER OF THE FIST",  "CLEAR ARCADE MODE AS AKUMA",          15  },
    { "PSYCHO CONQUEROR",    "CLEAR ARCADE MODE AS M. BISON",       15  },
    { "SAIKYO CHAMPION",     "CLEAR ARCADE MODE AS DAN",            15  },
};
const uint8_t port_ach_count = (uint8_t)(sizeof(port_achs) / sizeof(port_achs[0]));

static uint32_t s_vblanks;
static int16_t  s_prev_p2_hp;
static uint8_t  s_in_round;
static uint8_t  s_prev_p1_rounds;
static uint8_t  s_prev_p2_rounds;
static uint8_t  s_match_perfects;
static uint8_t  s_prev_bact;
static uint8_t  s_last_p2_chr;
static uint16_t s_prev_stage;
static uint8_t  s_arc_run_ok;
static uint8_t  s_arc_clear_pend;
static uint8_t  s_arc_clear_wait;
static uint8_t  s_arc_cleared;

/* Native Mode Select + EX Options + Achievements UI state */
static uint8_t  s_modesel_alive;  /* >0 while Mode Select screen is active */
static uint8_t  s_ms_sub;         /* 0 = MODE SELECT, 1 = EX OPTIONS, 2 = ACHIEVEMENTS */
static uint8_t  s_ms_sel;         /* 0..6 on MODE SELECT */
static uint8_t  s_ms_drawn;       /* 1 once our 7-row MODE SELECT has been drawn */
static uint8_t  s_ms_vs_dis;      /* cached VERSUS MODE disabled flag */
static uint8_t  s_ex_sel;         /* 0..4 on EX OPTIONS */
static uint8_t  s_ach_sel;        /* 0..port_ach_count-1 on ACHIEVEMENTS */
static uint8_t  s_ach_scroll;     /* top visible row on ACHIEVEMENTS */
static uint8_t  s_last_mc_st;     /* redraw EX/Ach page if hot-swapped MC changes status */
static uint8_t  s_ms_frames;      /* frames Mode Select has been visible (let fade-in finish before mc_load) */

/* Native 8x8 tilemap popup tracking (zero DrawSync, zero GP0 PIO!) */
static uint8_t  s_pop_drawn;
static uint8_t  s_pop_row;
static uint8_t  s_pop_c1, s_pop_l1;
static uint8_t  s_pop_c2, s_pop_l2;

/* 8 MB RAM probe + pending CD cache capture state (all below 2 MB, zeroed at boot) */
static uint8_t  s_ram8_state;      /* 0 = unprobed, 1 = 2 MB, 2 = 8 MB */
static uint8_t  s_ram8_inited;     /* 0 = upper RAM not yet invalidated this boot */
static uint8_t  s_pend_valid;      /* 1 = CD miss in flight, capture on cd_is_done */
static volatile uint32_t s_ram8_probe_word;
static uint32_t s_pend_fid;
static uint32_t s_pend_lba;
static uint32_t s_pend_sz;
static uint32_t s_pend_first4;
static uint32_t s_pend_dst;
static uint32_t s_hooks_keep;

/* ---------------- Non-Invasive 8 MB RAM Probe, Raw Tile Engine & Pinned/LRU CD Cache ---------------- */

static uint8_t psx_has_8mb(void) {
    if (s_ram8_state != 0u) return (s_ram8_state == 2u) ? 1u : 0u;
    int ok = psx_probe_8mb_default(&s_ram8_probe_word);
    s_ram8_state = ok ? 2u : 1u;
    return ok ? 1u : 0u;
}

static ram8_hdr_t *ram8_get_hdr(void) {
    ram8_hdr_t *hdr = (ram8_hdr_t *)RAM8_HDR_VA;
    if (!s_ram8_inited) {
        /* Unconditionally clear 8 KB upper-RAM header on first boot so stale MiSTer/emu RAM is invalidated */
        volatile uint32_t *p = (volatile uint32_t *)RAM8_HDR_VA;
        for (uint32_t i = 0; i < (RAM8_HDR_SIZE >> 2); i++) p[i] = 0u;
        hdr->magic = RAM8_MAGIC;
        hdr->raw_banks[0].base_va = RAM8_RAW_SLOT0_VA;
        hdr->raw_banks[1].base_va = RAM8_RAW_SLOT1_VA;
        s_ram8_inited = 1u;
    }
    return hdr;
}

/* Hot CharSel + Battle Common files: pinned permanently in RAM8_PIN_VA (never evicted!) */
static uint8_t ram8_is_pin_fid(uint32_t fid) {
    switch (fid) {
        case 18u:  /* BIN/DEMO.BIN */
        case 38u:  /* BIN/SELECT.BIN */
        case 50u:  /* S00/COMMON.S00 */
        case 82u:  /* S00/ZERO.SEP */
        case 96u:  /* CHAR/EFCT.COL */
        case 97u:  /* CHAR/EFCT.PAT */
        case 98u:  /* CHAR/EFCT.PIX */
        case 218u: /* CHAR/P_SELECT.COL */
        case 301u: /* CHAR/SELECT.PAT */
        case 302u: /* CHAR/SELECT.PIX */
        case 303u: /* CHAR/SELECT2.BPF */
        case 305u: /* CHAR/SELECT2.MAP */
        case 307u: /* CHAR/SELECTUS.BPF */
        case 308u: /* CHAR/SELECTUS.MAP */
        case 309u: /* CHAR/SEL_PL.PAC */
        case 310u: /* CHAR/SHADOW.PAT */
        case 311u: /* CHAR/SHADOW.PIX */
        case 312u: /* CHAR/SIGN.PAC */
        case 313u: /* CHAR/SIGN.PI3 */
        case 417u: /* CHAR/VSSELECT.BPF */
        case 418u: /* CHAR/VSSELECT.MAP */
        case 419u: /* CHAR/V_SELECT.COL */
            return 1u;
        default:
            return 0u;
    }
}

/* One-shot intro / ending / ranking / FMV files: skip caching so they never pollute Dynamic Zone */
static uint8_t ram8_is_skip_fid(uint32_t fid) {
    if (fid >= 61u && fid <= 66u) return 1u;   /* S00/OP_*.S00 */
    if (fid >= 258u && fid <= 296u) return 1u; /* CHAR/RANKPL*.* */
    if (fid >= 402u && fid <= 415u) return 1u; /* CHAR/U_ENDM*.PIX + U_RETRY */
    if (fid == 14u || fid == 15u || fid == 19u || fid == 103u ||
        fid == 144u || fid == 420u || fid == 421u || fid == 429u) {
        return 1u;
    }
    return 0u;
}

static uint32_t wcopy_cksum(uint32_t *dst, const uint32_t *src, uint32_t nwords) {
    uint32_t sum = 0x9E3779B9u;
    uint32_t mix = 0x85EBCA6Bu;
    while (nwords >= 4u) {
        uint32_t w0 = src[0];
        uint32_t w1 = src[1];
        uint32_t w2 = src[2];
        uint32_t w3 = src[3];
        dst[0] = w0; sum += w0; mix ^= sum;
        dst[1] = w1; sum += w1; mix ^= sum;
        dst[2] = w2; sum += w2; mix ^= sum;
        dst[3] = w3; sum += w3; mix ^= sum;
        src += 4;
        dst += 4;
        nwords -= 4u;
    }
    while (nwords > 0u) {
        uint32_t w0 = *src++;
        *dst++ = w0;
        sum += w0;
        mix ^= sum;
        nwords--;
    }
    return sum ^ ((mix << 1) | (mix >> 31));
}

static void psx_flush_cache(void) {
    /* BIOS A(44h) FlushCache(): ensures cached overlays (BIN/*.BIN) are I-cache coherent */
    __asm__ volatile (
        ".set push\n\t"
        ".set noreorder\n\t"
        "lui  $t0, 0x8000\n\t"
        "ori  $t0, $t0, 0x00A0\n\t"
        "jalr $t0\n\t"
        "ori  $t1, $zero, 0x44\n\t"
        ".set pop\n\t"
        : : : "$1","$2","$3","$4","$5","$6","$7","$8","$9","$10","$11","$12","$13","$14","$15","$24","$25","$31","memory"
    );
}

/* Pre-decode a DSM1 fighter CHR in lower RAM into one of the two 1.25 MB upper-RAM raw tile banks
 * (or reuse an already-decoded bank for rematch / mirror match / Arcade P1!), then stamp chunk
 * headers in-place with raw_ptr and mark magic = '8WAR' so sfa_dsm.S runs ZERO DSM1 decompression!
 */
static void ram8_prepare_chr(uint32_t lba, uint32_t chr_va, uint32_t sz) {
    if (sz < 4200u || (chr_va & 3u) != 0u) return;
    if (*(const volatile uint32_t *)chr_va != RAM8_DSM_MAGIC) return;

    uint32_t chunks_start = *(const volatile uint32_t *)(chr_va + 4u);
    if (chunks_start < 4172u || chunks_start >= sz || (chunks_start & 3u) != 0u) return;

    /* Pass 1: atomic bounds & total-tile pre-scan (never modifies chr_va unless 100% valid!) */
    uint32_t p = chunks_start;
    uint32_t tot_tiles = 0u;
    while (1) {
        if (p + 4u > sz) return;
        uint16_t nt = *(const uint16_t *)(chr_va + p);
        if (nt == 0xFFFFu) break;
        if (nt > 512u) return;
        uint32_t cur = p + 2u;
        for (uint32_t t = 0u; t < nt; t++) {
            if (cur >= sz) return;
            uint32_t slen = *(const uint8_t *)(chr_va + cur);
            cur += 1u + slen;
            if (cur > sz) return;
        }
        tot_tiles += nt;
        uint32_t next_p = (cur + 3u) & ~3u;
        if (next_p < p + 8u) next_p = p + 8u;
        p = next_p;
    }
    uint32_t raw_bytes = tot_tiles << 7;
    if (tot_tiles == 0u || raw_bytes > RAM8_RAW_SLOT_SIZE) return;

    ram8_hdr_t *hdr = ram8_get_hdr();
    int bank_idx = -1;
    int reused = 0;

    /* Check if this exact fighter CHR is ALREADY pre-decoded in bank 0 or bank 1! */
    for (int k = 0; k < 2; k++) {
        ram8_raw_bank_t *b = &hdr->raw_banks[k];
        if (b->lba == lba && b->size == sz && b->n_tiles == tot_tiles) {
            bank_idx = k;
            reused = 1;
            break;
        }
    }

    if (bank_idx < 0) {
        uint32_t chr_end = chr_va + sz;
        /* Rule 1: exact lower-RAM address replacement (same fighter slot being overwritten) */
        for (int k = 0; k < 2; k++) {
            if (hdr->raw_banks[k].lba != 0u && hdr->raw_banks[k].last_dst == chr_va) {
                bank_idx = k;
                break;
            }
        }
        /* Rule 2: empty bank */
        if (bank_idx < 0) {
            for (int k = 0; k < 2; k++) {
                if (hdr->raw_banks[k].lba == 0u) {
                    bank_idx = k;
                    break;
                }
            }
        }
        /* Rule 3: lower-RAM region overlap (e.g. Arcade Stage 2 overwriting P2 buffer while P1 stays live!) */
        if (bank_idx < 0) {
            for (int k = 0; k < 2; k++) {
                ram8_raw_bank_t *b = &hdr->raw_banks[k];
                if (b->last_dst < chr_end && chr_va < b->last_end) {
                    bank_idx = k;
                    break;
                }
            }
        }
        /* Rule 4: LRU fallback */
        if (bank_idx < 0) {
            bank_idx = (hdr->raw_banks[0].use_seq <= hdr->raw_banks[1].use_seq) ? 0 : 1;
        }
    }

    ram8_raw_bank_t *bank = &hdr->raw_banks[bank_idx];
    uint32_t raw_cur = bank->base_va;
    dsm_dec_fn dec = (dsm_dec_fn)SFA_DSM_DEC_VA;

    /* Save scratchpad row ring around assembly dsm_dec calls */
    uint32_t sp_save0 = 0u, sp_save1 = 0u;
    if (!reused) {
        sp_save0 = *(volatile uint32_t *)0x1F8003F0u;
        sp_save1 = *(volatile uint32_t *)0x1F8003F4u;
    }

    /* Pass 2: decode each unique tile (if not reused) and stamp in-place raw_ptr @ chunk+4 */
    p = chunks_start;
    while (1) {
        uint16_t nt = *(const uint16_t *)(chr_va + p);
        if (nt == 0xFFFFu) break;
        uint32_t cur = p + 2u;
        uint32_t chunk_raw = raw_cur;
        for (uint32_t t = 0u; t < nt; t++) {
            uint32_t slen = *(const uint8_t *)(chr_va + cur);
            if (!reused) {
                dec((const uint8_t *)(chr_va + cur + 1u), (uint8_t *)raw_cur, 128u, (const uint8_t *)chr_va);
            }
            cur += 1u + slen;
            raw_cur += 128u;
        }
        uint32_t next_p = (cur + 3u) & ~3u;
        if (next_p < p + 8u) next_p = p + 8u;
        *(uint32_t *)(chr_va + p + 4u) = chunk_raw;
        p = next_p;
    }

    if (!reused) {
        *(volatile uint32_t *)0x1F8003F0u = sp_save0;
        *(volatile uint32_t *)0x1F8003F4u = sp_save1;
        bank->lba        = lba;
        bank->size       = sz;
        bank->used_bytes = raw_bytes;
        bank->last_dst   = chr_va;
        bank->last_end   = chr_va + sz;
        bank->n_tiles    = tot_tiles;
        hdr->raw_decodes++;
        hdr->raw_tiles_dec += tot_tiles;
    } else {
        hdr->raw_reuses++;
    }
    bank->use_seq = ++hdr->seq;

    /* Flip header magic from 'DSM1' -> '8WAR' so sfa_dsm.S takes the 32-word raw-copy fast path! */
    *(volatile uint32_t *)chr_va = RAM8_RAW_MAGIC;
}

/* Trampoline to original 0x80147F58 (executes displaced prologue instructions and jumps to 0x80147F60) */
extern void sfa_cd_read_orig(int file_id, void *dst);
__asm__(
    ".section .text.sfa_cd_read_orig,\"ax\",@progbits\n"
    ".globl sfa_cd_read_orig\n"
    ".set push\n"
    ".set noreorder\n"
    "sfa_cd_read_orig:\n"
    "  addiu $sp, $sp, -32\n"
    "  j     0x80147F60\n"
    "  sw    $s0, 16($sp)\n"
    ".set pop\n"
);

static void ram8_store(uint32_t fid, uint32_t lba, uint32_t sz, uint32_t first4, uint32_t src_va) {
    uint32_t alloc_len = (sz + 3u) & ~3u;
    if (alloc_len == 0u || alloc_len > RAM8_MAX_FILE) return;
    if ((src_va & 3u) != 0u || src_va < 0x80010000u || src_va >= 0x80200000u) return;
    if (src_va + alloc_len > 0x80200000u) return;
    if (*(const volatile uint32_t *)src_va != first4) return;
    if (ram8_is_skip_fid(fid)) return;

    ram8_hdr_t *hdr = ram8_get_hdr();
    uint8_t want_pin = ram8_is_pin_fid(fid);

    /* Never re-store an already-pinned file */
    for (uint32_t i = 0u; i < RAM8_MAX_SLOTS; i++) {
        ram8_slot_t *s = &hdr->slots[i];
        if (s->lba == lba && (s->flags & RAM8_FLAG_PIN)) return;
    }

    uint32_t target_va = 0u;
    uint32_t flags = 0u;

    if (want_pin && hdr->pin_head + alloc_len <= RAM8_PIN_SIZE) {
        target_va = RAM8_PIN_VA + hdr->pin_head;
        flags = RAM8_FLAG_PIN;
    } else {
        if (alloc_len > RAM8_DYN_SIZE) return;
        uint32_t pos = hdr->dyn_head;
        if (pos + alloc_len > RAM8_DYN_SIZE) pos = 0u;
        target_va = RAM8_DYN_VA + pos;
    }

    uint32_t a0 = target_va;
    uint32_t a1 = target_va + alloc_len;

    /* Evict any duplicate LBA or overlapping dynamic slot (NEVER evict pinned slots!) */
    int free_idx = -1;
    uint32_t oldest_seq = 0xFFFFFFFFu;
    int oldest_idx = -1;
    for (uint32_t i = 0u; i < RAM8_MAX_SLOTS; i++) {
        ram8_slot_t *s = &hdr->slots[i];
        if (s->lba == 0u) {
            if (free_idx < 0) free_idx = (int)i;
            continue;
        }
        if (s->flags & RAM8_FLAG_PIN) continue;
        uint32_t b0 = s->va;
        uint32_t b1 = b0 + s->alloc_len;
        if (s->lba == lba || (a0 < b1 && b0 < a1)) {
            s->lba = 0u;
            hdr->evictions++;
            if (free_idx < 0) free_idx = (int)i;
        } else if (s->seq < oldest_seq) {
            oldest_seq = s->seq;
            oldest_idx = (int)i;
        }
    }
    if (free_idx < 0) {
        if (oldest_idx < 0) return;
        hdr->slots[oldest_idx].lba = 0u;
        hdr->evictions++;
        free_idx = oldest_idx;
    }

    uint32_t ck = wcopy_cksum((uint32_t *)target_va, (const uint32_t *)src_va, alloc_len >> 2);

    ram8_slot_t *slot = &hdr->slots[free_idx];
    slot->lba       = lba;
    slot->size      = sz;
    slot->first4    = first4;
    slot->cksum     = ck;
    slot->va        = target_va;
    slot->alloc_len = alloc_len;
    slot->seq       = ++hdr->seq;
    slot->flags     = flags;

    if (flags & RAM8_FLAG_PIN) {
        hdr->pin_head += alloc_len;
    } else {
        hdr->dyn_head = (target_va - RAM8_DYN_VA) + alloc_len;
    }
    hdr->misses++;
}

void sfa_cd_read_hook(int file_id, void *dst) {
    s_pend_valid = 0u;

    /* 2 MB consoles: zero overhead pass-through to original loader */
    if (!psx_has_8mb()) {
        sfa_cd_read_orig(file_id, dst);
        return;
    }

    uint32_t d = (uint32_t)dst;
    uint32_t fid = (uint32_t)file_id;
    if (fid < SFA_FTBL_CNT && (d & 3u) == 0u && d >= 0x80010000u && d < 0x80200000u) {
        const sfa_ftbl_t *fe = &((const sfa_ftbl_t *)SFA_FTBL_ADDR)[fid];
        uint32_t lba    = fe->lba;
        uint32_t sz     = fe->size;
        uint32_t first4 = fe->first4;
        uint32_t alloc_len = (sz + 3u) & ~3u;

        if (lba != 0u && sz > 0u && alloc_len <= RAM8_MAX_FILE && d + alloc_len <= 0x80200000u) {
            ram8_hdr_t *hdr = ram8_get_hdr();
            for (uint32_t i = 0u; i < RAM8_MAX_SLOTS; i++) {
                ram8_slot_t *s = &hdr->slots[i];
                if (s->lba == lba && s->size == sz && s->first4 == first4 &&
                    s->alloc_len == alloc_len && (s->va & 3u) == 0u &&
                    s->va >= RAM8_PIN_VA && s->va + s->alloc_len <= RAM8_ARENA_END) {
                    const uint32_t *src8 = (const uint32_t *)s->va;
                    uint32_t ck = wcopy_cksum((uint32_t *)d, src8, alloc_len >> 2);
                    if (ck == s->cksum && *(const volatile uint32_t *)d == first4) {
                        /* Verified cache hit! Stop CD-DA cleanly if audio was playing */
                        if (*(volatile uint32_t *)SFA_CD_MODE == 3u) {
                            while (((uint8_t (*)(void))SFA_CD_NOP_FN)() & 0x40u) ;
                            ((void (*)(int))SFA_CD_MIX_FN)(0);
                            while (!((int (*)(int, void *, void *))SFA_CD_CMD_FN)(9, (void *)0, (void *)0)) ;
                            ((void (*)(uint32_t))SFA_CD_RCB_FN)(0u);
                        }
                        /* Preserve all loader completion globals faithfully */
                        *(volatile uint32_t *)SFA_CD_CDDA_STATE  = 0u;
                        *(volatile uint32_t *)SFA_CD_MODE        = 1u;
                        *(volatile uint8_t  *)SFA_CD_SHELL_ERR   = 0u;
                        *(volatile uint32_t *)SFA_CD_BGM_PLAYING = 0u;
                        *(volatile uint32_t *)SFA_CD_FILE_ID     = fid;
                        *(volatile uint32_t *)SFA_CD_LBA         = lba;
                        *(volatile uint32_t *)SFA_CD_DST         = d;
                        *(volatile uint32_t *)SFA_CD_FILE_SIZE   = sz;
                        *(volatile uint32_t *)SFA_CD_EXP_FIRST4  = first4;
                        *(volatile uint32_t *)SFA_CD_REM         = 0u;
                        *(volatile uint32_t *)SFA_CD_CUR_PTR     = d + alloc_len;
                        *(volatile uint32_t *)SFA_CD_LAST_WORD   = first4;

                        s->seq = ++hdr->seq;
                        hdr->hits++;
                        hdr->bytes_hit += sz;
                        if (s->flags & RAM8_FLAG_PIN) hdr->pin_hits++;
                        else hdr->dyn_hits++;

                        /* If this is a DSM1 fighter CHR, pre-decode/reuse raw 128B tiles in upper RAM! */
                        if (first4 == RAM8_DSM_MAGIC) {
                            ram8_prepare_chr(lba, d, sz);
                        } else {
                            psx_flush_cache();
                        }

                        *(volatile uint32_t *)SFA_CD_STATUS      = 2u; /* DONE! */
                        return;
                    }
                    /* Checksum mismatch: invalidate slot and fall through to CD read */
                    s->lba = 0u;
                    hdr->cksum_fail++;
                    break;
                }
            }
            /* Cache miss: arm capture into 8 MB cache when original CD read finishes */
            s_pend_fid    = fid;
            s_pend_lba    = lba;
            s_pend_sz     = sz;
            s_pend_first4 = first4;
            s_pend_dst    = d;
            s_pend_valid  = 1u;
        }
    }

    sfa_cd_read_orig(file_id, dst);
}

int sfa_cd_done_hook(void) {
    if (*(volatile uint32_t *)SFA_CD_STATUS != 2u) return 0;
    if (s_pend_valid) {
        s_pend_valid = 0u;
        /* Store untouched DSM1 / file bytes FIRST (before ram8_prepare_chr stamps '8WAR'!) */
        ram8_store(s_pend_fid, s_pend_lba, s_pend_sz, s_pend_first4, s_pend_dst);
        if (s_pend_first4 == RAM8_DSM_MAGIC) {
            ram8_prepare_chr(s_pend_lba, s_pend_dst, s_pend_sz);
        }
    }
    return 1;
}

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

static void sfa_clear_popup(void) {
    if (!s_pop_drawn) return;
    if (s_pop_l1 > 0u) sfa_clear(s_pop_row, s_pop_c1, s_pop_l1, 1);
    if (s_pop_l2 > 0u) sfa_clear(s_pop_row + 1, s_pop_c2, s_pop_l2, 1);
    s_pop_drawn = 0u;
}

/* BIOS A0:28 bzero stub; open/read/write/close/firstfile/_card_write reuse SLUS_001.97's own stubs */
__asm__(
    ".set push\n\t"
    ".set noreorder\n\t"
    ".globl ex_zero\n"
    "ex_zero:\n\t"
    "addiu $t2, $zero, 0xA0\n\t"
    "jr    $t2\n\t"
    "addiu $t1, $zero, 0x28\n\t"
    ".set pop\n"
);

int bios_open(const char *name, int mode)       { return ((int (*)(const char *, int))0x8013DECCu)(name, mode); }
int bios_read(int fd, void *buf, int n)         { return ((int (*)(int, void *, int))0x8013DE8Cu)(fd, buf, n); }
int bios_write(int fd, const void *buf, int n)  { return ((int (*)(int, const void *, int))0x8013DBFCu)(fd, buf, n); }
int bios_close(int fd)                          { return ((int (*)(int))0x8013DBDCu)(fd); }
void *bios_firstfile(const char *name, void *d) { return ((void *(*)(const char *, void *))0x8013DEECu)(name, d); }
int bios_card_write(int port, int sec, const void *buf) {
    return ((int (*)(int, int, const void *))0x8013DB0Cu)(port, sec, buf);
}

static void sfa_draw_mc_status(int row) {
    const char *mc = ex_mc_text();
    int len = str_len(mc);
    if (!len) return;
    int col = (48 - len) / 2;
    if (col < 2) col = 2;
    sfa_draw_str(SFA_TXT_8X8_FN, row, col, mc, (ex_mc_state() == 1u) ? PAL_GREEN : PAL_YELLOW);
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
    if (psx_has_8mb()) {
        sfa_draw_str(SFA_TXT_8X8_FN, 26, 38, "8MB RAM", PAL_GREEN);
    }
    s_ms_drawn = 1u;
}

/* ---------------- 2. Native EX OPTIONS page (5 clean rows!) ---------------- */

static void sfa_draw_ex_page(void) {
    static const char *const labels[5] = {
        "HIDDEN CHARS",
        "INFINITE SUPER",
        "ACHIEVEMENT POP",
        "FPS METER",
        "EXIT"
    };
    static const char *const descs[5] = {
        "UNLOCK M. BISON, AKUMA AND DAN",
        "MAX LV3 SUPER GAUGE (PAUSES ACH)",
        "SHOW IN-GAME ACHIEVEMENT POPUPS",
        "SHOW LIVE FRAME RATE COUNTER",
        "RETURN TO MODE SELECT"
    };
    static const uint8_t rows[5] = { 7, 10, 13, 16, 19 };

    sfa_clear(0, 0, 48, 28);
    sfa_draw_str(SFA_TXT_16X16_FN, 2, 14, "EX OPTIONS", PAL_GREEN);

    uint8_t h_on   = ex_ach_get_opt(EX_OPT_HIDDEN);
    uint8_t sup_on = ex_ach_get_opt(EX_OPT_INFSUPER);
    uint8_t pop_on = ex_ach_get_opt(EX_OPT_POPUPS);
    uint8_t fps_on = ex_ach_get_opt(EX_OPT_FPS);

    for (uint8_t i = 0; i < 5u; i++) {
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
        }
    }

    sfa_draw_mc_status(21);
    const char *d = descs[s_ex_sel];
    int dc = (48 - str_len(d)) / 2;
    if (dc < 2) dc = 2;
    sfa_draw_str(SFA_TXT_8X8_FN, 23, dc, d, PAL_YELLOW);
    sfa_draw_str(SFA_TXT_8X8_FN, 26, 8, "L/R:CHANGE   X:SELECT   TRI:BACK", PAL_GRAY);
    s_last_mc_st = ex_mc_state();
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
    sfa_draw_str(SFA_TXT_8X8_FN, 4, 25, buf, PAL_YELLOW);

    for (uint8_t r = 0; r < 7u; r++) {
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
        sfa_draw_str(SFA_TXT_8X8_FN, 20, 5, port_achs[s_ach_sel].title, PAL_YELLOW);
        sfa_draw_str(SFA_TXT_8X8_FN, 20, 34, unl ? "UNLOCKED" : "LOCKED",
                     unl ? PAL_GREEN : PAL_GRAY);
        sfa_draw_str(SFA_TXT_8X8_FN, 22, 5, port_achs[s_ach_sel].desc, PAL_SILVER);
    }

    sfa_draw_mc_status(24);
    sfa_draw_str(SFA_TXT_8X8_FN, 26, 5, "U/D:MOVE  L/R:PAGE  TRI:BACK", PAL_GRAY);
    p = osd_u32(buf, (uint32_t)(s_ach_sel + 1u));
    p = append_str(p, "/");
    osd_u32(p, port_ach_count);
    sfa_draw_str(SFA_TXT_8X8_FN, 26, 37, buf, PAL_SILVER);
    s_last_mc_st = ex_mc_state();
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
        s_pop_drawn = 0u;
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
        /* EX OPTIONS native page: 5 clean rows (0..4) */
        if (edge & (EDGE_TRI | EDGE_CIR)) {
            sfa_sfx(0x32);
            s_ms_sub = 0u;
            sfa_draw_modesel();
            return;
        }
        if (edge & EDGE_UP) {
            s_ex_sel = (s_ex_sel == 0u) ? 4u : (uint8_t)(s_ex_sel - 1u);
            sfa_sfx(0x32);
            sfa_draw_ex_page();
            return;
        }
        if (edge & EDGE_DOWN) {
            s_ex_sel = (s_ex_sel >= 4u) ? 0u : (uint8_t)(s_ex_sel + 1u);
            sfa_sfx(0x32);
            sfa_draw_ex_page();
            return;
        }
        if (edge & (EDGE_LEFT | EDGE_RIGHT | EDGE_CROSS | EDGE_START)) {
            if (s_ex_sel <= 3u) {
                ex_ach_set_opt(s_ex_sel, (uint8_t)(ex_ach_get_opt(s_ex_sel) ^ 1u));
                sfa_sfx(0x32);
                sfa_draw_ex_page();
            } else if (s_ex_sel == 4u && (edge & (EDGE_CROSS | EDGE_START))) {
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
            s_ms_sub = 0u;
            sfa_draw_modesel();
            return;
        }
        if (port_ach_count == 0u) return;
        uint8_t old_sel = s_ach_sel;
        if (edge & EDGE_UP) {
            s_ach_sel = (s_ach_sel == 0u) ? (uint8_t)(port_ach_count - 1u) : (uint8_t)(s_ach_sel - 1u);
        } else if (edge & EDGE_DOWN) {
            s_ach_sel = (uint8_t)((s_ach_sel + 1u) % port_ach_count);
        } else if (edge & EDGE_LEFT) {
            s_ach_sel = (s_ach_sel >= 7u) ? (uint8_t)(s_ach_sel - 7u) : 0u;
        } else if (edge & EDGE_RIGHT) {
            s_ach_sel = (uint8_t)(s_ach_sel + 7u);
            if (s_ach_sel >= port_ach_count) s_ach_sel = (uint8_t)(port_ach_count - 1u);
        }
        if (s_ach_sel != old_sel) {
            if (s_ach_sel < s_ach_scroll) s_ach_scroll = s_ach_sel;
            if (s_ach_sel >= s_ach_scroll + 7u) s_ach_scroll = (uint8_t)(s_ach_sel - 6u);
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

uint8_t port_card_mode(void) {
    /* Never run MC I/O while a CD data read is in flight */
    if (*(volatile uint32_t *)SFA_CD_STATUS == 1u) return 0u;
    /* 2 = idle (Mode Select faded in, or EX Options / Achievements open) */
    if (s_modesel_alive > 0u && (s_ms_sub != 0u || (s_ms_drawn && s_ms_frames >= 25u))) return 2u;
    /* 1 = safe for async _card_write during active non-CD gameplay */
    uint8_t demo = *(volatile uint8_t *)DEMO_FLAG_ADDR;
    uint8_t gact = *(volatile uint8_t *)GAME_ACTIVE_ADDR;
    uint8_t bact = *(volatile uint8_t *)BATTLE_ACTIVE_ADDR;
    if (demo == 0u && gact == 1u && (bact == 1u || bact == 3u)) return 1u;
    return 0u;
}

uint8_t port_need_osd(void) {
    return 0u;
}

void port_draw_osd(int dw, int dh) {
    (void)dw; (void)dh;
}

/* Lightweight 2-line native Capcom 8x8 tilemap popup (XvSF/MvC style, ZERO DrawSync/GP0!) */
uint8_t port_native_popup(uint8_t active, const char *head, const char *body, uint8_t first) {
    if (!active) {
        sfa_clear_popup();
        return 1u;
    }

    uint8_t demo = *(volatile uint8_t *)DEMO_FLAG_ADDR;
    uint8_t gact = *(volatile uint8_t *)GAME_ACTIVE_ADDR;
    if (demo != 0u || gact != 1u || s_modesel_alive > 0u) {
        s_pop_drawn = 0u;
        return 1u;
    }

    /* Battle: rows 22..23 (above Super bar, clear of HUD/callouts).
     * Ending: rows 2..3 (top-center, clear of bottom subtitle box).
     */
    uint8_t row0 = (*(volatile uint32_t *)OVL_SIG_ADDR == OVL_ENDING_SIG) ? 2u : 22u;
    int l1 = str_len(head);
    int l2 = str_len(body);
    int c1 = (45 - l1) / 2;
    int c2 = (45 - l2) / 2;
    if (c1 < 1) c1 = 1;
    if (c2 < 1) c2 = 1;

    uint16_t probe = *(volatile uint16_t *)(SFA_TILEMAP_ADDR + ((uint32_t)row0 * 48u + (uint32_t)c1) * 2u);
    if (first || !s_pop_drawn || row0 != s_pop_row || probe == 0u) {
        if (s_pop_drawn && (first || row0 != s_pop_row)) {
            sfa_clear_popup();
        }
        sfa_draw_str(SFA_TXT_8X8_FN, row0,     c1, head, PAL_GOLD);
        sfa_draw_str(SFA_TXT_8X8_FN, row0 + 1, c2, body, PAL_SILVER);
        s_pop_row   = row0;
        s_pop_c1    = (uint8_t)c1;
        s_pop_l1    = (uint8_t)l1;
        s_pop_c2    = (uint8_t)c2;
        s_pop_l2    = (uint8_t)l2;
        s_pop_drawn = 1u;
    }
    return 1u;
}

static void unlock_arcade_clear(uint8_t cid) {
    /* 15 = ARCADE CHAMPION, 16 = TRUE ALPHA MASTER (no continues), 17..29 = Character Clears */
    ex_ach_unlock(15u);
    if (s_arc_run_ok) ex_ach_unlock(16u);
    static const uint8_t char_clear_map[13] = {
        17u, /* 0: Ryu     -> WANDERING WARRIOR */
        18u, /* 1: Ken     -> GOODBYE! */
        27u, /* 2: Akuma   -> MASTER OF THE FIST */
        20u, /* 3: Charlie -> SHADOWLAW'S DEMISE */
        19u, /* 4: Chun-Li -> FATHER! */
        21u, /* 5: Guy     -> BUSHIN MASTER */
        22u, /* 6: Sodom   -> AMERICAN DREAM */
        23u, /* 7: Adon    -> JAGUAR'S FANG */
        24u, /* 8: Birdie  -> CHAIN GANG */
        25u, /* 9: Rose    -> SOUL ILLUSION */
        28u, /* 10: Bison  -> PSYCHO CONQUEROR */
        26u, /* 11: Sagat  -> EMPEROR'S PRIDE */
        29u  /* 12: Dan    -> SAIKYO CHAMPION */
    };
    if (cid < 13u) ex_ach_unlock(char_clear_map[cid]);
}

void port_tick(uint8_t hidden_on, uint8_t inf_super_on, uint8_t ach_enabled) {
    /* Ensure 8 MB RAM probe ran and keep CD cache hooks alive under ld --gc-sections */
    if (!s_hooks_keep) {
        (void)psx_has_8mb();
        s_hooks_keep = (uint32_t)(void *)sfa_cd_read_hook ^ (uint32_t)(void *)sfa_cd_done_hook;
    }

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
            s_ms_frames = 0u;
        } else {
            if (s_ms_drawn && s_ms_frames < 255u) s_ms_frames++;
            if (s_ms_sub != 0u && ex_mc_state() != s_last_mc_st) {
                if (s_ms_sub == 1u) sfa_draw_ex_page();
                else if (s_ms_sub == 2u) sfa_draw_ach_page();
            }
        }
    }

    /* Native SFA1 hidden-character unlock flags (M. Bison, Akuma, Dan in Arcade, Versus & Training!) */
    uint8_t uval = hidden_on ? 1u : 0u;
    *(volatile uint8_t *)UNLOCK_BISON_ADDR = uval;
    *(volatile uint8_t *)UNLOCK_AKUMA_ADDR = uval;
    *(volatile uint8_t *)UNLOCK_DAN_ADDR   = uval;

    uint8_t  demo          = *(volatile uint8_t *)DEMO_FLAG_ADDR;
    uint8_t  game_active   = *(volatile uint8_t *)GAME_ACTIVE_ADDR;
    uint8_t  battle_active = *(volatile uint8_t *)BATTLE_ACTIVE_ADDR;
    uint8_t  vs_flag       = *(volatile uint8_t *)VERSUS_FLAG_ADDR;
    uint8_t  training      = *(volatile uint8_t *)TRAINING_FLAG_ADDR;
    uint8_t  p1_chr        = *(volatile uint8_t *)P1_CHR_ADDR;
    uint8_t  p2_chr        = *(volatile uint8_t *)P2_CHR_ADDR;
    uint8_t  p1_rounds     = *(volatile uint8_t *)P1_ROUNDS_ADDR;
    uint8_t  p2_rounds     = *(volatile uint8_t *)P2_ROUNDS_ADDR;
    uint32_t p1_score      = *(volatile uint32_t *)P1_SCORE_ADDR;
    uint16_t arc_stage     = *(volatile uint16_t *)ARC_STAGE_ADDR;

    volatile int16_t  *p1_hp  = (volatile int16_t *)P1_HP_ADDR;
    volatile int16_t  *p2_hp  = (volatile int16_t *)P2_HP_ADDR;
    volatile uint16_t *p1_sup = (volatile uint16_t *)P1_SUP_ADDR;
    volatile uint16_t *p2_sup = (volatile uint16_t *)P2_SUP_ADDR;
    int16_t hp1 = *p1_hp;
    int16_t hp2 = *p2_hp;

    /* STRICT real-gameplay gate: NEVER fires during attract/demo, title, or menu! */
    int real_game   = (demo == 0u && game_active == 1u);
    int in_arcade   = (real_game && vs_flag == 0u && training == 0u);
    int in_battle   = (battle_active == 1u || battle_active == 3u);
    int real_battle = (real_game && in_battle &&
                       hp1 <= 144 && hp2 <= 144 && hp1 >= -64 && hp2 >= -64 &&
                       (hp1 > 0 || hp2 > 0));

    if (inf_super_on && real_battle) {
        *p1_sup = 144u;
        *p2_sup = 144u;
    }

    /* Track Arcade run integrity (No-Continue & no Infinite Super cheese!) */
    if (!in_arcade) {
        s_arc_run_ok = 0u;
        s_arc_clear_pend = 0u;
        s_arc_clear_wait = 0u;
        s_arc_cleared = 0u;
        s_prev_stage = 0u;
    } else {
        if (inf_super_on) s_arc_run_ok = 0u;

        /* Fresh Arcade run start: Stage 0, 0 rounds won, 0 score, Infinite Super OFF */
        if (arc_stage == 0u && real_battle && p1_rounds == 0u && p2_rounds == 0u &&
            p1_score == 0u && !inf_super_on) {
            s_arc_run_ok = 1u;
            s_arc_cleared = 0u;
            s_arc_clear_pend = 0u;
        }

        /* Lost match in Arcade (battle ended with P2 winning more rounds) -> Continue used! */
        if (s_prev_bact == 1u && battle_active == 0u && p2_rounds > p1_rounds) {
            s_arc_run_ok = 0u;
        }

        /* Arcade Clear: Stage 7 -> 8 transition -> trigger once ENDING.BIN fades in */
        if (ach_enabled && !s_arc_cleared) {
            if (s_prev_stage == 7u && arc_stage == 8u) {
                s_arc_clear_pend = 1u;
                s_arc_clear_wait = 70u;
            }
            if (s_arc_clear_pend && *(volatile uint32_t *)OVL_SIG_ADDR == OVL_ENDING_SIG) {
                if (s_arc_clear_wait > 0u) {
                    s_arc_clear_wait--;
                } else {
                    s_arc_clear_pend = 0u;
                    s_arc_cleared = 1u;
                    unlock_arcade_clear(p1_chr);
                }
            }
        }

        /* Boss / Secret Challenger defeat when Arcade match won against Bison (10) or Akuma (2) */
        if (ach_enabled && s_prev_stage < arc_stage && arc_stage <= 8u) {
            if (s_last_p2_chr == 10u) ex_ach_unlock(13u); /* PSYCHO FALL (M. Bison) */
            if (s_last_p2_chr == 2u)  ex_ach_unlock(14u); /* SATSUI NO HADO (Akuma) */
        }

        /* Arcade Score & Stage milestones */
        if (ach_enabled && (in_battle || arc_stage > 0u)) {
            if (p1_score >= 500000u  && p1_score < 50000000u) ex_ach_unlock(10u);
            if (p1_score >= 1000000u && p1_score < 50000000u) ex_ach_unlock(11u);
            if (in_battle && arc_stage >= 4u && arc_stage <= 7u) ex_ach_unlock(12u);
        }

        s_prev_stage = arc_stage;
    }

    s_prev_bact = battle_active;

    /* Combat & Round Achievements: strictly gated on real non-training battle! */
    if (!ach_enabled || !real_battle || training != 0u) {
        s_in_round = 0u;
        s_prev_p2_hp = hp2;
        s_prev_p1_rounds = p1_rounds;
        s_prev_p2_rounds = p2_rounds;
        return;
    }

    s_last_p2_chr = p2_chr;

    /* Reset per-match Perfect counter at start of a fresh match */
    if (p1_rounds == 0u && p2_rounds == 0u && (s_prev_p1_rounds != 0u || s_prev_p2_rounds != 0u)) {
        s_match_perfects = 0u;
    }

    /* Arm round tracker only when both fighters are at full 144 HP (zero round-start false triggers!) */
    if (hp1 == 144 && hp2 == 144) {
        if (!s_in_round && p1_rounds == 0u && p2_rounds == 0u) {
            s_match_perfects = 0u;
        }
        s_in_round = 1u;
    }

    if (s_in_round) {
        /* 0: FIRST ATTACK (P1 damages P2 first while both started at 144 HP) */
        if (hp2 < s_prev_p2_hp && s_prev_p2_hp == 144 && hp1 == 144) {
            ex_ach_unlock(0u);
        }

        /* 1: ALPHA COUNTER (P1 native row 8 HUD callout "ALPHA COUNTER") */
        if (*(volatile uint16_t *)TM_P1_R8_C1 == 0x9891u &&
            *(volatile uint16_t *)TM_P1_R8_C2 == 0x989Cu &&
            *(volatile uint16_t *)TM_P1_R8_C7 == 0x9893u) {
            ex_ach_unlock(1u);
        }

        /* 2 & 3: 5-HIT CHAIN COMBO & 10-HIT ALPHA COMBO */
        uint8_t combo = *(volatile uint8_t *)P1_COMBO_ADDR;
        if (combo >= 5u  && combo <= 99u) ex_ach_unlock(2u);
        if (combo >= 10u && combo <= 99u) ex_ach_unlock(3u);

        /* P1 KOs P2! */
        if (hp2 <= 0 && s_prev_p2_hp > 0 && hp1 > 0) {
            s_in_round = 0u;

            /* 4 & 5: SUPER COMBO FINISH & LV3 SUPER FINISH */
            if (*(volatile uint8_t *)P1_SUPER_KO_ADDR != 0u) {
                ex_ach_unlock(4u);
                if (*(volatile uint8_t *)P1_SUPER_LV_ADDR == 2u) {
                    ex_ach_unlock(5u);
                }
            }

            /* 6: PERFECT VICTORY (144 HP) */
            if (hp1 == 144) {
                ex_ach_unlock(6u);
                if (in_arcade) s_match_perfects++;
            }

            /* 7: CLUTCH COMEBACK (< 20 HP) */
            if (hp1 < 20) {
                ex_ach_unlock(7u);
            }
        } else if (hp1 <= 0) {
            s_in_round = 0u;
        }
    }

    /* 8 & 9: STRAIGHT VICTORY (2-0) & DOUBLE PERFECT (2 Perfects in Arcade match) */
    if (in_arcade && p1_rounds >= 2u && s_prev_p1_rounds < 2u) {
        if (p2_rounds == 0u) {
            ex_ach_unlock(8u);
            if (s_match_perfects >= 2u) ex_ach_unlock(9u);
        }
        /* Immediate boss defeat credit if P2 is M. Bison (10) or Akuma (2) */
        if (p2_chr == 10u) ex_ach_unlock(13u);
        if (p2_chr == 2u)  ex_ach_unlock(14u);
    }

    s_prev_p2_hp     = hp2;
    s_prev_p1_rounds = p1_rounds;
    s_prev_p2_rounds = p2_rounds;
}
