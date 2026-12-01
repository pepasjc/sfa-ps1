"""Layer 3 - scenario (SwanStation 2 MB): verify stock 2 MB console mode on SwanStation.

Tests Mode Select (NO '8MB RAM' badge!) -> VS CharSel -> Match 1 (Ryu vs Ken)
-> Rematch -> CharSel -> Match 2 (Mirror Match Ryu vs Ryu) with DSM1 on-the-fly decoding.
"""
from __future__ import annotations

import pytest

import _helpers as H
import paths
from pepa.emu.libretro import Emu


@pytest.mark.scenario
@pytest.mark.needs_core
def test_swanstation_2mb_full_flow(built, golden):
    ram8_state_va, dsm_calls_va = H.symbol_addrs()
    e = Emu(system="psx:swan", ram8=False, log=False)
    try:
        e.load(str(paths.OUT_CUE))
        H.boot_to_modesel(e)

        # 1. Mode Select: 2 MB detected, NO '8MB RAM' badge!
        assert e.u8(ram8_state_va) == 1, "Expected s_ram8_state == 1 in 2 MB mode"
        ms_img = e.image()
        assert H.badge_green_pixels(ms_img) == 0, "'8MB RAM' badge must NEVER appear in 2 MB mode!"
        golden.image("swan_2mb_modesel", ms_img, threshold=6, max_frac=0.002)

        # 2. Mode Select -> VS CharSel -> Match 1 (Ryu vs Ken)
        e.tap("down", 6, 20)
        e.tap("cross", 6, 30)
        H.wait_bright(e)
        e.step(30)

        e.tap("cross", 6, 25, port=0)
        e.tap("cross", 6, 25, port=0)
        e.tap("cross", 6, 25, port=0)
        e.tap("cross", 6, 25, port=1)
        e.tap("cross", 6, 25, port=1)
        H.confirm_vs_handicap_and_stage(e)
        H.wait_vs_battle_ready(e)
        assert e.u8(H.P1_CHR_ADDR) == 0 and e.u8(H.P2_CHR_ADDR) == 1
        e.step(260)
        assert e.u32(dsm_calls_va) > 50, "Expected active DSM1 decoding in 2 MB mode"
        golden.image("swan_2mb_m1", e.image(), threshold=8, max_frac=0.005)

        # 3. Rematch -> CharSel -> Match 2 (Mirror Match Ryu vs Ryu)
        H.win_vs_match(e)
        e.step(380)
        e.tap("cross", 6, 40)
        e.step(40)
        e.tap("cross", 6, 20)
        H.wait_vs_battle_ready(e)
        e.step(120)

        H.win_vs_match(e)
        e.step(380)
        e.tap("cross", 6, 40)
        e.step(40)
        e.tap("down", 6, 20)
        e.tap("cross", 6, 20)
        H.wait_dark_then_bright(e)
        e.step(80)

        e.tap("cross", 6, 25, port=0)
        e.tap("cross", 6, 25, port=0)
        e.tap("cross", 6, 25, port=0)
        for _ in range(3):
            e.tap("left", 6, 12, port=1)
        e.tap("cross", 6, 25, port=1)
        e.tap("cross", 6, 25, port=1)
        H.confirm_vs_handicap_and_stage(e)
        H.wait_vs_battle_ready(e)
        assert e.u8(H.P1_CHR_ADDR) == 0 and e.u8(H.P2_CHR_ADDR) == 0
        e.step(260)
    finally:
        e.close()
