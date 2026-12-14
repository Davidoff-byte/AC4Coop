#pragma once
// sdk::crowd - civilians and the crowd: the herder's keep of paired members (keep), the crowd load radius (load). Each
// sub-namespace is its engine module (engine/crowdkeep.h, engine/crowdload.h).
#include "../engine/crowdkeep.h"
#include "../engine/crowdload.h"

namespace v2::sdk::crowd {

namespace keep { using namespace engine::crowdkeep; }
namespace load { using namespace engine::crowdload; }

}  // namespace v2::sdk::crowd

