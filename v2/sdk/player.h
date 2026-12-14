#pragma once
// sdk::player - the player's game state beyond the body: equipment on the puppet (gear), the item table (items), our builds
// kept out of the engine's builder (buildlock), saves (save), naval rewards (rewards), notoriety, chests and collectibles
// (collect), the story mission (mission), fast travel (travel), map icons (mapicon), factions (faction). Each sub-namespace is
// its engine module (engine/<module>.h).
#include "../engine/gear.h"
#include "../engine/itemtable.h"
#include "../engine/buildlock.h"
#include "../engine/savegame.h"
#include "../engine/rewards.h"
#include "../engine/notoriety.h"
#include "../engine/collect.h"
#include "../engine/mission.h"
#include "../engine/travel.h"
#include "../engine/mapicon.h"
#include "../engine/faction.h"

namespace v2::sdk::player {

namespace buildlock { using namespace engine::buildlock; }
namespace collect { using namespace engine::collect; }
namespace faction { using namespace engine::faction; }
namespace gear { using namespace engine::gear; }
namespace items { using namespace engine::itemtable; }
namespace mapicon { using namespace engine::mapicon; }
namespace mission { using namespace engine::mission; }
namespace notoriety { using namespace engine::notoriety; }
namespace rewards { using namespace engine::rewards; }
namespace save { using namespace engine::savegame; }
namespace travel { using namespace engine::travel; }

}  // namespace v2::sdk::player

