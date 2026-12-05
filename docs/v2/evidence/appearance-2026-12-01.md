# S-appearance: the partner's ghost wears the partner's customization (2026-12-01)

Feature: `[Coop] PeerShipLook` (default 0, needs `PeerShip`); design and RE map `docs/v2/design/ghost-appearance.md`.
Scenario: `tools/scenarios/S-appearance.ps1` + `appearance_rig.ps1` + `tools/appearance_judge.py`, pre-registered in
commit `cd624da` (pushed to `fork/feat/ghost-appearance` before the first run). Two copies on one PC, Havana boot save
`D:\AC4-RE\saves\havana-checkpoint-20261129-070951`.

## Static verdicts (before any run)

| check | result |
|---|---|
| build (DevTools, `v2\AC4Coop2.vcxproj`, OutDir `bin\v2\appearance\`) | builds, 0 warnings; commit `cd624da` tree clean, ASI sha256 `E8748A50E0485C64B3ABB0B9CE0246522A5DFCFFF8198D1939880EAB90A13BFE` |
| `py -3.14 tools\spine_gate.py` | VERDICT: OK (units 00717C30, 00872BF0 added; 0 engine calls without a unit) |
| `py -3.14 tools\v2_ini_check.py` | PASS (87 table keys, 87 template keys) |
| judge self-test (synthetic lines in the emitted formats) | positive case all True; a ghost reading back its own selection after the rebuild: A2=False ALL=False |

## Runs

(filled in per run: build hash + commit, verdict line, the judge's lines, frames)
