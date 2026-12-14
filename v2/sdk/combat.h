#pragma once
// sdk::combat - fights and the AI around them: fight-hit counts (fight), stimuli and guard sight (stim), the sight-check
// owner guard (sense), melee hit FX (hitfx), assassinations (assassin), dart effects (darts), smoke bombs (smoke),
// gameplay coordinators (coord) and their gate (coordgate), the statechart guard (scguard). Each sub-namespace is its engine
// module (engine/<module>.h).
#include "../engine/fight.h"
#include "../engine/stim.h"
#include "../engine/sense.h"
#include "../engine/hitfx.h"
#include "../engine/assassin.h"
#include "../engine/darts.h"
#include "../engine/smoke.h"
#include "../engine/coord.h"
#include "../engine/coordgate.h"
#include "../engine/scguard.h"

namespace v2::sdk::combat {

namespace assassin { using namespace engine::assassin; }
namespace coord { using namespace engine::coord; }
namespace coordgate { using namespace engine::coordgate; }
namespace darts { using namespace engine::darts; }
namespace fight { using namespace engine::fight; }
namespace hitfx { using namespace engine::hitfx; }
namespace scguard { using namespace engine::scguard; }
namespace sense { using namespace engine::sense; }
namespace smoke { using namespace engine::smoke; }
namespace stim { using namespace engine::stim; }

}  // namespace v2::sdk::combat

