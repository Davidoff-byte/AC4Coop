#include "test.h"
#include "../sync/travel_wire.h"

#include <cstring>

using namespace v2;

TEST(travel_wire_roundtrip) {
    travelwire::Travel t;
    t.refId = 0x000000020043A1B2ull; t.worldId = 0x0000000273CA8CEEull; t.seq = 7; t.flags = 1;
    strcpy_s(t.name, "MainFastTravel_Havana");
    net::Event ev;
    travelwire::Encode(t, ev);
    CHECK(ev.type == wire::kTravel && ev.len == 22 + 21 && ev.len <= net::kMaxEventPayload);
    travelwire::Travel u;
    CHECK(travelwire::Decode(ev, u));
    CHECK(u.refId == t.refId && u.worldId == t.worldId && u.seq == 7 && u.flags == 1 && strcmp(u.name, t.name) == 0);
    // the longest name is cut at 40 bytes and still fits one event
    memset(t.name, 'A', travelwire::kNameMax); t.name[travelwire::kNameMax] = 0;
    travelwire::Encode(t, ev);
    CHECK(ev.len == 62 && travelwire::Decode(ev, u) && strlen(u.name) == travelwire::kNameMax);
}

TEST(travel_wire_rejects) {
    travelwire::Travel t; strcpy_s(t.name, "x");
    net::Event ev; travelwire::Encode(t, ev);
    travelwire::Travel u;
    net::Event bad = ev; bad.len -= 1;            // length disagrees with the name length
    CHECK(!travelwire::Decode(bad, u));
    bad = ev; bad.type = wire::kShipFire;          // another event type
    CHECK(!travelwire::Decode(bad, u));
    bad = ev; bad.data[21] = 41;                   // a name longer than the wire allows
    CHECK(!travelwire::Decode(bad, u));
}
