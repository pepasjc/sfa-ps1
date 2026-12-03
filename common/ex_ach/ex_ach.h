/* ex_ach.h: Universal PS1 EX Options + Built-in Achievements + Hidden Chars runtime. */
#pragma once
#include "psx_osd.h"

/* Standard PS1 controller bitmask (active HIGH, matching PsyQ PadRead / raw inverted) */
#define PAD_SELECT 0x0001u
#define PAD_START  0x0008u
#define PAD_UP     0x0010u
#define PAD_RIGHT  0x0020u
#define PAD_DOWN   0x0040u
#define PAD_LEFT   0x0080u
#define PAD_L2     0x0100u
#define PAD_R2     0x0200u
#define PAD_L1     0x0400u
#define PAD_R1     0x0800u
#define PAD_TRI    0x1000u
#define PAD_CIR    0x2000u
#define PAD_CROSS  0x4000u
#define PAD_SQ     0x8000u

typedef struct {
    const char *title;
    const char *desc;
    uint8_t     pts;
} ach_def_t;

/* Per-game port contract */
extern const char      port_game_title[];
extern const char      port_card_file[];
extern const char      port_card_title[];
extern const uint8_t   port_card_icon_2bpp[64];
extern const uint16_t  port_card_pal4[4];
extern const ach_def_t port_achs[];
extern const uint8_t   port_ach_count;

/* Per-game hooks implemented in port.c */
void     port_orig_putdispenv(psx_dispenv_t *env);
void     port_orig_drawsync(int mode);
uint16_t port_read_pad(void);
uint32_t port_vblank_count(void);
void     port_tick(uint8_t hidden_on, uint8_t inf_super_on, uint8_t ach_enabled);
uint8_t  port_need_osd(void);
void     port_draw_osd(int dw, int dh);
uint8_t  port_card_mode(void);  /* 0=unsafe, 1=safe for _card_write, 2=idle (Mode Select/EX/Ach) */
void     ex_zero(void *dst, uint32_t n);
int      bios_open(const char *name, int mode);
int      bios_read(int fd, void *buf, int n);
int      bios_write(int fd, const void *buf, int n);
int      bios_close(int fd);
void    *bios_firstfile(const char *name, void *d);
int      bios_card_write(int port, int sector, const void *buf);

/* Option indices shared with native per-game menus */
#define EX_OPT_HIDDEN   0u
#define EX_OPT_INFSUPER 1u
#define EX_OPT_POPUPS   2u
#define EX_OPT_FPS      3u

/* Called by port_tick() when an achievement condition is met */
void     ex_ach_unlock(uint8_t idx);
/* Open EX Options (mode=1) or Achievements (mode=2) directly from the game's Main Menu */
void     ex_ach_open(uint8_t mode);
/* Returns non-zero while EX Options or Achievements overlay is open */
uint8_t  ex_ach_is_open(void);
/* Option & achievement state accessors for native game-font menus */
uint8_t  ex_ach_get_opt(uint8_t opt_id);
void     ex_ach_set_opt(uint8_t opt_id, uint8_t val);
uint8_t  ex_ach_is_unlocked(uint8_t idx);
void     ex_ach_get_totals(uint32_t *out_cnt, uint32_t *out_pts, uint32_t *out_max_pts);
uint8_t  ex_mc_state(void);
const char *ex_mc_text(void);
/* Optional port hook: return non-zero when port renders its own native Mode Select / EX menu */
uint8_t  port_in_native_menu(void);
/* Optional port hook: render/clear 2-line achievement popup natively (zero DrawSync/GP0 cost).
 * active=1: draw/maintain popup (first=1 on first frame); active=0: clear popup.
 * Return non-zero if handled natively (suppresses GP0 fallback).
 */
uint8_t  port_native_popup(uint8_t active, const char *head, const char *body, uint8_t first);
/* Main PutDispEnv hook entry point */
void     ex_ach_putdispenv(psx_dispenv_t *env);
