"""Project test setup. Fixtures (dump, built, emu, golden, project) and layers
(unit / build / scenario) come from pepa's pytest plugin (see pepa-tools docs/testing.md).

tools/ is put on sys.path so tests can import this project's tools (`paths`, `build_sfa`, `audio_sfa`).
"""
import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1] / "tools"
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))
