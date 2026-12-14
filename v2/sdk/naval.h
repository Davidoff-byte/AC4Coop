#pragma once
// sdk::naval - ships and the sea: AI and player ships (ship), the naval rules that assume one player (rules), per-element
// damage stages (state), broadsides (fire), the Jackdaw's look (look), ship-vs-ship hits (pvp), fort towers (fort).
// Each sub-namespace is its engine module (engine/<module>.h): thread contracts, receipts and measured runs are there.
#include "../engine/ship.h"
#include "../engine/naval.h"
#include "../engine/shipstate.h"
#include "../engine/shipfire.h"
#include "../engine/shiplook.h"
#include "../engine/pvp.h"
#include "../engine/fort.h"

namespace v2::sdk::naval {

namespace fire { using namespace engine::shipfire; }
namespace fort { using namespace engine::fort; }
namespace look { using namespace engine::shiplook; }
namespace pvp { using namespace engine::pvp; }
namespace rules { using namespace engine::naval; }
namespace ship { using namespace engine::ship; }
namespace state { using namespace engine::shipstate; }

}  // namespace v2::sdk::naval

