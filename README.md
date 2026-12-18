# AC4 Black Flag co-op

A native C++ plugin that adds co-op (two players; three or four built and tested on one PC) to **Assassin's Creed IV
Black Flag** (2013, AnvilNext, PC 1.08, md5 `2058342866688f780c8b34526a65bc35`). Loaded through an ASI loader;
everything is offsets and detours against `AC4BFSP.exe` (45,056,040 B, sha256 `bc11ad79…ab5150`). No engine source.
Some older files call this build "1.05": that label was wrong, it is the same binary.

**New here? Read [`START-HERE.md`](START-HERE.md) first** (which branch, how to build, where everything is), then
[`docs/v2/STATUS.md`](docs/v2/STATUS.md).

The current mod is **v2** in `v2/` (rewrite started 2026-11-28, rules in `docs/v2/ARCHITECTURE.md`). `src/` and
`AC4Coop.sln` are v1, frozen and kept for reference; `docs/STATUS.md`, `docs/ops/` and `docs/design/` describe v1.

## Before you run this: which game build

The plugin targets **one exact binary**:

| | |
|---|---|
| file | `AC4BFSP.exe` |
| size | **45,056,040** bytes |
| sha256 | `bc11ad7924e1eca7363ee86aa3332c05386d0a05896c0b7370131daee9ab5150` |

Check yours first — this is the whole compatibility question:

```powershell
$e = "C:\...\Assassin's Creed IV Black Flag\AC4BFSP.exe"
(Get-Item $e).Length
(Get-FileHash $e -Algorithm SHA256).Hash.ToLower()
```

- **Match** → every offset applies. Proceed.
- **Mismatch** — any other build, including a different patch level → the build gate in
  `known_builds.txt` keeps the plugin resident, logs `UNKNOWN_BUILD`, and **installs no patches**. By
  design: it will not crash the game, and it will not do anything either. (v1 had a `[Coop] ForceUnknownBuild=1`
  bypass; v2 has none.)

Porting to another build is a job, not a flag. Start with:

```powershell
py tools\verify_signatures.py
```

It parses the on-disk exe, maps RVA→file offset correctly, re-derives every patched address from the
pattern bases, and compares them against the literals baked into the plugin. **If it fails, the pattern
is wrong — fix the pattern, never the expectation.** A previous port attempt is recorded in
`docs/archive/ops/JOURNAL-2026-11-04.md` §11 (22 of 101 sites resolved); that is the realistic scale.

**Start with [`docs/STATUS.md`](docs/STATUS.md)**: the current state, what is proven and what is not, and
what comes next. Working rules for contributors and agents are in [`AGENTS.md`](AGENTS.md).


## What works (v2, 2026-12-15)

Every row has a pre-registered scenario that passed; the numbers and runs are in `docs/v2/STATUS.md`.

- **Connection:** Epic Online Services by default (lobby, server browser, 6-character join codes, NAT punch-through,
  Epic relay; no port forwarding or Epic account) through a 64-bit bridge; direct UDP as fallback. Host clock shared.
- **On foot:** the partner's body with its animation (S-anim run 2: 100 % action identity both ways with
  `PuppetRetarget`), worn weapons, outfit (rebuilt in about 2 s), idle pose while paused, HUD / map marker, regroup key.
- **Guards:** host-owned guards on both copies, combat, kills both ways, stealth hand-over, paired assassinations with
  the same death variant, hit blood and sound, shared wanted level.
- **Sea:** the host's AI ships on the guest (position error p95 0.06 m in the 2026-12-15 battery), the partner's Jackdaw
  with its look, sails and broadsides, naval combat by ownership, cripple and sink, boarding across copies, crew on deck,
  fort towers and capture, walking on the partner's ship, PvP between Jackdaws, shared plunder.
- **World:** weather and time of day, fast travel together, the guest plays on the host's save, shared chests / shanties /
  animus fragments, civilians and animals relayed near the guest.
- **For other modders:** `v2/sdk` (on `feat/coop-sdk`), a C++ API over everything above, with a plugin entry point:
  `docs/v2/sdk/README.md`.

## What does not, yet

- A two-machine run since the EOS switch: E4 run 1 (2026-12-08) failed with a guest crash at boarding; its fixes are on,
  E4 run 2 has not run.
- Built but not seen working in the game: ship type / livery / damage stages / cripple / re-entry flags, dead guards
  holding their death (`ReplicaDieContext`), the partner's own sword on its body, co-op classes beyond the first checks.
- The partner's body sometimes desyncs on ledges (diagnostics only).
- Guards do not perceive the other player as a player.
- One exe only: another build needs every offset relocated.

## Build (v2)

Visual Studio 2022+ Build Tools, toolset v143, Win32:

```
MSBuild v2\AC4Coop2.vcxproj /p:Configuration=Release /p:Platform=Win32
```

`DevTools` instead of `Release` adds the test pilot and `[Dev]` keys (the scenario rigs need it). Unit tests:
`v2\tests\AC4Coop2Tests.vcxproj`. Install next to `AC4BFSP.exe`: `AC4Coop.asi`, `v2\AC4Coop.ini`,
`known_builds.txt`, an ASI loader, and the `eos\` bridge folder. `tools\package.ps1` builds a kit. Before a commit:
`py tools\spine_gate.py`, `py tools\verify_signatures.py`, `py tools\v2_ini_check.py`.

v1 build (reference only): `MSBuild AC4Coop.sln /p:Configuration=Release /p:Platform=x86 /p:PlatformToolset=v143`.

## Documentation

```
START-HERE.md     start here: branches, build, where things are, what is open
docs/v2/STATUS.md the current state, with the run behind every claim
docs/v2/ARCHITECTURE.md, design/, re/, sdk/, evidence/
docs/STATUS.md, docs/ops/, docs/design/, docs/archive/   v1 (historical)
```

## Rules this project runs on

1. No guessing. Every claim carries a `file:line` or a binary address, or is labelled *unverified*.
2. Every engine call has a receipt in `decomp/units.json`; `tools/spine_gate.py` enforces it.
3. New behaviour ships behind an ini flag at 0 until a pre-registered scenario passes in the game.
4. A measured negative result is a result, recorded with its run and build.
5. Single-player, offline only. No anti-cheat, no DRM work, no piracy.

## Prerequisites — what is NOT in this repo

| needed | why | where from |
|---|---|---|
| **AC4 Black Flag PC 1.08** — `AC4BFSP.exe` 45,056,040 B, sha256 `bc11ad79…ab5150` | every offset targets this exact binary | you must own the game |
| an ASI loader (`dinput8.dll`) | loads `AC4Coop.asi` | any ASI loader works |
| **PS3 debug build `scimitar_final.elf`** | only for reverse-engineering tools | you must provide it — `docs/ops/PS3-SYMBOLS.md` |
| VS 2022+ Build Tools, toolset v143 | building | Microsoft |

The build is `/Brepro`; the ASI's hash still depends on the checkout path, so "same hash" means "same build from the
same directory". Every evidence file names the build it ran.

## Path configuration — `tools/paths.py`

No tool contains an absolute path any more. Everything resolves through `tools/paths.py`:

| variable | meaning | required |
|---|---|---|
| `AC4_GAME_DIR` | game install, the folder holding `AC4BFSP.exe` | yes |
| `AC4_KNOWN_EXE` | the build the offsets were derived from | yes |
| `AC4_TARGET_EXE` | a different build being relocated onto | no |
| `AC4_PS3_ELF` | PS3 debug executable with DWARF (`scimitar_final.elf`) | only for RE tools |
| `AC4_SYMBOLS` | folder with `functions.jsonl` / `functions_v2.jsonl` | only for RE tools |
| `AC4_WORK` | scratch root (IDA databases, dumps) | default `./work` |
| `AC4_EVIDENCE` | where tools write output | default `./docs/evidence` |

Check what it resolved:

```powershell
py tools\paths.py
```

Each tool prints usage and exits 2 rather than crashing when a required path is missing.

