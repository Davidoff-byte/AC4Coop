# Entities, components and the frame tick (phase 1b, static RE, 2026-12-13)

Part of the movement SDK track (see `spawner-system.md` for phase 1a). Binary: `AC4BFSP.exe` 1.08 unless a row says
MP. Tags: [V] read in IDA this session; [P] from an earlier project note, not re-read today; [U] unverified.

Question for the SDK: where can a co-op class (a) live on an entity, (b) get called every frame, without hooking game
functions?

## 1. Components on an entity

| Fact | Where | Tag |
|---|---|---|
| Component array at entity+0x60, count u16 at +0x66, +0x64 = u16 capacity \| flags (bit 15 = buffer not heap-owned) | CLAIMS C1 | [P] |
| `GetComponentByType(entity, desc)` = `0x005200C0` (binary search on desc+0x2C/+0x2E) | CLAIMS C1/C17; Kamzik `Entity.cpp` | [P] |
| Appending to +0x60 does not re-sort, while readers do a lower_bound, so a component added late can be invisible to `GetComponentByType` | CLAIMS C17 | [P] |
| `Entity::OnAddToWorld(world)` = `sub_5131F0`: for each element of +0x60 (count +0x66) calls `component->vt[36]` (byte 0x90) with the world; then the entity-type handler `sub_72E570(entity+0xA8 u16)->vt[3](handler, flags, world, entity)` | decompile | [V] |
| `sub_504F60(entity, child)` appends `*(child+0xC8)` (a ref-counted handle) to entity+0x60 and recurses into the child's own children (`sub_5220C0`, list +0x2C8 count +0x2CE) and a +0x1E8 provider. **Not a component add**: it stores handles of entities. Older notes call it `AddComponent`; that name is wrong for this body (C1 cites it as an +0x60 writer, which still holds) | decompile | [V] |
| Component base: class id `0xCB0F23F4`, size 0xC, ctor `sub_717CD0`, vt `0x01E66E98` (44 slots), +4 flags (bit `0x4000000` enabled), +8 owner | earlier this track | [V] |

So the component list exists and the game calls slot 36 on add-to-world, but the component itself gets **no per-frame
call from the entity**. Per-frame work in this engine runs in jobs owned by managers (next section). A co-op component
that only holds state is fine on the list (with the C17 sort caveat); a co-op component that must act every frame needs
a job.

## 2. Kamzik's custom-class path (what it covers)

`AC4BFCommunityPatches/sdk/AC4/CustomClasses.cpp` builds **ManagedObject** descriptors (parent `ManagedObject`,
`SeparateClassFlag`, alignment 4) with `DestructObject = 0x014E52F0`, `ReleaseResourcesObject = 0x00A27040` and a
stream reader on `FastLoadSerializer::ReadFromStream 0x009F0990`, then registers them through `ClassManager::AddClass
0x00A3F4C0` (hook at `0x00467BF1`, ClassManager global `0x04DD9920`). That gives **data** classes the loader can
deserialize. It does not give a ticking component: no manager, no job. We reuse it for any co-op data class (for example
a replicated spawn record) and credit Kamzik.

## 3. The AI frame graph (the tick seam) [V]

One object owns the AI frame jobs: `dword_2AC11B4`, size 0x930, vt `0x01E5C92C`, ctor `sub_6626C0`, allocated by
`sub_662ED0` from the startup routine at `0x0051659E` (`sub_4D0410`). Not a reflected class (no slot-5 getter). Its
vt slot 9 = `sub_663590(this, ?, world-ish a3, a4)` builds 14 job nodes inside the object:

| Node (this+) | Category | Job name | Work fn |
|---|---|---|---|
| 0x5F0 | - | BeginUpdateAINode | - |
| 0x010 | Ai::AIUpdate | SetupAIUpdate | `sub_663390` |
| 0x918 | Ai::AIUpdate | BeforeAIWorldManagers | `sub_15CACB0` (dword at node+0xD4) |
| 0xAC8 | Ai::NavigationSteeringUpdate | NavigationSteeringUpdate | `sub_6221D0` (node+0xD4) |
| 0x0E0 | Ai::AIUpdate | AIWorldManagersStep1 | `sub_1712270` (node+0xD4) |
| 0x510 | Ai::CoordinatorUpdate | UpdateCoordinatorMultiThreaded | `sub_59BD50` (node+0xD8) |
| 0x430 | Ai::CoordinatorUpdate | UpdateCoordinatorSingleThreaded | `sub_59BCA0` (node+0xD8) |
| 0x1B8 | Ai::AIUpdate | AIWorldManagersStep2 | `sub_64A680` (node+0xD4) |
| 0x290 | Ai::SpawningManagerUpdate | SpawningManagerUpdate1 | `sub_455240` (delegate node+0xC0, object = `*(a3+0x1C)`) |
| 0x360 | Ai::SpawningManagerUpdate | SpawningManagerUpdate2 | `sub_455310` (node+0xC0, same object) |
| 0x9F0 | Ai::NavigationPathingUpdate | NavigationPathingUpdate | `sub_61F230` (node+0xD4; node+0x30 = 1, node+0xD0 = 200) |
| 0x770 | Ai::AIUpdateAfterAIComponents | SetupAIUpdateAfterAIComponents | `sub_6634A0` |
| 0x840 | Ai::AIUpdateAfterAIComponents | AfterAIWorldManagers | `sub_55DA70` (node+0xD4) |
| 0x6B0 | - | (successor of SpawningManagerUpdate1, no work set here) | - |

Node offsets come from the shared pre-delegate (`sub_6632C0` at node+0x90) and `sub_70E800` at node+0xA0, written for
every node. Edges are set at the top of `sub_663590` with `node->vt[1](other)`:
Begin(0x5F0) -> Setup(0x010) -> BeforeAIWorldManagers(0x918) -> NavigationSteering(0xAC8) -> Step1(0x0E0) ->
CoordinatorMT(0x510) -> CoordinatorST(0x430) -> Step2(0x1B8) -> {Spawning1(0x290), Spawning2(0x360)};
NavigationSteering -> NavigationPathing(0x9F0); Spawning1 -> 0x6B0; SetupAfterAIComponents(0x770) ->
AfterAIWorldManagers(0x840). Spawning2 and NavigationPathing also get `node->vt[1](sub_45C330())`. Whether
vt[1] means "runs before" or "runs after" is [U] (read the node vtable next).

Delegate ABI [V]: a delegate is `{fn, 0, object | tag(2 bits), invoker}`; the invoker `sub_11A3180(&fn, object)` is
`cdecl` and calls `fn` as `thiscall(object)`. Job API: `sub_A0E6D0(category)`, `sub_A10250(name)`, `sub_A0E6C0(0)` on
the node (ecx).

**SDK seam (static recipe, [U] live):** after the graph is built (vt slot 9 has run), write our own `thiscall` function
into a node's fn slot (for example SpawningManagerUpdate2 at `dword_2AC11B4 + 0x360 + 0xC0`) and call the saved
original from it. That is a data write, no code patch, and it runs at a known point in the AI frame. Open: whether the
runner masks the 2 tag bits off the object before the call (our wrapper must do it if not), and which thread runs each
category (the "MultiThreaded" coordinator node says some run on workers).

MP (`AC4BFMP.exe`): the same job names are built by `sub_C482F3` (§2c of `spawner-system.md`).

## 4. Open for phase 1b

| # | Gap | Next step |
|---|---|---|
| T1 | Edge direction of `node->vt[1]`, and the runner that walks the graph | decompile the node vtable slot 1 and the runner that calls invokers |
| T2 | Thread per category | find where categories ("Ai::...") map to worker queues |
| T3 | The real component-insert function (sorted insert, the one that keeps `GetComponentByType` working) | xrefs to `GetComponentByType`'s sort keys desc+0x2C/+0x2E writers; the builder's component loop in `0x005FAC00` |
| T4 | Non-AI frame graphs (animation, physics, entity update) that drive locomotion | find other `sub_A10250` name pushes ("Anim", "Physic", "Character") |

## Negatives

| Claim | METHOD | COVERED | NAMES |
|---|---|---|---|
| The entity does not tick its components per frame | decompile `sub_5131F0` (add-to-world) and `sub_504F60` | those two bodies only | none. Not covered: the entity's own update (if any) and every manager job -> UNPROVEN as a general claim; true for the two bodies read |
| `dword_2AC11B4` is the only object of vt `0x01E5C92C` | byte search for the vtable address `2C C9 E5 01` (SP) | 1 hit, in the ctor `sub_6626C0`; 1 allocator `sub_662ED0` with 1 caller | none |
