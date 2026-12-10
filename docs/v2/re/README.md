# Full-scope RE job (2026-12-10)

The owner, 2026-12-10: "launch a full scope RE job to RE everything we even remotely touch or are involved with for the
features" (goal: `docs/v2/design/parity.md`). One read-only static agent per subsystem, IDA (SP idb, MP idb where asked),
under RULES-RE.md: every claim cites a VA / offset / file:line, every negative carries METHOD / COVERED / NAMES, live facts
are marked UNVERIFIED. These are leads with addresses, not verified behaviour: each fix built from them ships behind a
flag at 0 with its own pre-registered scenario.

| report | question | headline (as reported; check the report) |
|---|---|---|
| `spec-loading.md` | build any object from a data id on demand | possible: AddLoadTask `sub_A2A6C0` / bundle loader `sub_74EEE0` (done = loader byte 0); "noSpec" is spawnlib's own limit; one live check left (params+0x88 ids as roots) |
| `ship-crew.md` | how crew stay on a moving deck; why ours fall | physics hierarchy carry (`sub_74EF20`, CC+0xB0); ours: 150 ms crew vs 400 / 250 ms hull delay, physics=0 writes -> `[Coop] CrewDeck` |
| `entity-lifecycle.md` | add/remove queue, the R6 crash | +0xD0 = world-membership count; travel sweep = +0x50 mask 4 (runtime-built); R6 crash = an NPC's CharacterAI statechart during its removal, **not** the double-removed ghost (refuted statically); gear clones / puppet also removed blind |
| `fort-state.md` | the whole fort state | towers: DestroyAllTowers `sub_1B94670`, health +0x16C, state 6; capture is data-driven (no exe setter); MapIcon flag diff is HideIfUnknown, not ownership |
| `ship-visuals.md` | sails, fire, damage on every ship | AI sails on bound hulls follow the guest's own AI (nav apply `sub_1A64880`); fire choke points `sub_1724940` / 0x1747BF0 / `sub_1724AE0`; per-hit damage stages not mirrored |
| `npc-spawning.md` | NPC sources and a guest suppression point | SpawningRequest::Spawn `sub_79B8D0`; the naval decline owner is the CrowdHerder (land crowd too); replica bodies are unspawnable by the guest's engine; mission spawns must not be refused |
| `ship-population.md` | every ship source, identity, keep-alive | the guest decline owner is the CrowdHerder (non-ship members refused too -> `DeclineShipsOnly`); ghosts lost through the herder's re-test of released requests (`sub_198F080` / `sub_F8F260`), not the KeepFar call; wanted hunters and GameplayCoordinator ships never refused; MP: no naval code |
| `mp-replication.md` | what AC4BFMP replicates (checklist) | Quazal Net-Z ("HackNetZ") duplicated objects, 29 net classes / 111 fields / 197 calls; relevance 45 m out / 35 m in with a full snapshot; ranked GAPs: re-sync on re-entering range, first-come lock on contested actions, NPC awareness state, status effects; no naval net class |
| `world-objects.md` | barrels, loot, survivors, animals, props | one timer-seeded RNG stream (`sub_A36900`): rolls must be relayed as results; sink drops (barrels, survivors) rolled per copy (`sub_1205B30` / `sub_1205E20`) -> relay + force (`sub_1205A70` / `sub_1205D60`); supply-drop take not relayed |
| `spec-lifetime.md` | do borrowed specs die under live replica bodies (R6 lead) | **refuted**: statechart descriptors are static .data; the bad pointer is a CSrvPickpocketBump machine's per-instance active-state record; rule kept for 0x00F8F34A: hold the spec from submit to the request dtor |
| `r6-statechart.md` | the R6 machine-state fault: our detour in the deliver chain, double shutdown, races | one live state instance's descriptor field (+4) overwritten (writer UNPROVEN; fits a concurrent run of the sibling timer state sharing its arena slot); our SharedCollect deliver detour (frame #08) refuted as cause; the engine holds no lock around the deliver -> `StatechartGuard` (skip a transition on a bad chain) |
