#pragma once
// Engine layer: keeps our own entity builds (the puppet's BuildEntityWithSelector) out of the engine's EntityBuilder
// applies on other threads ([Coop] BuildLock; crash 0x0134E162, docs/v2/evidence/sea-ai-2026-11-30.md).
// Why: the EntityBuilder apply (sub_5FD560, vtable 0x01E57790 slot +0x38; sub_5FD790, vtable 0x01E577E0 slot +0x38, which
// wraps it) sets one process-wide binding context: for a root object in modes 2/4/5 it fills the global struct
// 0x04DF1EF8 through the getter registered at 0x02AC37A0 (sub_13751A0: memset 0xB0, [0] = the entity) and points
// 0x02AC3798 at it; the property handlers read it (sub_7A5DC0 0x007A5F23 / 0x007A5F43), e.g. 0x2764E875 -> sub_134E130,
// which writes ActionComponent+0x34 of [0] unchecked. Our puppet build runs on a human-update worker; the engine's apply
// of a new ship runs on another thread. In 5 of 5 crash records (S-sea-ai runs 9, 11, 15, 19, 20) the context entity
// in our puppet build (run 20's frame chain: ASI -> 0x005FAC00 -> sub_79BC50 -> sub_5FD560 -> ... -> sub_134E130) was
// the replay ship built 0.3-0.9 s before (a ship has no ActionComponent: "[Ship] comps ... act 0").
// How: one lock word. Every outermost sub_5FD560 / sub_5FD790 call on a thread (per-thread depth) counts itself in
// unless our build holds the word, then waits; our build takes the word only when no engine apply is counted in
// (TryBegin, bounded wait; a miss is a refusal the caller retries). Engine applies still run alongside each other, as
// before. Hooks are installed at init only (R6). No logging or engine calls in the detours.
#include <cstdint>

namespace v2::engine::buildlock {

bool Install();                       // init: hook 0x005FD560 and 0x005FD790 (expected prologue 55 8B EC 53 8B 5D 10)
bool Installed();
bool TryBegin(uint32_t waitUs);       // our build may start (this thread owns the word until End); false: busy
void End();

struct Stats { uint32_t ourBegins, ourBusy, engineWaits, engineWaitMaxUs, engineOverlap; };
Stats GetStats();                     // engineOverlap: outermost engine applies that started while another was running

}  // namespace v2::engine::buildlock
