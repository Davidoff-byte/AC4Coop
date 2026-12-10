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
| `ship-population.md` | every ship source, identity, keep-alive | (pending) |
| `mp-replication.md` | what AC4BFMP replicates (checklist) | (pending) |
| `world-objects.md` | barrels, loot, survivors, animals, props | (pending) |
| `spec-lifetime.md` | do borrowed specs die under live replica bodies (R6 crash lead) | (pending) |
