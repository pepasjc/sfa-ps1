"""Layer 1 - unit: SFA1 codecs, VAB parser, audio fallback, and 8 MB memory map invariants.
Fast, deterministic, zero disc dump and zero emulator required.
"""
from __future__ import annotations

import re
import struct

import numpy as np
import pytest

import audio_sfa
import build_sfa
import paths
from pepa.engines.capcom_dsp import dsm as DSM
from pepa.engines.capcom_dsp import nsp_mid as XM
from pepa.systems.ps1 import spuadpcm


@pytest.mark.unit
def test_sfa1_lzss_decode_synthetic():
    """Verify build_sfa.dec_sfa1 handles literals, zero-runs, back-refs, and EOF."""
    # Flags: bit 15 = 0 (lit 0x1122), bit 14 = 0 (lit 0x3344), bit 13 = 1 (zero run len=2),
    # bit 12 = 1 (back-ref dist=4 halfwords, len=2 halfwords -> copies 0x1122, 0x3344),
    # bit 11 = 1 (EOF: ln=0, dist=0, extra ln=0).
    flags = (1 << 13) | (1 << 12) | (1 << 11)
    stream = struct.pack(
        "<HHHHHHH",
        flags,
        0x1122,
        0x3344,
        (2 << 11) | 0,  # zero run: 2 halfwords = 4 zero bytes
        (2 << 11) | 4,  # back-ref: dist=4 halfwords (8B back), len=2 halfwords
        0,              # ln=0, dist=0 -> reads extra halfword
        0,              # extra ln=0 -> EOF
    )
    out = build_sfa.dec_sfa1(stream, 0)
    assert out == struct.pack("<HHHHHH", 0x1122, 0x3344, 0, 0, 0x1122, 0x3344)


@pytest.mark.unit
def test_dsm1_roundtrip_synthetic():
    """Verify DSM1 model training + emit + bit-exact round-trip decode on synthetic 128B tiles."""
    rng = np.random.default_rng(42)
    tiles = []
    for k in range(12):
        buf = np.zeros(128, dtype=np.uint8)
        buf[16:112] = rng.integers(0, 16, size=96, dtype=np.uint8) | (
            rng.integers(0, 16, size=96, dtype=np.uint8) << 4
        )
        tiles.append(buf.tobytes())
    data = [XM.tile_ctx(t, 8) + (8,) for t in tiles]
    model_raw, tmap, lens, codes, choices, _hist = DSM.build_model(data, K=8, passes=2)
    out_buf = np.empty(512, np.uint8)
    streams = []
    for i in range(len(tiles)):
        S, c, W = data[i]
        n = int(DSM.emit(S, W, tmap[c], choices[i], DSM.R, lens, codes, out_buf))
        assert n <= 255
        streams.append(bytes([n]) + out_buf[:n].tobytes())
    build_sfa.verify_dsm_roundtrip(model_raw, tiles, streams)


@pytest.mark.unit
def test_s00_parser_and_spuadpcm_quality_synthetic():
    """Verify S00 wrapper parser and that beam-search spuadpcm beats Sony's 1995 encoder."""
    t = np.arange(28 * 40, dtype=np.float64)
    pcm = np.round(18000.0 * np.sin(2 * np.pi * t / 23.0) * np.exp(-t / 900.0)).astype(np.int16)

    sony_blocks = spuadpcm.encode_sony(pcm)
    beam_blocks = spuadpcm.encode(pcm)
    assert len(sony_blocks) == len(beam_blocks)
    sse_sony = spuadpcm.sse(pcm, sony_blocks)
    sse_beam = spuadpcm.sse(pcm, beam_blocks)
    assert sse_beam < sse_sony * 0.70, f"beam SSE {sse_beam} did not improve enough over Sony {sse_sony}"

    vag = spuadpcm.frame_body(beam_blocks)
    # Build minimal valid S00 blob: 12B hdr + 4B SFX tbl + VAB header (ps=1, vs=1) + VAG body
    vh = bytearray(0x820 + 512 + 512)
    struct.pack_into("<4sIIIHHHH", vh, 0, b"pBAV", 6, 0, len(vh) + len(vag), 0, 1, 1, 1)
    # Tone 0: center=60, shift=0, min=60, max=60, vag=1
    struct.pack_into("<8B", vh, 0x820, 0, 0, 127, 64, 60, 0, 60, 60)
    struct.pack_into("<H", vh, 0x820 + 22, 1)
    # VAG size table: vag[1] = len(vag) // 8
    struct.pack_into("<H", vh, 0x820 + 512 + 2, len(vag) // 8)
    s00 = struct.pack("<3I", 4, len(vh), len(vag)) + bytes(4) + bytes(vh) + vag

    voff, vh_out, vb_out, vs, vag_sizes, vag_tones = audio_sfa.parse_s00(s00)
    assert voff == 16
    assert vs == 1
    assert vag_sizes == [0, len(vag)]
    assert vb_out == vag
    assert vag_tones[1] == [(0, 0, 60, 0, 60, 60)]


@pytest.mark.unit
def test_audio_graceful_skip_when_zip_absent(tmp_path):
    """If sfa.zip is missing, audio_sfa.upgrade_all_s00 must skip cleanly without raising."""
    missing = str(tmp_path / "does_not_exist_sfa.zip")
    updates, summary = audio_sfa.upgrade_all_s00(None, {}, missing)
    assert updates == {}
    assert summary["skipped"] is True
    assert summary["upgraded"] == 0


@pytest.mark.unit
def test_ram8_memory_map_bounds():
    """Verify upper 8 MB RAM layout in asm/sfa_port.c is contiguous and strictly <= 0x807E0000."""
    src = (paths.ROOT / "asm" / "sfa_port.c").read_text(encoding="utf-8")

    def macro(name: str) -> int:
        m = re.search(rf"#define\s+{name}\s+0x([0-9A-Fa-f]+)u?", src)
        assert m, f"Missing macro {name} in asm/sfa_port.c"
        return int(m.group(1), 16)

    hdr_va = macro("RAM8_HDR_VA")
    hdr_sz = macro("RAM8_HDR_SIZE")
    r0_va = macro("RAM8_RAW_SLOT0_VA")
    r1_va = macro("RAM8_RAW_SLOT1_VA")
    r_sz = macro("RAM8_RAW_SLOT_SIZE")
    pin_va = macro("RAM8_PIN_VA")
    pin_sz = macro("RAM8_PIN_SIZE")
    dyn_va = macro("RAM8_DYN_VA")
    dyn_sz = macro("RAM8_DYN_SIZE")
    end_va = macro("RAM8_ARENA_END")

    assert hdr_va == 0x80200000
    assert hdr_va + hdr_sz == r0_va
    assert r0_va + r_sz == r1_va
    assert r1_va + r_sz == pin_va
    assert pin_va + pin_sz == dyn_va
    assert dyn_va + dyn_sz == end_va
    assert end_va <= 0x807E0000, f"Upper RAM end 0x{end_va:08x} exceeds 0x807E0000 safety ceiling!"
    assert "psx_probe_8mb_default" in src
    assert '#include "psx_ram8.h"' in src
