"""Layer 3 - scenario (Beetle PSX 2 MB): cycle-accurate stock 2 MB PS1 verification.

Tests Mode Select (NO '8MB RAM' badge!) -> Arcade CharSel -> Match 1 (Sagat vs Birdie)
with live combat inputs on Beetle PSX (the release-gate 2 MB core).
"""
from __future__ import annotations

import numpy as np
import pytest

import _helpers as H
import paths


@pytest.mark.scenario
def test_beetle_2mb_arcade_flow(emu, built, golden):
    ram8_state_va, dsm_calls_va = H.symbol_addrs()
    emu.load(str(paths.OUT_CUE))
    H.boot_to_modesel(emu)

    # 1. Mode Select: 2 MB detected, NO '8MB RAM' badge!
    assert emu.u8(ram8_state_va) == 1, "Expected s_ram8_state == 1 on Beetle PSX 2 MB"
    ms_img = emu.image()
    assert H.badge_green_pixels(ms_img) == 0, "'8MB RAM' badge must NEVER appear on Beetle PSX 2 MB!"
    golden.image("beetle_2mb_modesel", ms_img, threshold=6, max_frac=0.002)

    # 2. Arcade Mode -> CharSel -> Pick Sagat (largest fighter)
    emu.tap("cross", 6, 30)
    H.wait_bright(emu)
    emu.step(30)
    emu.tap("down", 6, 10)
    emu.tap("down", 6, 10)
    emu.tap("right", 6, 10)
    emu.tap("right", 6, 10)
    emu.tap("cross", 6, 20)
    emu.tap("cross", 6, 20)
    emu.tap("cross", 6, 15)

    H.wait_dark_then_bright(emu)
    emu.step(360)
    assert emu.u8(H.BATTLE_ACTIVE_ADDR) == 1
    assert emu.u8(H.P1_CHR_ADDR) == 11  # Sagat
    assert emu.u32(dsm_calls_va) > 20

    # Combat activity check (not frozen, smooth animation)
    btns = ["right+square", "right+triangle", "circle", "up+right+cross"]
    prev = np.array(emu.image())
    changed = 0
    for f in range(120):
        b1 = btns[(f // 12) % len(btns)] if (f % 12) < 5 else ""
        emu.step(1, b1)
        cur = np.array(emu.image())
        if not np.array_equal(cur, prev):
            changed += 1
            prev = cur
    assert changed >= 60, f"Battle animation stalled on Beetle PSX: {changed}/120 changed frames"
    golden.image("beetle_2mb_battle", emu.image(), threshold=10, max_frac=0.02)
