# PuppetGear=2 in a real fight (2026-12-06)

S-gear2 run 71 PASS proved the stream by poking the host's source (hidden bit, bone byte); a real draw was never seen (pad
X gave no swing in 5 tries, no fight could be started). S-combat-own makes the guest fight its owned guards natively, so a
real draw / sheath can happen there.

## Pre-registered (before the run)
S-combat-own arm 1 (`-Conflict -AliasKeep -Hold -Rebody`, as the HitFx runs) with the shipped flags and `-Extra Coop.PuppetGear=2`, play79 asi 9fbfffa1 (e99cf24 code), (its own oracle unchanged, reported).
Judge `tools/gearfight_judge.py` over both whole logs:
- **G1:** the guest made >= 1 worn-weapon change (kind / bone / hidden differs from its previous self line), else INVALID.
- **G2:** >= 90 % of the guest's changes show on the host ("[Gear] peer 1 ...", same kind / bone / hidden) within 1.0 s.
- **C:** 0 crash contexts.
PASS iff G1, G2, C. Reported: the host's changes and their mirror, and the drawn-state local translations.

## Run 1 (2026-12-06 18:24-18:33, play79 asi 9fbfffa1; host 16308, guest 9408): INVALID (G1)
S-combat-own arm 1 PASS (reported). Judge: guest changes 0, host changes 0. The guest logged its five worn weapons once
(types 1A / 07 / 08 / 1E / 0E, kind 2, hidden 0) and no change after: in S-combat-own the guest's player is passive while
the guard attacks it, so it never swung or drew. The host mirrored the five initial lines ("peer 0 ..." on the guest,
"peer 1 ..." on the host). 0 crash contexts.

## Amendment 1 (before run 2)
`S-combat-own -PadAttack` (new, infrastructure): in phase S's 25 s window the guest's player also taps pad X (0.12 s)
every 2.5 s, 10 taps (runs 4-11 of S-combat-own did 30 such taps, so its player swung). G1, G2, C unchanged.
S-combat-own's own verdict is reported only (the taps change its C2 window).

## Run 2 (2026-12-06 18:36-18:45, play79 asi 9fbfffa1; host 13112, guest 9148): PASS by the letter; no draw seen
S-combat-own arm 1 PASS (reported; the guest took 3 hits in the window). Judge: `G1=True G2=True`, guest changes 10, on
the host within 1 s 10; host changes 0. 0 crash contexts.
- The 10 changes: all five worn weapons hidden 1 at local 167.484 and hidden 0 at 167.609 (kind and bone unchanged),
  78 ms after the rig's `[Pilot] teleport` to the guard (167.406). It is the engine hiding the gear around a
  teleport, not a draw. The 10 pad-X taps after it gave no worn-weapon change.
- So the stream carries a real, engine-made hide/unhide to the partner 10/10 within 1 s (no poke). A real draw or
  sheath (a bone change) was still not seen: whether pad X swung is not shown (the earlier S-gear2 work saw no swing
  from pad X either), and whether a drawn sword is one of the five streamed types is UNVERIFIED.
