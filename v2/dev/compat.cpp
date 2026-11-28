// DevTools only: the three v1 symbols the ported pilot bridge (pilot.cpp) calls, mapped onto v2.
#include "../core/log.h"
#include "../core/mem.h"
#include "../engine/world.h"
#include "../engine/npc.h"
#include "../engine/scimitar/AI/Human.h"

void Phase1_LogLine(const char* s) { LOGI("%s", s); }

// v1 S9 test command (kCmdLifeHit, phase1.cpp:11150-11163): SetLife(life - dmg) on ENT's health service, unmarked like a
// combat hit, from the player's frame. On a guest it lands on a bound copy's life hook and becomes a damage request.
int Phase1_TestLifeHit(void* ent, int dmg, int* before, int* after) {
    if (!ent || dmg <= 0) return -1;
    const uint32_t svc = v2::engine::npc::HealthService(ent);
    if (!svc) return -1;
    *before = v2::engine::npc::Life(svc);
    // A lethal hit writes 0, not life - dmg: SetLife 0x019FB4C0 ignores a negative write while life is already negative
    // (IDA 2026-11-29: `if (GetLife() >= 0 || value >= 0) { life = value; if (value < 0) sub_A014A0(...) }`), so the kill
    // below could not write its -1 after a -9949 (S-kills run 4: 4/4 "engine reads dead: 0", life left at -9949).
    const int want = *before - dmg;
    v2::engine::npc::SetLifeLikeCombat(svc, want > 0 ? want : 0);
    *after = v2::engine::npc::Life(svc);
    // SetLife alone leaves a body standing at life <= 0 (S-kills run 3, 2026-11-29: 4/4 host bodies at -9949 kept their
    // pose and death flag 0); the engine's damage path kills it then. Do the same when the write landed (not blocked).
    if (*after <= 0 && *after < *before) {
        const bool dead = v2::engine::npc::Kill(ent, true);
        LOGI("[Pilot] lifehit ent=%p: life %d, killed (engine reads dead: %d)\n", ent, *after, dead ? 1 : 0);
        *after = v2::engine::npc::Life(svc);
    }
    LOGI("[Pilot] lifehit ent=%p svc=%08X life %d -> requested %d -> now %d\n", ent, svc, *before, *before - dmg, *after);
    return 0;
}

namespace {
// A Scimitar Handle holds a HandleContainer* {object, ?, flags}; the engine's "none" sentinel is 0x04DD5F8C.
void* ResolveHandle(const Handle& h) {
    const uintptr_t hc = (uintptr_t)h.m_HandleContainer;
    if (!hc || hc == 0x04DD5F8C) return nullptr;
    void* o = v2::mem::HandleObject((const void*)hc);
    return (uintptr_t)o == 0x04DD5F8C ? nullptr : o;
}
}  // namespace

// The local player's ship (the vehicle Edward stands on): Human::m_IsOnShipEntity, else m_Data.m_Vehicle (v1 phase1.cpp:386).
void* Phase1_PlayerShipEntity() {
    Human* h = (Human*)v2::engine::LocalPlayerHuman();
    if (!h) return nullptr;
    void* s = ResolveHandle(h->m_IsOnShipEntity);
    return s ? s : ResolveHandle(h->m_Data.m_Vehicle);
}
