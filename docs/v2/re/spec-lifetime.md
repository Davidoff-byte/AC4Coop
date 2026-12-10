# Spec / template lifetime vs live bodies, and the R6 crash 0x009F9444 (static RE, 2026-12-10)

Static only. IDA 9.3 `D:\AC4-RE\ida\AC4BFSP.exe.i64` (session 61ba513f) and `AC4BFMP.exe.i64` (09149f18), nothing
renamed / commented / saved. Code: `ref/AC4Coop-sail` rewrite/v2 as checked out today. Crash data:
`local/r6-crash/AC4Coop_crashctx_11004_1.txt`, `local/r6-crash/phase1_log_11004.txt`. "V" = read this session.

## Question

H-A from `entity-lifecycle.md`: the R6 fault walks freed statechart descriptors because a spec / template our replica
path borrows was released while bodies built from it lived. Sub-questions: who owns the descriptors `sub_9F93F0` walks;
what keeps them alive; which handles spawnlib takes / holds / releases; can a body outlive every strong ref to its
template; does the R6 log show it; do 0x00F8F34A, 0x00539D6E, 0x005BC9F8 fit.

## Findings

### F1. Statechart state descriptors are exe-image statics, built once at engine init (V)

- State-descriptor ctor `sub_9FDF50(this = descriptor, a2, parent)`: `vt = off_25A508C`, `+0x24 = parent`, `+0x34`
  depth = parent's + 1. Every builder calls it with `this` = an address in the image's `.data`:
  - CharacterAI AI-logic chart `sub_7D4300`: descriptors `dword_27B5F98` (root), `27B5488`, `27B5F38`, `27B5C40`, ...
    (27 states); definition stored once in `dword_2AC3C0C` behind `if (!dword_2AC3C0C)`.
  - CLInterceptEntity `sub_191E460`: descriptors `0x02A30330..0x02A324F0`, 0x14-byte reaction objects
    `off_2A2FF58..off_2A30304` (stride 0x14; `sub_9F1540`: +4 state, +0x10 u16 evLo, +0x12 u16 evHi).
  - **CSrvPickpocketBump** chart `sub_1921220`: 5 descriptors `0x02A329C8` (root), `2A32970`, `2A32850`, `2A32910`,
    `2A328B0`; definition `dword_4E238C4` behind `if (!dword_4E238C4)`.
- Builders run once: `sub_7D4300` is called only from `sub_550E90` ("::Engine::Init::Statechart::RegisteredStatecharts::Engine",
  string 0x01E4F600); `sub_1921220` only from 0x01B6DD74 and `sub_191E460` only from 0x01B6DB5D (a flat init call
  list, no function boundary; same shape). Event ids are a global u16 counter (`sub_9F17B0`: `word_27F63F8++`).
- Data xrefs to the definition globals: `dword_4E238C4` 0x0192122F (test), 0x0192124D (the one write), 0x019213E6/F1,
  0x01936B30 (machine ctor read); `dword_2AC3C0C` 0x007D431A, 0x007D4339 (write), 0x007D4A44/4F, 0x007DFDFD. No clear.
- Machine (runtime) ctor for PickpocketBump: allocator thunk at 0x01939FC5 `sub_4061F0(0x64, 4)` -> `sub_5EF750`,
  `vt = 0x02706498` (**CSrvPickpocketBump**), `sub_1936B30`: `+0x0C = dword_4E238C4` (definition), +0x18 array of 5 x 8
  bytes, +0x40 bitset, `sub_A016C0`. Per-instance state objects come from the descriptor's factory `+0x4C`
  (`sub_A01750`: `v6 = (desc+0x4C)(desc, machine, ...)`), and are torn down in `sub_9FED90` (`vt[0](inst, 0)`).
- **Owner:** the descriptors and the definition belong to the exe image (writable `.data`), not to any spec, template,
  world or forge file. Nothing data-driven is involved: no handle, no refcount, no unload. They cannot be "freed".
- MP: the same descriptor ctor bytes (32 B, vtable wildcarded) hit once in AC4BFMP at `0x00E9B475`, called from
  `sub_409F64` with `ecx = unk_17C4C10` (static) - same model in MP (one call site read).

### F2. What the R6 walk actually read (V + crash file)

- `sub_9FF020` (frame #01, ebp 0x0AA1F648): `v38 = this` at ebp-4 = stack +0x138 = **0x02A30032** (source
  "descriptor"); `a2` at ebp+8 = stack +0x144 = **0x02A329C8** (target = PickpocketBump root, `*(machine+0xC)+4` passed by
  `sub_9FDE20`). The machine: `sub_A01BA0`'s `this` = **0x3807FE80, vt 0x02706498 CSrvPickpocketBump** (stack +0x000,
  +0x018, +0x154). Its vtable is intact.
- `sub_9F93F0` pushed node 1 = 0x02A30032 into the inline array at 0x0AA1F5C4 (= ecx; stack +0xB8 shows 02A30032),
  read `[0x02A30032+0x24]` = `[0x02A30056]` = **0x36B30192**, pushed it (eax = 2), then faulted reading
  `[0x36B30192+0x24]` (data 0x36B301B6). Image bytes at 0x02A30054: `E0 02 92 01 | 00 00 ..`: the dword at 0x02A30056 is
  `0x0192` (static high half of reaction off_2A30048's action 0x019202E0) | (evLo of off_2A30048 << 16). The low half
  matches the fault value exactly; the high half 0x36B3 is a runtime-written u16 event id (UNVERIFIED value).
- **So the first "descriptor" is 0x02A30032 = off_2A30020 + 0x12 (the evHi field of a CLInterceptEntity reaction),
  an image address inside another chart's reaction table.** It is not one of PickpocketBump's 5 descriptors, it is not
  heap, and nothing about it was freed. The bad value is `*(top active-state instance + 4)` of the PickpocketBump
  machine: the **per-instance** active-state record (heap, owned by the machine) holds a wrong descriptor.
- Path into it (V): `sub_9FED90` (exiting a CharacterAI state) -> `sub_9FDF00` shuts down every child machine bound to
  that state's slot range (`*(machine+0x30)[desc+0x3E .. +0x4A]`, **no check that the child is active**), then
  `child+0x24 = 0` -> `sub_9FDE20(child)` -> if active count > 1, `sub_A01BA0(child, top, root)` -> `sub_9FF020`.
  `sub_9FDE20` exits `*(child+4)[0]` unconditionally.

### F3. What holds the template while a spec / body lives (V)

- SpawningParams template holders (`sub_469CC0` -> `sub_63CCB0(ecx = params+8)`): **params+0x0C strong** (+8 count,
  released through `sub_A0C160`), **params+0x10 weak** (+4 count). Matches the R6 log line 113415
  ("+0x10 04DD5F8C -> 0BC7AA74, +0x0C 0BC7AA74").
- `sub_46D6F0` (template step) fills **params+0x88 with a weak ref** (`lock xadd [hc+4]`, 0x0046D7B9 / 0x0046D843..4C),
  from the tag DB or from +0x10.
- Build `sub_46D8E0` -> `BuildEntityWithSelector sub_5FAC00` -> builder vt[19] `sub_5FD520`: `obj = row entity`,
  `ent = obj->vt[3](0, 0)` inside a duplication scope, then `sub_526590(ent)` (flags 4|8|0x800000). **The body is a deep
  copy of the template's entity**; its AI machines point at F1's static definitions. No strong ref from the body to the
  EntityBuilder was found on this path (not searched in the copied components; see Negatives).

## Our code's handles (v2/engine/spawnlib.cpp)

| path | spec used | handles taken / held / released | engine calls |
|---|---|---|---|
| NPC replica (`Tick` 785-824) | the **engine's own** spec `e.spec`, borrowed, never cloned | none: no AddRef on the spec, its params or the template; `g_lib` keeps raw pointers (30-31, 455-464), checked by vtable reads (`SpecValid` 87-94, `SpecArmed` 95-102) | `sub_569560(e.spec, e.owner, e.ctx, 0, 0)` (812): our request becomes the spec's current one (+0x3C), the **engine owner** adopts the body ("body stays the engine's", owned.cpp:1412) |
| spec death under our NPC request | - | `DetSpecDtor` on `sub_501DF0` (379-399): re-points `req+0x10` to another armed spec in `g_snap`; skipped if `req+0x31` | - |
| AI-ship replay (`ShipTick` 726-761) | private deep clone `sub_4FECD0` in a duplication scope | clone registered in the naval container `sub_6B0570(owner+0x28)` (741); `req+0x31 = 1` (753): the request owns and frees the clone; params handles copied by the clone (copy refcounting UNVERIFIED) | `sub_569560(clone, PrivateOwner, ctx)`; owner swapped at build (`OnBuiltJob` 340) |
| ghost Jackdaw | clone of a live lib spec or of the reserve | `SetJackTemplate` (582-620): `sub_469CC0(params, &hc)` -> **+0x0C strong, +0x10 weak on PSM+0x48C's template**; released with the clone by the request dtor (`sub_79C640`, UNVERIFIED that it reaches `sub_A0C160`) | same as replay |
| reserve spec (`KeepReserve` 191-220) | one deep clone per world, never registered or submitted | its params' template refs live as long as the clone: **leaked, never released** (comment 153) | - |

Engine's own spawner in the same situation: it submits the same spec with the same owner; the template is held by the
spec's params+0x0C exactly as for our request, and the body built from it is a copy that does not need the template
afterwards. So **a body outliving its spec and template is the engine's normal state** (bodies outlive their requests),
and our NPC path creates no state the engine's path does not. Paths where a body outlives every strong ref to its
template: all of them, by design, including the engine's - harmless for the AI statechart (F1).

## Log evidence (phase1_log_11004.txt)

- 49 `[Spawn] fire` lines over **5 specs**, not one: FC6ACAE0 18, FC6A5040 16, **FC5834E0 11** (lines 117802..118378,
  2380.922-2396.407 s), FC6AD200 2, FC6AD140 2. (Corrects entity-lifecycle.md H-A "49 replicas from spec FC5834E0".)
- FC5834E0 passed `SpecValid` (vtable + params vtable + armed) at each of its 11 picks; the last 13 s before the crash.
- Spawnlib counters through 2406.735 s (last stats, ~2.7 s before the crash): `dying=0 redirected=0 redirectFail=0
  reqGone=0 badSpec=0 timeouts=0 fired=49 built=49`. No spec died under one of our NPC requests.
- No world change after "world gen 9" at 2357.891 s (51 s before the crash): no world / zone unload event in the window.
- Crash NPC entity 0x3BF7DE70, BhvGenericNPC 0x3EB51260, CharacterAI 0x3BF94F20, PickpocketBump 0x3807FE80: **0 hits**.
  Replica attach lines stopped at the `s_edges < 800` cap (last `[Own] rebody` at 2185.313 s); the 11 FC5834E0 bodies are
  not logged by pointer. Whether the crashing NPC is ours: UNPROVEN.

## Verdict

**"Borrowed spec released under live bodies frees their statechart descriptors": REFUTED.**
METHOD: decompiled the fault chain (`sub_9F93F0`, `sub_9FF020`, `sub_A01BA0`, `sub_9FDE20`, `sub_9FDF00`, `sub_9FED90`,
`sub_A01750`), the descriptor ctor `sub_9FDF50`, three chart builders (`sub_7D4300`, `sub_191E460`, `sub_1921220`) and
the machine ctor `sub_1936B30`; located every pointer of the crash frames on the dumped stack; read image bytes at
0x02A30020..0x02A3006F. Descriptors are image statics built once at init (F1); the bad node 0x02A30032 is itself an
image address and the faulting value's low half equals the image bytes at 0x02A30056 (F2). The corruption is in the
**per-instance active-state record of a CSrvPickpocketBump child machine** (vt intact) of the NPC's CharacterAI: a
machine-state fault (entity-lifecycle H-B: second teardown / stale state instance, or a concurrent writer; H-C: our
observe-only detour in the deliver) - not a data-lifetime fault. Spec / template release cannot reach it.

## Fix recipe

1. **Do not** add template pinning to fix R6; it cannot change F2. (It costs nothing to know: the lifetime rule below
   already holds for the engine's own bodies.)
2. Lifetime rule spawnlib must follow (for the *request*, which is where specs do matter, 0x00F8F34A family):
   - The spec must live from `sub_569560` until our request's dtor `sub_79C640` (or its built record + adoption,
     whichever is later). Ships: satisfied by the clone + `req+0x31 = 1` (the request owns it). NPCs: not owned; the
     only guard is the `sub_501DF0` redirect (0 fires in R6).
   - The template: held by the spec's params+0x0C (strong). Holding the spec covers it. No ref is needed after the
     build: the body is a copy.
   - If ever wanted (cheap): at fire, `lock inc [hc+8]` on `*(params+0x0C)`; at our request's dtor, `lock dec` and call
     `sub_A0C160(ecx = 0x04DD5FA0, hc)` when `(result & 0xFFFFFF) == 0`. Never hold it across a world change.
3. R6 itself (next static step, then one probe): instrument the crash context and, optionally, a read-only check at
   `sub_9FDF00` entry: for each bound child, log machine vt, `+0x24` (0 = already shut down), active count `u16 +0xA`,
   and per active entry `inst`, `*(inst)`, `*(inst+4)`; flag any `*(inst+4)` that is not one of the machine's
   definition descriptors. A guard that skips a child whose `+0x24 == 0` or whose top descriptor is not in its own
   chart is the candidate fix - UNVERIFIED until the instance-record corruption source is named.

## Negatives (METHOD / COVERED / NAMES)

- N1 descriptors are never heap / never freed. METHOD: ctor `sub_9FDF50` read; `this` at every `sub_9FDF50` call in
  three builders is an image `.data` address. COVERED: CharacterAI, CLInterceptEntity, CSrvPickpocketBump charts (the
  three on the crash stack) in AC4BFSP; one MP call site. NAMES: builder names from `ops/evidence/guard-ai/statechart.md`
  and IDA string 0x01E4F600. Not covered: every other builder (a heap-allocated descriptor elsewhere is not excluded).
  NEGATIVE for the crash's machines; UNPROVEN engine-wide.
- N2 definition globals are written once. METHOD: IDA data xrefs to `dword_4E238C4` and `dword_2AC3C0C`. COVERED:
  absolute-address operands only. Not covered: writes through a computed pointer. UNPROVEN as "only writer".
- N3 no body -> EntityBuilder strong ref. METHOD: `sub_5FAC00`, `sub_5FD520` decompiled. COVERED: those two bodies.
  Not covered: the entity / component copy (`obj->vt[3]`, `sub_526590`, `sub_A2E820`) and entity +0x68 (weak, per
  entity-lifecycle F5). UNPROVEN.
- N4 crash NPC is not one of ours. METHOD: grep `3BF7`, `3EB5`, `3BF94F20`, `3807F` in the log: 0. COVERED: lines
  before the 800-edge cap. UNPROVEN either way.
- N5 no spec death under our NPC requests in R6. METHOD: spawnlib stats `dying/redirected/redirectFail/reqGone` = 0.
  COVERED: our in-flight NPC request only (`s_dying` counts only `g_fly` hits); spec deaths of idle library specs are
  not logged. NEGATIVE for our in-flight requests only.

## Same family? (0x00F8F34A, 0x00539D6E, 0x005BC9F8)

- 0x00F8F34A (STATUS line 82): a spec freed under its **live request** (`sub_F8F260`, request dtor -> vt[16] of the
  freed spec). Spec-vs-request lifetime: the rule in Fix 2 applies; `OwnedSpecRedirect` covers it. Not body-vs-template.
- 0x00539D6E (STATUS 111): an NPC prop release using a cached component (`PropCacheGuard`, naval.cpp:114-130 clears
  `+0xB0` when `+0x88 == 4`). Component-pointer lifetime, not template data. Not the same.
- 0x005BC9F8 (`polish-2026-12-07.md`:179): `sub_5BC9D0` reading a client request whose entity handle `req+0x34` is 0.
  Request-list state, not template data. Not the same.
- None fits "template freed under a live body"; F1 rules that mechanism out for AI statecharts.

## UNVERIFIED

- The runtime value of off_2A30048's evLo (0x36B3 implied by the fault value).
- How 0x02A30032 (= &evHi of reaction off_2A30020) reached a PickpocketBump state instance's +4 (stale instance
  memory reused, a wrong pointer in the active array, or a race).
- Whether `sub_4FECD0` clones bump the params' template refs; whether the request dtor releases the clone's +0x0C ref.
- Whether the init list at 0x01B6DB5D/0x01B6DD74 runs once per process (it is not inside a function in the idb).

## Next

1. Static: who else writes a CSrvPickpocketBump machine's active array (+4 / u16 +0xA) and its 5x8 instance array
   (+0x18); whether `sub_9FDE20` can run twice on one child (callers of `sub_9FDF00` / `sub_9FDE20`, the `+0x24` test
   that is missing at 0x009FDF00), and from which threads (crash: job worker tid 9236 inside ExecuteCommands).
2. Crash context: dump `0x3807FE80`-style machine fields as in Fix 3 for every frame in `sub_9FDE20` / `sub_A01BA0`.
3. Raise the `s_edges` cap for replica attach lines (or log body pointers in `[Spawn] fire`/build lines) so a crashing
   entity can be matched to our replicas.
