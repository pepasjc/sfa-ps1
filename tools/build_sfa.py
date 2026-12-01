"""Build Street Fighter Alpha: Warriors' Dreams (PS1, USA SLUS_001.97) Fast-Load DSM1 disc image.

Replaces SFA1's halfword-LZSS sprite compression across all 14 character sprite banks
(CHAR/PL00..PL0D.CHR, 5.92 MB -> ~3.85 MB, -35%) with our fast in-place R3000 DSM1 decoder
+ word-level H/V flip (asm/sfa_dsm.S), slashing CD-ROM battle load times while keeping
100% of SFA1's full arcade animations and 60 FPS performance on a stock 2 MB PS1 console.
"""
from __future__ import annotations
import os, sys, struct, shutil, subprocess, json
import numpy as np

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.path.insert(0, os.path.join(ROOT, "common"))
sys.path.insert(0, os.path.join(ROOT, "common", "dsp"))

from iso import Disc
import psx_disc
import dsm as DSM
import nsp_mid as XM
import cps2_sfa

PATHS = json.load(open(os.path.join(ROOT, "local_paths.json")))
GCC = PATHS["mips"] + "gcc.exe"
LD = PATHS["mips"] + "ld.exe"
OBJCOPY = PATHS["mips"] + "objcopy.exe"
SFA_ZIP = PATHS.get("sfa_zip", cps2_sfa.DEFAULT_SFA_ZIP)
MAX_PAIR_RAM = 1_003_696  # Exact stock SFA1 2-fighter sprite RAM budget (max stock pair = PL06 + PL09 = 993,452 B)

DISC_BIN = os.path.join(ROOT, "disc", "sfa.bin")
DISC_CUE = os.path.join(ROOT, "disc", "sfa.cue")
CACHE_DIR = os.path.join(ROOT, "work", "dsm_cache")
BUILD_DIR = os.path.join(ROOT, "build")

T_ADDR = 0x80128000
HOOK_VA = 0x80152D98
CODE_CAVE_VA = 0x801D4000
CODE_CAVE_MAX = 0x801D5800 - CODE_CAVE_VA  # 6144 B (outside BSS 0x8013F960..0x80147294)
FILE_TBL_VA = 0x80156E80
PROJ_DATA_VA = 0x8015A3D4
BODY_TBL_VA = 0x8015A40C
PROJ_TBL_VA = 0x8015A444


def dec_sfa1(buf: bytes, off: int) -> bytes:
    out = bytearray()
    p = off; op = 0
    while p + 2 <= len(buf) and op < 32768:
        flags, = struct.unpack_from("<H", buf, p); p += 2
        for b in range(16):
            if flags & (0x8000 >> b):
                v1, = struct.unpack_from("<H", buf, p); p += 2
                ln = v1 >> 11; dist = v1 & 0x7FF
                if ln == 0:
                    ln, = struct.unpack_from("<H", buf, p); p += 2
                if ln == 0 and dist == 0:
                    return bytes(out)
                if dist == 0:
                    out += bytes(ln * 2); op += ln * 2
                else:
                    src = op - dist * 2
                    for _ in range(ln):
                        out += out[src:src+2]; op += 2; src += 2
            else:
                out += buf[p:p+2]; p += 2; op += 2
    raise ValueError(f"Failed to decode SFA1 stream @ 0x{off:x}")


_CPS2_CACHE: list[cps2_sfa.CPS2SFA1] = []


def get_cps2() -> cps2_sfa.CPS2SFA1:
    if not _CPS2_CACHE:
        _CPS2_CACHE.append(cps2_sfa.CPS2SFA1(SFA_ZIP))
    return _CPS2_CACHE[0]


def verify_dsm_roundtrip(model_raw: bytes, u_tiles: list[bytes], u_streams: list[bytes]) -> None:
    """Assert 100% bit-exact DSM1 round-trip decode on every unique 128-byte tile."""
    mod_arr = np.frombuffer(model_raw, dtype=np.uint8)
    out = np.empty(128, dtype=np.uint8)
    for idx_t, (orig, st) in enumerate(zip(u_tiles, u_streams)):
        n = st[0]
        # Pad with 4 zero bytes after stream so ref_decode's lookahead 16-bit refill never reads OOB
        # (sfa_dsm.S uses the explicit 1-byte stream_len prefix to advance between tiles; 4B pad at EOF)
        mem = np.concatenate([mod_arr, np.frombuffer(st[1:] + b"\x00\x00\x00\x00", dtype=np.uint8)])
        consumed = int(DSM.ref_decode(mem, len(mod_arr), 128, 0, out))
        assert consumed <= n + 4, f"DSM1 overrun on tile {idx_t}: consumed={consumed} > n+4={n+4}"
        assert out.tobytes() == orig, f"DSM1 round-trip mismatch on tile {idx_t}!"


def encode_sfa_chr_dsm(idx: int, name: str, blob: bytes, pd: int, bt: int, pt: int) -> tuple[bytes, int, int, int]:
    """Re-encode CHAR/PLxx.CHR (both body & proj) with one shared DSM1 model at offset 0,
    restoring any cut CPS2 arcade body frames listed in cps2_sfa.RESTORE_FRAMES.
    Returns (new_chr_bytes, new_body_tbl_off, new_proj_tbl_off, restored_tiles) with new_proj_data_off = 0!
    """
    restore_list = cps2_sfa.RESTORE_FRAMES.get(idx, [])
    os.makedirs(CACHE_DIR, exist_ok=True)
    cache_p = os.path.join(CACHE_DIR, f"PL{idx:02X}.chr")
    cache_m = os.path.join(CACHE_DIR, f"PL{idx:02X}.json")
    if os.path.exists(cache_p) and os.path.exists(cache_m):
        meta = json.load(open(cache_m))
        if meta.get("restored_frames", []) == restore_list and meta.get("dsm_verified", False):
            return open(cache_p, "rb").read(), meta["bt"], meta["pt"], meta.get("restored_tiles", 0)

    n_body = (pt - bt) // 28
    n_proj = (len(blob) - pt) // 28
    restore_set = set(restore_list)

    # Restore cut frames directly from CPS2 SFA1 ROM (with bit-exact verification against stock neighbor!)
    restored_recs: dict[int, bytes] = {}
    restored_raws: dict[int, bytes] = {}
    restored_tiles = 0
    if restore_list:
        cps2 = get_cps2()
        assert len(cps2.char_sprs[idx]) == n_body, f"{name}: CPS2 frame count {len(cps2.char_sprs[idx])} != PS1 {n_body}"
        # Sanity-check our CPS2->PS1 composer against the first untouched hi==0 stock frame!
        for probe_fi in range(n_body):
            if probe_fi in restore_set:
                continue
            rec = blob[bt + probe_fi * 28 : bt + (probe_fi + 1) * 28]
            if rec[3] != 0:
                continue
            rt, pix, _ = cps2.compose_ps1_frame(idx, probe_fi)
            orig_pix = dec_sfa1(blob, struct.unpack_from("<I", rec, 0)[0] & 0xFFFFFF)
            assert rt == rec[4:] and pix == orig_pix, f"{name} f[{probe_fi}] alignment check failed!"
            break
        for fi in restore_list:
            rt, pix, n_pres = cps2.compose_ps1_frame(idx, fi)
            restored_recs[fi] = rt
            restored_raws[fi] = pix
            restored_tiles += n_pres

    # Decode all still-referenced stock body & projectile sprite chunks into 128-byte tile lists
    b_offs = sorted(
        set(
            struct.unpack_from("<I", blob, bt + j * 28)[0] & 0xFFFFFF
            for j in range(n_body)
            if j not in restore_set
        )
    )
    p_offs = sorted(set(struct.unpack_from("<I", blob, pt + j * 28)[0] & 0xFFFFFF for j in range(n_proj)))

    b_chunks: dict[int, list[bytes]] = {}
    r_chunks: dict[int, list[bytes]] = {}
    p_chunks: dict[int, list[bytes]] = {}
    uniq: dict[bytes, int] = {}
    u_tiles: list[bytes] = []

    def add_chunk(raw: bytes) -> list[bytes]:
        assert len(raw) % 128 == 0
        ts = []
        for o in range(0, len(raw), 128):
            t = raw[o:o+128]
            ts.append(t)
            if t not in uniq:
                uniq[t] = len(u_tiles)
                u_tiles.append(t)
        return ts

    for uo in b_offs:
        b_chunks[uo] = add_chunk(dec_sfa1(blob, uo))
    for fi in restore_list:
        r_chunks[fi] = add_chunk(restored_raws[fi])
    for uo in p_offs:
        p_chunks[uo] = add_chunk(dec_sfa1(blob, pd + uo))

    # Train shared DSM1 model on all unique tiles (body + restored + proj!)
    data = [XM.tile_ctx(t, 8) + (8,) for t in u_tiles]
    model_raw, tmap, lens, codes, choices, _hist = DSM.build_model(data, K=48, passes=3)
    out_buf = np.empty(512, np.uint8)
    u_streams = []
    for i in range(len(u_tiles)):
        S, c, W = data[i]
        n = int(DSM.emit(S, W, tmap[c], choices[i], DSM.R, lens, codes, out_buf))
        assert n <= 255
        u_streams.append(bytes([n]) + out_buf[:n].tobytes())

    verify_dsm_roundtrip(model_raw, u_tiles, u_streams)

    # Pack new CHR: [model_raw (4B aligned)] + [body chunks] + [restored chunks] + [proj chunks] + 4B pad + [body_tbl] + [proj_tbl]
    out = bytearray(model_raw)
    if len(out) & 3:
        out += bytes(4 - (len(out) & 3))

    b_new_off: dict[int, int] = {}
    for uo in b_offs:
        if len(out) & 1:
            out.append(0)  # keep 2-byte aligned for lhu n_tiles!
        b_new_off[uo] = len(out)
        ts = b_chunks[uo]
        out += struct.pack("<H", len(ts))
        for t in ts:
            out += u_streams[uniq[t]]

    r_new_off: dict[int, int] = {}
    for fi in restore_list:
        if len(out) & 1:
            out.append(0)
        r_new_off[fi] = len(out)
        ts = r_chunks[fi]
        out += struct.pack("<H", len(ts))
        for t in ts:
            out += u_streams[uniq[t]]

    p_new_off: dict[int, int] = {}
    for uo in p_offs:
        if len(out) & 1:
            out.append(0)
        p_new_off[uo] = len(out)
        ts = p_chunks[uo]
        out += struct.pack("<H", len(ts))
        for t in ts:
            out += u_streams[uniq[t]]

    out += b"\x00\x00\x00\x00"
    if len(out) & 3:
        out += bytes(4 - (len(out) & 3))

    new_bt = len(out)
    for j in range(n_body):
        if j in restore_set:
            # hi = 0 (unflipped canonical CPS2 frame) + new_off + 24-byte CPS2 record tail
            out += struct.pack("<I", r_new_off[j]) + restored_recs[j]
        else:
            rec = bytearray(blob[bt + j * 28 : bt + (j + 1) * 28])
            old_w, = struct.unpack_from("<I", rec, 0)
            struct.pack_into("<I", rec, 0, (old_w & 0xFF000000) | b_new_off[old_w & 0xFFFFFF])
            out += rec

    new_pt = len(out)
    for j in range(n_proj):
        rec = bytearray(blob[pt + j * 28 : pt + (j + 1) * 28])
        old_w, = struct.unpack_from("<I", rec, 0)
        struct.pack_into("<I", rec, 0, (old_w & 0xFF000000) | p_new_off[old_w & 0xFFFFFF])
        out += rec

    new_bytes = bytes(out)
    open(cache_p, "wb").write(new_bytes)
    json.dump(
        {
            "bt": new_bt,
            "pt": new_pt,
            "restored_frames": restore_list,
            "restored_tiles": restored_tiles,
            "dsm_verified": True,
        },
        open(cache_m, "w"),
    )
    return new_bytes, new_bt, new_pt, restored_tiles


def assemble_sfa_dsm() -> bytes:
    src = os.path.join(ROOT, "asm", "sfa_dsm.S")
    obj = os.path.join(ROOT, "work", "sfa_dsm.o")
    elf = os.path.join(ROOT, "work", "sfa_dsm.elf")
    out = os.path.join(ROOT, "work", "sfa_dsm.bin")
    subprocess.run([GCC, "-c", "-march=r3000", "-EL", "-G0", src, "-o", obj], check=True)
    subprocess.run([LD, f"-Ttext=0x{CODE_CAVE_VA:x}", obj, "-o", elf], check=True)
    subprocess.run([OBJCOPY, "-O", "binary", "-j", ".text", elf, out], check=True)
    code = open(out, "rb").read()
    assert len(code) <= CODE_CAVE_MAX
    print(f"[asm] sfa_dsm.bin: {len(code)} B (max {CODE_CAVE_MAX} B, linked @ 0x{CODE_CAVE_VA:08x})")
    return code


def main():
    dsm_code = assemble_sfa_dsm()
    d = Disc(DISC_BIN)
    fmap = {full: (lba, sz) for full, lba, sz, fl in d.walk() if not (fl & 2)}

    exe_lba, exe_sz = fmap["SLUS_001.97"]
    exe = bytearray(d.read(exe_lba, exe_sz))
    def va2off(va: int) -> int:
        return 0x800 + (va - T_ADDR)
    def r32(va: int) -> int:
        return struct.unpack_from("<I", exe, va2off(va))[0]
    def w32(va: int, val: int) -> None:
        struct.pack_into("<I", exe, va2off(va), val & 0xFFFFFFFF)

    chrs = sorted(k for k in fmap if k.startswith("CHAR/PL") and k.endswith(".CHR"))
    assert len(chrs) == 14

    chr_updates: dict[str, tuple[int, bytes]] = {}
    lba_new_meta: dict[int, tuple[int, int]] = {}
    new_char_offs: dict[int, tuple[int, int]] = {}
    tot_old = tot_new = tot_restored_frames = tot_restored_tiles = 0
    playable_sizes: list[tuple[int, str]] = []

    for i, full in enumerate(chrs):
        fname = full.split("/")[-1]
        lba, old_sz = fmap[full]
        blob = d.read(lba, old_sz)
        pd = r32(PROJ_DATA_VA + i * 4)
        bt = r32(BODY_TBL_VA + i * 4)
        pt = r32(PROJ_TBL_VA + i * 4)

        new_chr, new_bt, new_pt, r_tiles = encode_sfa_chr_dsm(i, fname, blob, pd, bt, pt)
        assert len(new_chr) <= old_sz, f"{fname} grew!"
        chr_updates[fname] = (lba, new_chr)
        lba_new_meta[lba] = (len(new_chr), struct.unpack_from("<I", new_chr, 0)[0])
        new_char_offs[i] = (new_bt, new_pt)
        if i < 13:
            playable_sizes.append((len(new_chr), fname))

        # Update SLUS_001.97 per-char offsets (proj_data_off = 0 so body & proj share DSM1 model @ 0!)
        w32(PROJ_DATA_VA + i * 4, 0)
        w32(BODY_TBL_VA + i * 4, new_bt)
        w32(PROJ_TBL_VA + i * 4, new_pt)

        tot_old += old_sz; tot_new += len(new_chr)
        rf = len(cps2_sfa.RESTORE_FRAMES.get(i, []))
        tot_restored_frames += rf
        tot_restored_tiles += r_tiles
        r_tag = f" [+{rf:2d}f/{r_tiles:3d}t CPS2]" if rf else ""
        print(f"  {fname:16s}: {old_sz:6d} -> {len(new_chr):6d} B (-{100*(1-len(new_chr)/old_sz):4.1f}%, saves {old_sz-len(new_chr):6d} B){r_tag}")

    playable_sizes.sort(reverse=True)
    max_pair = playable_sizes[0][0] + playable_sizes[1][0]
    assert max_pair <= MAX_PAIR_RAM, f"Max fighter pair exceeds RAM budget: {max_pair} > {MAX_PAIR_RAM}"
    print(f"  TOTAL 14 CHRs: {tot_old:,} -> {tot_new:,} B (-{100*(1-tot_new/tot_old):.1f}%, saves {tot_old-tot_new:,} B!)")
    print(f"  RESTORED CPS2: {tot_restored_frames} body frames ({tot_restored_tiles} tiles), 100% DSM1 round-trip verified!")
    print(f"  MAX 2-FIGHTER PAIR: {playable_sizes[0][1]} + {playable_sizes[1][1]} = {max_pair:,} B <= {MAX_PAIR_RAM:,} B ({MAX_PAIR_RAM - max_pair:,} B spare!)")

    # Update SLUS_001.97 file table (0x80156e80, 12-byte stride: lba, sz, first4)
    patched = 0
    for i in range(450):
        va = FILE_TBL_VA + i * 12
        l = r32(va)
        if l in lba_new_meta:
            nsz, nw2 = lba_new_meta[l]
            w32(va + 4, nsz)
            w32(va + 8, nw2)
            patched += 1
    assert patched == 14

    # Place sfa_dsm.bin in code cave 0x801d4000 and hook 0x80152d98 -> j 0x801d4000; nop
    cave_off = va2off(CODE_CAVE_VA)
    assert all(b == 0 for b in exe[cave_off : cave_off + len(dsm_code)])
    exe[cave_off : cave_off + len(dsm_code)] = dsm_code
    assert r32(HOOK_VA) == 0x27BDFFF0 and r32(HOOK_VA + 4) == 0x00804021
    w32(HOOK_VA, 0x08000000 | ((CODE_CAVE_VA & 0x0FFFFFFF) >> 2))
    w32(HOOK_VA + 4, 0x00000000)

    # Inject EX Options + Built-in Achievements + 8 MB RAM CD Cache safely at 0x801d6800
    # (zero-ref RAM gap 0x801d6300..0x801dce00, completely outside live SFA1 BSS 0x801d5ea0..0x801d62b0!).
    # Payload rides in SLUS_001.97's unused zero gap 0x80141800..0x80146700 (20,224 B) and is copied
    # to 0x801d6800 (and source zeroed back) by the boot stub at 0x801d6300.
    sys.path.insert(0, os.path.join(ROOT, "common", "ex_ach"))
    import build_ex
    nm = PATHS["mips"] + "nm.exe"
    ex_src = 0x80141800
    ex_dst = 0x801D6800
    stub_va = 0x801D6300
    ex_bin, ex_entry, ex_end = build_ex.build_ex_ach(
        GCC, LD, OBJCOPY, nm,
        os.path.join(ROOT, "common", "ex_ach"),
        os.path.join(ROOT, "asm", "sfa_port.c"),
        ex_dst, os.path.join(ROOT, "work"), tag="sfa_ex",
    )
    assert len(ex_bin) <= (0x80146700 - ex_src), f"sfa_ex image too big for staging: {len(ex_bin)} B"
    assert ex_end <= 0x801DC000, f"sfa_ex overflowed RAM gap: 0x{ex_end:08x}"
    src_off = va2off(ex_src)
    assert all(b == 0 for b in exe[src_off : src_off + len(ex_bin)])
    exe[src_off : src_off + len(ex_bin)] = ex_bin

    # Resolve 8 MB RAM CD cache hook entry points from sfa_ex.elf
    ex_syms = {}
    for line in subprocess.check_output([nm, os.path.join(ROOT, "work", "sfa_ex.elf")], text=True).splitlines():
        parts = line.split()
        if len(parts) == 3:
            ex_syms[parts[2]] = int(parts[0], 16) & 0xFFFFFFFF
    cd_read_hook_va = ex_syms["sfa_cd_read_hook"]
    cd_done_hook_va = ex_syms["sfa_cd_done_hook"]

    orig_pc0 = struct.unpack_from("<I", exe, 0x10)[0]
    assert orig_pc0 == 0x801289E4, f"Unexpected pc0: 0x{orig_pc0:08x}"
    stub = build_ex.make_copy_stub(ex_src, ex_dst, len(ex_bin), ex_end, orig_pc0)
    stub_off = va2off(stub_va)
    assert all(b == 0 for b in exe[stub_off : stub_off + len(stub)])
    exe[stub_off : stub_off + len(stub)] = stub
    struct.pack_into("<I", exe, 0x10, stub_va)

    # Hook PutDispEnv single caller 0x8014be0c -> jal ex_ach_putdispenv
    assert r32(0x8014BE0C) == (0x0C000000 | ((0x8013A660 & 0x0FFFFFFF) >> 2))
    w32(0x8014BE0C, 0x0C000000 | ((ex_entry & 0x0FFFFFFF) >> 2))

    # Hook central CD file loader 0x80147f58 -> j sfa_cd_read_hook; nop
    # and completion poll 0x80148538 -> j sfa_cd_done_hook; nop
    assert r32(0x80147F58) == 0x27BDFFE0 and r32(0x80147F5C) == 0xAFB00010
    w32(0x80147F58, 0x08000000 | ((cd_read_hook_va & 0x0FFFFFFF) >> 2))
    w32(0x80147F5C, 0x00000000)
    assert r32(0x80148538) == 0x3C028016 and r32(0x8014853C) == 0x8C426708
    w32(0x80148538, 0x08000000 | ((cd_done_hook_va & 0x0FFFFFFF) >> 2))
    w32(0x8014853C, 0x00000000)
    print(f"[ram8] Hooked cd_read_file 0x80147f58 -> 0x{cd_read_hook_va:08x}, cd_is_done 0x80148538 -> 0x{cd_done_hook_va:08x}")

    # Update BIN/DEMO.BIN's 5 hardcoded attract-mode CHR pointer tables at 0xc320..0xc370
    # (PL00 Ryu, PL01 Ken, PL03 Charlie, PL04 Adon, PL07 Guy; base = 0x8006a0a8).
    # Without this, attract mode reads stale stock body_tbl/proj_tbl pointers past DSM1 EOF and freezes!
    demo_lba, demo_sz = fmap["BIN/DEMO.BIN"]
    demo = bytearray(d.read(demo_lba, demo_sz))
    demo_chars = [0, 1, 3, 4, 7]
    for k, ci in enumerate(demo_chars):
        off = 0xC320 + k * 16
        base = struct.unpack_from("<I", demo, off)[0]
        assert base == 0x8006A0A8, f"Unexpected DEMO.BIN base @ 0x{off:x}: 0x{base:08x}"
        new_bt, new_pt = new_char_offs[ci]
        struct.pack_into("<4I", demo, off, base, base, base + new_bt, base + new_pt)
    print(f"[demo] Patched BIN/DEMO.BIN 5 attract-mode CHR tables (PL00/01/03/04/07 @ 0xc320..0xc370)")

    # Write build/sfa_fast.bin + .cue
    os.makedirs(BUILD_DIR, exist_ok=True)
    out_bin = os.path.join(BUILD_DIR, "sfa_fast.bin")
    out_cue = os.path.join(BUILD_DIR, "sfa_fast.cue")
    shutil.copy2(DISC_BIN, out_bin)
    cue_txt = open(DISC_CUE, "r", encoding="utf-8").read().replace("sfa.bin", "sfa_fast.bin")
    open(out_cue, "w", encoding="utf-8").write(cue_txt)

    with open(out_bin, "r+b") as f:
        psx_disc.write_file_sectors(f, exe_lba, bytes(exe))
        psx_disc.write_file_sectors(f, demo_lba, bytes(demo))
        dir_updates = {}
        for fname, (lba, new_chr) in chr_updates.items():
            psx_disc.write_file_sectors(f, lba, new_chr)
            dir_updates[fname] = (lba, len(new_chr))
        chr_lba, chr_sz = psx_disc.find_dir_lba(f, "CHAR")
        n_dir = psx_disc.update_dir_entries(f, chr_lba, chr_sz, dir_updates)
        assert n_dir == len(dir_updates)
    print(f"[done] Built {out_bin} (14 CHRs compressed with DSM1, SLUS_001.97 patched!)")


if __name__ == "__main__":
    main()
