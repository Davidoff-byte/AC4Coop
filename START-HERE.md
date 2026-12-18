# Hand-off (2026-12-18)

This is the state of the AC4 Black Flag co-op mod on the day it was handed over. Read this file first, then
`docs/v2/STATUS.md`.

## What it is

A native C++ ASI plugin that adds co-op (2 players, 3-4 built) to **Assassin's Creed IV Black Flag**, PC 1.08,
`AC4BFSP.exe` 45,056,040 B, sha256 `bc11ad7924e1eca7363ee86aa3332c05386d0a05896c0b7370131daee9ab5150`
(md5 `2058342866688f780c8b34526a65bc35`). Older docs say "1.05": that label was wrong, it is the same binary
(`feat/live-tests`, 2026-11-16). Any other build is refused by the build gate.

There are two codebases in this repo:

| | Folder | State |
|---|---|---|
| **v2** | `v2/` (`v2/AC4Coop2.vcxproj`, ini `v2/AC4Coop.ini`, tests `v2/tests/`) | **the current mod.** Rewritten from 2026-11-28 under the rules in `docs/v2/ARCHITECTURE.md` |
| v1 | `src/`, `AC4Coop.sln` | frozen (ARCHITECTURE.md names a tag `v1-final`, which is not on GitHub); its docs are `docs/STATUS.md`, `docs/ops/`, `docs/design/`. Reference only |

The repository started from the initial commit of Kamzik123/AC4Coop; that skeleton was fully replaced (`CREDITS.md`, `docs/archive/MIGRATION-OFF-UPSTREAM.md`).

## Which branch

| Branch | What | Use it for |
|---|---|---|
| `rewrite/v2` | the integrated v2 mod, last merge `224f3cc` (2026-12-14) | the stable base; all gates were green at `f23c9f6` |
| `feat/coop-sdk` | `v2/sdk` (one API for the engine), co-op classes, the SDK audit fixes, plugins; includes `feat/object-spawn` and `feat/movement-sdk` up to `5070036` | the newest code. **Not merged into `rewrite/v2`** (+32 commits) |
| `feat/movement-sdk` | movement SDK, S-anim (100 % animation identity), spawner / ship RE, the 2026-12-15 ship battery | its last 12 commits (2026-12-14/15) are in **neither** branch above |
| `feature/coop-hotswap` | one commit after the merge: weapon "In hand" | small, not merged |
| older `feat/*`, `re/*`, `docs/*` | v1-era work. Not in `rewrite/v2`: `fix/shipmirror-v2` (+7), `feat/live-tests` (+5), `re/guard-spawn-probe` (+5), `feat/enemy-placement` (+3), `feat/ship-fields` (+2), `re/humanik-ik-s2` (+2), and one commit each on `docs/lobby-code-12`, `docs/pose-sync`, `docs/review-phase1-a`, `docs/review-phase1-b`, `re/guard-alert-apply`, `re/shipmirror-crash` | history |

First job for whoever continues: merge `feat/coop-sdk` + `feat/movement-sdk` into one line, then run the gates and the
sea / shipped scenarios on that build.

**Not on GitHub yet** (on the previous owner's PC on 2026-12-18; ask for them if you need them):
`compat/kamzik-2026-12-14` (3 commits: run beside AC4BFCommunityPatches, hotkeys moved off Community Patches' keys,
shipped ini with those keys) and `compat/kamzik-hotswap-2026-12-14` (1 commit: the hot-swap panel inside the
Community Patches window). The compatibility study behind them found one shared code site, `0x016FAACD` (Human update;
Community Patches' Cheats module and our tick both patch it; the co-op now chains), plus `0x004065A0` (window style:
co-op skips its detour when `WindowMode.dll` is loaded), and key clashes on F9 / F10 / F11.

## Build and run (v2)

- Visual Studio 2022+ Build Tools, toolset v143, Win32: build `v2/AC4Coop2.vcxproj` (configurations `Release` and
  `DevTools`; DevTools adds the test pilot and the `[Dev]` keys, and is the one the scenario rigs need). Output
  `bin/v2/<Config>/AC4Coop.asi`.
- Unit tests: `v2/tests/AC4Coop2Tests.vcxproj`.
- Install next to `AC4BFSP.exe`: the ASI, `v2/AC4Coop.ini`, `known_builds.txt`, an ASI loader (`dinput8.dll`), and the
  `eos/` bridge folder for the default Epic Online Services transport (`docs/v2/design/eos-core.md`; without it the ASI
  falls back to direct UDP). `tools/package.ps1` builds a kit.
- Paths for tools: `AC4_GAME_DIR`, `AC4_KNOWN_EXE` etc. through `tools/paths.py`.
- Gates before a commit: `py tools/spine_gate.py` (every engine call has a receipt in `decomp/units.json`),
  `py tools/verify_signatures.py`, `py tools/v2_ini_check.py`, and on `feat/coop-sdk` `tools/sdk_layer_gate.py` and
  `tools/sdk_curate.py --check`.
- Tests in the game are pre-registered scenarios: `tools/scenarios/S-*.ps1` with a `*_judge.py` each, usually two game
  copies on one PC (`proxy/version` lets two copies run). Evidence goes to `docs/v2/evidence/` with the build named.

The plugin does not depend on BF-RW. (The wider suite's Rust tools do; that is not this repo.)

## Where the knowledge is

| Need | File |
|---|---|
| what works, with the run that proved it | `docs/v2/STATUS.md` |
| architecture and its rules | `docs/v2/ARCHITECTURE.md` |
| per-feature design notes | `docs/v2/design/` |
| reverse-engineering notes (spawner, movement, entity lifetime, ship visuals, co-op classes...) | `docs/v2/re/` |
| the SDK for other modders | `docs/v2/sdk/README.md`, `docs/v2/sdk/API.md` (on `feat/coop-sdk`) |
| evidence per run | `docs/v2/evidence/` |
| v1 history | `docs/archive/`, `docs/ops/`, `docs/STATUS.md` |
| working rules | `AGENTS.md`, `docs/ops/LESSONS.md` |

The private reverse-engineering workspace (IDA databases, PS3 symbol extracts, run logs, dumps) is not in this repo and
cannot be: it holds game-derived data.

The day-by-day development journal is kept privately by the previous owner and is not in this repo; the commit
messages carry the same commit-level detail, and the per-feature resume points are in the design notes named below.

## Open at hand-off

1. Merge `feat/coop-sdk` and the last 12 commits of `feat/movement-sdk` into `rewrite/v2` (or make one of them the main
   line), then run the gates and S-shipped / S-sea-defaults on the merged build.
2. Live tests still owed: the ship-sync flags `ShipLook` / `ShipDamage` / `ShipCripple` / `ShipReentry`
   (`docs/v2/design/ship-sync.md`); `ReplicaDieContext` after `2c32ab0` (`docs/v2/evidence/dead-guards-2026-12-13.md`);
   `PuppetWeaponMeshSwap=1` (`docs/v2/design/customization-relay.md`, "Where we stopped"); `CivKeepPaired` and the
   civ load radii (`docs/v2/design/civilian-relay.md`, "Status / resume here"); co-op classes C3-C5
   (`docs/v2/re/coop-classes.md`); whether `CrewKeep` should default to 1.
3. The partner's body desyncs on ledges (diagnostics only, `PuppetSkinDiag` / `FocusDiag`); one 21 s guest freeze after
   teleport + puppet spawn, cause unknown (`b181662`).
4. Two machines: E4 run 2 has not run ("Open" in `docs/v2/STATUS.md`).

## Things that are not settled

- **Licence.** The repo has no `LICENSE` file. The upstream skeleton had none either. The owner has not chosen one.
- **Decompiled code.** `decomp/` holds hand-written reconstructions of engine functions (the receipts), and some notes
  quote short decompiler output. Review that before publishing a release.
