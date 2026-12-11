# R6 host crash 0x009F9444: the CSrvPickpocketBump child machine, our deliver detour, races (static RE, 2026-12-10)

Static only. IDA 9.3 `D:\AC4-RE\ida\AC4BFSP.exe.i64` (session 61ba513f; nothing renamed / commented / saved). MP not
re-read (see Negatives). Code: `ref/AC4Coop-sail` rewrite/v2 as checked out today; the crash build is commit 2aad11d,
DevTools ASI sha256 346c0846... (log line 1), which is **not on disk** (no matching .asi / .pdb / .map found), so the
ASI side is placed from the hook log, not disassembled. Crash data: `local/r6-crash/AC4Coop_crashctx_11004_1.txt`
(below "ctx"), `local/r6-crash/phase1_log_11004.txt` ("log"). Builds on `spec-lifetime.md` and `entity-lifecycle.md`.
"V" = read this session.

## Question

1. Which of our detours is frame #08, what it does, which thread, can it re-enter / double-deliver / race?
2. CSrvPickpocketBump machine layout: who writes its active array, instance storage; can a shutdown run twice and leave a
   stale entry pointing into another chart's static table?
3. What in our mod touches pickpocket / bump reactions or NPC CharacterAI statecharts at all?
4. Is there a race between the population manager's remove (worker) and the NPC's / our update on the same machine; what
   lock does the engine hold around the deliver?

## Findings

### F1. The machine and its state storage (V)

- Machine (CSrvPickpocketBump 0x3807FE80, ctx line 608, 0x180 of 0x240 bytes readable) and the runtime fields the core
  uses (decompiles of `sub_A011D0` start, `sub_9FDE20` shutdown, `sub_A01750` enter, `sub_9FED90` exit, `sub_9F9E50`
  active insert):

  | off | meaning | crash value | writers (V, statechart core only) |
  |---|---|---|---|
  | +0x04 | active-state array (inst*) | FD167600 | `sub_9F9E50` insert (0x009F9EA0, after `sub_40DE20` grow), `sub_A04CC0` erase from exit (0x009FEFCC) |
  | +0x08 / +0x0A | u16 capacity / **u16 active count** | 4 / **4** | same two |
  | +0x0C | definition (root desc = *(+0xC)+4) | 02A32A50 (root 02A329C8) | ctor |
  | +0x18 | per-state 8-byte array (5) | FC4A1090, 5/5 | ctor `sub_1936B30` |
  | +0x20 | root machine (busy counter at root+0x3C) | 3BF94F20 = the NPC's CharacterAI | ctor |
  | +0x24 | bound parent state instance | 3E6A1420 (vt 026AA778, CharacterAI state 027B5C90, +0x2C) | enter 0x00A01B4C (bind + start), `sub_9FDF00` 0x009FDF36 (= 0 after shutdown) |
  | +0x40 | active bitset | FC7077CC | `sub_9F9E50`, exit 0x009FEFF3 |
  | +0x54 | **state arena** | 38CEEEF0 | start 0x00A01206 (alloc `def+0x32` bytes, `sub_A085B0`/`sub_406270`), shutdown 0x009FDEE4 (free via `dword_2AC40F0` vt[5], then 0) |

- **State instances are not heap objects: they are placement-constructed inside the machine's arena.** Every factory
  (`desc+0x4C`) calls `sub_9EE650(ecx = machine, desc+0x44)` = `return *(machine+0x54) + desc+0x44` (0x009EE650), then
  writes `+0 vt, +4 desc, +8 parent inst, +0xC machine` (root factory 0x010C35E0; 8B0 factory 0x01928BC0, bytes
  `89 7E 04 / 89 5E 0C / 89 4E 08`). Exit calls the instance dtor `vt[0](inst, 0)` (no free). The arena is freed only by
  `sub_9FDE20`.
- Arena layout is computed once by `sub_9FD4E0` (from `sub_9FDD70` at chart build): offset `+0x44` = align(cursor,
  `+0x48`), size `+0x46`; for a state of kind `+0x30 == 1` (exclusive) **every child is laid at the same offset** (the
  children overlap: only one can be active). PickpocketBump (`sub_1921220`; static bytes of the 5 descriptors):

  | desc | parent | idx +0x42 | size +0x46 | factory / class vt | arena offset (computed) |
  |---|---|---|---|---|---|
  | 02A329C8 root | - | 4 | 0x10 | 0x010C35E0 / 026AA778 StatechartState | 0x00 |
  | 02A32970 | root | 3 | 0x38 | 0x01928B40 | 0x10 |
  | 02A32850 (timer) | 970 | 2 | 0x50 | 0x01928B80 -> ctor 0x0191CA30 / **02705B98** | **0x48 .. 0x98** |
  | 02A32910 | 970 | 1 | 0x10 | 0x010C35E0 / 026AA778 | **0x48** |
  | 02A328B0 | 910 | 0 | 0x10 | 0x01928BC0 / **02705BC4** (only writer: 0x01928BEA; dtor `sub_19214F0`) | **0x58** |

  Total 0x98. 850 and 910 are exclusive siblings sharing [0x48, 0x58); **910's child 8B0 (0x58..0x68) lies inside 850's
  slot** at 850+0x10.
- 850 is a 20 s timer state: enter `sub_191CAA0` (via thunk 0x019214E0) writes `+0x2C/+0x4C = &clock`
  (`*(*(world)+0x5C)+0x888`, u64), `+0x10/+0x14 = clock`, `+0x18 = clock + 600000`, `+0x28/+0x30.. `; exit
  `sub_1356ED0` rewrites `+0x10, +0x18, +0x14, +0x1C, +0x20..+0x48` (dwords). Any 850 write while 910/8B0 is the live
  branch lands on 8B0: 850+0x10 = 8B0.vt, **850+0x14 = 8B0.desc (+4)**, 850+0x18 = 8B0.parent, 850+0x1C = 8B0.machine.

### F2. What the crash actually shows (V + ctx)

- Frame #02 = `sub_A01BA0(child = 3807FE80, a2 = top inst, a3)` called from `sub_9FDE20` (ret 0x009FDE5A). Its args on the
  stack (ctx +39C / the ecx dump line 505): `a2 = 0x38CEEF48`, a3 slot already zeroed by `sub_9FF020` (0x009FF03A).
- **0x38CEEF48 = arena 0x38CEEEF0 + 0x58 = the 8B0 instance**, and its first dword at crash time is `0x02705BC4` (ctx +39C
  "-> 02705BC4 *"), the 8B0 class vtable. So the top active entry is the correct, live, constructed 8B0 instance.
- Active count 4 = exactly the depth of root -> 970 -> 910 -> 8B0 (the array contents themselves were not dumped).
- `sub_A01BA0` read `v3 = *(a2+4)` (0x00A01BAD) = **0x02A30032** (frame #01 `var_4` = ecx at 0x009FF034, ctx +138).
  Correct value: **0x02A328B0**. High half 0x02A3 is kept; low half 0x28B0 became 0x0032.
- So the fault is **a single corrupted field: the descriptor pointer (+4) of the live 8B0 instance, inside a live arena**
  (vtable intact, arena allocated, machine bound, count consistent). Not a stale array entry, not freed memory being
  walked, not another chart's instance. The "pointer into CLInterceptEntity's table" is incidental: 0x02A3xxxx is just
  the surviving high half of the real descriptor.
- Root busy counter: CharacterAI 3BF94F20 +0x3C = **2** (ctx line 784). The faulting thread accounts for both:
  +1 at deliver `sub_A00470` (0x00A00499 on `*(rt+0x20)+0x3C`), +1 at shutdown (0x009FDE35 on `*(child+0x20)+0x3C`, same
  root). **No other thread was running this AI tree through deliver / start / shutdown at fault time.**
- Why 0x02A30032 would be an 850 write: if 850's exit ran on this arena after 8B0's ctor started, its order
  (+0x10, +0x18, +0x14) can leave vt intact only if 8B0's ctor wrote vt between 850's +0x10 and +0x14 stores - i.e. two
  threads transitioning the same child at once; then +4 = clock high dword. That needs clock_hi == 0x02A30032 (UNVERIFIED;
  the clock's unit is not known; 600000 = 20 s implies 30000/s, which gives hi = 0 at 2409 s - against it).

### F3. Locks around the deliver (V)

- Population manager: `sub_5BEEA0` takes its CS (this+4, `sub_D587F0`) at 0x005BEF5E and **releases it at 0x005BEF80**,
  before the vt call (0x005BEFC2) that leads to `sub_5C5CF0`; `sub_5C5CF0` takes/releases the same CS (0x005C5D25 /
  0x005C5D88) and only then calls `sub_709FA0` -> deliver (0x005C5DE2). **The deliver runs with no population lock held.**
- Statechart: no lock. `sub_A00FD0` tests `*(rt+0x20)+0x3C > 0` (0x00A00FDC, plain cmp) and either queues the event in the
  root's ring (`*(rt+0x4C)`, unlocked stores 0x00A01014..0x00A0103B) or runs it (`sub_A00470`, which then increments).
  Test and increment are not atomic together: **two threads can both see 0 and run the same tree**. The only exclusion
  the engine has is its job ordering (ExecuteCommands vs AI updates), and our CoordGate (coordinator updates only).
- AI coordinator lock (coordinator+0x16C, `sub_59BD50`): not on this stack (no coordinator frame in #00-#28).

## Our detour

- Frame #08 ret `0x56D205FC` = asi+0x605FC (asi base 0x56CC0000, ctx line 1). Hook log line 282: `collect/StatechartDeliver
  jmp at 00A00FD0 (6 bytes) -> 56D20350`; line 283: `InventoryAdd ... -> 56D20610`. 0x56D205FC lies inside **`MyDeliver`**
  (`v2/engine/collect.cpp:47-75`, installed at `collect.cpp:161`, `InstallProbe`), after its only call into the engine, the
  tail call `g_origDeliver(rt, ev, owner, arg)` (line 74). Chain: `sub_A014A0` (0x00A014E2 call, ret 0x00A014E7 = frame #09)
  -> jmp -> MyDeliver -> trampoline (6 stolen bytes `55 8B EC 83 EC 10`, position-independent) -> `sub_A00FD0` body (its
  frame is #08) -> `sub_A00470` (#07, ret 0x00A01053).
- Installed in R6 although `[Log] CollectProbe=0`: SharedCollect=1 needs it (log 286 "probe 0 share 1"). It is
  engine-wide: **every** statechart trigger/event delivery in the process, on whatever thread delivers.
- Body: SEH-guarded reads of `owner` vt, `ev+0xC/+0xE`, optional event object (16 bytes), three trigger globals; if the
  owner is a collectible (or one of three triggers / the chest event) one ring slot write + `GetCurrentThreadId` +
  `clock::NowUs`; then one call of the original with the same four values. No lock taken, none held, none dropped; no
  write to engine memory; no second call; no call back into any statechart.
- ABI: `__fastcall(ecx=rt, edx unused, ev, owner, arg)` = `__thiscall(rt, ev, owner, arg)` with `retn 0Ch` both sides.
  `sub_A00FD0` reads only ecx and its stack args (0x00A00FD6..0x00A01047); its 4 callers use nothing after the call but
  eax/leave (`sub_A014A0`: 0x00A014E7 `mov esp,ebp`). Only cost: one extra frame on the stack (size not measured: ASI
  not on disk).
- Expected thread: any. It cannot run the deliver twice, cannot re-enter (it is the callee of the engine's own entry), and
  does not move the deliver to another thread - the worker thread here is the engine's own (ExecuteCommands, tid 9236).

## Mechanisms (ranked)

| # | mechanism | verdict | METHOD |
|---|---|---|---|
| M1 | A write into the live arena of the NPC's PickpocketBump child replaced the low u16 of the 8B0 instance's descriptor (+4); the next transition (here the population manager's despawn event shutting the child down) walks it. Writer unknown: (a) a second thread running this child's timer branch (850 enter/exit store into 8B0's header, F1) at the same time as this thread's 910/8B0 enter; (b) a foreign stale pointer into a recycled heap block (UAF) or a neighbour overflow | **CONFIRMED (corrupted field) / UNPROVEN (writer)** | F2: arena 0x38CEEEF0 + 0x58 = 8B0 slot by the computed layout (`sub_9FD4E0`), vt 02705BC4 at it, count 4 = chain depth, +4 = 0x02A30032 vs 0x02A328B0 |
| M2 | Two threads run the same CharacterAI tree concurrently (engine has only a non-atomic busy test, F3); our candidates: `owned.cpp` OwnUpdate Kill / Die / Take / Release (body's own update), tick-thread stimuli (`engine/stim` Broadcast/PostStim -> 0x0064A020), `collect::FireTrigger`, `naval::PostSink` | **UNPROVEN** (not at fault time: root busy = 2, F2) | ctx root +0x3C; log counts in R6: `[Loud] rx` 0, `[PFS]` 0, `[FI] rx` 0, FireTrigger 0, PostSink 0, replica die/dies 0 (ReplicaDie=0); `[Own] death of` 46 (Kill on owned bodies, OwnUpdate, CoordGate entered 479 / forced 0) |
| M3 | `sub_9FDE20` twice on one child leaves a stale entry | **REFUTED for R6** | child +0x24 = 3E6A1420 (still bound), arena live, count 4: this was the first shutdown of this life. (General hazard stays: `sub_9FDE20` exits `*(+4)[0]` with no count check, 0x009FDE65; >60 callers besides `sub_9FDF00`.) |
| M4 | Double start (`sub_A011D0` on a running child) | **REFUTED as direct cause** | it re-allocates +0x54 without freeing (0x00A01206): old instances leak but stay valid; count 4 = one chain. Our only direct start is the puppet's CSrvNavigation (`puppet_drive.cpp:303`), not this NPC |
| M5 | Our deliver detour re-enters, double-delivers, changes thread or drops a lock | **REFUTED** | "Our detour" above; hook log 282-283 + frame return addresses |
| M6 | Engine lock around the deliver that we hold/drop | **REFUTED** | F3: no lock is held at the deliver (CS released 0x005BEF80 / 0x005C5D88 before 0x005C5DE2) |
| M7 | Descriptors freed / bad pointer from CLInterceptEntity's static table | **REFUTED** | spec-lifetime.md F1; F2 here: 0x02A3 is the kept high half of 0x02A328B0 |

**Single most likely cause:** M1 - a stray store into the PickpocketBump child's arena of this NPC (8B0 instance +4),
made while the machine was live, earlier than the despawn. Of the writer classes, (a) the union-overlapped timer state
850 being written while 910/8B0 is the live branch fits the exact offset (850+0x14 == 8B0+4) and needs a concurrent run
of the same CharacterAI tree; whether our code ever causes that is UNPROVEN (the crashing NPC is not matched to our
tables: entity 3BF7DE70 / CharacterAI 3BF94F20 / machine 3807FE80 have 0 log hits). Nothing in the mod names or drives
PickpocketBump.

## Fix recipe

G1 (containment, our code, no engine behaviour change on healthy machines) - a guard on the transition entry:
- Hook `sub_A01BA0` (0x00A01BA0, thiscall `ecx = machine`, `[esp+4] = inst a2`, `[esp+8] = target desc a3`, retn 8;
  6 stolen bytes `55 8B EC 8B 45 08`, position-independent). (Or `sub_9FDE20` 0x009FDE20, `55 8B EC 83 EC 14 56`; G1 at
  `sub_A01BA0` also covers ordinary transitions, which use the same `*(a2+4)` read.)
- Validate the source chain before the original runs (pure reads, `mem::ReadOr`):
  `d = *(a2+4)`; require d 4-aligned, readable, `*(u32*)d == 0x025A508C` (descriptor vtable, ctor 0x009FDF58; other writers
  0x009FD3EA, 0x009FDFBA), and the `+0x24` parent walk reaches `*(*(machine+0xC)+4)` (root desc) within `*(u16*)(d+0x34)+1`
  steps. Same check for a3 if non-zero.
- On failure, repair from the layout instead of walking garbage: `p = *(a2+8)` (parent inst), `pd = p ? *(p+4) : 0`;
  candidates = children of pd (`*(pd+4)` array, `u16 *(pd+0xA)` count; for p == 0 the root desc) whose
  `*(machine+0x54) + u16 *(c+0x44) == a2`. Exactly one candidate (8B0: unique under 910) -> write it to `a2+4`, log, run
  the original. Zero / several -> log a full dump (see below) and **skip the call** (return; the machine keeps its states:
  a leak, not a walk through garbage). Count `[SC] guard repaired / skipped` in [Stats].
- Thread: the hook runs inside the engine's own transition (the root's busy count is already held by the caller), so the
  one repair store races nothing the engine itself does not.
- Behind a switch `[Coop] StatechartGuard` (default 1 once S-* runs show `repaired+skipped` only on real corruption). This
  hides the symptom: keep G2 to find the writer.

G2 (find the writer): a debug-only check on every `sub_A01750` (enter) exit path, or in G1 on success: compare every
active instance of the machine with its expected descriptor (same layout rule); the first mismatch logged with the
machine, its root, the thread, the time and our per-thread marker (below) bounds when the store happened.

Do not add template pinning or any spawnlib change for R6 (spec-lifetime.md).

## Crash-context addition

When eip is in `sub_9F93F0` (0x009F93F0..0x009F9460) or any frame returns into `sub_A01BA0` / `sub_9FDE20` / `sub_9FF020`,
for the machine (frame #02's ecx: stack slot after the two args, here ctx +3A4, or G1's thread-local "current machine"):
1. machine 0x64 bytes; active array `*(+4)` for `u16 +0xA` entries; for each entry 0x20 bytes;
2. **the whole arena** `*(+0x54)` for `u16 *(*(+0xC)+0x32)` bytes (0x98 here) **plus 0x20 bytes before it** (heap block
   header / neighbour);
3. root `*(+0x20)`: +0x3C busy, +0x4C ring header (+4 count, +8 head) and `*(+0x4C)+0x18/+0x1C` registry base/count;
4. `*(+0x24)` parent instance 0x10 bytes and its descriptor;
5. the world clock u64 `*(*(world)+0x5C)+0x888` (tests M1a: equals the bad +4 as clock high, or the bad +8 as clock low);
6. the entity: `owned::ByEnt` / `guards` / spawnlib knows it (id, role, taken, life), `+0x50` qword, its BhvGenericNPC
   enabled bit (`+4 & 0x4000000`);
7. per-thread markers of our engine calls: which tid is in `tick::RunTick` (`g_inTick` + owner tid), in `owned::OwnUpdate`
   (entity), in `coordgate::Section`, in stim / FireTrigger / PostSink, with QPC of entry.
Decision rule: arena dump shows 850-pattern values (clock at 8B0.vt/+4/+8) -> M1a concurrency; anything else at +4 with
the rest of the arena sane -> M1b foreign store; root busy > own count -> live concurrency at the fault.

## Negatives (METHOD / COVERED / NAMES)

- N1 "MyDeliver writes no engine memory / calls the original once". METHOD: read `collect.cpp:47-75`. COVERED: source at
  HEAD; the crash binary is 2aad11d and `git diff 2aad11d HEAD -- v2/engine/collect.cpp v2/core/hooks.cpp` is empty.
  NAMES: MyDeliver, CallerRet2, KindOf, Glob16. Not covered: compiled code (ASI not on disk). NEGATIVE for source.
- N2 "nothing in v2 names PickpocketBump / bump reactions". METHOD: grep v2 `*.cpp *.h` for `02706498`, `Pickpocket`,
  `Bump`, `0x0192`, `0x0193`, `0x02A3`, `0x009FDE20`, `0x00A01BA0`, `A011D0`. COVERED: v2 tree. NAMES: hits only in
  declarations (`AIActor.h` ActorStateID_Pickpocket*, `Human.h` m_Bump*, `CharacterController.h` m_UseBumping...) and the
  puppet's `sub_A011D0` start (`puppet_drive.cpp:303`). Not covered: indirect reach (any statechart deliver we cause, M2).
  NEGATIVE for direct references only.
- N3 "only these write the active array / arena pointer". METHOD: decompiles of the statechart core (`sub_9F9E50`,
  `sub_9FED90`/`sub_A04CC0`, `sub_A011D0`, `sub_9FDE20`, `sub_A01750`). COVERED: those bodies. Not covered: encoding
  families outside them (no `mov/lea [r+4]`, `[r+0Ah]`, `[r+54h]` sweep; struct copies; memcpy). **UNPROVEN** as "only writers".
- N4 "`sub_9FDF00` has one caller". METHOD: IDA xrefs_to 0x009FDF00. COVERED: code xrefs in AC4BFSP. NAMES: 0x009FEDC9
  in `sub_9FED90`. Not covered: indirect calls. NEGATIVE for direct calls (SP).
- N5 "no concurrent runner on the crash root at fault time". METHOD: root +0x3C = 2 vs the faulting thread's own two
  increments. COVERED: runners entering via `sub_A00470`, `sub_A011D0`, `sub_9FDE20`. Not covered: code that mutates a
  machine without the busy counter (not searched). NEGATIVE at fault time only; says nothing about the moment of the store.
- N6 "crash NPC is ours". METHOD: grep log for 3BF7DE70 / 3BF94F20 / 3807FE80 / 38CEEEF0: 0. COVERED: log lines (replica
  attach lines capped). **UNPROVEN** either way.
- N7 AC4BFMP: not re-read for this report (layout rule, factories, lock placement). **UNPROVEN** in MP.

## UNVERIFIED

- Arena offsets are computed from `sub_9FD4E0` + static descriptor fields, not read live; the vt match at +0x58 is the
  only live confirmation.
- The world clock's unit / value (M1a needs clock_hi == 0x02A30032).
- Contents of the active array (4 entries assumed = root, 970, 910, 8B0).
- `sub_A04CC0` / `sub_9FDE20` behaviour on count 0 (the double-shutdown hazard in M3's note).
- Whether the engine's job graph ever overlaps ExecuteCommands with Human/AI updates.
- Whether `0x025A508C` is the vtable of every descriptor (no subclass found; 3 writers).

## Next

1. Code G1 + G2 + the crash-context fields above (one build), `[Coop] StatechartGuard` default 1, `[Stats] sc` counters.
2. Static: the world clock at `*(world+0x5C)+0x888` (unit, writer) to settle M1a; a `[r+4]` / `[r+0Ah]` / `[r+54h]` store
   sweep over the statechart core range 0x009F0000..0x00A10000 (N3); MP equivalents (N7).
3. Live (one run, after 1): soak at sea with crew aboard and owned guards; PASS = G1 `repaired+skipped` = 0 and no crash;
   any G1/G2 hit gives the writer class by the decision rule.

## Addendum 2026-12-11: M1(a) tested against the 850 state's own stores (static, SP)

- 850 (timer, vt 0x02705B98, V: 11 entries 0x019214B0 dtor, 0x019214E0 enter thunk, 0x01356ED0 exit, rest nullsubs /
  shared base slots) writes only these fields: enter `sub_191CAA0` dwords +0x10 +0x14 +0x18 +0x1C +0x20 +0x24 +0x2C +0x30
  +0x34 +0x38 +0x3C +0x4C, byte +0x28 (0x0191CACF..0x0191CB59); exit `sub_1356ED0` dwords +0x10 +0x14 +0x18 +0x1C +0x20
  +0x24 +0x30 +0x34 +0x38 +0x3C +0x40 +0x44, bytes +0x28 +0x48 (0x01356ED5..0x01356F0F). Every store is a full dword of
  the clock `*(world+0x5C)+0x888` (or 0); 850+0x14 = 8B0+4 always receives the clock's **high dword**.
- Against M1(a): (1) the observed +4 = 0x02A30032 would need clock_hi = 0x02A30032, i.e. a 30000/s clock past
  2^32 x 0x02A30032 / 30000 s (absurd; F2 already noted hi = 0 at 2409 s); (2) every 850 enter / exit also stores
  850+0x10 = 8B0.vt with the clock's low dword, and the crash shows 8B0.vt = 0x02705BC4 intact. An interleaving that keeps
  vt needs 8B0's ctor to land between 850's +0x10 and +0x14 stores and nothing of 850 after it, and still gives the
  clock's hi, not 0x02A30032. **M1(a) REFUTED for the observed value** (METHOD: decompile of both 850 methods with
  addresses; COVERED: the 850 vtable's non-nullsub slots; NAMES: sub_191CAA0, sub_1356ED0, sub_19214B0. Not covered: slots
  0x00678550, 0x009EE670, 0x006C7780 (shared base slots, not read this pass)).
- The change is the low u16 only (0x28B0 -> 0x0032, the high u16 0x02A3 kept): a 16-bit store at 8B0+4 (arena +0x5C) or
  two byte stores fit; a full dword store would need the writer to hold 0x02A30032 itself. Immediate-word family:
  `66 C7 4x 04 32 00` and `66 C7 4x 5C 32 00` for base eax/ecx/edx/ebx/ebp/esi/edi over the whole SP image: **0 hits**
  (METHOD find_bytes; COVERED disp8 4 and 0x5C with imm16 0x32; NOT covered: register-sourced word stores, disp32 forms,
  esp-based SIB forms, byte stores, rep movs / memcpy). Writer stays **UNPROVEN**; M1(b) (a stale foreign pointer into the
  recycled arena block) is the remaining live lead. AC4BFMP not read for this addendum.
- Consequence for the gate: containment (`StatechartGuard`) is the route for R6, judged live with its own hit counter
  (lesson 144: `[Stats] scguard` skipped >= 1 or no crash with 0 hits is "no harm", not the fix).
