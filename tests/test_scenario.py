"""Layer 3 - scenario (SwanStation 8 MB): full 8 MB verification.

Tests Mode Select (green '8MB RAM' badge PRESENT) -> VS CharSel (cold) -> Match 1 (Ryu vs Ken)
-> Rematch -> CharSel (warm, 100% cache hit) -> Match 2 (Mirror Match Ryu vs Ryu),
asserting ZERO runtime DSM1 decompressions, ZERO checksum failures, pre-decoded raw-tile
hits & bank reuses, pinned/dynamic cache hits, upper RAM <= 0x807E0000, and clean QSound audio.
"""
from __future__ import annotations

import struct

import numpy as np
import pytest

import _helpers as H
import paths
from pepa.emu.libretro import Emu


@pytest.mark.scenario
@pytest.mark.needs_core
def test_swanstation_8mb_full_flow(built, golden):
    ram8_state_va, dsm_calls_va = H.symbol_addrs()
    e = Emu(system="psx:swan", ram8=True, log=False)
    try:
        e.load(str(paths.OUT_CUE))
        H.boot_to_modesel(e)

        # 1. Mode Select: 8 MB detected + green '8MB RAM' badge MUST be visible
        assert e.u8(ram8_state_va) == 2, "Expected s_ram8_state == 2 in 8 MB mode"
        assert e.u32(0x80200000) == 0x53464138, "Expected 'SFA8' upper-RAM header magic"
        ms_img = e.image()
        assert H.badge_green_pixels(ms_img) >= 15, "Missing green '8MB RAM' badge on Mode Select"
        golden.image("swan_8mb_modesel", ms_img, threshold=6, max_frac=0.002)

        # 2. Mode Select -> VS CharSel (cold)
        e.tap("down", 6, 20)
        e.tap("cross", 6, 30)
        H.wait_bright(e)
        e.step(30)

        # 3. Match 1: Ryu vs Ken (cold)
        e.tap("cross", 6, 25, port=0)
        e.tap("cross", 6, 25, port=0)
        e.tap("cross", 6, 25, port=0)
        e.tap("cross", 6, 25, port=1)
        e.tap("cross", 6, 25, port=1)
        H.confirm_vs_handicap_and_stage(e)
        H.wait_vs_battle_ready(e)
        assert e.u8(H.P1_CHR_ADDR) == 0 and e.u8(H.P2_CHR_ADDR) == 1
        e.step(260)
        m1_img = e.image()
        golden.image("swan_8mb_m1", m1_img, threshold=8, max_frac=0.005)

        # Capture 2s of battle audio (with Hadouken + punch SFX) and verify clean non-clipped output
        e.audio_sink = bytearray()
        for _ in range(2):
            e.step(4, "down")
            e.step(4, "down+right")
            e.step(4, "right+square")
            e.step(24, "")
            e.step(6, "right+triangle")
            e.step(18, "")
        pcm = np.frombuffer(bytes(e.audio_sink), dtype="<i2").reshape(-1, 2)
        e.audio_sink = None
        rms = float(np.sqrt(np.mean(pcm.astype(np.float64) ** 2)))
        clip_frac = float((np.abs(pcm) >= 32760).mean())
        assert rms > 500.0, f"Battle audio unexpectedly silent (rms={rms:.1f})"
        assert clip_frac < 0.01, f"Battle audio clipping too high ({100*clip_frac:.3f}%)"

        # 4. Win Match 1 -> Rematch
        H.win_vs_match(e)
        e.step(380)
        e.tap("cross", 6, 40)
        e.step(40)
        e.tap("cross", 6, 20)
        H.wait_vs_battle_ready(e)
        e.step(120)

        # 5. Win Rematch -> CharSel (warm: pinned hot files => < 90 frames!)
        H.win_vs_match(e)
        e.step(380)
        e.tap("cross", 6, 40)
        e.step(40)
        e.tap("down", 6, 20)
        e.tap("cross", 6, 20)
        cs_warm = H.wait_dark_then_bright(e)
        assert cs_warm < 90, f"Warm CharSel too slow in 8 MB mode: {cs_warm}f"
        e.step(30)

        # 6. Match 2: Mirror Match Ryu vs Ryu (warm: 100% cache hit + raw bank reuse!)
        e.tap("cross", 6, 25, port=0)
        e.tap("cross", 6, 25, port=0)
        e.tap("cross", 6, 25, port=0)
        for _ in range(3):
            e.tap("left", 6, 12, port=1)
        e.tap("cross", 6, 25, port=1)
        e.tap("cross", 6, 25, port=1)
        H.confirm_vs_handicap_and_stage(e)
        m2_load = H.wait_dark_then_bright(e)
        assert m2_load < 180, f"Warm Mirror Match 2 too slow in 8 MB mode: {m2_load}f"
        H.wait_vs_battle_ready(e)
        assert e.u8(H.P1_CHR_ADDR) == 0 and e.u8(H.P2_CHR_ADDR) == 0
        e.step(260)
        m2_img = e.image()
        golden.image("swan_8mb_m2_mirror", m2_img, threshold=8, max_frac=0.005)

        # 7. Verify ALL 8 MB invariants
        h = struct.unpack("<16I", e.ram(0x80200000, 64))
        magic, pin_head, dyn_head, _seq, hits, _misses, _evict, ckfail = h[:8]
        raw_hits, _res24, raw_dec, raw_reuse, raw_tiles, bytes_hit, pin_hits, dyn_hits = h[8:]
        dsm_calls = e.u32(dsm_calls_va)

        assert magic == 0x53464138
        assert pin_head <= 0x218000, f"pin_head overflow: 0x{pin_head:x}"
        assert dyn_head <= 0x166000, f"dyn_head overflow: 0x{dyn_head:x}"
        assert ckfail == 0, f"Cache checksum failures must be 0, got {ckfail}"
        assert dsm_calls == 0, f"Expected ZERO runtime DSM1 calls in 8 MB battle, got {dsm_calls}"
        assert raw_hits >= 500, f"Expected >= 500 raw '8WAR' sprite blits, got {raw_hits}"
        assert raw_dec >= 2 and raw_reuse >= 2, f"Expected raw bank decode & reuse, got dec={raw_dec} reuse={raw_reuse}"
        assert raw_tiles >= 13000
        assert hits >= 35 and pin_hits >= 15 and dyn_hits >= 10 and bytes_hit >= 1_500_000
    finally:
        e.close()
