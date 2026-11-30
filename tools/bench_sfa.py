"""Benchmark Street Fighter Alpha 1 (PS1, SLUS_001.97) battle load time & 60 FPS."""
import sys, os
import numpy as np
sys.path.insert(0, os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "common")))
from emu import E

cue = sys.argv[1] if len(sys.argv) > 1 else r"C:\projects\sfa-ps1\disc\sfa.cue"
tag = sys.argv[2] if len(sys.argv) > 2 else "stock"

def bright_frac(e: E) -> float:
    return float((np.array(e.image()).sum(axis=2) > 30).mean())

e = E(cue=cue)
e.step(1800)
# Tap start until Title Screen appears (nb > 0.18), then start -> MODE SELECT
for _ in range(40):
    e.tap("start", 6, 45)
    if bright_frac(e) > 0.18:
        break
e.tap("start", 6, 40)
e.shot(f"{tag}_01_menu")

# Select ARCADE MODE
e.tap("cross", 6, 30)

# Wait until PLAYER SELECT is visibly rendered (nb > 0.50)
for _ in range(900):
    e.step(4)
    if bright_frac(e) > 0.50:
        break
e.step(30)
e.shot(f"{tag}_02_charsel")

# Pick Sagat (PL0D.CHR — largest fighter at 584 KB stock -> 386 KB DSM1!)
e.tap("down", 6, 10); e.tap("down", 6, 10)
e.tap("right", 6, 10); e.tap("right", 6, 10)
e.tap("cross", 6, 20)     # pick Sagat
e.tap("cross", 6, 20)     # confirm AUTO/NORMAL
e.tap("cross", 6, 15)     # confirm SPEED if shown

# Wait for NOW LOADING (screen goes dark nb < 0.12)
for _ in range(400):
    e.step(2)
    if bright_frac(e) < 0.12:
        break

f_load_start = e.f
load_f = None
for s in range(1, 2400):
    e.step(1)
    if s % 2 == 0 and bright_frac(e) > 0.50:
        load_f = e.f - f_load_start
        break

# Wait for VS overlay & Round 1 Fight to finish
e.step(360)
shot_start = e.shot(f"{tag}_start")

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

shot = e.shot(f"{tag}_combat")
load_s = f"{load_f/60.0:.2f}s" if load_f is not None else "N/A"
print(f"[{tag}] SFA1 (Arcade, Sagat): load={load_f}f ({load_s}) | unique={changed}/300 ({changed*60.0/300.0:.1f} fps) | start={shot_start} | combat={shot}")
