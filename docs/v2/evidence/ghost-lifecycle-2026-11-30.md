# The peer's Jackdaw (4b ghost): lifecycle RE, 2026-11-30 (static, AC4BFSP 1.05)

Method: three read-only IDA passes on `AC4BFSP.exe.i64` (sub-agents), then the key addresses re-read by hand in the same
IDB (disassembly / decompile at each VA below). Nothing was saved to the IDB. No live run. AC4BFMP: see each section.

## A. Why removing v1's clone crashed (C11, `AC4BFSP.exe+0x155A22`): VERIFIED static

| step | VA | bytes / code |
|---|---|---|
| Entity ctor sets the world-list index to -1 | `0x0052A570` | `mov [esi+0C4h], edx` (edx = -1) |
| Entity::AddToWorld skips an entity whose world is already set | `0x00513417` | `cmp dword ptr [esi+5Ch],0` / `jnz` (skip) |
| A real add stores the list index | `0x00561F73` (sub_561ED0) | `mov [ebx+0C4h], ecx` |
| RemoveFromWorld clears the world, then erases index `+0xC4` with no check | `0x00561E62`, `0x00561E69`, `0x00561E73` (sub_561E10) | `mov [ebx+5Ch],0`; read `+0xC4`; `call sub_5559F0` |
| The erase with index -1 touches the slot before the array | `0x00555A16`..`0x00555A22` (sub_5559F0) | `eax = [arr + idx*4]`, `lock xadd`, fault at `0x555A22` |

- v1 `DuplicateShip` writes `dup+0x5C = World` **before** `World::AddEntity` (v1 `src/phase1.cpp:4119-4120`).
- So AddToWorld takes the skip at `0x513417`, `+0xC4` stays -1, and the later removal faults at `0x555A22`: the exact
  site v1 logged (`phase1.cpp:4533`, "AC4BFSP.exe+0x155A22 on disembark; SHIP-RE C11").
- The engine's own ship removal: `if (ent+0x5C) [ent+5Ch]->RemoveEntity(ent)` (`0x01062A80`, sub_17E7970);
  World::AddEntity `0x0070E860` and RemoveEntity `0x0070E880` (thiscall, `retn 4`) queue commands.

**Fix:** no `+0x5C` pre-write; let AddEntity set `+0x5C` and `+0xC4`; remove with `[clone+5Ch]->RemoveEntity(clone)`.
- UNVERIFIED: v1's reason for the pre-write ("cloned World null player damage path"); whether vt[31] (which also
  removes the `+0x140` sub-entity list) touches children the clone shares with its source (section C).
- Does **not** address the fast-travel registry crash (`sub_773B60` / `sub_76E0F0`; section C).
- AC4BFMP: the SP byte patterns of the four sites gave no match; UNPROVEN there.

## B. A second Jackdaw built by the engine's spawner (no clone): route VERIFIED static, the build UNVERIFIED live

The player's Jackdaw is a normal SpawningManager build from a forge template; nothing in its path copies an entity.

- `SpawnPlayerShipParams` vt `0x026A20C8` (size 0xA4; base ctor `sub_197B9A0`, factory case 6 in `sub_1439100`
  `0x01439246`). Re-read slots: 24 = `0x011F7D90`, 31 = `0x0122BD30`, 32 = `0x0046D6F0` (SpawnShipParams' own),
  34 = `0x0122FE30`.
- Slot 24 calls `sub_13094F0(PSM, params)` at `0x011F7DA1`, with PSM = `dword_4DEEDDC` (ctor `sub_13089C0`,
  vt `0x026AF650`). In `sub_13094F0`:
  - `sub_13044C0` returns the template handle (tags: params+0x98, else PSM+0x2EC, else PSM+0x388); `0x01309516` skips on
    the empty handle `dword_4DD5F8C`;
  - the template holder is PSM+0x484 (`0x0130953D`; handle at holder+8, compared at `0x01309543`); `0x01309601`
    `mov [esi], edi` overwrites holder+0 with these params; `sub_12F37D0` loads (async);
  - `0x0130960E` clears the tag array at params+0x30 (`sub_415E80`);
  - `0x01309628` `sub_469CC0(params, &handle)` sets the template (it calls `sub_63CCB0`, the handle copy with both
    refcounts); `sub_469CC0` has 1 code xref (this one);
  - `sub_1307850` returns PSM+0x438 (decompile: `return v10 + 1080`); `0x01309662` `sub_7A3BD0` makes the customisation
    instance and `sub_872BF0` attaches it to the params.
- The holder is released by `sub_12D6BA0` (holder+8 through the handle's `+4` count, holder+0x10 through its `+8`
  count). Its 3 code xrefs: PSM vt slot 22 `sub_12F9630` (`this+0x484`, vtable xref `0x026AF6A8`), the PSM ctor
  (`0x01308DAD`), and `0x012DD5B6`, a tail (`add ecx,484h; jmp sub_12D6BA0`) reached from the atexit destructor at
  `0x01B6F200` (process exit). So the handle stays in the holder from the load until slot 22 (unload) runs (static
  reading; a live read decides).
- The engine builds ship specs at runtime in `sub_156EAE0`: spec alloc 0x60 + `sub_501D70` (`0x0156EC97`), params
  `sub_197B9A0`, tags copied with `sub_12FBD20`, attach `sub_4FEE80`, submit `sub_FCDB00(req, spec, 0, 0)`, which calls
  `sub_569560(spec, req+0x38, req[+0x1E8]->vt[1](), 0, 0)` (`0x00FCDB2E`, re-read).

**Route (4b-E):** a plain SpawnShipParams (not a second SpawnPlayerShipParams), template = `*(PSM+0x48C)` via
`sub_469CC0`, no tags, optional customisation (`sub_7A3BD0(PSM+0x438, 0, 0)` + `sub_872BF0`), submitted with
`sub_FCDB00` through the naval request owner the ship replay captures.
- It skips the player-only side effects: the holder+0 overwrite, the `+0xE1` clear and the component vt[0xFC/0x100]
  calls in slot 31.
- A fresh build has its own children, so section C's sharing does not arise (UNVERIFIED until its children are compared
  live).
- UNVERIFIED: PSM+0x48C live after the spawn; whether the AI build steps (`sub_517490`, `sub_5200C0`) add AI to a
  player template; where the ship is registered as "the player ship" (not found).
- AC4BFMP: class ids `0xB65E7BCD`, `0x8CB9375D` and event `0x6C09FAC3`: 0 hits (control: `0x6C09FAC3` at `0x010AC120`
  in SP); strings "SpawnPlayerShip", "PlayerShip", "SpawnShipParams": 0 hits. The MP binary has no player-ship spawner
  under these names.
- AC4Tweaker: `0xDC0748AE` (`0x012DABC3`) not in the dictionary.

**Oracle for the first build (pre-registered before any run):** PASS when the new entity is in the naval list, its class
reads 7, it is not the local Jackdaw, its `+0x100..+0x13F` and component pointers all differ from the local Jackdaw's,
and it survives one sea -> Havana fast travel and one RemoveEntity with no crash and no crash context.

**Live (2026-11-30, `tools/scenarios/S-ghost-build.ps1`, oracle amended before run 1 and B1/B3 again before run 2, both
with reasons in the script):**

| run | asi (commit) | result | what it showed |
|---|---|---|---|
| 1 | 0F339B3D (3fb22b3) | FAIL (B1, B3, L) | `sub_469CC0` set the template (params+0x10: empty -> the player handle) but both builds were class 1. The AI spec's tag array chose the template: SpawnShipParams' own step (`sub_46D6F0`, vt `0x0270A538` slot 32) uses the tags first and falls back to `+0x10` only when they yield none (`0x0046D830`). RemoveEntity (B2), and a fast travel with the build alive that reloaded the guest's world 3 times (B4), both passed, with no crash context |
| 2 | AD1CDDFA (e513932) | **PASS** | with the tags cleared first (`sub_415E80` on params+0x30, as `0x0130960E` does): both builds class 7, in the naval list, not the local Jackdaw, 19 components each like it, 0 shared component pointers; RemoveEntity of build 1, then build 2 kept alive through a fast travel (3 world reloads); L (7 stalls, 7 excused), no crash context on either copy |

The 4b-E route is verified live: a second Jackdaw built by the engine's own spawner from the player template, removed
and torn down by the engine without the clone's two crashes. Not yet: its customisation (sails, colours: params+0x14
is dropped), its AI (built from an AI ship spec's AIDataParams; whether it acts on its own is UNVERIFIED), and the
drive from the partner's stream (S-sea-ghost).

**The drive (`sync/peership`, `[Coop] PeerShip`, default 0): S-sea-ghost run 1 PASS** (asi 3FF591EA, afd4266; oracle in
`tools/scenarios/S-sea-ghost.ps1`, pre-registered before the run; the host moved 374 m in S, about 1.6 m/s).
**Correction (S-sea-aboard run 2, 2026-11-30):** that was drift, not sailing. The rig's left-stick pushes do not raise
sails: in S-sea-aboard run 2 both copies drifted ~1 m/s side by side with the same pushes, and the wheel prompt sets
sails with A. This PASS covers a drifting and turning ship, not one under sail. Full-sail speed is S-sea-aboard's.
- P1: each copy had its partner's Jackdaw on 100 % of its S stats lines (1 build each, class 7, drive off).
- P2: the guest's ghost of the host's sailing Jackdaw had 0.12 % of frames over 15 m/s^2, against 2.91 % on the host's
  own engine-driven Jackdaw.
- P3: 0 steps over 1 m.
- P4: 0.02 m mean, 0.05 m p95 from the host's Jackdaw at t - 250 ms, over 475 pairs.
- L (4 stalls, 4 excused), no crash context.
- Not covered: full-sail speed (UNVERIFIED above ~2 m/s), the deck puppet, keel in the water, sails and helm state, a
  10 min soak, and a fast travel with the drive running (S-ghost-build covered the fast travel without the drive).

## C. What the clone shares with its source: VERIFIED static (the earlier "shared children" reading is refuted)

**`+0x100..+0x13F` is a 4x4 float matrix, not child pointers.**
- `sub_503600` copies it with four `movaps` (`0x005036A2`..`0x005036D3`). The ctor's source `0x01E49060` holds the
  identity matrix (re-read: 1.0f at +0x00, +0x14, +0x28 and +0x3C, 0 elsewhere).
- The children are the handle array at `+0x140` (u16 count `+0x146`). `sub_503600` deep-clones them through
  `sub_4F9870` (`0x0050369D`); the agent read `child->vt[3](child, 0, ctx)` at `0x004F98BC` inside it (not re-read).
- So `fast-travel-shared-0x100-2026-11-27.md` is wrong about `+0x100`.

**The shared object: a GuidanceSystem component's `+0x30`, shared on purpose by a process-wide registry.**
- Component vt `0x01E4B160` (dtor `sub_512C10`); its base vt `0x01E43F38` is GuidanceSystemComponent in the project's
  vt class map. The name from its type descriptor (`0x027604B0`) is the agent's reading.
- The registry is `*(0x02AC08A8)`. Per the agent, it is built in Engine::Init (`sub_47F950` -> `sub_47F6D0` ->
  `sub_776840`, `0x0047F7CE`) and cleared only in that singleton's dtor `sub_47F7E0` (not re-read). If so, it is not
  reset on a world change, so the claim in `fast-travel-crash-2026-11-26.md` that it is reset there is wrong.
- Record: `+0` the object, `+0x14` refcount (low 24 bits), `+0x17` pending byte, `+0x18/+0x1C` key. The key is the owner
  entity's `+0xC8` container id with `slot << 24` (`0x00776992`..`0x007769A3`, re-read).

**How a clone ends up sharing** (re-read: component clone `sub_517270`):

| step | VA | what it does |
|---|---|---|
| 1 | `0x00517280` | `sub_776950(src)`: find or create the record for the source's key |
| 2 | `0x00776A92`, then `0x00755E90` | `sub_755DF0(src)`: the source's arrays become borrowed (`0xC000`) and `src+0x30 = 0` |
| 3 | `0x005172A9`..`0x005172F8` | read `src+0x30`, which is now 0, so `clone+0x30 = 0`. The vt[3] deep-copy branch at `0x005172E6` cannot run on this path, so `sub52A980-audit-2026-11-27.md` is wrong here |
| 4 | `0x0051730D` | `sub_773A40(src, clone)`: refcount +1 (`0x00773B09`), clone -> record. While the pending byte is 1, also `sub_75DDC0(rec, src)`; always `sub_75DDC0(rec, clone)`. That sets `+0x30 = rec->obj` (`0x0075DE8F`) and points the arrays at the record's, flagged `0xC000` |

So the source and the clone hold **one** `+0x30` object through one refcounted record.

**Release paths:**
- `sub_773B60` (component vt[7]):
  - unmaps the component and sets `+0x30 = 0` (`0x00773BB2`);
  - decrements the refcount;
  - at 0 it unmaps the key and runs `sub_76E0F0(rec)`, which calls `obj->vt[0]` at `0x0076E111`.
- That is v1's fast-travel crash function (`sub_773B60` / `sub_76E0F0`).
- The component dtor `sub_512C10` frees `+0x30` **unconditionally** (`0x00512C17`..`0x00512C4B`, re-read). It is safe
  only after vt[7] has already zeroed `+0x30`.

**Hazards (which one fires is UNVERIFIED):**
- H1: a holder destroyed without vt[7] frees `rec->obj` directly, and the other holder's later vt[7] reaches refcount 0
  on a freed object (`0x0076E111`). The engine runs vt[7] first in `sub_513160` (`0x0051319B`) and in `sub_A0B150`
  (`0x00A0B20D` before vt[0] at `0x00A0B313`). The entity dtor `sub_526D90` deletes components at `0x00526DE0` without
  vt[7]. These VAs are from the agent; not re-read.
- H2: a source that already borrows (a clone of a clone, or of a template-built ship) makes the new record an owner
  too (`0x8000` cleared at `0x0075DD2C` / `0x0075DDA0`, not re-read): two owners for one object.

**Fixup for a clone (the fallback route only), from the agent and UNVERIFIED as a whole.** Run it right after the clone,
while the source is alive, for each `0x01E4B160` component in the clone's `+0x60` array and in its `+0x140` children:
1. Make the clone its own `+0x30`: `sub_A2D5A0(0, 1)`, then `X2 = X->vt[3](X, 0, 0)`, then `sub_A2F320()` (the scope
   `sub_527BA0` uses at `0x00527BA4`..`0x00527BC1`).
2. Detach the clone from the record: `sub_773B60(registry, G)`. The refcount drops by 1 and the source keeps the
   record.
3. Set `G+0x30 = X2`.
4. Drop the borrowed arrays, or copy them; the allocator conventions for a copy are UNVERIFIED.

**Differential to settle H1 or H2 (live, later):**
- Before the first clone, read the source component's `+0x10 & 0x8000`; set means H2 is live.
- Log `sub_773B60` (component, record, refcount, the object's vtable).
- Confirmed when a refcount reaches 0 on an object whose vtable is outside `.rdata`.

**What this means for 4b-E:**
- An engine-built Jackdaw takes the engine's own registry path, like every AI ship it spawns.
- Its teardown is the engine's own order (vt[7] before the dtor), which is the path v1's clone skipped or broke.
- That route keeps both hazards out of our code. UNVERIFIED live: S-sea-fast-travel decides.

**AC4BFMP:** the string "GuidanceSystem" is at `0x014286AC`. Five SP byte patterns (the `sub_517270` prologue,
`sub_75DCC0` tail and variants) gave no match. UNPROVEN in MP.

## D. A private spawn spec: the engine's copy path `sub_12DAB00` (static, re-read 2026-11-30)

Needed by the ship replay (S-sea-ai runs 9, 11 and 15 crashed while we were borrowing a spec the engine's naval requester
still waited on) and by 4b-E. Calls in order (disassembly `0x012DAB00`..`0x012DAC35`):

| step | VA | call (convention) | what it does |
|---|---|---|---|
| 1 | `0x012DAB36` | `sub_4F33C0` (ecx = source spec) | source params |
| 2 | `0x012DAB41`..`0x012DAB5B` | `sub_A2D5A0(0,1)` cdecl; `params->vt[3](0,0)` thiscall; `sub_A2F320()` | params copy (the scope `sub_527BA0` also uses) |
| 3 | `0x012DAB72`..`0x012DAB8A` | `sub_A085B0(0x60,4,dword_4DD5EE0)`, `sub_4061F0(0x60,4,…)` cdecl; `sub_501D70` (ecx = mem) | new spec; the ctor leaves `+0x28`, `+0x34`, `+0x38`, `+0x3C` at 0 |
| 4 | `0x012DABA1` | `sub_F87FF0(spec, owner+0x17F8, 3)` (ecx = owner) | appends the spec to the owner's array, then `sub_648ED0` -> `sub_6B0570(spec)` |
| 5 | `0x012DABC3` | `sub_507370(ctx+0x54, 0xDC0748AE, counter+4, spec)` cdecl | registers the spec under a key (`0xDC0748AE` not in the AC4Tweaker dictionary) |
| 6 | `0x012DABCF`, `0x012DABD8`, `0x012DABE5` | `sub_4FED70(spec,3)`, `sub_4FB170(spec,1)`, `sub_4FEE80(spec,2,copy)` thiscall | spawn mode; position params `spec+0x28` = `dword_2AC3748->vt[0](1, kind)` (`sub_4FB170`); attaches the params copy (`sub_4FEE80`: count `+0x32`, array `+0x2C`) |
| 7 | `0x012DABF3` | `sub_4EEAE0(spec, *(src+0x38))` thiscall | `spec+0x38` = the source's object; `sub_6B3CF0` re-parents it (child+4 = new spec) |
| 8 | `0x012DABFA`..`0x012DAC04` | `sub_E10E50(spec)` = `spec+0x28`; `+0x38 \|= 1` | a position-params flag |
| 9 | `0x012DAC1D` | `sub_FCDB00(requester, spec, 0, 0)` | the submit (`sub_569560`) |

- Step 7 shares or steals the source's `+0x38` object (the source's own dtor frees it with `sub_A1E800`). A private
  replay must not copy it that way. UNVERIFIED what the object is.
- Steps 4-5 belong to the statechart owner that runs `sub_12DAB00`. Whether a spec needs `sub_6B0570` to be built is
  UNVERIFIED (being read).
