#pragma once
// Every STATE record kind and EVENTS type on the wire, in one place (docs/v2/ARCHITECTURE.md s5). A number is never
// reused for something else; a receiver skips kinds it does not know (records are self-delimiting).
#include <cstdint>

namespace v2::wire {

// STATE record kinds
constexpr uint8_t kPresence = 1;     // sync/presence: tick count + host time, 20 Hz (link and latency oracle)
constexpr uint8_t kAvatarPose = 2;   // sync/avatar: worldId, position, rotation, context (every tick)
constexpr uint8_t kAvatarAnim = 3;   // sync/avatar: action alias, ratio, blend-in, time scale, blend factors (every tick)

// EVENTS types (< 64)
constexpr uint16_t kBeat = 1;        // sync/presence: a counter every second (reliable-channel oracle)

}  // namespace v2::wire
