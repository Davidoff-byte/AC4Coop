#include "test.h"
#include "../sync/shipstate_wire.h"

using namespace v2;

TEST(shiplook_roundtrip) {
    shipwire::Look l; l.tplId = 0x0000000273CA8CEEull; l.selId = 0x00000002000ABCDEull; l.n = 3;
    l.keys[0] = 0xDEADBEEF; l.keys[1] = 7; l.keys[2] = 0x80000001;
    net::Record r;
    CHECK(shipwire::EncodeLook(l, r));
    CHECK(r.kind == wire::kShipLook && r.len == 18 + 12);
    shipwire::Look u;
    CHECK(shipwire::DecodeLook(r, u) && shipwire::LookEqual(l, u));
    // the full selection fits one record
    l.n = shipwire::kMaxKeys;
    for (int i = 0; i < l.n; ++i) l.keys[i] = 0x01000193u * (uint32_t)(i + 1);
    CHECK(shipwire::EncodeLook(l, r) && r.len == 18 + 4 * shipwire::kMaxKeys && r.len <= net::kMaxRecordPayload);
    CHECK(shipwire::DecodeLook(r, u) && shipwire::LookEqual(l, u));
    // one key differs: not equal
    u.keys[17] ^= 1;
    CHECK(!shipwire::LookEqual(l, u));
    l.n = shipwire::kMaxKeys + 1;
    CHECK(!shipwire::EncodeLook(l, r));
}

TEST(shiplook_rejects) {
    shipwire::Look l; l.tplId = 1; l.n = 2; l.keys[0] = 5; l.keys[1] = 6;
    net::Record r; shipwire::EncodeLook(l, r);
    shipwire::Look u;
    net::Record bad = r; bad.len -= 1;            // length disagrees with n
    CHECK(!shipwire::DecodeLook(bad, u));
    bad = r; bad.data[0] = 2;                      // unknown format
    CHECK(!shipwire::DecodeLook(bad, u));
    bad = r; bad.kind = wire::kShip;               // another kind
    CHECK(!shipwire::DecodeLook(bad, u));
    bad = r; bad.data[17] = shipwire::kMaxKeys + 1; // n past the cap
    CHECK(!shipwire::DecodeLook(bad, u));
}

TEST(shipdamage_roundtrip) {
    Rng rng(42);
    const int kNs[] = { 0, 1, 2, 7, 64, 255 };
    for (int n : kNs) {
        shipwire::Damage d; d.sig = rng.Next(); d.n = n;
        for (int i = 0; i < n; ++i) d.stage[i] = (uint8_t)rng.Below(16);
        net::Record r;
        CHECK(shipwire::EncodeDamage(d, r));
        CHECK(r.kind == wire::kShipDamage && r.len == 6 + (n + 1) / 2 && r.len <= net::kMaxRecordPayload);
        shipwire::Damage u;
        CHECK(shipwire::DecodeDamage(r, u));
        bool same = u.sig == d.sig && u.n == d.n;
        for (int i = 0; i < n; ++i) same = same && u.stage[i] == d.stage[i];
        CHECK(same);
    }
    shipwire::Damage d; d.n = 1; d.stage[0] = 200;   // out of range is sent as "no stage"
    net::Record r; shipwire::EncodeDamage(d, r);
    shipwire::Damage u; CHECK(shipwire::DecodeDamage(r, u) && u.stage[0] == shipwire::kNoStage);
    net::Record bad = r; bad.len += 1;
    CHECK(!shipwire::DecodeDamage(bad, u));
    bad = r; bad.data[0] = 0;
    CHECK(!shipwire::DecodeDamage(bad, u));
}

TEST(shipdamage_diff) {
    shipwire::Damage h, l;
    h.sig = l.sig = 0x1234; h.n = l.n = 5;
    const uint8_t hs[5] = { 0, 3, shipwire::kNoStage, 2, 1 };
    const uint8_t ls[5] = { 0, 1, 4, shipwire::kNoStage, 1 };
    for (int i = 0; i < 5; ++i) { h.stage[i] = hs[i]; l.stage[i] = ls[i]; }
    int idx[8];
    CHECK(shipwire::DamageDiff(h, l, idx, 8) == 1 && idx[0] == 1);   // index 2 / 3: one side has no stage, skipped
    l.stage[1] = 3;
    CHECK(shipwire::DamageDiff(h, l, idx, 8) == 0);
    l.sig = 0x1235;
    CHECK(shipwire::DamageDiff(h, l, idx, 8) == -1);   // another layout: nothing written
    l.sig = h.sig; l.n = 4;
    CHECK(shipwire::DamageDiff(h, l, idx, 8) == -1);
}

TEST(shipdamage_sig) {
    // order and destruction presence both change the signature
    uint32_t a = shipwire::kSigSeed, b = shipwire::kSigSeed, c = shipwire::kSigSeed;
    a = shipwire::SigStep(shipwire::SigStep(a, 0x026E1118, true), 0x027279E8, true);
    b = shipwire::SigStep(shipwire::SigStep(b, 0x027279E8, true), 0x026E1118, true);
    c = shipwire::SigStep(shipwire::SigStep(c, 0x026E1118, true), 0x027279E8, false);
    CHECK(a != b && a != c && b != c);
    uint32_t a2 = shipwire::SigStep(shipwire::SigStep(shipwire::kSigSeed, 0x026E1118, true), 0x027279E8, true);
    CHECK(a == a2);
}
