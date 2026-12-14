# Co-op classes: bodies the engine updates as classes of their own (2026-12-14)

Kamzik's advice (Discord, 2026-12-13): "first reverse engineer the entire movement system and have it as an SDK that the
coop mod then can use to add custom coop specific classes into the game to have proper sync, instead of hooking existing"
code. The SDK is `v2/sdk`; this note is the "custom co-op classes" step. Binary: `AC4BFSP.exe` 1.08. Tags: [V] read in
IDA this session, [P] earlier note, [U] unverified. Code: `v2/engine/coopclass.{h,cpp}`, `coopclass_sigs.h`,
`v2/sdk/coop.h`, `tools/coopclass_sigs_check.py`, `tests/test_coopclass.cpp`. Flag: `[Coop] CoopClasses` (default 0).

## What was hooked, and what replaces it

Every body co-op drives gets its per-frame work from "own-update" handlers (`tick::RegisterOwnUpdate`): the partner's
puppet (avatar), the host's guards on the guest (guards), owned and replica NPCs (owned), and the puppet's fight state
(combat). Until now they ran from two shared seams, for **every** Human and AnimalActor in the world, each handler
filtering out the bodies that were not its own:

- a code detour inside the Human update (`0x016FAACD`, 6 stolen bytes);
- a swap of the shared AnimalActor vtable slot 14 (`0x0272CB28`, `[Coop] AnimalRelay`).

A co-op class replaces that for the bodies we drive. `CoopHuman` derives from Human and `CoopAnimal` from AnimalActor
the way the engine's classes derive: a vtable that is the base's, with the update overridden. Adopting a body points
**that body's** vtable pointer at the class. The engine then calls the class's update for that body, on its own update
thread, once per frame; the class runs the engine's update and then the body's co-op handlers. Nothing in the game's
code or shared tables changes, and every other body keeps its class.

## Static facts [V]

| Fact | Evidence |
|---|---|
| Human primary vtable `0x026EBBB0`, 25 slots; slot 25 holds `0x412B3333` (a float), not code | bytes at the table; ctor store `0x017048D8`, dtor `sub_1701C20` (`*this = off_26EBBB0`, also +0x10C / +0x110 / +0x114 secondary tables) |
| Human slot 8 = `0x016F19E0` (Human::GetContextByID, matches movement-stack.md) and slot 14 = `sub_16FA7D0` | table bytes |
| `sub_16FA7D0` is the Human update: thiscall, no stack argument, aligned frame, plain `retn` at `0x016FAAF2`; only reference is the slot `0x026EBBE8` (no direct call); the co-op tick detour `0x016FAACD` is inside it | disasm, xrefs |
| AnimalActor vtable `0x0272CAF0`, 20 slots (slot 20 = the string "PlayerShip"); slot 14 = `sub_1C9B7D0`, thiscall, tail `jmp 0x01C5ED00` which ends in `retn` | bytes, disasm; tick.h already documents slot 14 as the animal update |
| No engine code compares an object's vtable pointer with either table | byte search for `B0 BB 6E 02` (2 hits: ctor, dtor) and `F0 CA 72 02` (2 hits: `sub_1C79050` and `0x01C833AF`), whole image |
| The mod does not compare a Human's or AnimalActor's vtable pointer either | grep of v2 for both addresses and `Vtable(` on a Human |

**Negative** "the engine never identifies a Human by its vtable pointer". METHOD: byte search for the 4-byte table
address (covers `mov [reg], imm32`, `cmp [reg], imm32`, `push imm32` and data words) plus IDA xrefs. COVERED: the
whole `AC4BFSP.exe` 1.08 image. NAMES: none. NOT COVERED: a comparison against a pointer read from another object at run
time (for example, two objects' vtables compared with each other): no such site was searched for, so that part is
UNPROVEN. `AC4BFMP.exe`: not covered (Human's table differs there; the classes are gated to SP 1.08).

## How it works

1. `coopclass::Gate()` (init thread, before `modules::Init` swaps the shared AnimalActor slot): both update functions
   by signature (unique), both slot 14 values, both table lengths (every slot is code, the next word is not). On any
   mismatch the classes stay off.
2. It builds `CoopHuman` and `CoopAnimal`: a copy of `[vt[-1], slot 0 .. n-1]`, slot 14 replaced by the class update.
3. `sdk::coop::Adopt(body)` (where a module binds a body): an atomic compare-and-swap of the body's vtable pointer,
   only from the plain base table to the class (a subclass or another mod's table is left alone).
4. The class update calls the engine's update (`0x016FA7D0` / `0x01C9B7D0`) and then `tick::OnCoopUpdate`, which runs
   the own-update handlers (and, for an animal, the AnimalRelay binder) for that body.
5. The shared Human detour skips a co-op body's handlers (`coopclass::KindOf(human) >= 0`), so each body's handlers
   still run exactly once per update. An adopted AnimalActor never passes the shared slot.
6. `sdk::coop::Release(body)` puts the base table back when a body leaves co-op's table: a guard copy unbound
   (`guards.cpp`), an owned or replica entry reset while its body is alive (`owned.cpp` `Reset`, 2026-12-14: the audit
   found owned bodies were never released). A hand-back to the AI (`ai::Release`) keeps the class: the entry still
   follows the body. `Release` reads the vptr through `mem::Read` first and swaps only our table. A freed body needs
   nothing: the engine's destructor stores the base table itself.

Adoption sites: the partner's puppet when it is spawned (`avatar.cpp`), a guard copy when bound (`guards.cpp`), an owned
or replica body when attached and an animal actor when bound (`owned.cpp`).

## Differences from the shared path, and what is not done

- **Timing:** the shared detour ran the handlers just before the last two steps of the Human update (`sub_14238E0` /
  `sub_169A170`, a flag check and a camera-collision toggle on Human +0x5ED..0x5EF). The class runs them after the whole
  update. [U] whether that changes anything visible; it is one of the things the live run compares.
- **The local player's tick** still comes from the shared detour: it also finds the player and keeps the fallback clock
  (the helm stops the player's update). Moving it to a class (or to the AI frame job graph, entity-component-tick.md §3)
  is the next step.
- **Event hooks** (about 60 function hooks that observe "this happened": spawns, hits, rewards, saves) are not covered by
  this. They are the next family to replace, with the engine's own event listeners where those exist.
- **ClassManager registration** (Kamzik's `CustomClasses`, `ClassManager::AddClass 0x00A3F4C0`) is for classes the game
  loads from data files. These classes are never loaded from data and report the base's class descriptor, so they are
  not registered. A registered co-op component (state the engine itself can look up) would need it.

## Live check to run (not run yet)

Oracle, with control: two copies, `[Coop] CoopClasses=1` on both against a run with 0.

| # | Check | PASS |
|---|---|---|
| C1 | `[CoopClass] gate ok` on both copies | the line is there; FAIL = classes off (look at the FAIL row) |
| C2 | adopted bodies: `[Stats] coopclass` (every 5 s) adopts > 0, updates growing, refused counted | adopts >= puppets + bound guards; no crash |
| C3 | handlers once per update: own-update counts per body (owned `ownUpdates`) match the 0-run within 5 % | same rate as control |
| C4 | puppet animation identity (S-anim foot_metrics) | not lower than the control run |
| C5 | a reload and a guard hand-back with adopted bodies | no crash, `releases` > 0 |

Run 1, 2026-12-14 (by hand, two copies from `D:\AC4-SDKRUN\game`, host 1144 / guest 1872, about 3 minutes, build
7835c89 + DevTools): C1 PASS on both (`gate ok (2 entries, 2 slots, 2 tables, 0 failed)`). C2 PASS on both (adopts=43
already=0 refused=0, human updates 12,857-12,900 per 5 s on each, so about 2,570 per second; animal 0: no animal near).
No crash. C3-C5 not judged: no control run, and no reload or hand-back in that run (releases=0, before the owned release
fix). The partner's stuck-body desync showed again; it is the movement thread's ledge bug, not the classes (the
stream positions agreed on both copies). `tools/coopclass_judge.py` (C1-C3, with `--selftest`) and
`tools/scenarios/S-coopclass.ps1` (control run, then classes on) are the automated version.
