"""CPS2 Street Fighter Alpha 1 (sfa.zip) sprite composer for 1:1 PS1 frame restoration.

Reads the 68000 ROMs (sfze.03d, sfz.04b, sfz.05a, sfz.06) and 8 MB GFX ROMs
(sfz.14m, sfz.16m, sfz.18m, sfz.20m) from Z:/ROMS/fbneo/sfa.zip, decodes all 65,536
16x16 tiles using MAME's exact 2 MB CPS2 unshuffle + (px+1)&15 PS1 palette mapping,
and composites any character body frame into the exact 28-byte PS1 frame record
(bytes 4..27) + 256-px-wide 4bpp strip pixel buffer used by CHAR/PLxx.CHR.
"""
from __future__ import annotations
import os, struct, zipfile
import numpy as np

DEFAULT_SFA_ZIP = r"Z:\ROMS\fbneo\sfa.zip"
CHAR_TBL_68K = 0x05438A
POS_TBL_68K = 0x1280EC

# Complete 1:1 CPS2 arcade frame restoration list (34 frames across 5 fighters):
# - Sodom  (PL06): 11 cut frames (all 11 non-identical body frames)
# - Birdie (PL08): 10 cut frames (all 8 brief cut frames + f[32], f[46])
# - Rose   (PL09): 11 cut frames (all 8 brief cut frames + f[139] Capcom offset bugfix + f[226], f[229])
# - Charlie (PL03): 1 frame (f[117])
# - M. Bison (PL0A): 1 frame (f[143])
RESTORE_FRAMES: dict[int, list[int]] = {
    3:  [117],
    6:  [27, 41, 46, 114, 118, 127, 131, 144, 165, 181, 201],
    8:  [32, 46, 50, 60, 128, 153, 158, 184, 199, 207],
    9:  [47, 64, 68, 70, 128, 129, 139, 178, 216, 226, 229],
    10: [143],
}


def _unshuffle(arr: np.ndarray) -> None:
    n = len(arr)
    if n == 2:
        return
    h = n // 2
    _unshuffle(arr[:h])
    _unshuffle(arr[h:])
    q = h // 2
    tmp = arr[q:h].copy()
    arr[q:h] = arr[h : h + q]
    arr[h : h + q] = tmp


class CPS2SFA1:
    """Lazy-loaded CPS2 SFA1 ROM & GFX bank for exact 1:1 PS1 sprite composition."""

    def __init__(self, zip_path: str = DEFAULT_SFA_ZIP):
        if not os.path.exists(zip_path):
            raise FileNotFoundError(f"CPS2 SFA1 ROM not found: {zip_path}")
        self.zip_path = zip_path
        with zipfile.ZipFile(zip_path) as zf:
            raw68k = b"".join(zf.read(n) for n in ("sfze.03d", "sfz.04b", "sfz.05a", "sfz.06"))
            self.D = np.frombuffer(raw68k, dtype=np.uint8).reshape(-1, 2)[:, ::-1].tobytes()
            r0 = np.frombuffer(zf.read("sfz.14m"), dtype=np.uint8)
            r1 = np.frombuffer(zf.read("sfz.16m"), dtype=np.uint8)
            r2 = np.frombuffer(zf.read("sfz.18m"), dtype=np.uint8)
            r3 = np.frombuffer(zf.read("sfz.20m"), dtype=np.uint8)

        n_words = len(r0) // 2
        buf = np.empty((n_words, 4, 2), dtype=np.uint8)
        buf[:, 0, :] = r0.reshape(-1, 2)
        buf[:, 1, :] = r1.reshape(-1, 2)
        buf[:, 2, :] = r2.reshape(-1, 2)
        buf[:, 3, :] = r3.reshape(-1, 2)
        g64 = buf.reshape(-1).view(np.uint64).copy()
        chunk = 0x200000 // 8
        for base in range(0, len(g64), chunk):
            _unshuffle(g64[base : base + chunk])
        raw_gfx = g64.view(np.uint8).reshape(-1, 16, 2, 4)
        bits = np.unpackbits(raw_gfx, axis=-1).reshape(-1, 16, 2, 4, 8)
        tiles = (
            bits[:, :, :, 0, :]
            | (bits[:, :, :, 1, :] << 1)
            | (bits[:, :, :, 2, :] << 2)
            | (bits[:, :, :, 3, :] << 3)
        ).reshape(-1, 16, 16)
        self.T_ps1 = ((tiles + 1) & 15).astype(np.uint8)

        ptrs = list(struct.unpack_from(">13I", self.D, CHAR_TBL_68K))
        ends = ptrs[1:] + [0x107232]
        self.char_sprs: dict[int, list[int]] = {}
        for ci in range(13):
            self.char_sprs[ci] = self._find_char_sprs(ptrs[ci], ends[ci])

    def _find_char_sprs(self, lo: int, hi: int) -> list[int]:
        D = self.D
        refs = set()
        for o in range(lo, hi - 4, 2):
            v = struct.unpack_from(">I", D, o)[0]
            if lo <= v < hi and (v & 1) == 0:
                w0, w1, w2, w3 = struct.unpack_from(">4H", D, v)
                if w0 in (0, 1, 2, 3, 4) and 1 <= w1 <= 128 and w2 < 48 and w3 < 0x1000:
                    tot = 0
                    ok = True
                    for i in range(w2 + 1):
                        if v + 8 + i * 4 + 4 > hi:
                            ok = False
                            break
                        _c, sz, _at = struct.unpack_from(">HBB", D, v + 8 + i * 4)
                        tot += ((sz & 0xF) + 1) * ((sz >> 4) + 1)
                    if ok and tot == w1:
                        refs.add(v)
        start = min(refs)
        sprs = []
        cur = start
        while cur + 8 <= hi:
            w0, w1, w2, w3 = struct.unpack_from(">4H", D, cur)
            if w0 in (0, 1, 2, 3, 4) and 1 <= w1 <= 128 and w2 < 48 and w3 < 0x1000:
                tot = 0
                ok = True
                for i in range(w2 + 1):
                    if cur + 8 + i * 4 + 4 > hi:
                        ok = False
                        break
                    _c, sz, _at = struct.unpack_from(">HBB", D, cur + 8 + i * 4)
                    tot += ((sz & 0xF) + 1) * ((sz >> 4) + 1)
                if ok and tot == w1:
                    sprs.append(cur)
                    cur += 8 + (w2 + 1) * 4
                    continue
            break
        return sprs

    def compose_ps1_frame(self, ci: int, fi: int) -> tuple[bytes, bytes, int]:
        """Return (rec_tail_24B, raw_pixels_bytes, n_present_tiles) for char ci, frame fi."""
        D = self.D
        sp = self.char_sprs[ci][fi]
        _w0, _ntiles, nm1, pos_idx = struct.unpack_from(">4H", D, sp)
        nparts = nm1 + 1
        p_ptr = struct.unpack_from(">I", D, POS_TBL_68K + pos_idx * 4)[0]
        parts = []
        for i in range(nparts):
            code, sz, attr = struct.unpack_from(">HBB", D, sp + 8 + i * 4)
            nx = (sz & 0xF) + 1
            ny = (sz >> 4) + 1
            x, y = struct.unpack_from(">hh", D, p_ptr + i * 4)
            parts.append((code, nx, ny, attr, x, y))

        min_x = min(x for _, _, _, _, x, _ in parts)
        max_x = max(x + nx * 16 for _, nx, _, _, x, _ in parts)
        min_y = min(y for _, _, _, _, _, y in parts)
        max_y = max(y + ny * 16 for _, _, ny, _, _, y in parts)
        W = ((max_x - min_x) + 15) & ~15
        H = ((max_y - min_y) + 15) & ~15
        canvas = np.zeros((H, W), dtype=np.uint8)

        for code, nx, ny, attr, x, y in reversed(parts):
            base_code = code + 0x400
            for dy in range(ny):
                for dx in range(nx):
                    tc = (base_code & ~0xF) + ((base_code + dx) & 0xF) + 0x10 * dy
                    t = self.T_ps1[tc]
                    if attr & 0x20:
                        t = t[:, ::-1]
                    if attr & 0x40:
                        t = t[::-1, :]
                    px_x = (x - min_x) + (nx - 1 - dx if (attr & 0x20) else dx) * 16
                    px_y = (y - min_y) + (ny - 1 - dy if (attr & 0x40) else dy) * 16
                    dst = canvas[px_y : px_y + 16, px_x : px_x + 16]
                    m = t != 0
                    dst[m] = t[m]

        cols = W // 16
        rows = H // 16
        assert cols * rows <= 128, f"Frame grid {cols}x{rows} exceeds 128-bit mask"
        masks = [0, 0, 0, 0]
        tiles_list = []
        for r in range(rows):
            for c in range(cols):
                cell = canvas[r * 16 : (r + 1) * 16, c * 16 : (c + 1) * 16]
                if np.any(cell):
                    k = r * cols + c
                    masks[k >> 5] |= 1 << (31 - (k & 31))
                    packed = (cell[:, 0::2] & 0xF) | ((cell[:, 1::2] & 0xF) << 4)
                    tiles_list.append(packed)

        n_present = len(tiles_list)
        n_strips = max(1, (n_present + 15) // 16)
        vh = n_strips * 16
        vw = 0x40
        assert vh <= 64, f"Restored frame vh={vh} exceeds safe VRAM strip height"
        raw = np.zeros((n_strips, 16, 128), dtype=np.uint8)
        for ti, tb in enumerate(tiles_list):
            strip = ti >> 4
            tx = ti & 15
            raw[strip, :, tx * 8 : (tx + 1) * 8] = tb

        rec_tail = struct.pack("<hhBBBB4I", min_x, min_y, cols, rows, vw, vh, *masks)
        return rec_tail, raw.tobytes(), n_present
