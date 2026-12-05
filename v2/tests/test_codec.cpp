#include "test.h"
#include "../net/codec.h"

using namespace v2::net;

TEST(codec_header_roundtrip) {
    uint8_t buf[64];
    Writer w(buf, sizeof(buf));
    Header h; h.sender = 3; h.type = Type::State; h.seq = 0xA1B2C3D4u; h.evAck = 77;
    WriteHeader(w, h);
    CHECK(w.ok() && w.size() == kHeaderBytes);
    CHECK(buf[0] == 'A' && buf[1] == 'C' && buf[2] == '4' && buf[3] == '2');
    Reader r(buf, w.size());
    Header g;
    CHECK(ReadHeader(r, g));
    CHECK(g.proto == kProto && g.sender == 3 && g.type == Type::State && g.seq == 0xA1B2C3D4u && g.evAck == 77);
}

TEST(codec_header_rejects) {
    uint8_t buf[64];
    Writer w(buf, sizeof(buf));
    Header h; WriteHeader(w, h);
    for (size_t n = 0; n < kHeaderBytes; ++n) { Reader r(buf, n); Header g; CHECK(!ReadHeader(r, g)); }   // every short read
    buf[0] = 'X';
    { Reader r(buf, kHeaderBytes); Header g; CHECK(!ReadHeader(r, g)); }                                      // magic
    buf[0] = 'A'; buf[4] = 9;
    { Reader r(buf, kHeaderBytes); Header g; CHECK(!ReadHeader(r, g)); CHECK(g.proto == 9); }               // proto
}

TEST(codec_bodies_roundtrip) {
    uint8_t buf[256];
    {
        Writer w(buf, sizeof(buf));
        Hello a; a.nonce = 0xDEADBEEF; a.build = 0x581619DC; memcpy(a.name, "host-a", 7);
        WriteHello(w, a);
        Reader r(buf, w.size()); Hello b; CHECK(ReadHello(r, b));
        CHECK(b.nonce == a.nonce && b.build == a.build && strcmp(b.name, "host-a") == 0 && r.left() == 0);
    }
    {
        Writer w(buf, sizeof(buf));
        Hello a; memset(a.name, 'z', sizeof(a.name));                 // unterminated name on the wire
        WriteHello(w, a);
        Reader r(buf, w.size()); Hello b; CHECK(ReadHello(r, b)); CHECK(strlen(b.name) == sizeof(b.name) - 1);
    }
    {
        Writer w(buf, sizeof(buf));
        Welcome a; a.nonce = 5; a.peerId = 1; a.players = 2; a.session = 0x01020304;
        WriteWelcome(w, a);
        Reader r(buf, w.size()); Welcome b; CHECK(ReadWelcome(r, b));
        CHECK(b.nonce == 5 && b.peerId == 1 && b.players == 2 && b.session == 0x01020304 && r.left() == 0);
    }
    {
        Writer w(buf, sizeof(buf));
        Clock a; a.pong = 1; a.id = 9; a.t0 = 1ull << 40; a.t1 = 123456789012345ull; a.t2 = ~0ull;
        WriteClock(w, a);
        CHECK(w.size() == 29);
        Reader r(buf, w.size()); Clock b; CHECK(ReadClock(r, b));
        CHECK(b.pong == 1 && b.id == 9 && b.t0 == a.t0 && b.t1 == a.t1 && b.t2 == a.t2);
        for (size_t n = 0; n < w.size(); ++n) { Reader s(buf, n); Clock c; CHECK(!ReadClock(s, c)); }
    }
    {
        Writer w(buf, sizeof(buf));
        WriteBye(w, Bye{ kByeTimeout });
        Reader r(buf, w.size()); Bye b; CHECK(ReadBye(r, b) && b.reason == kByeTimeout);
    }
}

TEST(codec_state_fill_and_read) {
    uint8_t buf[kMaxDatagram];
    Writer w(buf, sizeof(buf));
    const size_t off = BeginState(w, 0x1122334455667788ull);
    Record rec; rec.kind = 2; rec.mask = 0x8001; rec.len = kMaxRecordPayload;
    uint8_t n = 0;
    while (true) {
        rec.netId = 1000 + n;
        for (int i = 0; i < (int)kMaxRecordPayload; ++i) rec.data[i] = (uint8_t)(n + i);
        if (!AddRecord(w, rec)) break;
        ++n;
    }
    EndCount(w, off, n);
    CHECK(w.ok() && w.size() <= kMaxDatagram);
    CHECK(n == (kMaxDatagram - kStateHead) / (kRecordOverhead + kMaxRecordPayload));   // 4 full records
    Reader r(buf, w.size());
    uint64_t stamp = 0; uint8_t count = 0;
    CHECK(ReadStateHead(r, stamp, count) && stamp == 0x1122334455667788ull && count == n);
    bool all = true;
    for (uint8_t i = 0; i < count; ++i) {
        Record g;
        if (!ReadRecord(r, g) || g.netId != 1000u + i || g.kind != 2 || g.mask != 0x8001 || g.len != kMaxRecordPayload ||
            g.data[5] != (uint8_t)(i + 5)) all = false;
    }
    CHECK(all && r.left() == 0);
}

TEST(codec_record_bad_len) {
    uint8_t buf[64];
    Writer w(buf, sizeof(buf));
    w.U32(1); w.U8(1); w.U16(0); w.U8(kMaxRecordPayload + 1);   // len 241
    Reader r(buf, w.size()); Record g;
    CHECK(!ReadRecord(r, g));
    Record big; big.len = kMaxRecordPayload + 1;
    Writer w2(buf, sizeof(buf));
    CHECK(!AddRecord(w2, big) && w2.size() == 0);
    Event ev; ev.len = kMaxEventPayload + 1;
    CHECK(!AddEvent(w2, ev) && w2.size() == 0);
}

TEST(codec_truncated_events_never_overrun) {
    uint8_t buf[kMaxDatagram];
    Writer w(buf, sizeof(buf));
    const size_t off = BeginEvents(w, 41);
    Event ev; ev.type = 7; ev.netId = 0x01000005; ev.len = 10;
    for (int i = 0; i < 5; ++i) { ev.data[0] = (uint8_t)i; CHECK(AddEvent(w, ev)); }
    EndCount(w, off, 5);
    // Every prefix: the reader reports failure instead of reading past the end.
    for (size_t len = 0; len < w.size(); ++len) {
        Reader r(buf, len);
        uint32_t first = 0; uint8_t count = 0;
        bool ok = ReadEventsHead(r, first, count);
        int got = 0;
        for (uint8_t i = 0; ok && i < count; ++i) { Event g; ok = ReadEvent(r, g); if (ok) ++got; }
        CHECK(!ok || got == 5);
        CHECK(got < 5);
    }
}

TEST(codec_golden_vectors) {
    // The same bytes tools/v2peer.py --selftest pins (GOLDEN_STATE / GOLDEN_EVENTS): C++ and Python agree on the wire.
    auto hex = [](const uint8_t* p, size_t n) { static char s[256]; for (size_t i = 0; i < n; ++i) sprintf(s + 2 * i, "%02x", p[i]); s[2 * n] = 0; return s; };
    uint8_t buf[128];
    {
        Writer w(buf, sizeof(buf));
        Header h; h.sender = 1; h.type = Type::State; h.seq = 0x01020304; h.evAck = 0x0A0B0C0D;
        WriteHeader(w, h);
        const size_t off = BeginState(w, 0x1122334455667788ull);
        Record r; r.netId = 0x01000002; r.kind = 1; r.mask = 3; r.len = 2; r.data[0] = 0xAA; r.data[1] = 0xBB;
        AddRecord(w, r); EndCount(w, off, 1);
        CHECK(strcmp(hex(buf, w.size()), "4143343201000105040302010d0c0b0a8877665544332211010200000101030002aabb") == 0);
    }
    {
        Writer w(buf, sizeof(buf));
        Header h; h.sender = 0; h.type = Type::Events; h.seq = 0x11; h.evAck = 7;
        WriteHeader(w, h);
        const size_t off = BeginEvents(w, 7);
        Event e; e.type = 1; e.netId = 0; e.len = 4; e.data[0] = 1;
        AddEvent(w, e); EndCount(w, off, 1);
        CHECK(strcmp(hex(buf, w.size()), "4143343201000006110000000700000007000000010100000000000401000000") == 0);
    }
}

TEST(codec_routed_event_roundtrip) {
    // N players (n-players.md s2): a routed event carries origin + dest behind len's top bit; a plain one is unchanged.
    uint8_t buf[256];
    Writer w(buf, sizeof(buf));
    const size_t off = BeginEvents(w, 9);
    Event plain; plain.type = 3; plain.netId = 0x02000007; plain.len = 3; plain.data[0] = 1; plain.data[2] = 9;
    Event routed = plain; routed.origin = 2; routed.dest = kAllPeers;
    Event direct = plain; direct.origin = 1; direct.dest = 3; direct.len = kMaxEventPayload;
    CHECK(EventBytes(plain) == kEventOverhead + 3 && EventBytes(routed) == kEventOverhead + kRouteBytes + 3);
    CHECK(AddEvent(w, plain) && AddEvent(w, routed) && AddEvent(w, direct));
    EndCount(w, off, 3);
    CHECK(w.size() == kEventsHead + EventBytes(plain) + EventBytes(routed) + EventBytes(direct));
    Reader r(buf, w.size());
    uint32_t first = 0; uint8_t count = 0;
    CHECK(ReadEventsHead(r, first, count) && first == 9 && count == 3);
    Event a, b, c;
    CHECK(ReadEvent(r, a) && !a.Routed() && a.len == 3 && a.data[2] == 9 && a.netId == 0x02000007);
    CHECK(ReadEvent(r, b) && b.Routed() && b.origin == 2 && b.dest == kAllPeers && b.len == 3 && b.data[2] == 9);
    CHECK(ReadEvent(r, c) && c.origin == 1 && c.dest == 3 && c.len == kMaxEventPayload);
    CHECK(r.left() == 0);
    // a route naming nobody is malformed
    uint8_t bad[] = { 3, 0, 7, 0, 0, 2, 0x80 | 1, kNoPeer, kNoPeer, 5 };
    Reader rb(bad, sizeof(bad)); Event x;
    CHECK(!ReadEvent(rb, x));
    // a routed event too big for the room left is refused whole
    Writer small(buf, kEventOverhead + 3 + 1);
    CHECK(!AddEvent(small, routed) && small.size() == 0);
}

TEST(codec_statefwd_and_roster_roundtrip) {
    uint8_t buf[256];
    Writer w(buf, sizeof(buf));
    const size_t off = BeginStateFwd(w, 2, 0xA1B2C3D4u, 0x1122334455667788ull);
    Record rec; rec.netId = 0x02000001; rec.kind = 2; rec.len = 2; rec.data[0] = 0xAA; rec.data[1] = 0xBB;
    CHECK(AddRecord(w, rec)); EndCount(w, off, 1);
    CHECK(w.size() == kStateFwdHead + kRecordOverhead + 2);
    Reader r(buf, w.size());
    uint8_t origin = 0, count = 0; uint32_t fseq = 0; uint64_t stamp = 0; Record got;
    CHECK(ReadStateFwdHead(r, origin, fseq, stamp, count) && origin == 2 && fseq == 0xA1B2C3D4u && stamp == 0x1122334455667788ull && count == 1);
    CHECK(ReadRecord(r, got) && got.netId == rec.netId && got.data[1] == 0xBB && r.left() == 0);
    RosterEntry e[3] = { { 1, kRosterLive, 4 }, { 2, 0, 9 }, { 3, kRosterLive, 255 } };
    Writer wr(buf, sizeof(buf)); WriteRoster(wr, e, 3);
    CHECK(wr.size() == 1 + 9);
    Reader rr(buf, wr.size()); RosterEntry o[kMaxPeers]; uint8_t n = 0;
    CHECK(ReadRoster(rr, o, kMaxPeers, n) && n == 3 && o[1].id == 2 && o[1].flags == 0 && o[1].gen == 9 && o[2].gen == 255);
    Reader rr2(buf, wr.size()); RosterEntry two[2];
    CHECK(!ReadRoster(rr2, two, 2, n));   // more entries than room: refused
}
