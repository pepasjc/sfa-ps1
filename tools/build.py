"""Standard pepa entry point (used by `pepa check`'s `built` fixture)."""
from __future__ import annotations

import os
import sys

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if TOOLS_DIR not in sys.path:
    sys.path.insert(0, TOOLS_DIR)

import build_sfa

if __name__ == "__main__":
    build_sfa.main()
