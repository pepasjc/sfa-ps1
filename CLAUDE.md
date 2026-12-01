# Street Fighter Alpha: Warriors' Dreams (PS1, SLUS_001.97) — Fast-Load & 8 MB Edition

SFA1 PS1 enhanced: DSM1 fast-load sprite compression, 34 restored CPS2 arcade body frames,
native EX Options & 30 built-in achievements, QSound SPU audio upgrades, and 8 MB RAM mode
(pre-decoded raw tile buffers + pinned/LRU CD file cache).

## Toolkit

Shared tools come from the `pepa` package (pepa-tools, `C:/projects/pepa-tools`), installed
editable in this project's uv env. Before writing a new tool, check whether pepa
has it (`uv run pepa list`). Read first:
- `C:/projects/pepa-tools/docs/lessons.md` (rules learnt across all projects)
- `C:/projects/pepa-tools/docs/systems/ps1.md` (system gotchas)
- `C:/projects/pepa-tools/docs/testing.md` (automatic test layers and `pepa check`)

A tool that turns out generic belongs in pepa-tools (with a provenance line), not here.

## Layout

- `disc/` original dump (`sfa.bin` + `sfa.cue`, never committed) · `build/` output · `work/` scratch · `release/` patches
- `asm/` MIPS assembly (`sfa_dsm.S`) and freestanding C port (`sfa_port.c`)
- `common/ex_ach/` SFA1's EX Options + Achievements runtime (`ex_ach.c/.h`)
- `tools/` this game's build & benchmark tools; `tools/paths.py` holds `ROOT`/`DISC`/`BUILD`/`WORK`/`OUT`
- `tests/` unit / build / scenario test layers (`uv run pepa check`)

## Rules

- Never commit game data: images, extracted files, dumps, savestates, memory cards, screenshots, audio bytes.
- Machine paths: `~/.pepa/config.json`, overrides in git-ignored `local_paths.json`. Never hardcode in code.
- Automatic tests (`uv run pepa check`) must pass before finishing; never re-record goldens without visually checking them.
- Upper 8 MB RAM must stay strictly below `0x807E0000` (128 KB safety margin below 8 MB BIOS stack).
- `8MB RAM` badge on Mode Select appears ONLY in 8 MB mode, NEVER in 2 MB mode.
- Commits: no AI attribution.
