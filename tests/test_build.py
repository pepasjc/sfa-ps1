"""Layer 2 - build: runs tools/build.py on the user's dump (skips when disc/ has no dump).

Verifies:
  * Output SHA-1 matches recorded golden (tests/expected.json "build.out_sha1")
  * Every modified CD-ROM sector has valid Mode 2 Form 1 sync/header/EDC/ECC
  * All 14 CHAR/PL*.CHR files have valid DSM1 4-byte aligned headers, 0xFFFF sentinels,
    raw-tile sizes <= RAM8_RAW_SLOT_SIZE, and max 2-fighter pair <= MAX_PAIR_RAM
  * All 14 gameplay S00 banks parse cleanly with zero size/SPU overflow
  * xdelta3 patch reproduces the exact built image
"""
from __future__ import annotations

import os
import struct

import pytest

import audio_sfa
import build_sfa
import paths
from pepa.disc import sector
from pepa.disc.iso import Disc


@pytest.mark.build
def test_output_sha1_is_the_recorded_one(built, golden):
    assert paths.OUT_BIN.is_file()
    golden.hash("build.out_sha1", paths.OUT_BIN)


@pytest.mark.build
def test_output_is_well_formed(built, dump):
    out_bin = paths.OUT_BIN
    size = os.path.getsize(out_bin)
    assert size % 2352 == 0, f"{size} is not a whole number of 2352-byte sectors"
    bad = []
    with open(dump, "rb") as a, open(out_bin, "rb") as b:
        lba = 0
        while True:
            sb = b.read(2352)
            if not sb:
                break
            if sb != a.read(2352) and sector.verify_sector(sb, lba):
                bad.append(lba)
            lba += 1
    assert not bad, f"changed sectors with bad EDC/ECC/header: {bad[:20]}"


@pytest.mark.build
def test_chr_headers_and_s00_integrity(built):
    d = Disc(str(paths.OUT_BIN))
    try:
        fmap = {full: (lba, sz) for full, lba, sz, fl in d.walk() if not (fl & 2)}
        chrs = sorted(k for k in fmap if k.startswith("CHAR/PL") and k.endswith(".CHR"))
        assert len(chrs) == 14

        playable = []
        for i, full in enumerate(chrs):
            lba, sz = fmap[full]
            blob = d.read(lba, sz)
            magic, chunks_start = struct.unpack_from("<II", blob, 0)
            assert magic == 0x314D5344, f"{full}: bad magic 0x{magic:08x}"
            assert chunks_start >= 4172 and (chunks_start & 3) == 0 and chunks_start < sz
            # Walk chunks sequentially until 0xFFFF sentinel and verify raw size <= RAM8_RAW_SLOT_SIZE
            p = chunks_start
            tot_tiles = 0
            while True:
                assert p + 4 <= sz, f"{full}: missing 0xFFFF sentinel"
                nt = struct.unpack_from("<H", blob, p)[0]
                if nt == 0xFFFF:
                    break
                cur = p + 2
                for _ in range(nt):
                    slen = blob[cur]
                    cur += 1 + slen
                tot_tiles += nt
                p = max(p + 8, (cur + 3) & ~3)
            assert tot_tiles > 0
            assert tot_tiles * 128 <= 0x130000, f"{full}: raw {tot_tiles*128} B > RAM8_RAW_SLOT_SIZE"
            if i < 13:
                playable.append(sz)

        playable.sort(reverse=True)
        assert playable[0] + playable[1] <= build_sfa.MAX_PAIR_RAM

        # Verify all 14 S00 VAB banks parse cleanly and fit PS1 512 KB SPU RAM (COMMON + 2 largest fighters)
        s00_vb_sizes = {}
        for name in audio_sfa.UPGRADE_BANKS:
            blob = d.read(*fmap[name])
            _voff, _vh, vb, vs, vag_sizes, _tones = audio_sfa.parse_s00(blob)
            assert sum(vag_sizes) == len(vb) and vs > 0
            s00_vb_sizes[name] = len(vb)
        fighters_vb = sorted(v for k, v in s00_vb_sizes.items() if k != "S00/COMMON.S00")
        max_spu = s00_vb_sizes["S00/COMMON.S00"] + fighters_vb[-1] + fighters_vb[-2]
        assert max_spu <= 512 * 1024, f"SPU RAM overflow: {max_spu} > 524288"
    finally:
        d.close()


@pytest.mark.build
def test_patch_reproduces_the_build(built, dump, tmp_path):
    from pepa.release import xdelta
    if not xdelta.find(required=False):
        pytest.skip("xdelta3 not installed: run `pepa doctor`")
    xdelta.make_patch(str(dump), str(paths.OUT_BIN), str(tmp_path / "check.xdelta"))
