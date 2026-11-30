# Street Fighter Alpha: Warriors' Dreams (PS1) — Fast-Load DSM1 Edition

> **Stock 2 MB PlayStation 1 console** fast-load codec upgrade for **Street Fighter Alpha: Warriors' Dreams** (USA, `SLUS_001.97`).

## What This Does

Unlike later Capcom PS1 ports (*X-Men: COTA*, *Marvel Super Heroes*, *Street Fighter Alpha 2*), the PlayStation 1 port of **Street Fighter Alpha 1** already ships with **100% of its CPS2 arcade animation frames intact** across all 14 character banks (`CHAR/PL00..PL0D.CHR`, 104,024 tiles total). Its main technical bottleneck is **slow CD-ROM battle load times** caused by Capcom's legacy halfword-LZSS sprite compression (`5.92 MB` across the 14 fighters).

This project replaces SFA1's stock halfword-LZSS decompressor (`0x80152d98`) with a hand-tuned R3000 **`DSM1`** (4-bit Markov + canonical Huffman + RLE) decoder and fast word-level H/V flip in [`asm/sfa_dsm.S`](asm/sfa_dsm.S), re-encoding all 14 character sprite banks (both body and projectile banks sharing a single per-character `DSM1` model at offset `0`):

| Metric | Stock PS1 (`SLUS_001.97`) | Fast-Load `DSM1` Edition | Delta |
|---|---:|---:|---:|
| **14 Character Banks (`CHAR/PL*.CHR`)** | 5,922,388 B (5.65 MiB) | **3,924,732 B (3.74 MiB)** | **-1,997,656 B (-33.7%)** |
| **Sagat vs Birdie Battle Load (2x CD-ROM)** | 730f (12.17s) | **664f (11.07s)** | **-66f (-1.10s / -9.0%)** |
| **Animation Frames** | 100% Arcade (104,024 tiles) | **100% Arcade (bit-exact)** | Lossless |
| **Target Hardware** | Stock 2 MB PS1 | **Stock 2 MB PS1 (60 FPS)** | 100% compatible |

## Per-Character Compression Results

| File | Fighter | Stock Size | DSM1 Size | Saved | Ratio |
|---|---|---:|---:|---:|---:|
| `PL00.CHR` | Ryu | 395,180 B | 264,432 B | 130,748 B | -33.1% |
| `PL01.CHR` | Ken | 391,044 B | 260,840 B | 130,204 B | -33.3% |
| `PL02_USA.CHR` | Chun-Li | 399,436 B | 265,392 B | 134,044 B | -33.6% |
| `PL03_USA.CHR` | Charlie | 398,964 B | 251,672 B | 147,292 B | -36.9% |
| `PL04.CHR` | Adon | 363,364 B | 253,244 B | 110,120 B | -30.3% |
| `PL05.CHR` | Birdie | 458,160 B | 286,896 B | 171,264 B | -37.4% |
| `PL06.CHR` | Sodom | 501,848 B | 329,948 B | 171,900 B | -34.3% |
| `PL07.CHR` | Guy | 367,332 B | 253,408 B | 113,924 B | -31.0% |
| `PL08.CHR` | Rose | 491,436 B | 318,148 B | 173,288 B | -35.3% |
| `PL09.CHR` | M. Bison | 491,604 B | 333,100 B | 158,504 B | -32.2% |
| `PL0A_USA.CHR` | Akuma | 380,820 B | 260,632 B | 120,188 B | -31.6% |
| `PL0B.CHR` | Dan | 464,240 B | 295,188 B | 169,052 B | -36.4% |
| `PL0C.CHR` | Chun-Li (Classic) | 234,100 B | 164,984 B | 69,116 B | -29.5% |
| `PL0D.CHR` | Sagat | 584,860 B | 386,848 B | 198,012 B | -33.9% |
| **Total** | **14 Fighters** | **5,922,388 B** | **3,924,732 B** | **1,997,656 B** | **-33.7%** |

## Architecture

- **R3000 Decoder (`asm/sfa_dsm.S`, 1,032 B @ `0x801d4000`)**:
  - Hooks `SLUS_001.97`'s sole sprite decompressor at `0x80152d98` (caller `0x80152774`).
  - Checks `*(u32*)(CHR_base) == 'DSM1'`; non-`DSM1` data seamlessly falls back to the stock LZSS decoder at `0x80152da0`.
  - Decodes `[u16 n_tiles][u8 len][DSM1 bitstream]...` directly to the destination sprite buffer using a scratchpad row ring (`0x1f8003f0`), then applies word-at-a-time H-flip and 128-byte-row V-flip (`0x1f800031`).
- **Unified Body + Projectile Model (`SLUS_001.97` + `BIN/DEMO.BIN`)**:
  - Sets `proj_data_off[0..13]` (`0x8015a3d4`) to `0` and updates `body_tbl_off[0..13]` (`0x8015a40c`), `proj_tbl_off[0..13]` (`0x8015a444`), the 12-byte-stride disc file table (`0x80156e80`), `BIN/DEMO.BIN`'s 5 attract-mode CHR tables (`0xc320..0xc370`), and ISO-9660 `CHAR/` directory entries in place.
- **EX Options, Built-in Achievements & Hidden Characters (`common/ex_ach/` + `asm/sfa_port.c`)**:
  - **100% Native Capcom Font `MODE SELECT` Integration**: **`ACHIEVEMENTS`** and **`EX OPTIONS`** are rendered in SFA1's exact native 16x16 arcade brush font (`0x8014fe4c`) directly on `MODE SELECT` (`ARCADE MODE / VERSUS MODE / TRAINING MODE / ACHIEVEMENTS / EX OPTIONS / OPTION / BACKUP`).
  - **Native `MAIN OPTION`-Style `EX OPTIONS` & `ACHIEVEMENTS` Pages**: Both pages render directly through SFA1's own native Capcom tilemap fonts (`16x16` brush headers, `8x16` option font, `8x8` arcade font) and palettes — matching the stock `MAIN OPTION` aesthetic with native Capcom SFX (`EX OPTIONS`: 5 clean rows — `HIDDEN CHARS`, `INFINITE SUPER`, `ACHIEVEMENT POP`, `FPS METER`, `EXIT`).
  - **Native Hidden Characters Unlock (ON by default)**: Drives SFA1's native scratchpad unlock flags (`0x1f800240..0x1f800242`) so **M. Bison**, **Akuma**, and **Dan** are natively selectable in Arcade, Versus (1P & 2P), and Training modes — move to **`?`** on Character Select and press **`DOWN`** to cycle **M. Bison / Akuma / Dan** with full portraits, sprites, and grid icons (clean, zero Character Select overlay).
  - **30 RetroAchievements-Grade Built-in Achievements (400 pts) & Zero-DrawSync Native Popups**: Modeled on the RetroAchievements *Street Fighter Alpha: Warriors' Dreams* Arcade set — covering First Attack, Alpha Counter, 5-Hit & 10-Hit Combos, Super & Lv3 Super Finishes, Perfect Victory, Clutch Comeback (`< 20 HP`), Straight Victory (2-0), Double Perfect, 500K/1M Score milestones, Stage 5, Boss & Secret Challenger Akuma defeats, No-Continue Arcade Clear (`50P`), and all 13 Character Arcade Clears with authentic SFA1 titles. Unlocks render as a lightweight 2-line centered native SFA1 8x8 tilemap popup (`ACHIEVEMENT UNLOCKED` in gold + `TITLE (PTS)` in white, zero `DrawSync`, zero GP0 PIO, zero slowdown) and clear cleanly when expired.
  - **100% Arcade Gameplay & Frames**: SFA1 PS1 already ships with 100% CPS2 arcade animation frames and arcade gameplay balance (with `GAME SPEED: FREE / NORMAL / T1 / T2`, `DAMAGE`, and `ROUNDS` built into `OPTION -> SETUP`).
  - **Real PS1 / MiSTer FPGA Hardware Safety**: Strictly gated to real non-training gameplay (`0x8018705d == 0`, zero attract-mode, training, round-start, or Infinite Super unlocks), relocated cleanly to `0x801d6800` via a boot copy stub with BIOS `FlushCache()` (`A(44h)`), pure data-table Mode Select hooks (zero self-modifying code), and `GPUSTAT` bit-26 PIO safety.

## Building

Requires:
- Your own legal USA copy of **Street Fighter Alpha: Warriors' Dreams** (`SLUS_001.97`) placed at `disc/sfa.bin` + `disc/sfa.cue` (no copyrighted game files are included in this repository).
- Python 3.10+ (`numpy`, `numba`, `Pillow`) and `mipsel-none-elf-gcc` / `ld` / `objcopy`.
- Configure toolchain paths in `local_paths.json` (git-ignored).

```bash
python tools/build_sfa.py
```

Output: `build/sfa_fast.bin` + `build/sfa_fast.cue` (ready for real PS1 hardware via ODE/CD-R or accurate emulators like Beetle PSX / DuckStation).
