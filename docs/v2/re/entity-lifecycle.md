# Entity lifecycle the mod depends on: command queue, +0xD0, sweep flag, handles, R6 crash (static RE, 2026-12-10)

Static only. IDA 9.3 on `D:\AC4-RE\ida\AC4BFSP.exe.i64` (session shared, nothing written) and `AC4BFMP.exe.i64`. Code refs
are `ref/AC4Coop-sail` rewrite/v2 as checked out today. "V" = read this session (decompile / disasm / bytes). "D" = from a
project doc, not re-read. Crash data: `local/r6-crash/AC4Coop_crashctx_11004_1.txt`, `local/r6-crash/phase1_log_11004.txt`.

## Question

Where are World add/remove commands consumed and what does a processed remove do; what is entity +0xD0 and does a double
remove corrupt state a later unload walks; what crashed in R6 (vts 0x026D3CD8 / 0x02706498 / 0x027218E8, list walked by
sub_9F93F0); what the sweep flag at +0x50 means and which of our entities carry it; how entities die (dtors, handle
refcounts) and how to tell "alive and in world" from any thread; every entity pointer the mod keeps; a safe-handle recipe.

## Findings

### F1. The command queue (V)

- Producers: `sub_5A7F20` (add, from World::AddEntity 0x0070E860 -> sub_5A8A80) and `sub_5A8080` (remove, from
  World::RemoveEntity 0x0070E880 -> sub_5A8AC0). Each builds a 64-byte command: `+0` type (0 add, 1 remove, 8 no-op),
  `+4` world handle record, `+8` entity handle record, `+0x30` u16 (add only: AddEntity's 3rd arg). Both records are taken
  with `sub_A0BE50` (strong ref, `lock xadd [rec+8],1` at 0x00A0BEA4), so **a queued command keeps the entity alive**.
- Normal mode: ring under the CS at mgr+0 (`dword_2AC17A0`): base +0x1C, count +0x20, tail +0x24, head +0x28, cap +0x2C;
  producers bump +0x38 (0x005A7FCF / 0x005A8129). Deferred mode (`byte_2AC17A9` set): CS +0x138, array +0x154/u16 +0x15A;
  a remove first scans the pending ring (+0x15C..+0x16C) for the same entity and turns that command into type 8 (cancel,
  0x005A81B3) instead of queueing.
- Consumer: `sub_5A89A0` = "::Engine::ExecuteCommands" (wrapper `sub_5A8B00`, string 0x01E536C8). It drains the ring in
  `sub_5A66E0` (copy out under the CS 0x5A6751, drop the ring's refs 0x5A6788/0x5A67A8, run `sub_5A54C0` on the copy, the
  copy's refs drop in `sub_5957D0`). Callers of sub_5A8B00: `sub_467CE0` x8 (the world shutdown sequence; it also runs the
  sweep, 0x00467EDF), `sub_467C30` 0x00467C5C, `sub_468030` 0x0046806A, `sub_563970` 0x00563A70. It runs on an engine job
  worker: in the crash the chain ends `0x005A89C8 -> 0x00A327A6` (`sub_A326D0`, the worker loop that runs task vt[7]),
  tid 9236. Which caller is the per-frame one: UNVERIFIED (ebp-chain skips frame-less functions).
- `sub_5A54C0` case 0 (add, 0x005A54E3): `ent+0xA8 = cmd+0x30` (the removal-callback id), then `sub_50A8C0`:
  `world+0x880 == 1` and (`ent+0x58 != 0` or `ent+0xD0 != 0`, 0x0050A8D5) -> `vt[30]` (+0x78, Entity `sub_5133E0`: sets
  +0xC0 = world, `sub_561ED0` list insert, graphics add `sub_9243C0`).
- Case 1 (remove, 0x005A5517): ecx = resolved entity (no null check), `sub_50A900`: **if `ent+0x58 == 0 && ent+0xD0 > 0`
  return (no-op), else `jmp vt[31]`** (+0x7C) (0x0050A903..0x0050A918).
- vt[31]: Entity `sub_513460`; EntityGroup (ship) `sub_4F8B50` = children at +0x140 get `vt[31](world, 1, a4)`, then
  sub_513460. sub_513460 (0x00513460):
  1. if the 5-bit type at qword+0x50 bits 46..50 == 0xC and `world+0x44` resolves: `sub_4881A0` releases the entity's
     slot in that registry (keyed by its `AutoFakeEntityComponent`, class-info 0x02751FD8) - **runs even when the entity
     is already out of the world** (no +0x5C test before it, 0x0051346E..0x00513496);
  2. only if `ent+0x5C` (world) != 0: vt[24] (+0x60) unless `sub_45BEE0`; graphics remove `sub_924410` (if a3 == a4 == 0);
     `sub_561E10(world+0x7C, ent)`: vt[22] `sub_513360` (fires the +0xA8 callback through `sub_72E570`, sets +0xA8 =
     0xFFFF, then every component's vt[37]), `sub_561AF0` per component, `+0x5C = 0` (0x00561E62), erase the world-list
     slot `+0xC4` (`sub_5559F0`, drops the list's strong ref), `+0xC4 = -1` (0x00561E8F); then `+0xC0 = 0` (0x005134D0).
- A processed remove destroys nothing and unregisters no statechart by itself; the +0xA8 callback is where subsystems
  react (for NPCs: the population manager, F3). Destruction happens only when the strong count reaches 0 (F5).

### F2. +0xD0 = world-membership count (V)

- Writers found (lea r,[r+0D0h] + lock xadd): +1 `0x005A7F2E` (queued add), -1 `0x005A808E` (queued remove), +1
  `0x0050EE45` (Entity vt[8] `sub_50EE30`, immediate add -> vt[30]), -1 `0x0050EE95` (vt[9] `sub_50EE80`, immediate
  remove -> vt[31] when `+0xD0 <= 0` or +0x58). vt[8]/vt[9] skip when +0x50 bit 5 (mask 0x20) is set.
- Readers (`cmp [ecx/eax+0D0h],0`): 0x0050A8D5, 0x0050A909, 0x0050EE67, 0x0050EEA9, and Graphic::CommandManager
  `sub_924F60` (string 0x0259506C): graphics add only if `+0xD0 > 0 || +0x58` (0x00924FA2); **graphics remove only if
  `+0xD0 == 0 || +0x58`** (0x0092500C, an equality test).
- Double remove (R1 then R2, entity added once): +0xD0 = -1. R2 still runs vt[31] (because -1 <= 0). Effects, all static:
  - (a) +0x5C is already 0, so step 2 of sub_513460 is skipped: no second list erase, no second callback, no graphics op.
  - (b) type 0xC only: a second `sub_4881A0` on a slot already reset to the empty sentinel `0x04DD5F8C` decrements the
    shared sentinel's count (`dword_4DD5F94`), or a later occupant's. Whether our ships/humans are type 0xC: UNVERIFIED.
  - (c) a later AddEntity brings +0xD0 to 0: the add is skipped (0x0050A8DC), the entity never re-enters the world.
  - (d) if R2 lands before the graphics remove that R1 queued is processed, `+0xD0 == -1` fails the 0x0092500C test and the
    render side keeps the entity (dangling once it dies). In R6 R2 came 5.2 s after R1 (log 112414 vs 112842): not hit.
  - None of these touches an NPC's AI statechart or the world entity list a later unload walks.

### F3. The R6 crash, identified (V + crash file)

- Fault: eip 0x009F9444 in `sub_9F93F0` (V): `for (i = this; i; i = i[9]) push i` - the walk of a **statechart state
  descriptor's parent chain** (+0x24), node 0x36B30192 (odd address: garbage). Caller `sub_9FF020` (ret 0x009FF13B is the
  first call, on the *source* state) = least-common-ancestor of a transition. Its caller `sub_A01BA0` (ret 0x00A01F7D)
  takes `*(active_state + 4)` = the descriptor of the top active state of a statechart runtime.
- Path (ebp chain, each VA V): remove command case 1 (0x005A553B) -> Entity vt[31] `sub_513460` -> `sub_561E10`
  (0x005134D0) -> vt[22] `sub_513360` -> +0xA8 callback (0x005133A0) `sub_736010` -> `sub_4496B0` (0x004498E5) ->
  population manager vt[1] `sub_5BEEA0` (0x005BEFC4) -> `sub_1ABF2A0` (0x01ABF310) -> `sub_5C5CF0` (record state = 6) ->
  `sub_709FA0` (walks the entity, via its own handle +0xC8, and its group) -> per member `*(ent+0xE8)` -> `sub_1A2F8B0`
  -> `sub_A014A0(ai, dword_2AC0BCC)` = deliver to `ai+0x20` -> **our collect detour** (frame #08, asi+0x605FC) ->
  `sub_A00FD0` -> `sub_A00470` -> `sub_A01BA0` -> exit a state `sub_9FED90` -> shut down its child statechart
  `sub_9FDF00`/`sub_9FDE20` (`sub_A01BA0(child, top-of-stack, root)`) -> `sub_9FF020` -> fault.
- The torn-down entity (frame values from the dump): entity `0x3BF7DE70` (vt 0x01E4CE90 Entity, the Human vtable; it is
  sub_5C5CF0's `edi` saved at +0x7C8), its `+0xE8` = `0x3EB51260` vt 0x026E34D8 **BhvGenericNPC** (sub_1A2F8B0's arg at
  +0x7C4; class-info global 0x029C8F0C -> 0x029D3550 "BhvGenericNPC"), `*(bhv+0x1C)` = `0x3BF94F20` vt 0x026D3CD8
  **CharacterAI** (class map). Other stack objects of the same NPC: 0x3807FE80 vt 0x02706498 **CSrvPickpocketBump**,
  0xFC6AD2C0 vt 0x027218E8 **CSrvGroundNavigation**, 0x3E65FA80 vt 0x02712F60 **CSrvNPCHealth** (all from
  `ops/evidence/class-info-map.tsv`), vt 0x026AA778 / 0x02705BC4 StatechartState, 0x01E7F474 = the base `Object` vtable
  (what a destructed object's memory shows after `sub_63C280` -> `sub_9EE2A0` -> `sub_A1C980`).
- So the crash is **a BhvGenericNPC human (CharacterAI) being world-removed by an engine path**; not a ship, not the
  puppet (puppets in the crumbs: 3A599CF0, 2D74B480, 3E94B410, 37B75AF0, 3CD69DB0, 3A041AE0), not removed by our crumbed
  removers (the last ship::Remove / puppet::Remove crumbs are 35 s / 89 s before the crash).
- Timing (log): host followed ft3 at 2345.2 s, "in world gen 9" at 2357.891; the last log line is 2409.110 at sea, both
  ships sailing; the crash is ~0.3 s later (crash tick 2891968 vs host 2891953208 us at 2409.000). It is **not** during a
  world unload (the R6 row's "during ft3" is 51 s off). The double-removed ghost 390ED230 belonged to the world left at
  2226-2238 s.

### F4. +0x50 "bit 4" is mask 4 (bit 2): the runtime-instance flag (V)

- The sweep test is `shrd edx,eax,2; test dl,1` (0x00562168 / 0x0056216F): qword+0x50 bit 2 (mask 0x4). Set -> queue
  `sub_5A8AC0` (0x0056217D); clear -> `sub_507B00` (0x00562174: `sub_60C990` if +0x78). Sweep = `sub_718780(world)` ->
  `sub_562110(world+0x7C)`, every world entity in the +4 list; in R6 it ran as a job (log 112414: 0x00562182 <-
  0x0071878B <- 0x00406839 `sub_4067C0`, the job runner); `sub_467CE0` calls it for every world except `*(dword_2AC17AC+0x4C)`.
- Setters (or imm8 4 at [r+50h]): `sub_527BA0` 0x00527BCE (Duplicate: |= 4 | 8 | 0x800000), `sub_526590` 0x00526593
  (same three flags; called by builder vt[19] `sub_5FD520` (builder vt 0x01E57790) and `sub_5FD730` (vt 0x01E577E0),
  which `sub_5FAC00` BuildEntityWithSelector calls as `this->vt[19]`, plus 7 more callers), `sub_1889620` 0x0018967C,
  0x004B7CC8, 0x0093EA55, 0x016D3A1D / 0x016D3CF1 (`sub_16D3930`/`sub_16D3BD0`, which then AddEntity), 0x01B824D0,
  0x01CF2D23. Clear: entity ctor `sub_52A4A0` 0x0052A5AA (`and [esi+50h], 0FFFFFFFBh`). Meaning (from the uses): the
  entity was instantiated at runtime, not loaded with the world; the unload sweep removes it.
- Our entities: gear clones and smoke instances (built with sub_527BA0 -> set, V); the partner ghost (live: swept, log
  112414); puppet (set if its cached builder is vt 0x01E57790/0x01E577E0: UNVERIFIED); replica bodies and replay hulls
  (engine spawner: UNVERIFIED, expected set like the ghost).

### F5. Handles, refcounts, destruction (V)

- HandleContainer entry (20 bytes, `sub_A0BBF0`): `+0` object, `+4` weak count, `+8` flags | strong count (low 24 bits),
  `+0xC` u64 id (unique per object: the object's id or minted by `HandleContainer_MintID`). Flags: bit31 attached
  (resolve = `obj & (flags >> 31)`, set when the id matches in `sub_A04330`, the attach flush run before each
  ExecuteCommands in sub_467CE0), 0x1000000 destroy queued, 0x4000000 record freed, 0x8000000 never destroy.
- Strong 0 -> `sub_A0C160`: if obj null, 0x8000000 or `byte_4DD5F03` -> `sub_A08710` only (**object not destroyed: leak**);
  else set 0x1000000 and queue (`sub_A03B10`). Flush `sub_A0B150`: strong back above 0 -> un-queue; else `obj->vt[7]`
  (0x00A0B20D; Entity vt[7] `sub_513160` unloads every component), `sub_A2EFA0` -> deferred-delete ring, clear 0x1000000,
  `sub_A08710(rec)`. The ring is drained by `sub_A29D90`: `vt[0](obj, 0)` + free (0x00A29E24 = the `ship dtor` crumb's
  frame).
- `sub_A08710` clears obj and bit31 **only when weak == 0 and strong == 0**. The entity holds a weak ref on its own record
  (+0xC8; the dtor `sub_526D90` drops it, then frees the record via `sub_A094D0` if nothing else holds it). So between
  vt[7] and the deferred dtor, and after it while anyone else holds a weak ref, the record **still resolves to the dead
  entity**; only `strong == 0` tells it apart.
- Dtors: ship vt 0x01E4A128 slot 0 `sub_503480` -> `sub_4FFE70`; Human/Entity vt 0x01E4CE90 slot 0 `sub_52A950` ->
  `sub_526D90` (deletes components +0x60/u16 +0x66 via vt[0], frees +0xAC, +0xD4, +0x78; drops weak refs on +0xC8 and
  +0x68; base `sub_63C280`).
- Ghost 390ED230 had no dtor after its sweep removal + our second removal (log 112414, 112842; no "ghost destroyed").
  F2 shows the double remove does not hold a ref. Candidates: a strong ref held elsewhere, or the leak branch of
  sub_A0C160 (`byte_4DD5F03` / 0x8000000) during the unload. UNVERIFIED.

## Crash verdict

**"A double-removed ship explains the garbage node in sub_9F93F0": REFUTED (static), cause of R6: UNPROVEN.**
Method: decompiled every frame of the crash chain (F3) and the full remove path (F1); enumerated what a second remove
executes (F2). The walked list is a statechart **state-descriptor parent chain** of a child statechart under the
**CharacterAI of a BhvGenericNPC human** (0x3BF7DE70), owned by that NPC's AI component; the double remove of a ship only
moves +0xD0 to -1 and (type 0xC only) re-releases an AutoFake registry slot - neither reaches an NPC's statechart; the
crash is 171 s after that double remove, in another world, during play.
Leads (UNVERIFIED, ranked): H-A the NPC's state descriptors were freed under it - descriptors are statechart *data*; the
host fired 49 replica builds from one borrowed spec (log 118296..118378: spec FC5834E0, five fires 13-16 s before the crash)
and OwnedSpecRedirect's note records a spec destructed under its live request; H-B the child runtime or its active stack
was freed earlier (a second teardown of the same AI); H-C our observe-only detour inside the deliver (frame #08).

## Held-pointer table

| kind (where) | held as | engine events that free / unlink it without us | current check | gap / check that detects |
|---|---|---|---|---|
| Puppet (`sync/avatar.cpp` Remote.ent/handle/gen, `g_puppetPub`, `engine/puppet` g_marker) | raw + own handle + WorldGen | sweep at travel (if bit 2 set), world reload, refcount 0 | WorldGen, `npc::StillIs` (handle decodes to ent) | Despawn after a sweep = double remove (no +0xD0 test); StillIs true in the vt[7]->dtor window -> add strong>0 + id |
| Gear clones (`engine/gear` Set.clone[]) | raw | **sweep (bit 2 V)**, refcount 0 | none (Release(false) RemoveEntity blind) | double remove after a travel; test `+0xD0 > 0 && +0x5C` before RemoveEntity |
| Partner ghost (`sync/peership` Ghost.ent/gen; `engine/ship` g_ghost[8]; `engine/faction`, `engine/rewards`, `engine/pvp` g_ghost; `sync/ghostfaction` g_doneEnt/g_flagEnt; `sync/walkship` g_prevGhost; avatar Plan.ghost) | raw + WorldGen | sweep (live V), unspawn queue `sub_5BCBE0` (4 periodic callers blocked by KeepFar, `sub_F9D670` not), refcount 0, leak branch | IsShip (vtable read), WorldGen, RemoveRequested (hook on 0x005A8AC0) | IsShip passes on a removed or freed-not-reused ship; hook misses vt[9] immediate removes; use EntRef + `+0xD0` |
| Bound / replay AI hulls (`sync/ships` Bound.ent/gen, res/resGen, orphans; `engine/spawnlib` g_jackEnt) | raw + WorldGen | naval far unspawn, sink teardown, sweep, refcount 0 | IsShip, WorldGen, RemoveRequested | same as ghost |
| Guard copies / replicas (`sync/owned` Entry.ent/handle/human; `sync/guards` Copy.ent/handle/human; `engine/hitfx` g_body; `engine/pvp` g_aiEnt/g_repEnt) | raw + own handle + WorldGen | population far unload (graceUnloads 138 in R6), corpse cleanup, sweep, refcount 0 | `npc::StillIs`, WorldGen, own-update `lost` | vt[7]->dtor window (strong 0 but resolves): add strong>0 + id |
| Fort towers (`sync/forts` per call; `engine/fort` g_lastEnt) | per call / compare | any | `npc::Alive` per call | same window |
| Travel icon (`sync/travel` g_iconEnt), ReferenceEntity (`engine/travel` refEnt) | raw + WorldGen | world change | WorldGen | not read further |
| status `g_lastEnt`, walkship `g_prevGhost` | compare only | n/a | no deref | none needed |
| Chests / collectables (`sync/collect`) | not read | - | - | UNVERIFIED |

## Safe-handle recipe

`struct EntRef { void* ent; uint32_t rec; uint64_t id; }` - pure reads, any thread (`mem::Read` SEH-guarded).
1. Bind (once the entity is attached): `rec = *(ent+0xC8)`; require `rec != 0x04DD5F8C`, `rec[0] == ent`, `rec[8] < 0`,
   `(rec[8] & 0xFFFFFF) > 0`; `id = *(u64*)(rec+0xC)`. The id is the generation (beats WorldGen: it changes per object,
   survives same-world travels, and catches a record and an address both reused).
2. `Alive(r)`: read the 20-byte record; `obj == ent && (flags & 0x80000000) && (flags & 0xFFFFFF) > 0 &&
   !(flags & 0x05000000) && id == r.id`. strong > 0 excludes the vt[7]->dtor window and a freed entity whose record a weak
   holder keeps (F5).
3. `InWorld(r)`: `Alive && *(ent+0x5C) != 0 && *(int*)(ent+0xC4) != -1`. `RemovalPending(r)`: `*(int*)(ent+0xD0) <= 0`
   (any queued or immediate removal already decremented it: 0x005A808E / 0x0050EE95) - no hook needed.
4. Remove only when `InWorld && !RemovalPending`, then drop the EntRef. Replace RemoveOnce's hook test with this in
   ship::Remove, naval::RemoveHull, puppet::Remove and gear::Release (the latter two have no guard today).
5. Optional pin for the length of one engine call: `lock inc [rec+8]` ... `lock dec`; on (result & 0xFFFFFF) == 0 call
   `sub_A0C160(ecx = byte_4DD5FA0, rec)`. Do not hold a pin across a world change (it would keep an entity past its
   world's teardown): UNVERIFIED safe beyond one call.
Race: the reads in 2-4 are not atomic with the engine's job thread; a removal that lands between the check and our
RemoveEntity is still caught by sub_50A900's `+0xD0` test only if +0x5C is already 0 (F2a): residual risk = F2 (b)-(d).

## Negatives (METHOD / COVERED / NAMES)

- N1 other writers of entity +0xD0. METHOD find_bytes `8D ?? D0 00 00 00` + 0..8 bytes + `F0 0F C1`, plus direct
  `F0 0F C1 ?? D0 00 00 00`, `F0 FF ?? D0..`, `F0 83 ?? D0..`. COVERED AC4BFSP only. NAMES 4 entity writers above; 5 hits
  not classified (0x008389CD no function, 0x012ED3BA, 0x012FD2F9, 0x018CA730, 0x01B51C0F). Not covered: non-locked
  `mov/add/sub/inc/dec [r+0D0h]`, SIB forms. **UNPROVEN** as "only writers".
- N2 setters of +0x50 mask 4. METHOD `83 /1` and `80 /1` imm 04 with modrm 48/49/4A/4B/4E/4F, `and` imm FB (83/80 /4).
  COVERED AC4BFSP. NAMES F4. Skipped: ebp/SIB modrm, imm32 (`81`), whole-qword writes (serialized flags, copies).
  **UNPROVEN** complete.
- N3 AC4BFMP. METHOD bytes of `sub_50A900`/`sub_50A8C0` bodies (3 variants, offsets wildcarded): 0 hits; strings
  "::Engine::ExecuteCommands", "::Engine::HandleManager::HandleContainer": 0; the sub_9F93F0 loop bytes: 1 hit at
  0x00E7ACC5; "AutoFakeEntityComponent" at 0x01401FB0. COVERED those patterns. **UNPROVEN** in MP (not absent).
- N4 the crash NPC is one of ours. METHOD grep `3BF7`, `3BF94F20`, `3EB51260` in phase1_log_11004.txt (0 hits) and the 64
  crumbs (0). COVERED that log; replica attach lines are capped at 800 (`owned.cpp` s_edges). **UNPROVEN** either way.
- N5 no removal by our code in the last 35 s. METHOD crumbs. COVERED ship::Remove, puppet::Remove only; gear::Release and
  RemoveHull's request path are not crumbed. **UNPROVEN**.

## UNVERIFIED

- Per-frame ExecuteCommands call site; ring pending counter transfer (+0x38 -> +0x34).
- Type field (qword+0x50 bits 46..50) of our ships/humans (== 0xC makes F2b live); puppet builder vtable (bit 2).
- Why 390ED230 never reached its dtor (strong ref held vs `byte_4DD5F03` leak branch).
- H-A/H-B/H-C for the R6 crash; whether the record pages are ever freed (reads of a stale `rec` assumed safe).
- Case-1 null deref at 0x0050A903 (entity handle no longer resolving while the command holds a strong ref): no path found.

## Next

1. Code (no run needed to write): EntRef + `RemovalPending` guard in all four removers; keep RemoveOnce as a log only.
2. Crash context: dump 0xA00 bytes of stack (frame #12's args were at +0x82C/+0x830, past the +0x7FC limit) and, for
   frames in `sub_5C5CF0`/`sub_513460`, log the entity, its BhvGenericNPC arch and whether owned::ByEnt knows it.
3. One instrumented run (one differential, per the rules): before/after a travel read for puppet, gear clones, ghost:
   +0x50 (mask 4, type bits), +0xD0, +0x5C, +0xC4, record flags; dtor probe on vt 0x01E4CE90 slot 0 as for ships.
4. Static: spec-borrow lifetime vs AI statechart resources (H-A) - whether a BhvGenericNPC's statechart descriptors are
   owned by the spawn spec/template that spawnlib borrows.
