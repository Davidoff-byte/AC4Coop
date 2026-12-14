#pragma once
// Movement SDK (phase 3 of the movement track, docs/v2/re/movement-stack.md). One engine-layer module (ARCHITECTURE.md
// R7) that owns the engine's own locomotion inputs, so co-op code drives bodies the way the engine does instead of
// writing their matrices:
//
//   Nav   - CSrvNavigation of any Human: start, location update, NavigateToPosition. This is how the engine moves NPCs,
//           and the one path measured to move a co-op body by itself (v1 runs 26108..28064, oracle 4/4; §1c).
//   Ground- IHumanGround slots 0/1 (DestHeading +0x20, DestSpeedRatio +0x98). Measured for the local player only (Pilot,
//           2026-11-15). Writes on a body whose controller does not call these slots moved it 0.0 m (runs 17580,
//           19364), so do not use Ground for remote bodies.
//
// Gate: Gate() runs once on the init thread. Every entry's signature must match at its VA (and be unique in the image
// where marked), and every vtable slot must hold its entry (movesdk_sigs.h; offline twin tools/movesdk_sigs_check.py).
// Any failure leaves the whole SDK off: every call then returns kNotReady and does nothing.
//
// Threads (R1/R2/R4): call Nav* and Ground* only on the game tick or on the body's own Human update; no SEH is put around
// the engine calls; reads of engine memory go through mem::Read. Only binary: AC4BFSP.exe 1.08 (BuildGate). MP is not
// covered.
#include <cstdint>

namespace v2::engine::movesdk {

enum Result : int {
    kNotReady  = -2,   // Gate() failed or was not run
    kNoTarget  = -1,   // no such service / interface on this body
    kSkipped   = 0,    // a crash guard held the call back (state torn down); try again next frame
    kDone      = 1,
};

// NavigationSpeed (PS3 cu 12, DIE 0x2C411B; values used by engine caller 0x01282FD0 and v1 runs).
enum class Speed : int { Stop = 1, Slowest = 2, Slow = 3, Regular = 4, RegularFast = 5, Fast = 6, VeryFast = 7, Fastest = 8 };

struct alignas(16) Vec4 { float x, y, z, w; };

bool Gate();                 // init thread, once; logs one line per check and a verdict
bool Ready();

// ---- Nav ---------------------------------------------------------------------------------------------------------------
// *(*(entity+0xE8)+0x94) when its vtable is CSrvNavigation (0x026F4B70), else nullptr.
void* NavService(void* entity);
// Starts the service's statechart once (0x00A011D0) when it was never started (u16 +0xA == 0 and +0x88 null). The
// engine leaves it unstarted on a body whose behaviour component we disabled. kDone = started now, kSkipped = already.
int NavStart(void* svc);
// Slot 45 UpdateNavLocation (0x0179CDF0): the service re-reads the body's position. Call after any matrix write.
// Guard: skipped while [[[svc+0x84]+4]+0x40] is null (v1 run 33576 crashed there).
int NavLocate(void* svc);
// Slot 49 NavigateToPosition (0x01793650) toward pos (w = 1) at speed, facing dir (w = 0) on arrival [U what dir does
// in motion]. Arguments other than pos/speed/dir are the engine caller 0x01282FD0's template. Guards: skipped while
// [[svc+0x84]+0xC]+0xC8 (run 7432) or [[svc+0x84]+4]+0x40 (run 33576) is null. Returns kDone when the call ran; the
// engine's own return value (al = 0 seen while moving, meaning [U]) is in *engineRet when given.
int NavigateTo(void* svc, const Vec4& pos, Speed speed, const Vec4& dir, int* engineRet = nullptr);

// ---- Ground (local player only) ----------------------------------------------------------------------------------------
// IHumanGround* = *(Human+0x720) + 0x10, when +0 holds HumanGround's vtable and +0x10 IHumanGround's. Else nullptr.
void* GroundInterface(void* human);
// Slot 1 SetSpeedRatio(ratio 0..1) then slot 0 SetDirection(dir), the order of the player's ground handler 0x01AF7C80.
int GroundIntent(void* ihg, const Vec4& dir, float ratio);

struct Stats { uint32_t navStarts, navLocates, navCalls, navSkips, groundCalls, notReady; };
Stats Counters();

}  // namespace v2::engine::movesdk
