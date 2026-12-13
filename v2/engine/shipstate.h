#pragma once
// engine/shipstate: a ship's per-element damage stages, read and written the way the engine's own ActionShipDamageState
// save / restore does it ([Coop] ShipDamage; docs/v2/design/ship-sync.md, docs/v2/re/ship-visuals.md F3 / R3).
// IDA (AC4BFSP.exe 1.08, 2026-12-13, decompile + disasm):
//  - save sub_199E100 / restore sub_199E250: a 1 KiB on-stack handle list {buf[0x400]; data*; u32 cap|flags = 0x8100}
//    (0x199E16F..0x199E179), sub_5001A0(ecx = ship entity, &{data, cap}) appends every child entity handle, recursive
//    (entity +0x140 / u16 +0x146; each appended handle's +8 count +1, 0x00500293); per child: sub_5200C0(ecx = child,
//    sub_1711360() = *0x029DFB6C = the WatercraftElement class info 0x029E3208) -> the element component, its +0x18 =
//    WatercraftDestruction, +0x4C = the stage (0x199E218..0x199E228); afterwards sub_121CCD0(ecx = &buf) releases the
//    handles (sub_42EAB0 unless cap & 0x4000) and frees a grown list (unless cap & 0x8000) (0x199E23B).
//  - the restore refuses on a count mismatch (0x199E2CC) and sets each stage through sub_19D4910(destr, stage) (thiscall,
//    retn 4; 0x199E320): if it differs, +0x4C = stage, then sub_18D1010(stage table, destr+0x1C0, stage) applies the
//    stage's entry when the owner entity (destr+0x1E8)+0x5C passes sub_18A5D70.
//  - the ship build sub_1996AB0 walks the same list after sub_46D8E0 and removes unused elements (sub_52B730), so two
//    builds of one class may differ in count: the layout signature (sync/shipstate_wire.h SigStep) guards every write.
// Game tick only (engine calls).
#include "../sync/shipstate_wire.h"

namespace v2::engine::shipstate {

// The stages of every element (kNoStage where an element has no destruction object or its stage is out of 0..14), and
// the layout signature. False: not a ship, or more than kMaxElems elements (nothing read).
bool Read(void* ent, shipwire::Damage* out);

// Writes host's stages where they differ from the hull's own (same signature and count only). Returns the stages written,
// -1 on a layout mismatch, -2 when the hull could not be read.
int  Write(void* ent, const shipwire::Damage& host);

}  // namespace v2::engine::shipstate
