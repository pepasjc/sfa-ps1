"""Benchmark Street Fighter Alpha 1 (PS1, SLUS_001.97) battle load time & 60 FPS."""
from __future__ import annotations

import os
import sys

import numpy as np

from pepa.emu.libretro import Emu

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if TOOLS_DIR not in sys.path:
    sys.path.insert(0, TOOLS_DIR)

import paths


def bright_frac(e: Emu) -> float:
    return float((np.array(e.image()).sum(axis=2) > 30).mean())


def main() -> None:
    cue = sys.argv[1] if len(sys.argv) > 1 else str(paths.OUT_CUE)
    tag = sys.argv[2] if len(sys.argv) > 2 else "fast"
    ram8 = "--ram8" in sys.argv
    core = "swanstation" if (ram8 or "--swan" in sys.argv) else None
    system = "psx:swan" if core else "psx"

    out_dir = paths.WORK / "emu"
    os.makedirs(out_dir, exist_ok=True)

    e = Emu(system=system, ram8=ram8, log=False)
    try:
        e.load(cue)
        e.step(1800)
        for _ in range(40):
            e.tap("start", 6, 45)
            if bright_frac(e) > 0.18:
                break
        e.tap("start", 6, 40)
        e.image().save(out_dir / f"{tag}_01_menu.png")

        # Select ARCADE MODE
        e.tap("cross", 6, 30)

        for _ in range(900):
            e.step(4)
            if bright_frac(e) > 0.50:
                break
        e.step(30)
        e.image().save(out_dir / f"{tag}_02_charsel.png")

        # Pick Sagat (PL0D.CHR — largest fighter)
        e.tap("down", 6, 10)
        e.tap("down", 6, 10)
        e.tap("right", 6, 10)
        e.tap("right", 6, 10)
        e.tap("cross", 6, 20)
        e.tap("cross", 6, 20)
        e.tap("cross", 6, 15)

        for _ in range(400):
            e.step(2)
            if bright_frac(e) < 0.12:
                break

        f_load_start = e.frames
        load_f = None
        for s in range(1, 2400):
            e.step(1)
            if s % 2 == 0 and bright_frac(e) > 0.50:
                load_f = e.frames - f_load_start
                break

        e.step(360)
        shot_start = out_dir / f"{tag}_start.png"
        e.image().save(shot_start)

        btns = ["right+square", "right+triangle", "circle", "up+right+cross", "left+square", "down+circle"]
        prev = np.array(e.image())
        changed = 0
        for f in range(300):
            b1 = btns[(f // 12) % len(btns)] if (f % 12) < 5 else ""
            e.step(1, b1)
            cur = np.array(e.image())
            if not np.array_equal(cur, prev):
                changed += 1
                prev = cur

        shot = out_dir / f"{tag}_combat.png"
        e.image().save(shot)
        load_s = f"{load_f / 60.0:.2f}s" if load_f is not None else "N/A"
        print(f"[{tag}] SFA1 (Arcade, Sagat): load={load_f}f ({load_s}) | unique={changed}/300 ({changed*60.0/300.0:.1f} fps) | start={shot_start} | combat={shot}")
    finally:
        e.close()


if __name__ == "__main__":
    main()
