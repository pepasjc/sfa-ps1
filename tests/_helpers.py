"""Shared deterministic helpers for SFA1 emulator scenario tests."""
from __future__ import annotations

import struct

import numpy as np

import paths
from pepa.core import config
from pepa.systems.ps1 import build_ex

P1_HP_ADDR = 0x8018710C
P2_HP_ADDR = 0x801873D4
P1_CHR_ADDR = 0x80187162
P2_CHR_ADDR = 0x8018742A
BATTLE_ACTIVE_ADDR = 0x8018708A


def symbol_addrs() -> tuple[int, int]:
    """Return (s_ram8_state_va, sfa_dsm_calls_va) from built ELFs."""
    nm = config.mips_prefix() + "nm"
    ex_syms = build_ex.nm_symbols(nm, str(paths.WORK / "sfa_ex.elf"))
    dsm_syms = build_ex.nm_symbols(nm, str(paths.WORK / "sfa_dsm.elf"))
    return ex_syms["s_ram8_state"], dsm_syms["sfa_dsm_calls"]


def bright_frac(emu) -> float:
    return float((np.array(emu.image()).sum(axis=2) > 30).mean())


def badge_green_pixels(img) -> int:
    """Count bright Capcom green pixels in the Mode Select bottom-right '8MB RAM' badge zone."""
    arr = np.array(img.convert("RGB"))
    h, w, _ = arr.shape
    crop = arr[int(h * 0.83) :, int(w * 0.68) :]
    return int(((crop[:, :, 1] > 120) & (crop[:, :, 0] < 80)).sum())


def boot_to_modesel(emu) -> None:
    nm = config.mips_prefix() + "nm"
    mc_dbg_va = build_ex.nm_symbols(nm, str(paths.WORK / "sfa_ex.elf"))["g_mc_dbg"]
    emu.step(1800)
    for _ in range(40):
        emu.tap("start", 6, 45)
        if bright_frac(emu) > 0.18:
            break
    emu.tap("start", 6, 40)
    # Wait for Mode Select fade-in + initial dedicated Memory Card load to finish cleanly
    for _ in range(240):
        if emu.u8(mc_dbg_va + 7) == 1:
            break
        emu.step(2)
    emu.step(20)


def wait_bright(emu, limit_steps: int = 900, step_size: int = 4) -> int:
    f0 = emu.frames
    for _ in range(limit_steps):
        emu.step(step_size)
        if bright_frac(emu) > 0.50:
            break
    return emu.frames - f0


def wait_dark_then_bright(emu, dark_timeout: int = 600, bright_timeout: int = 2400) -> int:
    for _ in range(dark_timeout // 2):
        emu.step(2)
        if bright_frac(emu) < 0.12:
            break
    f0 = emu.frames
    for s in range(1, bright_timeout):
        emu.step(1)
        if s % 2 == 0 and bright_frac(emu) > 0.50:
            return emu.frames - f0
    raise AssertionError("Timed out waiting for screen to brighten after NOW LOADING")


def confirm_vs_handicap_and_stage(emu) -> None:
    emu.step(30)
    emu.tap("cross", 6, 15, port=0)
    emu.tap("cross", 6, 15, port=1)
    emu.step(20)
    emu.tap("right", 6, 12, port=0)  # Ken stage (when P1 controls stage select)
    emu.tap("cross", 6, 15, port=0)
    emu.step(10)
    emu.tap("right", 6, 12, port=1)  # Ken stage (when loser P2 controls stage select after a match)
    emu.tap("cross", 6, 15, port=1)
    emu.step(15)
    emu.tap("cross", 6, 15, port=0)
    emu.tap("cross", 6, 15, port=1)


def wait_vs_battle_ready(emu, max_frames: int = 1500) -> None:
    for _ in range(max_frames):
        emu.step(1)
        if (
            emu.u8(BATTLE_ACTIVE_ADDR) == 3
            and emu.s16(P1_HP_ADDR) == 144
            and emu.s16(P2_HP_ADDR) == 144
        ):
            return
    raise AssertionError("Timed out waiting for VS battle ready (BATTLE_ACTIVE==3, HP==144)")


def win_vs_match(emu) -> None:
    for _ in range(2):
        for _ in range(600):
            emu.step(4)
            if emu.s16(P1_HP_ADDR) == 144 and emu.s16(P2_HP_ADDR) == 144:
                break
        emu.step(60)
        emu.poke(P2_HP_ADDR, struct.pack("<h", 1))
        for _ in range(150):
            emu.step(4, "right+square")
            if emu.s16(P2_HP_ADDR) <= 0:
                break
        emu.step(40, "")
