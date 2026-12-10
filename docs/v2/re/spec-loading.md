# Building any object on demand from a data id (spec loading RE, 2026-12-10)

Static only. IDA 9.3 on `D:\AC4-RE\ida\AC4BFSP.exe.i64` (session 61ba513f) and `AC4BFMP.exe.i64` (09149f18).
Nothing renamed, commented or saved. Nothing run. Every VA is AC4BFSP unless marked MP.

## Question

The guest builds ships and NPCs only from specs it has already seen (spawnlib "noSpec"). After a fast travel it has
no AI ship spec for minutes. Questions:
- Can the engine load a spawn template by its 64-bit data id when nothing in the world refers to it?
- How do you know when the load is done?
- Can a spec be built without an engine-made one to clone?

## Findings (verified, with addresses)

### F1. The engine has one async load-by-id API, and the spawn path uses it itself

- **`sub_A2A6C0`: AddLoadTask (cdecl, 11 args).**
  - It forwards to `sub_A29AF0` with `ecx = *0x04DD98E0` (the loader object).
  - Args: `(0, groupA, groupB, idLo, idHi, HandleHolder* parent, cb, cbCtx, refObj, byte, immediate)`.
  - `sub_A29730` fills the 0x40-byte task:
    - +0 = `CreateHandle(id)`;
    - +8 = `*parent`;
    - +0x10 = cb, +0x1C = ctx;
    - +0x24 / +0x28 / +0x30 = the group/prio values;
    - +0x34 = refObj;
    - +0x39 = byte.
  - The task is queued under the CS at loader+0x184.
- **Synchronous variant: `sub_A2A700` (AddLoadTaskAndWait, 9 args).**
  - It goes through `sub_A29D10`, which spins `sub_8175C0` until loader+0x1AC reaches the task's ticket.
  - The world loader uses it (`sub_563970` case 7, `0x00563CF3`). We must not use it on the game tick: it blocks.
- **Loader thread: `sub_A2A5B0`** (string `::Engine::Loading::LoadingThread::ThreadRun`, `0x025A8DDC`).
  - It loops `sub_A28560` / `sub_A29D90` / `sub_A29F50` on its own thread.
  - `sub_A29F50` takes a task and calls `sub_A412C0(idLo, idHi, ...)` ("::Engine::Loading"), which goes to `sub_A4E490` and then `sub_A4B4F0`.
  - `sub_A4B4F0` returns at once if `HandleContainer_GetObjectByID(id)` (`0x00A1F160`) already has the object. Otherwise it queues the id.
  - `sub_A53A50` reads the file and registers every object in it: `sub_A0BB40(0x4DD5FA0, id, obj, 0)` at `0x00A53FE4`.
  - The task callback runs **on the loader thread**: `cb(status, refObj, task+4, task+8, ctx)`, with status 1 / 2 / 0 (`0x00A2A305` / `0x00A2A366` / `0x00A2A3B8`).
- **Data source: every `*.forge` file is mounted at boot.**
  - `sub_4557B0` enumerates `"*.forge"` (`0x01E423EC`).
  - It calls `sub_4541A0` for each file, which mounts it with `dword_4DD9268->vt[22]` (`0x00454209`).
  - A file is opened by id through `dword_4DD9268->vt[41](group, idLo, idHi, prio)` (`sub_A0E5A0`, from `sub_A50B70` `0x00A50B97`).
- **Cross-file references are loaded by the referenced id itself.**
  - When a file opens, `sub_A50B70` walks its dependency list (this+0x68, 28-byte entries, type 2).
  - For each dependency whose handle is still empty it calls `sub_A2A6C0(0, g, g, depIdLo, depIdHi, &empty, 0, 0, 0, 0, 1)` (`0x00A50C90`).
  - So an id that appears in a handle that points into another file is a loadable id.
- **Bundle helper: `sub_74D7B0` / `sub_74EEE0`** (used by the spawn path and by the player-ship template load).
  - `sub_74EEE0` is thiscall: `ecx` = loader record; args `(SmallArray<u64>* ids, HandleHolder* parent)`.
  - It takes its priorities from the current World +0x800 / +0x804 (`sub_54D4D0`), then calls `sub_74D7B0`.
  - The loader record is 12 bytes:
    - +0 busy byte, set to 1 on entry (`0x0074D7CF`);
    - +1 cancel byte;
    - +4 parent handle;
    - +8 number of outstanding ids.
  - Ids whose handle is already loaded are skipped (`0x0074D84C`..`0x0074D85C`).
  - One AddLoadTask is issued per missing id, with cb `sub_74B020` (`0x0074D959`).
  - `sub_74B020` decrements +8. At 0 it posts `sub_747A70` (= `sub_743530`) to the engine command queue through `sub_5A8A40` (`dword_2AC17A0`).
  - If no id was missing, `sub_74D7B0` posts the same completion at once (`0x0074D995`: the delegate is 0x747A70).
  - `sub_743530` releases the parent handle and **clears busy (+0)**. It frees the record only if cancel (+1) is set.
  - The cancel/free path is `sub_7435C0`.
  - The command queue is drained by `sub_5A8B00` "::Engine::ExecuteCommands". Its per-frame caller is `sub_468030` ("::Engine::ExecuteEngineCommands"), a job set up in `sub_470B00` (`0x00471079`).
- **Users found:**
  - `sub_12F37D0`: the player-ship template load, already cited in ghost-lifecycle B as "loads (async)" (`0x012F395E`).
  - `sub_4706B0`: the spawn path, F2.
  - `sub_6B3200` / `sub_6B3370`: per-variant handle lists in the singleton `*0x02AC2200` (vt slots at `0x01E60A28` / `0x01E60A2C` / `0x01E60A58`, callback `sub_6B31B0`).

### F2. A spawning request already streams in part of what it needs (params "IsReadyToSpawn")

- Slot 24 of SpawnShipParams (vt `0x0270A538`), SpawnNPCParams (`0x026FD610`) and SpawnCharacterParams (`0x026FD4F0`) is the same function, `sub_47B620` (`0x0270A598`, `0x026FD670`, `0x026FD550`).
  - It returns 0 while the handle at +0x24 is unloaded, or while the +0x10 template is unloaded or its +0x9C byte is 0.
  - It returns 0 while streamed cells near the spawn point are unloaded (`sub_74BC10(12 / 1, pos, ...)`).
  - Otherwise it calls `sub_4706B0`.
- `sub_4706B0` (base IsReady):
  1. If the template handle **params+0x88** is not resolved, call vt[32] (the template step: ship `sub_46D6F0`, NPC `sub_18A03A0`). That step queries the tag database (`sub_7E9980`). If the tags yield nothing it copies the **params+0x10** handle into +0x88 (`0x0046D830`..`0x0046D858`).
  2. If +0x88 is resolved and `obj+0x9C == 0`, the spec is not ready.
  3. If the builder handle (selector +0x10 = params+0x4C) is unresolved, call vt[33] `sub_465820`. That calls `sub_5FD690` with `ecx = obj(+0x88)` (an EntityBuilder, `0x00465854`), which fills the RowSelector at params+0x3C.
  4. It collects the ids of every handle in the selector list (`sub_162BEE0(params+0x3C)`).
  5. **It allocates its own loader record at params+0x90 and loads those ids asynchronously** (`sub_74EEE0`, `0x00470924`).
  6. Ready = `*(u8*)params+0x90 == 0`.
- Slot 28 `sub_46D6C0` cancels it (`sub_7435C0`).
- **The template EntityBuilder (+0x88 / +0x10) itself is never loaded on this path.** It has to be resident already: the selector rows are loaded on demand, the template is not.
- The build is `sub_46D8E0`: `obj(params+0x4C)->vt[17](&ent, params+0x3C)`, i.e. EntityBuilder::BuildEntityWithSelector `0x005FAC00`. It returns no entity when that handle is unloaded (`0x0046D8FC`).

### F3. The engine builds specs at runtime without cloning (ships): `sub_156EAE0`, disasm `0x0156EC93`..`0x0156ED72`

```
spec   = alloc(0x60);  sub_501D70(spec)                       // SpawningSpecification ctor
sub_6B0570(ecx = owner[+0x1E8]+0x10, spec)                    // register in the container ("armed": spec+0x1C)
sub_4FED70(spec, 3);  sub_4FB170(spec, 1)                     // component kinds (dword_2AC3748 svc)
t = sub_E10E50(spec); sub_6A8B70(t, pos); sub_69A420(t, rot); sub_69AA00(t, ...); t->+0x38 |= 1
params = alloc(0x98); sub_197B9A0(params)                     // SpawnShipParams ctor
sub_12FBD20(params, tags)                                     // template tags (our route: sub_469CC0 instead)
sub_4FEE80(spec, 5, params)                                   // attach
sub_FCDB00(owner, spec, 0, 0)                                 // -> sub_569560(spec, owner+0x38, owner[+0x1E8]->vt[1](), 0, 0)
```

`owner` = `*(*(x+0x20)+0x70)`: the naval request owner that spawnlib already captures (ghost-lifecycle B). So "no ship spec
after a fast travel" is a limit of spawnlib's library of learned specs, **not of the engine**. A spec can be built from
nothing if a resident EntityBuilder can be named as its template.

### F4. Ship templates

- The naval manager ("CrowdHerder::UpdateStep1", `sub_19792A0`) calls `sub_1978B50`, which calls the picker `sub_1978790`.
- Candidates come from zone entries (manager+0x28 list; `sub_1957880` keys them by entry+0x14 floats).
- `sub_13CD020` (`0x019788AB`, `ecx = entry->+0x1C->+8`) reads data tables: table+0x44 holds 20-byte records, and record+0xC is a group.
  - Group type 1 (vt[14]) is one embedded spec at +0xC.
  - Group type 2 is a spec-pointer array at +0xC.
  - Each spec's params (spec+0x24, `sub_4EFD00`) must be of the class `sub_15881C0` (`off_29A4E68`) (`sub_13AEF20`).
- The picker clones those specs (`0x01978A5F`..`0x01978A77`). The spawner submits through `dword_2AC1E88->vt[33](mgr+0xA8, spec)` (`0x01978C4D`), then `sub_79C6C0` and `sub_79B8D0`.
- **So the ship templates are world data: specs inside loaded zone tables, not a fixed id list in code.** Which class each one builds is chosen later by tags (`sub_46D6F0`).
- The player ship's template is a handle loaded with `sub_12F37D0` (F1).

### F5. NPC templates

- The NPC template step `sub_18A03A0` scans the PSM list `*(0x04DEEDDC)+0x23C` (count u16 +0x242) for an entry whose +0x40 equals params+0xAC, and lets that entry's vt[19] edit the request (`0x018A040E`). Then it runs the same `sub_46D6F0` (tags first, then params+0x10).
- The build step is the same as for ships (F2). Template = an EntityBuilder handle.

### F6. Handle primitives (thiscall, `ecx = 0x04DD5FA0`)

| VA | Function | Count it bumps | Notes |
|---|---|---|---|
| `sub_A0BDE0(idLo, idHi, obj)` | CreateHandle | soft +4 | |
| `sub_A0BE50(idLo, idHi, obj)` | CreateReference | hard +8 | the empty handle is `0x04DD5F8C` when id = obj = 0 |
| `sub_A0C160(hc)` | hard release | — | called by every engine site when `(--hc[2] & 0xFFFFFF) == 0` |
| `sub_A094D0(hc)` | soft release | — | |

- Resolve a handle with `obj = hc[0] & (hc[2] >> 31)`.
- The u64 id is at hc+0xC (entity-id.md).
- `0x027F3F90` is a static holder that contains `0x04DD5F8C` (read: 0x04DD5F8C). Engine callers pass it as the "no parent" HandleHolder (`0x006B346A`, `0x00563CF3`).

### F7. AC4BFMP

- MP `sub_124C2D0` parses a CREATE_DUPLICA message: it reads u32 DOHandle, u32 master station and u8 (`sub_120EC90` x3), then calls `sub_1225F00`. The class is `DOHandle >> 22`, an index into the DOClass table.
  - **The creation message carries no archetype or data id.**
- DOClass factories make only the net object:
  - NetGenericNPC: registration `sub_4FD326`, factory `sub_4F1663` = alloc 0xA70 + ctor `sub_4EBE48`, vt `0x0139AAB0`;
  - NetEntity: registration `sub_C30386`.
- MP has no byte match for SP's AddLoadTask wrapper (method under Negatives).

## Recipe (static; UNVERIFIED live)

**Host, at its own build:**
- At the build job (spawnlib already detours `sub_46D8E0`), read `hc = *(params+0x88)`. If it is unresolved, read `*(params+0x10)` instead.
- Send `id = *(u64*)(hc+0xC)` with the spawn message. For a 1:1 look, also send the selector keys (spawnlib's JackLook already does this for ships).

**Guest, game tick (Human update `0x016FAACD`):**
1. `hc = sub_A0BE50(0x04DD5FA0, idLo, idHi, 0)`. Keep this hard reference for as long as the template may be needed.
2. If `hc[0] & (hc[2]>>31)` is non-zero, the template is resident: go to step 5.
3. Allocate the 12-byte loader record and the id array:
   - record `L` = {busy=0, cancel=0, +4 = 0x04DD5F8C, +8 = 0};
   - `ids` = SmallArray {ptr → u64 id, packed word count:16 high = 1, capacity low}.
   - Call `sub_74EEE0(ecx = &L, &ids, (HandleHolder*)0x027F3F90)`. It needs a current World.
   - If the record is not engine-allocated (`sub_A085B0(0xC,4,*0x04DD5EE0)` + `sub_4061F0`), never set cancel and never call `sub_7435C0`; keep `L` alive until busy is 0.
4. Poll `L.busy == 0` on later ticks. It is cleared on the engine-command thread (F1).
   - Then re-read `hc`. Resolved means loaded. Still empty means the id is not a loadable root: fail and log.
   - Alternative: `sub_A2A6C0` with your own cb, which is called on the **loader thread**; post from it with `tick::Post`.
5. Build a spec, by either route:
   - **(a)** clone a learned spec of the right params class, as spawnlib does today;
   - **(b) ships:** the F3 sequence with no learned spec at all.
   - In both, clear the tags (`sub_415E80(params+0x30)`, as `0x0130960E` does) and set `sub_469CC0(params, &hc)` (params+0x10). This is the step proven live for the Jackdaw (ghost-lifecycle B run 2).
   - Then submit with `sub_569560` or `sub_FCDB00` on the game tick.
   - The request's IsReady (`sub_47B620` → `sub_4706B0`) streams in the selector rows itself and builds when they are ready.
6. Release `hc` (`--hc[2]`, then `sub_A0C160` when the low 24 bits reach 0) only when the replica is gone.

## Negatives

- **N1. The SpawningParams IsReady path never loads the template EntityBuilder itself.**
  - METHOD: decompile `sub_47B620`, `sub_4706B0`, `sub_46D6F0`, `sub_18A03A0`, `sub_465820`.
  - COVERED: every call in those bodies; the only load is `sub_74EEE0` at `0x00470924`, for the selector ids.
  - NAMES: none used.
  - Not COVERED: the tag database `sub_7E9980` internals and the template class's own vt[24] overrides (`sub_11F7D90` for the player ship).
  - Verdict: NEGATIVE for that path only.
- **N2. MP CREATE_DUPLICA carries no data id.**
  - METHOD: decompile the only xref of the format string `0x01784D34`, `sub_124C2D0`.
  - COVERED: its three reads.
  - NAMES: from the HackNet assert strings.
  - Not covered: payload read later by `sub_1225F00` / datasets (e.g. NetCharacter SpawnData +0x190 per x360 PDB lead).
  - Verdict: NEGATIVE for the create message; whether MP builds the entity from a later dataset is UNPROVEN.
- **N3. MP has no SP-identical AddLoadTask wrapper.**
  - METHOD: find_bytes of SP `0x00A2A6C0`'s first 51 bytes in MP: 0 hits. The 10-byte core gave 1 hit, `sub_11AA9D0`: a different function with a different prologue.
  - Control: the same pattern hits `0x00A2A6C0` in SP.
  - Verdict: UNPROVEN that MP lacks a loader. A byte match is not a semantic search.

## UNVERIFIED leads

- The id at params+0x88 / +0x10 is a forge root that AddLoadTask can resolve. Supported by `sub_A50B70` loading cross-file references by their own id (`0x00A50C90`), not proven for builder handles. Live check: step 4.
- A runtime-built **NPC** spec (F3 shape with an NPC params ctor) has no engine precedent found. Use clone route (a) for NPCs.
- The loader/command thread vs the game-tick thread: loads lock (CS loader+0x184, handle lock 0x04DD5FA0+0x7C). The engine itself calls `sub_74EEE0` from IsReady inside the spawning update. Same-thread with our tick is not proven.
- Names AddLoadTask, AddLoadTaskAndWait and IsReadyToSpawn are PS3 DWARF names with no address (stream_save_funcs.txt, index_funcs.tsv); they are leads only.
- The `*0x02AC2200` handle-list singleton (`sub_6B3800` loads 3 variant indices from a stream, `sub_6B3200`) looks like a variant-preloading data object. Class not resolved.

## Next static questions

1. Read a live params+0x88 id on the host and check that it is a file root: static via `dword_4DD9268` vt[41] (`sub_A0E5A0` → +164) and the forge index lookup it reaches.
2. `sub_7E9980` (tag DB): what it queries, and whether its handles are resident after a fast travel. This decides whether route (a) gets its original look back.
3. The NPC params ctor, from the factory switch `sub_1439100` cases. This would make route (b) work for NPCs.
4. Any eviction of a template we hold a hard ref to on world unload: `sub_467CE0` world teardown, then `sub_A04330`.
5. MP: `sub_1225F00` and `EventDuplicaCreated` (NetGenericNPC vt `0x0139AAB0` slot 4 = `sub_C186C4`, which calls `(this+0x30)->vt[28]` = `sub_4C80F0`). Where does a duplica get its Entity, and is an archetype loaded there?
