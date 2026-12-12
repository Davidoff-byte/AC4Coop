// The ownership core (owners.h). A port of AU-RW acoop::Session (acu-85-coop-core 35fd78a) onto v2's reliable events;
// the comments name the ACU evidence each rule rests on. Game callbacks must not call back into the Table (they run
// while it iterates its records).
#include "owners.h"
#include "kinds.h"

namespace v2::own {
namespace {

net::Event Make(uint16_t type) { net::Event e; e.type = type; e.netId = 0; e.len = 0; return e; }
void Finish(net::Event& e, const net::Writer& w) { e.len = (uint8_t)w.size(); }
void PutState(net::Writer& w, const State& s) {
    w.U32((uint32_t)s.life);
    w.U8((uint8_t)((s.lifeKnown ? 1 : 0) | (s.dead ? 2 : 0)));
}
State GetState(net::Reader& rd) {
    State s; s.life = (int32_t)rd.U32();
    const uint8_t f = rd.U8(); s.lifeKnown = (f & 1) != 0; s.dead = (f & 2) != 0;
    return s;
}

}  // namespace

void Table::Reset(uint8_t self) {
    self_ = self;
    recs_.clear();
    for (bool& u : up_) u = false;
    nowUs_ = 0;
}

void Table::PeerUp(uint8_t p) {
    if (p >= net::kMaxPeers || p == self_) return;
    up_[p] = true;
    for (const auto& kv : recs_) if (kv.second.owner == self_) SendGrant(p, kv.first, kv.second);   // join resync (ACU-RE-0083)
}

void Table::PeerDown(uint8_t p) {
    if (p >= net::kMaxPeers) return;
    up_[p] = false;   // its things stay assigned to it until a loaded machine takes them over in Tick: never two owners
}

void Table::Loaded(Key k) {
    if (!k || self_ == kNone) return;
    Rec& r = recs_[k];
    r.loaded = true;
    if (r.owner == kNone) {
        // ACU: the local creator makes an owner (sub_140C1E360 with a3 != 0). Equal-epoch races: the lower peer id wins.
        r.owner = self_; r.epoch = 0;
        ++st_.announces;
        net::Event e = Make(wire::kOwnAnnounce);
        net::Writer w(e.data, sizeof(e.data)); w.U64(k); Finish(e, w);
        Broadcast(e);
    } else if (r.owner != self_ && up_[r.owner]) {
        // An owner that does not have it loaded (handed over on unload) grants at once; else the distance rule decides.
        SendClaim(k, r, Why::Distance);
    }
    game_.OnRole(k, RoleOf(r), r.state);
}

void Table::Unloaded(Key k) {
    auto it = recs_.find(k);
    if (it == recs_.end()) return;
    Rec& r = it->second;
    Vec3 where; bool have = game_.Position(k, where);
    if (!have && r.haveLastPos) { where = r.lastPos; have = true; }
    r.loaded = false;
    if (r.owner != self_ || !have || game_.KeepOwner(k)) return;   // KeepOwner: a player's Jackdaw crew stays (its owner forgets it)
    uint8_t best = kNone; float bestD = 0;
    for (uint8_t p = 0; p < net::kMaxPeers; ++p) {
        Vec3 pp;
        if (!up_[p] || p == self_ || !game_.PlayerPos(p, pp)) continue;
        const float d = Planar(pp, where);
        if (best == kNone || d < bestD) { best = p; bestD = d; }
    }
    if (best != kNone) { game_.OnTransfer(k, best, 3); Transfer(k, r, best); }
}

void Table::Engage(Key k) {
    auto it = recs_.find(k);
    if (it == recs_.end()) return;
    Rec& r = it->second;
    if (r.state.dead || !r.loaded || r.owner == self_ || r.owner == kNone || !up_[r.owner]) return;
    if (r.claimPending && r.claimEpoch == r.epoch && nowUs_ - r.lastClaimUs < pol_.claimRetryUs) return;
    SendClaim(k, r, Why::Engage);
}

bool Table::GiveTo(Key k, uint8_t peer) {
    auto it = recs_.find(k);
    if (it == recs_.end() || peer >= net::kMaxPeers || peer == self_ || !up_[peer]) return false;
    Rec& r = it->second;
    if (r.owner != self_ || r.state.dead) return false;
    game_.OnTransfer(k, peer, 5);
    Transfer(k, r, peer);
    return true;
}

void Table::LocalHit(Key k, int32_t amount, Key attacker) {
    auto it = recs_.find(k);
    if (it == recs_.end() || it->second.state.dead || amount <= 0) { ++st_.damageDropped; return; }
    Rec& r = it->second;
    if (r.owner == self_ && r.loaded) { ApplyAsOwner(k, r, amount, attacker); return; }
    if (r.owner == kNone || r.owner == self_) { ++st_.damageDropped; return; }
    SendDamage(r.owner, k, amount, attacker, 0);
}

void Table::ReportLife(Key k, int32_t life) {
    auto it = recs_.find(k);
    if (it == recs_.end() || it->second.owner != self_ || it->second.state.dead) return;
    Rec& r = it->second;
    r.state.life = life; r.state.lifeKnown = true;
    if (life <= 0) MarkDead(k, r);
    SendOutcome(k, r);
}

void Table::Tick(uint64_t nowUs) {
    nowUs_ = nowUs;
    Vec3 me; const bool haveMe = self_ != kNone && game_.PlayerPos(self_, me);
    for (auto& kv : recs_) {
        Rec& r = kv.second;
        if (!r.loaded) continue;
        Vec3 at;
        if (!game_.Position(kv.first, at)) continue;
        r.lastPos = at; r.haveLastPos = true;
        if (r.state.dead || r.owner == self_ || r.owner == kNone) continue;
        if (!up_[r.owner]) {
            // The owner left. Every machine that has it loaded takes over at the next epoch; equal epochs settle on the
            // lower peer id in OnGrant, so all machines end with one owner (acoop owner-disconnect rule).
            game_.OnTransfer(kv.first, self_, 4);
            r.owner = self_; ++r.epoch;
            ++st_.grantsSent; ++st_.takeovers;
            game_.OnRole(kv.first, Role::Owner, r.state);
            SendGrant(net::kAllPeers, kv.first, r);
            continue;
        }
        if (!haveMe) continue;
        const float dMe = Planar(me, at);
        Vec3 o;   // an unknown owner position counts as outside the release distance
        const bool haveO = game_.PlayerPos(r.owner, o);
        const float dO = haveO ? Planar(o, at) : 1e30f;
        if (pol_.nearOn) {   // R-own-3b: our player has been the nearer one by nearGapM, within nearM, for nearHoldUs
            if (dMe < pol_.nearM && dMe + pol_.nearGapM < dO) { if (!r.nearSinceUs) r.nearSinceUs = nowUs_; }
            else r.nearSinceUs = 0;
        }
        if (dMe >= pol_.claimM) continue;
        if (r.claimPending && r.claimEpoch == r.epoch && nowUs_ - r.lastClaimUs < pol_.claimRetryUs) continue;
        if (!haveO || dO > pol_.releaseM) { SendClaim(kv.first, r, Why::Distance); continue; }
        if (pol_.nearOn && r.nearSinceUs && nowUs_ - r.nearSinceUs >= pol_.nearHoldUs && (!r.handedUs || nowUs_ - r.handedUs >= pol_.nearTenureUs))
            SendClaim(kv.first, r, Why::Near);
    }
}

void Table::SendGrant(uint8_t to, Key k, const Rec& r) {
    net::Event e = Make(wire::kOwnGrant);
    net::Writer w(e.data, sizeof(e.data));
    w.U64(k); w.U32(r.epoch); w.U8(r.owner); PutState(w, r.state); Finish(e, w);
    if (to == net::kAllPeers) Broadcast(e); else Post(to, e);
}

// The owner gives it to `to`. The old owner becomes a replica before the grant leaves, so two owners never exist; until
// the grant arrives there is briefly no owner.
void Table::Transfer(Key k, Rec& r, uint8_t to) {
    r.owner = to; ++r.epoch; r.handedUs = nowUs_; r.nearSinceUs = 0;
    ++st_.grantsSent;
    if (r.loaded) game_.OnRole(k, Role::Replica, r.state);
    SendGrant(net::kAllPeers, k, r);
}

void Table::SendClaim(Key k, Rec& r, Why why) {
    r.claimPending = true; r.claimEpoch = r.epoch; r.lastClaimUs = nowUs_;
    ++st_.claimsSent; if (why == Why::Engage) ++st_.engageClaims; else if (why == Why::Near) ++st_.nearClaims;
    Vec3 me; const bool have = game_.PlayerPos(self_, me);
    net::Event e = Make(wire::kOwnClaim);
    net::Writer w(e.data, sizeof(e.data));
    w.U64(k); w.U32(r.epoch); w.U8((uint8_t)why); w.U8(have ? 1 : 0); w.F32(me.x); w.F32(me.y); w.F32(me.z); Finish(e, w);
    Post(r.owner, e);
}

void Table::ApplyAsOwner(Key k, Rec& r, int32_t amount, Key attacker) {
    r.state.life = game_.ApplyDamage(k, amount, attacker);
    r.state.lifeKnown = true;
    if (r.state.life <= 0) MarkDead(k, r);
    SendOutcome(k, r);
}

void Table::MarkDead(Key k, Rec& r) {
    if (r.state.dead) return;
    r.state.dead = true;
    ++st_.deaths;
    game_.OnDeath(k);
}

void Table::SendOutcome(Key k, const Rec& r) {
    ++st_.outcomesSent;
    net::Event e = Make(wire::kOwnOutcome);
    net::Writer w(e.data, sizeof(e.data));
    w.U64(k); w.U32(r.epoch); PutState(w, r.state); Finish(e, w);
    Broadcast(e);
}

void Table::SendDamage(uint8_t to, Key k, int32_t amount, Key attacker, uint8_t hops) {
    ++st_.damageRequests;
    net::Event e = Make(wire::kOwnDamage);
    net::Writer w(e.data, sizeof(e.data));
    w.U64(k); w.U32((uint32_t)amount); w.U64(attacker); w.U8(hops); Finish(e, w);
    Post(to, e);
}

void Table::OnEvent(uint8_t from, const net::Event& e) {
    if (from >= net::kMaxPeers || from == self_ || self_ == kNone) { ++st_.badEvents; return; }
    net::Reader rd(e.data, e.len);
    switch (e.type) {
    case wire::kOwnAnnounce: {
        const Key k = rd.U64();
        if (!rd.ok() || !k) break;
        OnAnnounce(from, k);
        return;
    }
    case wire::kOwnClaim: {
        const Key k = rd.U64(); const uint32_t ep = rd.U32(); const uint8_t why = rd.U8(); const bool hasPos = rd.U8() != 0;
        Vec3 at; at.x = rd.F32(); at.y = rd.F32(); at.z = rd.F32();
        if (!rd.ok() || !k || why > 2) break;
        OnClaim(from, k, ep, (Why)why, hasPos, at);
        return;
    }
    case wire::kOwnGrant: {
        const Key k = rd.U64(); const uint32_t ep = rd.U32(); const uint8_t owner = rd.U8(); const State s = GetState(rd);
        if (!rd.ok() || !k || owner >= net::kMaxPeers) break;
        OnGrant(k, ep, owner, s);
        return;
    }
    case wire::kOwnDamage: {
        const Key k = rd.U64(); const int32_t amount = (int32_t)rd.U32(); const Key attacker = rd.U64(); const uint8_t hops = rd.U8();
        if (!rd.ok()) break;
        OnDamage(k, amount, attacker, hops);
        return;
    }
    case wire::kOwnOutcome: {
        const Key k = rd.U64(); const uint32_t ep = rd.U32(); const State s = GetState(rd);
        if (!rd.ok()) break;
        OnOutcome(from, k, ep, s);
        return;
    }
    default: break;
    }
    ++st_.badEvents;
}

void Table::OnAnnounce(uint8_t from, Key k) {
    Rec& r = recs_[k];
    if (r.owner == kNone) {
        r.owner = from; r.epoch = 0;
        if (r.loaded) game_.OnRole(k, Role::Replica, r.state);
        return;
    }
    if (r.epoch == 0 && r.owner == self_) {
        // Both machines loaded it first: the lower peer id wins, decided the same way on both sides.
        if (from < self_) {
            r.owner = from;
            if (r.loaded) game_.OnRole(k, Role::Replica, r.state);
        } else {
            SendGrant(from, k, r);   // it may never have seen our announce (we loaded it before it joined)
        }
        return;
    }
    if (r.owner == self_) SendGrant(from, k, r);   // the announcer is behind: tell it the owner and state
}

void Table::OnClaim(uint8_t from, Key k, uint32_t ep, Why why, bool hasPos, const Vec3& claimant) {
    auto it = recs_.find(k);
    if (it == recs_.end() || it->second.owner != self_ || it->second.epoch != ep || it->second.state.dead) {
        ++st_.claimsRefused;
        return;
    }
    Rec& r = it->second;
    Vec3 at;
    if (game_.KeepOwner(k)) { ++st_.claimsHeld; ++st_.claimsRefused; return; }   // a player's Jackdaw crew: each copy has its own
    if (!r.loaded || !game_.Position(k, at)) { game_.OnTransfer(k, from, 0); Transfer(k, r, from); return; }   // cannot simulate it: whoever asks
    if (game_.HoldEngaged(k)) { ++st_.claimsHeld; ++st_.claimsRefused; return; } // R-own-4 latch: our player fights it
    if (why == Why::Engage) { game_.OnTransfer(k, from, 1); Transfer(k, r, from); return; }   // R-own-4: to the engaged player
    if (why == Why::Near) {   // R-own-3b: the owner re-checks with its own position of the thing and of its player
        Vec3 me; const bool haveMe = game_.PlayerPos(self_, me);
        const float dC = hasPos ? Planar(claimant, at) : 1e30f, dMe = haveMe ? Planar(me, at) : 1e30f;
        if (!pol_.nearOn || dC >= pol_.nearM || dC + pol_.nearGapM >= dMe || (r.handedUs && nowUs_ - r.handedUs < pol_.nearTenureUs)) { ++st_.claimsRefused; return; }
        ++st_.nearGrants;
        game_.OnTransfer(k, from, 6);
        Transfer(k, r, from);
        return;
    }
    // R-own-3: the owner re-checks with its own authoritative position of the thing.
    Vec3 me; const bool haveMe = game_.PlayerPos(self_, me);
    const bool claimantInside = hasPos && Planar(claimant, at) < pol_.claimM;
    const bool ownerOutside = !haveMe || Planar(me, at) > pol_.releaseM;
    if (!claimantInside || !ownerOutside) { ++st_.claimsRefused; return; }
    game_.OnTransfer(k, from, 2);
    Transfer(k, r, from);
}

void Table::OnGrant(Key k, uint32_t ep, uint8_t owner, const State& s) {
    Rec& r = recs_[k];
    // Higher epoch wins. Equal epochs only come from simultaneous announces or simultaneous take-overs after an owner
    // left: the lower peer id wins, decided the same way on every machine.
    const bool newer = ep > r.epoch || (ep == r.epoch && (r.owner == kNone || (owner != r.owner && owner < r.owner)));
    if (!newer) { ++st_.grantsStale; return; }
    const Role before = RoleOf(r);
    if (owner != r.owner) { r.handedUs = nowUs_; r.nearSinceUs = 0; }
    r.owner = owner; r.epoch = ep; r.claimPending = false;
    const bool wasDead = r.state.dead;
    r.state = s; r.state.dead = wasDead || s.dead;   // the death latch: a grant never revives (ACU-RE-0109)
    ++st_.grantsApplied;
    if (r.loaded) {
        const Role now = RoleOf(r);
        if (now != before) game_.OnRole(k, now, r.state);
        else if (now == Role::Replica && r.state.lifeKnown) game_.ShowLife(k, r.state.life);
    }
    if (s.dead && !wasDead) { ++st_.deaths; game_.OnDeath(k); }
}

void Table::OnDamage(Key k, int32_t amount, Key attacker, uint8_t hops) {
    auto it = recs_.find(k);
    if (it == recs_.end() || it->second.state.dead || amount <= 0) { ++st_.damageDropped; return; }
    Rec& r = it->second;
    if (r.owner == self_) {
        if (!r.loaded) { ++st_.damageDropped; return; }
        ApplyAsOwner(k, r, amount, attacker);
        return;
    }
    // Ownership moved while the request was in flight: forward it to the owner we know (ACU route 1).
    if (r.owner == kNone || hops >= 2 || !up_[r.owner]) { ++st_.damageDropped; return; }
    ++st_.damageForwarded;
    SendDamage(r.owner, k, amount, attacker, (uint8_t)(hops + 1));
}

void Table::OnOutcome(uint8_t from, Key k, uint32_t ep, const State& s) {
    Rec& r = recs_[k];
    if (ep < r.epoch || r.owner == self_) { ++st_.outcomesStale; return; }
    if (r.owner == kNone) { r.owner = from; r.epoch = ep; }   // an outcome's sender is its owner
    const bool wasDead = r.state.dead;
    r.state = s; r.state.dead = wasDead || s.dead;
    ++st_.outcomesApplied;
    if (r.loaded && RoleOf(r) == Role::Replica && s.lifeKnown) game_.ShowLife(k, s.life);
    if (s.dead && !wasDead) { ++st_.deaths; game_.OnDeath(k); }
}

Role Table::RoleOf(Key k) const { auto it = recs_.find(k); return it == recs_.end() ? Role::Unowned : RoleOf(it->second); }
uint8_t Table::OwnerOf(Key k) const { auto it = recs_.find(k); return it == recs_.end() ? kNone : it->second.owner; }
uint32_t Table::EpochOf(Key k) const { auto it = recs_.find(k); return it == recs_.end() ? 0 : it->second.epoch; }
State Table::StateOf(Key k) const { auto it = recs_.find(k); return it == recs_.end() ? State{} : it->second.state; }
bool Table::IsLoaded(Key k) const { auto it = recs_.find(k); return it != recs_.end() && it->second.loaded; }

}  // namespace v2::own
