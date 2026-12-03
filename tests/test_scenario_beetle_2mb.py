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


def _make_blank_mcd() -> bytes:
    import struct
    mc = bytearray(128 * 1024)
    mc[0:2] = b"MC"
    mc[127] = 0x0E
    for i in range(1, 16):
        o = i * 128
        mc[o : o + 4] = struct.pack("<I", 0xA0)
        mc[o + 8 : o + 10] = struct.pack("<H", 0xFFFF)
        x = 0
        for b in mc[o : o + 127]:
            x ^= b
        mc[o + 127] = x
    for i in range(16, 36):
        o = i * 128
        mc[o : o + 4] = struct.pack("<I", 0xFFFFFFFF)
        mc[o + 8 : o + 10] = struct.pack("<H", 0xFFFF)
        x = 0
        for b in mc[o : o + 127]:
            x ^= b
        mc[o + 127] = x
    mc[63 * 128 : 63 * 128 + 128] = mc[0:128]
    return bytes(mc)


def _parse_ach_block(mc: bytes) -> dict | None:
    import struct
    for slot in range(1, 16):
        o = slot * 128
        if mc[o] == 0x51:
            name = mc[o + 10 : o + 30].split(b"\x00", 1)[0].decode("ascii", errors="replace")
            if name == "BASLUS-00197ACH":
                blk = slot * 8192
                sec4 = mc[blk + 0x200 : blk + 0x280]
                magic, n, ver = struct.unpack_from("<IHH", sec4, 0)
                bits = struct.unpack_from("<I", sec4, 8)[0]
                opts = list(sec4[16:20])
                stored_sum = struct.unpack_from("<I", sec4, 24)[0]
                s = 0x01234567
                for b in sec4[:24]:
                    s = ((((s << 5) | (s >> 27)) & 0xFFFFFFFF) + b) & 0xFFFFFFFF
                return {
                    "sc": mc[blk : blk + 4],
                    "sjis": mc[blk + 4 : blk + 68].split(b"\x00", 1)[0].decode("shift_jis", errors="replace"),
                    "magic": magic,
                    "n": n,
                    "ver": ver,
                    "bits": bits,
                    "opts": opts,
                    "sum_ok": s == stored_sum,
                }
    return None


@pytest.mark.scenario
def test_beetle_2mb_memcard_persistence(built, tmp_path):
    """Dedicated BASLUS-00197ACH Memory Card slot: create, async _card_write, cold-reboot reload."""
    import struct
    from pepa.emu.libretro import BTN, Emu
    from pepa.systems.ps1 import hooks_build

    syms = hooks_build.nm(str(paths.WORK / "sfa_ex.elf"))
    mc_dbg_va, st_va = syms["g_mc_dbg"], syms["g_st"]

    blank_mcd = tmp_path / "blank.mcd"
    saved_mcd = tmp_path / "saved.mcd"
    blank_mcd.write_bytes(_make_blank_mcd())

    # Session 1: blank card -> creates BASLUS-00197ACH -> toggle FPS -> unlock in Arcade -> async save
    e = Emu(system="ps1", savedir=str(tmp_path / "s1"), log=False)
    try:
        e.load(str(paths.OUT_CUE), ports={0: 1, 1: 1})
        e.load_card(str(blank_mcd))
        H.boot_to_modesel(e)
        e.step(30)
        port, sec, res, state, loaded, pending, tries = struct.unpack_from("<hhhBBBB", e.ram(mc_dbg_va, 12), 0)
        assert loaded == 1 and state == 1 and port == 0 and sec >= 68

        # Open EX OPTIONS (cursor 4) -> toggle FPS METER (row 3) ON -> verify async _card_write
        for _ in range(4):
            e.tap("down", 6, 12)
        e.tap("cross", 6, 20)
        for _ in range(3):
            e.tap("down", 6, 10)
        e.tap("right", 6, 140)
        _, _, res, _, _, pending, _ = struct.unpack_from("<hhhBBBB", e.ram(mc_dbg_va, 12), 0)
        assert res == 1 and pending == 0, f"EX Options _card_write failed: res={res}, pending={pending}"

        # Exit EX Options -> ARCADE MODE (cursor 0) -> fight -> unlock FIRST ATTACK -> async save
        e.tap("triangle", 6, 20)
        for _ in range(4):
            e.tap("up", 6, 12)
        e.tap("cross", 6, 30)
        H.wait_bright(e)
        e.step(30)
        e.tap("cross", 6, 20)
        e.tap("cross", 6, 20)
        e.tap("cross", 6, 15)
        H.wait_dark_then_bright(e)
        e.step(240)
        combos = [
            {BTN["right"], BTN["square"]},
            {BTN["right"], BTN["triangle"]},
            {BTN["right"], BTN["cross"]},
            {BTN["right"], BTN["circle"]},
            {BTN["right"]},
            {BTN["up"], BTN["right"], BTN["square"]},
        ]
        for f in range(480):
            e.pads[0] = combos[(f // 10) % len(combos)] if (f % 10) < 7 else {BTN["right"]}
            e.run()
            if struct.unpack_from("<II", e.ram(st_va, 8), 0)[1] != 0:
                break
        e.pads[0] = set()
        e.step(180)
        bits_s1 = struct.unpack_from("<II", e.ram(st_va, 8), 0)[1]
        assert bits_s1 != 0, "Expected combat achievement unlock in Arcade Mode"
        e.save_card(str(saved_mcd))
        blk = _parse_ach_block(saved_mcd.read_bytes())
        assert blk is not None and blk["sc"] == b"SC\x11\x01"
        assert blk["sjis"] == "ＳＦＡ１　ＡＣＨＩＥＶＥＭＥＮＴＳ"
        assert blk["magic"] == 0x56484341 and blk["n"] == 30 and blk["sum_ok"]
        assert blk["bits"] == bits_s1 and blk["opts"][3] == 1 and blk["opts"][1] == 0
    finally:
        e.close()

    # Session 2: cold reboot fresh emulator -> verify achievements & EX options reloaded
    e2 = Emu(system="ps1", savedir=str(tmp_path / "s2"), log=False)
    try:
        e2.load(str(paths.OUT_CUE), ports={0: 1, 1: 1})
        e2.load_card(str(saved_mcd))
        H.boot_to_modesel(e2)
        e2.step(30)
        st2 = e2.ram(st_va, 20)
        bits_s2 = struct.unpack_from("<II", st2, 0)[1]
        opts_s2 = list(st2[13:17])
        assert bits_s2 == bits_s1, f"Cold reboot lost achievements: 0x{bits_s2:x} != 0x{bits_s1:x}"
        assert opts_s2[3] == 1 and opts_s2[1] == 0, f"Cold reboot EX options mismatch: {opts_s2}"
    finally:
        e2.close()
