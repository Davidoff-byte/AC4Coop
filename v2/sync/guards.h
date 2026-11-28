#pragma once
#include <cstdint>
namespace v2::guards {
void Init();   // init thread, after net::Start (docs/v2/design/phase3-combat.md 3a)
// Game tick only (the tables belong to the tick): the guard NetId of a local body (host: a live host guard; guest: a
// bound copy), 0 = none; and the host's live body for a guard NetId (host only), nullptr = none or dead.
uint32_t NetIdOfBody(void* ent);
void*    HostBody(uint32_t netId);
}
