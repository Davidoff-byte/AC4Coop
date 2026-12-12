#pragma once
// The ownership core (docs/v2/design/coop-model.md R-own-1..7): one owner per shared thing, replicas everywhere else,
// hand-over by distance with hysteresis and by engagement, damage as a request to the owner, the owner's life on every
// replica, a gone owner replaced by a machine that has the thing loaded.
//
// Ported from the owner's AU-RW `coop/core/include/acoop/session.hpp` (branch acu-85-coop-core 35fd78a, ACU-RE-0092 /
// 0097 / 0103: AC Unity's rules, measured live there). Changes for v2:
//  - no lane of its own: messages are v2 reliable events (kinds.h kOwn*), ordered and exactly once per sender;
//  - no PlayerPos message: each player's position comes from the avatar stream (Game::PlayerPos);
//  - a Claim carries a reason: distance (R-own-3), engagement (R-own-4) or nearer player (R-own-3b, phase 3D, Policy::nearOn);
//    an owner refuses all of them while Game::HoldEngaged (the engagement latch AU-RW asked for, cross-session review
//    2026-11-29; with 3D also a detection start on the owner's player);
//  - join resync on the net's peer-joined edge (acoop: Hello);
//  - times in microseconds.
// Pure code: no engine, no logging, no threads. The game tick drives it; v2/tests/test_owners.cpp runs it over a
// simulated reliable network with fake games.
#include "../net/codec.h"

#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace v2::own {

// Semantic id, equal on every machine for the same thing (R-own-1: a placed fighter's data id, a spawn key, a peer's
// own ship). Never a pointer. 0 = invalid.
using Key = uint64_t;
constexpr uint8_t kNone = 0xFF;   // no owner (= net::kNoPeer)

enum class Role : uint8_t { Unowned = 0, Owner = 1, Replica = 2 };
enum class Why : uint8_t { Distance = 0, Engage = 1, Near = 2 };   // the claim's reason (R-own-3 / R-own-4 / R-own-3b)

struct Vec3 { float x = 0, y = 0, z = 0; };
inline float Planar(const Vec3& a, const Vec3& b) {   // ACU measured hand-over in the horizontal plane; AC4: z is up
    const float dx = a.x - b.x, dy = a.y - b.y;
    return sqrtf(dx * dx + dy * dy);
}

struct State { int32_t life = 0; bool lifeKnown = false; bool dead = false; };

// The sync module's side. Called on the game tick from Table methods only.
class Game {
public:
    virtual ~Game() = default;
    virtual bool Position(Key k, Vec3& out) = 0;               // false = not loaded on this machine
    virtual bool PlayerPos(uint8_t peer, Vec3& out) = 0;       // any peer, self included; false = unknown
    virtual void OnRole(Key k, Role r, const State& s) = 0;    // Owner: release it to its AI, adopt s.life. Replica: take it
    virtual int32_t ApplyDamage(Key k, int32_t amount, Key attacker) = 0;   // owner only: the engine's rules; new life
    virtual void ShowLife(Key k, int32_t life) = 0;            // replica: show the owner's value
    virtual void OnDeath(Key k) = 0;                           // exactly once per thing on every machine
    virtual bool KeepOwner(Key) { return false; }              // owner: never give it away, not even unloaded (a player's Jackdaw crew)
    virtual bool HoldEngaged(Key) { return false; }            // owner: its own player holds a latched fight with it
    // Diagnostics: this machine gives k away (why: 0 claim while not loaded here, 1 engagement claim, 2 distance claim,
    // 3 unloaded here, handed to the nearest player, 5 given by this owner, 6 nearer-player claim) or takes it over from a
    // gone owner (why 4).
    virtual void OnTransfer(Key, uint8_t /*to*/, int /*why*/) {}
};

// Reliable, ordered per sender (net::PostEvent).
class Out {
public:
    virtual ~Out() = default;
    virtual bool Post(uint8_t peer, const net::Event& e) = 0;
};

struct Policy {
    float    claimM = 50.0f;           // ACU: claim between 49.83 and 52.56 m (one alarm bell, ACU-RE-0092 obs 19-20); AC4's
    float    releaseM = 57.0f;         // own radius comes from the census (coop-model.md s6). Release between 55.48 and 88.8 m
    uint64_t claimRetryUs = 1000000;   // after a refused or lost claim
    // R-own-3b (phase 3D, docs/v2/design/coop-model.md): a thing within nearM of a player, nearGapM nearer to that player
    // than to its owner's player for nearHoldUs, goes to that player's machine, so its own detection runs natively there
    // (with that player's notoriety and zones). nearTenureUs: no near hand-over within this long of the last hand-over.
    bool     nearOn = false;
    float    nearM = 30.0f;
    float    nearGapM = 5.0f;
    uint64_t nearHoldUs = 1000000;
    uint64_t nearTenureUs = 5000000;
};

struct Stats {
    uint64_t announces = 0, claimsSent = 0, engageClaims = 0, claimsRefused = 0, claimsHeld = 0, grantsSent = 0,
             grantsApplied = 0, grantsStale = 0, takeovers = 0, damageRequests = 0, damageForwarded = 0, damageDropped = 0,
             outcomesSent = 0, outcomesApplied = 0, outcomesStale = 0, deaths = 0, badEvents = 0, postFails = 0,
             nearClaims = 0, nearGrants = 0;
};

class Table {
public:
    Table(Game& g, Out& o, Policy p = {}) : game_(g), out_(o), pol_(p) {}

    void Reset(uint8_t self);                  // a new session: self id, every record and peer forgotten
    void SetPolicy(const Policy& p) { pol_ = p; }
    uint8_t Self() const { return self_; }

    // peers (net link edges)
    void PeerUp(uint8_t p);                    // joined: it gets every thing this machine owns (ACU-RE-0083)
    void PeerDown(uint8_t p);                  // its things stay assigned until a loaded machine takes them over

    // local game events
    void Loaded(Key k);                        // the thing exists on this machine now
    void Unloaded(Key k);                      // gone here; an owner hands it to the nearest other player
    void Engage(Key k);                        // the local player is engaged with it (R-own-4); a replica asks the owner
    bool GiveTo(Key k, uint8_t peer);          // owner: hand it to that peer now (its own decision, e.g. its guard targets the
                                               // peer's player); false = not ours, dead, or the peer is not up
    void LocalHit(Key k, int32_t amount, Key attacker);   // owner: apply; replica: request it from the owner
    void ReportLife(Key k, int32_t life);      // owner only: life changed for another reason
    void Tick(uint64_t nowUs);                 // distance claims, owner-gone take-overs

    void OnEvent(uint8_t from, const net::Event& e);   // every kOwn* event

    Role     RoleOf(Key k) const;
    uint8_t  OwnerOf(Key k) const;
    uint32_t EpochOf(Key k) const;
    State    StateOf(Key k) const;
    bool     IsLoaded(Key k) const;
    const Stats& stats() const { return st_; }
    template <class F> void ForEach(F f) const { for (const auto& kv : recs_) f(kv.first, kv.second.owner, kv.second.loaded); }

private:
    struct Rec {
        uint8_t  owner = kNone;
        uint32_t epoch = 0;
        bool     loaded = false;
        State    state;
        Vec3     lastPos;
        bool     haveLastPos = false;
        uint64_t lastClaimUs = 0;
        bool     claimPending = false;
        uint32_t claimEpoch = 0;
        uint64_t nearSinceUs = 0;     // R-own-3b: since when our player has been the nearer one (0 = not)
        uint64_t handedUs = 0;        // when its owner last changed, as seen here (R-own-3b tenure; 0 = never handed)
    };
    Role RoleOf(const Rec& r) const { return r.owner == kNone ? Role::Unowned : r.owner == self_ ? Role::Owner : Role::Replica; }
    void Post(uint8_t p, const net::Event& e) { if (!out_.Post(p, e)) ++st_.postFails; }
    void Broadcast(const net::Event& e) { for (uint8_t p = 0; p < net::kMaxPeers; ++p) if (up_[p] && p != self_) Post(p, e); }
    void SendGrant(uint8_t to, Key k, const Rec& r);          // to = net::kAllPeers broadcasts
    void Transfer(Key k, Rec& r, uint8_t to);
    void SendClaim(Key k, Rec& r, Why why);
    void ApplyAsOwner(Key k, Rec& r, int32_t amount, Key attacker);
    void MarkDead(Key k, Rec& r);
    void SendOutcome(Key k, const Rec& r);
    void SendDamage(uint8_t to, Key k, int32_t amount, Key attacker, uint8_t hops);
    void OnAnnounce(uint8_t from, Key k);
    void OnClaim(uint8_t from, Key k, uint32_t ep, Why why, bool hasPos, const Vec3& at);
    void OnGrant(Key k, uint32_t ep, uint8_t owner, const State& s);
    void OnDamage(Key k, int32_t amount, Key attacker, uint8_t hops);
    void OnOutcome(uint8_t from, Key k, uint32_t ep, const State& s);

    Game&  game_;
    Out&   out_;
    Policy pol_;
    Stats  st_;
    uint8_t self_ = kNone;
    bool   up_[net::kMaxPeers] = {};
    std::unordered_map<Key, Rec> recs_;
    uint64_t nowUs_ = 0;
};

}  // namespace v2::own
