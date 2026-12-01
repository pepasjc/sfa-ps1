"""Project paths. Every tool imports these instead of building its own."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DISC = ROOT / "disc"          # original dump (not committed)
BUILD = ROOT / "build"        # patched output
WORK = ROOT / "work"          # scratch
RELEASE = ROOT / "release"

SYSTEM = "psx"
IMAGE_CUE = DISC / "sfa.cue"
IMAGE_BIN = DISC / "sfa.bin"
OUT_CUE = BUILD / "sfa_fast.cue"
OUT_BIN = BUILD / "sfa_fast.bin"
IMAGE = IMAGE_CUE
OUT = OUT_CUE
