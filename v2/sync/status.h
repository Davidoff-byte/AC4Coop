#pragma once
// sync/status ([Coop] PlayerStatus): every copy tells every peer its player's status (life, max life, dead, no player /
// loading, reload count), 2 Hz + on change; the partner's status is logged on change and read by Partner() for other modules.
#include <cstdint>

namespace v2::status {

struct Status {
    bool     have = false;     // a record arrived from this peer
    int16_t  life = -1, maxLife = 0;
    uint8_t  flags = 0;        // kDead | kNoPlayer
    uint16_t reloads = 0;      // the sender's player entity changed this many times (a death's reload, a load)
    uint64_t rxUs = 0;         // host timeline, when it arrived
};
constexpr uint8_t kDead = 1, kNoPlayer = 2;

void Init();                          // init thread (after net::Start)
bool Partner(uint8_t peer, Status& out);   // the last status from peer; false when none
}  // namespace v2::status
