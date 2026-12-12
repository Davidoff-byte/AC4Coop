// sync/owners over a simulated reliable network (ordered per link, latency + jitter) with fake games. The hand-over
// distances replay AU-RW's ACU runs (acoop test_session.cpp: migrate1/2/3, ACU-RE-0092 obs 18-20), so the port keeps
// the measured rule; the engagement and latch tests are v2's (coop-model.md R-own-4). Synthetic: they prove the code
// implements the rule, not that AC4 behaves with it.
#include "test.h"
#include "../sync/owners.h"
#include "../sync/kinds.h"

#include <map>
#include <memory>
#include <vector>

using namespace v2;
using own::Key;
using own::Role;
using own::Vec3;

namespace {

struct Ent { Vec3 pos; bool loaded = false; Role role = Role::Unowned; int32_t life = 100; int deaths = 0, applied = 0; };

struct Sim;
struct FakeGame : own::Game {
    Sim* sim = nullptr;
    uint8_t self = 0;
    std::map<Key, Ent> ents;
    std::map<Key, bool> hold;   // HoldEngaged answers
    std::map<Key, bool> keep;   // KeepOwner answers
    bool Position(Key k, Vec3& out) override {
        auto it = ents.find(k);
        if (it == ents.end() || !it->second.loaded) return false;
        out = it->second.pos; return true;
    }
    bool PlayerPos(uint8_t peer, Vec3& out) override;
    void OnRole(Key k, Role r, const own::State& s) override { Ent& e = ents[k]; e.role = r; if (s.lifeKnown) e.life = s.life; }
    int32_t ApplyDamage(Key k, int32_t amount, Key) override { Ent& e = ents[k]; ++e.applied; e.life -= amount; return e.life; }
    void ShowLife(Key k, int32_t life) override { ents[k].life = life; }
    void OnDeath(Key k) override { ++ents[k].deaths; }
    bool HoldEngaged(Key k) override { auto it = hold.find(k); return it != hold.end() && it->second; }
    bool KeepOwner(Key k) override { auto it = keep.find(k); return it != keep.end() && it->second; }
};

struct Msg { uint8_t from, to; net::Event e; uint64_t at; };

struct SimOut : own::Out {
    Sim* sim = nullptr;
    uint8_t self = 0;
    bool Post(uint8_t peer, const net::Event& e) override;
};

struct Sim {
    int n;
    std::vector<std::unique_ptr<FakeGame>> games;
    std::vector<std::unique_ptr<SimOut>> outs;
    std::vector<std::unique_ptr<own::Table>> t;
    std::vector<Msg> wire;
    uint64_t lastAt[8][8] = {};
    std::vector<Vec3> player;
    std::vector<bool> up;
    uint64_t now = 0;           // ms
    uint32_t latencyMs = 30, jitterMs = 0;
    Rng rng{12345};
    bool checkOwners = true;
    bool star = false;          // N players: guest-to-guest messages go through peer 0 (two hops of latency, n-players.md s2)
    int doubleOwners = 0;

    explicit Sim(int count) : n(count), player(count), up(count, true) {
        for (int i = 0; i < n; ++i) {
            games.emplace_back(new FakeGame); games.back()->sim = this; games.back()->self = (uint8_t)i;
            outs.emplace_back(new SimOut); outs.back()->sim = this; outs.back()->self = (uint8_t)i;
            t.emplace_back(new own::Table(*games.back(), *outs.back()));
            t.back()->Reset((uint8_t)i);
        }
    }
    void ConnectAll() { for (int a = 0; a < n; ++a) for (int b = 0; b < n; ++b) if (a != b) t[a]->PeerUp((uint8_t)b); }
    void Enqueue(uint8_t from, uint8_t to, const net::Event& e) {
        const uint32_t hops = star && from != 0 && to != 0 ? 2 : 1;
        uint64_t at = now + hops * latencyMs + (jitterMs ? rng.Below(hops * jitterMs) : 0);
        if (at < lastAt[from][to]) at = lastAt[from][to];   // the reliable channel is ordered per sender
        lastAt[from][to] = at;
        wire.push_back({ from, to, e, at });
    }
    void Step(uint64_t dt = 10) {
        now += dt;
        std::vector<Msg> due, rest;
        for (Msg& m : wire) (m.at <= now ? due : rest).push_back(m);
        wire.swap(rest);
        for (const Msg& m : due) if (up[m.to] && up[m.from]) t[m.to]->OnEvent(m.from, m.e);
        for (int i = 0; i < n; ++i) if (up[i]) t[i]->Tick(now * 1000);
        if (checkOwners) CountDoubleOwners();
    }
    void Run(uint64_t ms) { for (uint64_t x = 0; x < ms; x += 10) Step(10); }
    void CountDoubleOwners() {
        std::map<Key, int> owners;
        for (int i = 0; i < n; ++i) {
            if (!up[i]) continue;
            for (auto& kv : games[i]->ents) if (kv.second.loaded && t[i]->RoleOf(kv.first) == Role::Owner) ++owners[kv.first];
        }
        for (auto& kv : owners) if (kv.second > 1) ++doubleOwners;
    }
    void Load(int peer, Key k, Vec3 at) { Ent& e = games[peer]->ents[k]; e.pos = at; e.loaded = true; t[peer]->Loaded(k); }
    void Unload(int peer, Key k) { t[peer]->Unloaded(k); games[peer]->ents[k].loaded = false; }
    void Move(int peer, float x) { player[peer] = Vec3{ x, 0, 0 }; }
};

bool FakeGame::PlayerPos(uint8_t peer, Vec3& out) {
    if (peer >= sim->n || !sim->up[peer]) return false;
    out = sim->player[peer]; return true;
}
bool SimOut::Post(uint8_t peer, const net::Event& e) { sim->Enqueue(self, peer, e); return true; }

const Key BELL = 0x5106001A;   // the ACU alarm bell's id (any non-zero key); the thing at the origin, players on the x axis

bool Settled(Sim& s, int expect) {
    s.Run(3000);
    return s.t[0]->OwnerOf(BELL) == expect && s.t[1]->OwnerOf(BELL) == expect;
}

}  // namespace

TEST(owners_acu_bell_sequences) {
    Sim s(2);
    s.ConnectAll();
    const int HOST = 0, JOIN = 1;
    s.Move(HOST, 88.8f); s.Move(JOIN, 30.0f);
    s.Run(200);
    s.Load(JOIN, BELL, Vec3{});
    s.Run(200);
    s.Load(HOST, BELL, Vec3{});
    CHECK(Settled(s, JOIN));                                        // the joiner loaded it first (migrate1 start)
    for (float d : { 45.0f, 58.6f, 62.5f, 88.2f, 100.0f }) { s.Move(JOIN, d); CHECK(Settled(s, JOIN)); }   // owner keeps it
    s.Move(JOIN, 111.0f); s.Unload(JOIN, BELL);
    CHECK(Settled(s, HOST));                                        // unload at 111 m hands over
    s.Move(JOIN, 100.0f); s.Load(JOIN, BELL, Vec3{});
    for (float d : { 100.0f, 88.2f, 62.5f, 58.56f, 55.47f, 52.56f }) { s.Move(JOIN, d); CHECK(Settled(s, HOST)); }
    s.Move(JOIN, 49.83f);
    CHECK(Settled(s, JOIN));                                        // migrate2: claims at 49.83 m
    s.Move(JOIN, 111.0f); s.Unload(JOIN, BELL);
    CHECK(Settled(s, HOST));
    s.Move(HOST, 47.5f); s.Run(500);
    s.Move(JOIN, 29.99f); s.Load(JOIN, BELL, Vec3{});
    CHECK(Settled(s, HOST));                                        // migrate3 A: an owner inside the claim radius keeps it
    s.Move(JOIN, 111.0f); s.Unload(JOIN, BELL);
    CHECK(Settled(s, HOST));
    s.Move(HOST, 55.48f); s.Run(500);
    s.Move(JOIN, 49.83f); s.Load(JOIN, BELL, Vec3{});
    CHECK(Settled(s, HOST));                                        // migrate3 B: owner at 55.48 m keeps it
    s.Move(HOST, 88.83f);
    CHECK(Settled(s, JOIN));                                        // owner leaves to 88.83 m
    s.Move(JOIN, 111.0f); s.Unload(JOIN, BELL);
    CHECK(Settled(s, HOST));
    s.Move(HOST, 59.0f); s.Move(JOIN, 42.0f); s.Load(JOIN, BELL, Vec3{});
    CHECK(Settled(s, JOIN));                                        // Danton (obs 18): 42 m vs 59 m moves
    CHECK(s.doubleOwners == 0);
    CHECK(s.games[JOIN]->ents[BELL].role == Role::Owner);
    CHECK(s.games[HOST]->ents[BELL].role == Role::Replica);
}

TEST(owners_announce_races) {
    {   // both load before they are connected: peer 0 ends the only owner
        Sim s(2); s.checkOwners = false;
        s.Load(0, 1, Vec3{}); s.Load(1, 1, Vec3{});
        s.ConnectAll(); s.Run(1000);
        CHECK(s.t[0]->RoleOf(1) == Role::Owner);
        CHECK(s.t[1]->RoleOf(1) == Role::Replica);
        CHECK(s.games[1]->ents[1].role == Role::Replica);
    }
    {   // both load at the same instant while connected
        Sim s(2); s.checkOwners = false;
        s.ConnectAll(); s.Run(200);
        s.Load(1, 2, Vec3{}); s.Load(0, 2, Vec3{});
        s.Run(1000);
        CHECK(s.t[0]->RoleOf(2) == Role::Owner);
        CHECK(s.t[1]->RoleOf(2) == Role::Replica);
    }
}

TEST(owners_damage_authority) {
    Sim s(2);
    s.ConnectAll(); s.Move(0, 5); s.Move(1, 5); s.Run(200);
    s.Load(0, 9, Vec3{}); s.Run(200); s.Load(1, 9, Vec3{}); s.Run(500);
    CHECK(s.t[0]->RoleOf(9) == Role::Owner);
    s.t[1]->LocalHit(9, 30, 0xA77AC4E5);   // a hit on the replica is a request; only the owner applies it
    s.Run(500);
    CHECK(s.games[0]->ents[9].applied == 1);
    CHECK(s.games[1]->ents[9].applied == 0);
    CHECK(s.games[0]->ents[9].life == 70 && s.games[1]->ents[9].life == 70);
    s.t[0]->LocalHit(9, 80, 1); s.t[1]->LocalHit(9, 80, 2);   // two lethal hits at once: one death per machine
    s.Run(1000);
    CHECK(s.games[0]->ents[9].deaths == 1 && s.games[1]->ents[9].deaths == 1);
    CHECK(s.games[0]->ents[9].applied == 2);                  // the second request met a dead body and was dropped
    CHECK(s.t[0]->StateOf(9).dead && s.t[1]->StateOf(9).dead);
    CHECK(s.t[0]->stats().damageDropped >= 1);
}

TEST(owners_damage_during_handover) {
    Sim s(3);
    s.ConnectAll();
    s.Move(0, 90); s.Move(1, 60); s.Move(2, 70); s.Run(200);
    s.Load(0, 5, Vec3{}); s.Run(200); s.Load(1, 5, Vec3{}); s.Load(2, 5, Vec3{}); s.Run(500);
    CHECK(s.t[2]->OwnerOf(5) == 0);
    s.Move(1, 10);
    for (int i = 0; i < 600 && s.t[0]->OwnerOf(5) == 0; ++i) s.Step(5);   // the claim reached owner 0 ...
    CHECK(s.t[0]->OwnerOf(5) == 1);
    CHECK(s.t[2]->OwnerOf(5) == 0);                                        // ... and 2 has not seen the grant yet
    s.t[2]->LocalHit(5, 25, 3);
    s.Run(1000);
    CHECK(s.t[0]->stats().damageForwarded == 1);
    int applied = 0; for (auto& g : s.games) applied += g->ents[5].applied;
    CHECK(applied == 1);
    CHECK(s.games[1]->ents[5].applied == 1);
    CHECK(s.games[0]->ents[5].life == 75 && s.games[2]->ents[5].life == 75);
    CHECK(s.doubleOwners == 0);
}

TEST(owners_join_resync) {
    Sim s(3);
    s.t[0]->PeerUp(1); s.t[1]->PeerUp(0);
    s.Move(0, 5); s.Move(1, 80); s.Run(200);
    s.Load(0, 11, Vec3{}); s.Run(200);
    s.t[0]->LocalHit(11, 40, 4); s.Run(500);
    s.t[2]->PeerUp(0); s.t[2]->PeerUp(1); s.t[0]->PeerUp(2); s.t[1]->PeerUp(2);
    s.Move(2, 70); s.Run(500);
    s.Load(2, 11, Vec3{}); s.Run(1000);
    CHECK(s.t[2]->OwnerOf(11) == 0);
    CHECK(s.t[2]->RoleOf(11) == Role::Replica);
    CHECK(s.games[2]->ents[11].life == 60);
    CHECK(s.doubleOwners == 0);
}

TEST(owners_owner_disconnect) {
    Sim s(3); s.checkOwners = false;
    s.ConnectAll();
    for (int i = 0; i < 3; ++i) s.Move(i, 20.0f + (float)i);
    s.Run(200);
    s.Load(0, 21, Vec3{}); s.Run(200); s.Load(1, 21, Vec3{}); s.Load(2, 21, Vec3{}); s.Run(500);
    CHECK(s.t[1]->OwnerOf(21) == 0);
    s.up[0] = false; s.t[1]->PeerDown(0); s.t[2]->PeerDown(0);
    s.Run(2000);
    CHECK(s.t[1]->OwnerOf(21) == 1 && s.t[2]->OwnerOf(21) == 1);   // both took over at one epoch; the lower id wins
    CHECK(s.t[1]->RoleOf(21) == Role::Owner);
    CHECK(s.t[2]->RoleOf(21) == Role::Replica);
    CHECK(s.t[1]->stats().takeovers == 1 && s.t[2]->stats().takeovers == 1);
}

// R-own-4: a guard fighting the guest's player goes to the guest even though the host's player stands next to it, and
// the latch holds it against engagement and distance claims until it is released.
TEST(owners_engagement_and_latch) {
    Sim s(2);
    s.ConnectAll();
    s.Move(0, 5); s.Move(1, 20); s.Run(200);
    const Key G = 0x1001;
    s.Load(0, G, Vec3{}); s.Run(200); s.Load(1, G, Vec3{}); s.Run(500);
    CHECK(s.t[1]->OwnerOf(G) == 0);
    s.Run(2000);
    CHECK(s.t[1]->OwnerOf(G) == 0);                         // distance alone never moves it: the owner is at 5 m
    s.t[1]->Engage(G); s.Run(500);
    CHECK(s.t[0]->OwnerOf(G) == 1 && s.t[1]->OwnerOf(G) == 1);
    CHECK(s.games[1]->ents[G].role == Role::Owner && s.games[0]->ents[G].role == Role::Replica);
    s.games[1]->hold[G] = true;                              // the guest's player is in a latched fight with it
    s.t[0]->Engage(G); s.Run(1500);
    CHECK(s.t[0]->OwnerOf(G) == 1);                          // the host's engagement claim is refused
    CHECK(s.t[1]->stats().claimsHeld >= 1);
    s.Move(1, 80); s.Run(3000);                              // the guest walks off with the fight still latched
    CHECK(s.t[0]->OwnerOf(G) == 1);                          // distance claims are refused too
    s.games[1]->hold[G] = false;                             // latch over: the host's next distance claim wins
    s.Run(3000);
    CHECK(s.t[0]->OwnerOf(G) == 0 && s.t[1]->OwnerOf(G) == 0);
    CHECK(s.doubleOwners == 0);
    CHECK(s.t[1]->stats().engageClaims == 1);
}

// R-own-3b (phase 3D): a guard goes to the nearer player (5 m gap, within 30 m, held 1 s), never back within 5 s of a
// hand-over, never while its owner's latch holds; off by policy, the distance rule alone decides (the owner keeps it).
TEST(owners_near_claim) {
    Sim s(2);
    own::Policy pol; pol.nearOn = true;
    for (auto& t : s.t) t->SetPolicy(pol);
    s.ConnectAll();
    s.Move(0, 10); s.Move(1, 40); s.Run(200);
    const Key G = 0x2001;
    s.Load(0, G, Vec3{}); s.Run(200); s.Load(1, G, Vec3{}); s.Run(500);
    CHECK(s.t[1]->OwnerOf(G) == 0);
    s.Move(1, 4); s.Run(600);                                // the guest 6 m nearer: not yet held 1 s
    CHECK(s.t[0]->OwnerOf(G) == 0);
    s.Run(1000);
    CHECK(s.t[0]->OwnerOf(G) == 1 && s.t[1]->OwnerOf(G) == 1);
    CHECK(s.t[1]->stats().nearClaims >= 1 && s.t[0]->stats().nearGrants == 1);
    s.Move(0, 7); s.Run(8000);                               // the host 3 m farther than the guest: inside the gap, no claim
    CHECK(s.t[0]->OwnerOf(G) == 1);
    s.Move(0, 1); s.Run(8000);                               // the host 3 m nearer: still inside the gap
    CHECK(s.t[0]->OwnerOf(G) == 1);
    s.Move(1, 20); s.Run(2000);                              // the host 19 m nearer: back to the host
    CHECK(s.t[0]->OwnerOf(G) == 0 && s.t[1]->OwnerOf(G) == 0);
    s.Move(0, 15); s.Move(1, 2); s.Run(3000);                // swapped at once: tenure (5 s since the last hand-over) holds
    CHECK(s.t[1]->OwnerOf(G) == 0);
    s.Run(4000);                                             // past the tenure: the guest's claim wins
    CHECK(s.t[1]->OwnerOf(G) == 1);
    s.games[1]->hold[G] = true;                              // the guest's player is detected by it (latched)
    s.Move(0, 1); s.Move(1, 25); s.Run(10000);
    CHECK(s.t[0]->OwnerOf(G) == 1 && s.t[1]->stats().claimsHeld >= 1);
    s.games[1]->hold[G] = false; s.Run(2000);
    CHECK(s.t[0]->OwnerOf(G) == 0);
    CHECK(s.doubleOwners == 0);
}

TEST(owners_near_off) {
    Sim s(2);
    s.ConnectAll();
    s.Move(0, 10); s.Move(1, 40); s.Run(200);
    const Key G = 0x2002;
    s.Load(0, G, Vec3{}); s.Run(200); s.Load(1, G, Vec3{}); s.Run(500);
    s.Move(1, 2); s.Run(5000);                               // policy off: the owner at 10 m keeps it (R-own-3 only)
    CHECK(s.t[0]->OwnerOf(G) == 0 && s.t[1]->OwnerOf(G) == 0);
    CHECK(s.t[1]->stats().nearClaims == 0);
}

// R-own-7: the owner's world reloads (death, fast travel): it unloads everything, which hands each thing to the nearest
// other player; when it comes back it is a replica, and a dead thing stays dead.
TEST(owners_reload_hands_over) {
    Sim s(2);
    s.ConnectAll();
    s.Move(0, 5); s.Move(1, 30); s.Run(200);
    for (Key k = 1; k <= 6; ++k) { s.Load(0, k, Vec3{ (float)k, 0, 0 }); }
    s.Run(200);
    for (Key k = 1; k <= 6; ++k) s.Load(1, k, Vec3{ (float)k, 0, 0 });
    s.Run(500);
    s.t[0]->LocalHit(3, 500, 7); s.Run(500);
    CHECK(s.t[1]->StateOf(3).dead && s.games[1]->ents[3].deaths == 1);
    for (Key k = 1; k <= 6; ++k) s.Unload(0, k);
    s.Run(500);
    int toGuest = 0; for (Key k = 1; k <= 6; ++k) toGuest += s.t[1]->OwnerOf(k) == 1 && s.t[1]->RoleOf(k) == Role::Owner;
    CHECK(toGuest == 6);
    for (Key k = 1; k <= 6; ++k) s.Load(0, k, Vec3{ (float)k, 0, 0 });
    s.Run(3000);
    int replicas = 0; for (Key k = 1; k <= 6; ++k) replicas += s.t[0]->RoleOf(k) == Role::Replica;
    CHECK(replicas == 6);                                    // the guest's player is inside 50 m: it keeps them all
    CHECK(s.t[0]->StateOf(3).dead && s.games[0]->ents[3].deaths == 1);   // death once, and it stays dead
    CHECK(s.doubleOwners == 0);
}

// [Coop] CrewKeep (live 2026-12-12 s6): a player's Jackdaw crew never changes owner, neither when its owner unloads it
// nor on a claim while it is not loaded there; the rest of the same set still hands over (control).
TEST(owners_keep_owner) {
    Sim s(2);
    s.ConnectAll();
    s.Move(0, 5); s.Move(1, 30); s.Run(200);
    for (Key k = 1; k <= 6; ++k) s.Load(0, k, Vec3{ (float)k, 0, 0 });
    s.Run(200);
    for (Key k = 1; k <= 6; ++k) s.Load(1, k, Vec3{ (float)k, 0, 0 });
    s.Run(500);
    for (Key k = 1; k <= 3; ++k) s.games[0]->keep[k] = true;
    for (Key k = 1; k <= 6; ++k) s.Unload(0, k);
    s.Run(3000);
    int kept = 0, moved = 0;
    for (Key k = 1; k <= 3; ++k) kept += s.t[0]->OwnerOf(k) == 0 && s.t[1]->OwnerOf(k) == 0;
    for (Key k = 4; k <= 6; ++k) moved += s.t[1]->OwnerOf(k) == 1 && s.t[1]->RoleOf(k) == Role::Owner;
    CHECK(kept == 3);
    CHECK(moved == 6 - 3);
    CHECK(s.doubleOwners == 0);
}

// The death latch (ACU-RE-0109): once dead, a later grant or outcome that says "alive" (a take-over by a machine that
// never saw the death) does not revive it, and death is reported once.
TEST(owners_death_latch) {
    Sim s(2);
    s.ConnectAll(); s.Move(0, 5); s.Move(1, 5); s.Run(200);
    s.Load(0, 31, Vec3{}); s.Run(200); s.Load(1, 31, Vec3{}); s.Run(500);
    s.t[0]->LocalHit(31, 500, 1); s.Run(500);
    CHECK(s.t[1]->StateOf(31).dead && s.games[1]->ents[31].deaths == 1);
    const uint32_t ep = s.t[1]->EpochOf(31);
    auto alive = [&](uint16_t type, uint32_t epoch) {
        net::Event e; e.type = type;
        net::Writer w(e.data, sizeof(e.data));
        w.U64(31); w.U32(epoch); if (type == wire::kOwnGrant) w.U8(0); w.U32(50); w.U8(1);
        e.len = (uint8_t)w.size();
        return e;
    };
    s.t[1]->OnEvent(0, alive(wire::kOwnGrant, ep + 1));
    CHECK(s.t[1]->StateOf(31).dead);
    s.t[1]->OnEvent(0, alive(wire::kOwnOutcome, ep + 1));
    CHECK(s.t[1]->StateOf(31).dead);
    CHECK(s.games[1]->ents[31].deaths == 1);
    s.t[1]->LocalHit(31, 10, 2);
    CHECK(s.t[1]->stats().damageDropped >= 1);   // a dead thing takes no more damage
}

// The owner gives a guard away on its own decision (3D: its guard detects the other player): only the owner can, the
// receiver becomes owner, the giver a replica, and the latch of the receiver then keeps it.
TEST(owners_give_to) {
    Sim s(2);
    s.ConnectAll(); s.Move(0, 5); s.Move(1, 8); s.Run(200);
    const Key G = 0x2002;
    s.Load(0, G, Vec3{}); s.Run(200); s.Load(1, G, Vec3{}); s.Run(500);
    CHECK(s.t[0]->OwnerOf(G) == 0);
    CHECK(!s.t[1]->GiveTo(G, 0));                // not the owner: refused
    CHECK(s.t[0]->GiveTo(G, 1));
    s.Run(500);
    CHECK(s.t[0]->OwnerOf(G) == 1 && s.t[1]->OwnerOf(G) == 1);
    CHECK(s.games[1]->ents[G].role == Role::Owner && s.games[0]->ents[G].role == Role::Replica);
    s.games[1]->hold[G] = true;
    s.t[0]->Engage(G); s.Run(1500);
    CHECK(s.t[0]->OwnerOf(G) == 1);              // the receiver's latch holds it
    CHECK(!s.t[0]->GiveTo(G, 1));                // a replica cannot give
    CHECK(s.doubleOwners == 0);
}

TEST(owners_bad_events) {
    Sim s(2);
    s.ConnectAll();
    Rng rng(7);
    for (int i = 0; i < 2000; ++i) {
        net::Event e; e.type = (uint16_t)(wire::kOwnAnnounce + rng.Below(6)); e.len = (uint8_t)rng.Below(40);
        for (uint8_t& b : e.data) b = (uint8_t)rng.Next();
        s.t[0]->OnEvent(1, e);
    }
    CHECK(s.t[0]->stats().badEvents > 0);
    net::Event e; e.type = wire::kOwnGrant; e.len = 0;
    s.t[0]->OnEvent(0, e);                                   // from itself: refused
    s.t[0]->OnEvent(9, e);                                   // from a peer id out of range: refused
    CHECK(s.t[0]->stats().badEvents >= 2);
}

TEST(owners_random_walk) {
    Sim s(2);
    s.jitterMs = 60;
    s.ConnectAll();
    Rng rng(2026);
    const int E = 24;
    auto unit = [&] { return (float)(rng.Next() & 0xFFFFFF) / (float)0x1000000; };
    for (int e = 1; e <= E; ++e) {
        const Vec3 at{ (unit() - 0.5f) * 300, (unit() - 0.5f) * 300, 0 };
        s.Load(0, (Key)e, at); s.Load(1, (Key)e, at);
    }
    s.checkOwners = false; s.Run(2000); s.checkOwners = true;
    float px[2] = { 0, 0 }, py[2] = { 0, 0 };
    for (int step = 0; step < 600; ++step) {
        for (int p = 0; p < 2; ++p) { px[p] += (unit() - 0.5f) * 8; py[p] += (unit() - 0.5f) * 8; s.player[p] = Vec3{ px[p], py[p], 0 }; }
        if (rng.Below(5) == 0) s.t[rng.Below(2)]->LocalHit(1 + rng.Below(E), 1 + (int32_t)rng.Below(15), 77);
        if (rng.Below(10) == 0) s.t[rng.Below(2)]->Engage(1 + rng.Below(E));
        s.Run(100);
    }
    s.Run(5000);
    int agree = 0, oneOwner = 0, lifeAgree = 0, deathsOk = 0;
    for (int e = 1; e <= E; ++e) {
        const Key k = (Key)e;
        agree += s.t[0]->OwnerOf(k) == s.t[1]->OwnerOf(k);
        oneOwner += ((s.t[0]->RoleOf(k) == Role::Owner) + (s.t[1]->RoleOf(k) == Role::Owner)) == 1;
        lifeAgree += s.games[0]->ents[k].life == s.games[1]->ents[k].life;
        const int d0 = s.games[0]->ents[k].deaths, d1 = s.games[1]->ents[k].deaths;
        deathsOk += d0 == d1 && d0 <= 1 && (d0 == 1) == (s.games[0]->ents[k].life <= 0);
    }
    CHECK(agree == E);
    CHECK(oneOwner == E);
    CHECK(lifeAgree == E);
    CHECK(deathsOk == E);
    CHECK(s.doubleOwners == 0);
}

// N players (n-players.md s2): four machines, guest-to-guest messages relayed through peer 0 (two hops), random walks,
// hits and engagement claims from every machine: every thing ends with one owner all four agree on, the same life and at
// most one death, and no frame ever had two owners.
TEST(owners_random_walk_four_star) {
    const int N = 4;
    Sim s(N);
    s.star = true; s.jitterMs = 60;
    s.ConnectAll();
    Rng rng(4242);
    const int E = 32;
    auto unit = [&] { return (float)(rng.Next() & 0xFFFFFF) / (float)0x1000000; };
    for (int e = 1; e <= E; ++e) {
        const Vec3 at{ (unit() - 0.5f) * 300, (unit() - 0.5f) * 300, 0 };
        for (int p = 0; p < N; ++p) s.Load(p, (Key)e, at);
    }
    s.checkOwners = false; s.Run(3000); s.checkOwners = true;
    float px[N] = {}, py[N] = {};
    for (int step = 0; step < 600; ++step) {
        for (int p = 0; p < N; ++p) { px[p] += (unit() - 0.5f) * 8; py[p] += (unit() - 0.5f) * 8; s.player[p] = Vec3{ px[p], py[p], 0 }; }
        if (rng.Below(4) == 0) s.t[rng.Below(N)]->LocalHit(1 + rng.Below(E), 1 + (int32_t)rng.Below(15), 77);
        if (rng.Below(8) == 0) s.t[rng.Below(N)]->Engage(1 + rng.Below(E));
        s.Run(100);
    }
    s.Run(6000);
    int agree = 0, oneOwner = 0, lifeAgree = 0, deathsOk = 0, handed = 0;
    for (int e = 1; e <= E; ++e) {
        const Key k = (Key)e;
        bool same = true, lifeSame = true, dOk = true;
        int owners = 0;
        for (int p = 0; p < N; ++p) {
            same = same && s.t[p]->OwnerOf(k) == s.t[0]->OwnerOf(k);
            owners += s.t[p]->RoleOf(k) == Role::Owner;
            lifeSame = lifeSame && s.games[p]->ents[k].life == s.games[0]->ents[k].life;
            const int d = s.games[p]->ents[k].deaths;
            dOk = dOk && d == s.games[0]->ents[k].deaths && d <= 1 && (d == 1) == (s.games[p]->ents[k].life <= 0);
        }
        agree += same; oneOwner += owners == 1; lifeAgree += lifeSame; deathsOk += dOk;
        handed += s.t[0]->EpochOf(k) > 0;
    }
    CHECK(agree == E);
    CHECK(oneOwner == E);
    CHECK(lifeAgree == E);
    CHECK(deathsOk == E);
    CHECK(s.doubleOwners == 0);
    CHECK(handed > 0);   // the walk did move things between machines
    std::printf("  4 players (star): %d of %d things handed at least once\n", handed, E);
}
