#pragma once
// Every STATE record kind and EVENTS type on the wire, in one place (docs/v2/ARCHITECTURE.md s5). A number is never
// reused for something else; a receiver skips kinds it does not know (records are self-delimiting).
#include <cstdint>

namespace v2::wire {

// STATE record kinds
constexpr uint8_t kPresence = 1;     // sync/presence: tick count + host time, 20 Hz (link and latency oracle)
constexpr uint8_t kAvatarPose = 2;   // sync/avatar: worldId, position, rotation, context (every tick)
constexpr uint8_t kAvatarAnim = 3;   // sync/avatar: action alias, ratio, blend-in, time scale, blend factors (every tick)
constexpr uint8_t kGuard = 4;        // sync/guards: host guard pose, health, stage, action (20 Hz)

// EVENTS types (< 64)
constexpr uint16_t kBeat = 1;        // sync/presence: a counter every second (reliable-channel oracle)
constexpr uint16_t kGuardSpawned = 2;   // sync/guards: host -> peers, a guard enters sync (objId, arch, position)
constexpr uint16_t kGuardRemoved = 3;   // sync/guards: host -> peers, the guard left sync (unseen 10 s)
constexpr uint16_t kGuardKilled = 4;    // sync/guards: host -> peers, the guard died on the host
constexpr uint16_t kGuardDamage = 5;    // sync/guards: guest -> host, damage on a copy {total permille u32, last u32}
constexpr uint16_t kFightIntent = 6;    // sync/combat: guest -> host, the guest's fight enter / attack / exit {op u8}, netId =
                                        // the guard it fights (0 for exit)
constexpr uint16_t kGuestLoud = 7;      // sync/combat: guest -> host, the guest fired its pistol {count u32}: the host
                                        // broadcasts 48 + 49 from the guest's body (v1 player-stimuli mode 2)

}  // namespace v2::wire
