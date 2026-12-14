#pragma once
// sdk::avatar - the local player's pose and animation as the wire carries them (engine/avatar.h), and every action
// controller of a Human. Game tick.
#include "../engine/avatar.h"

namespace v2::sdk::avatar {

using engine::avatar::kOvBlends;
using engine::avatar::kMaxBlends;
using engine::avatar::Pose;
using engine::avatar::Anim;
using engine::avatar::InWhiteRoom;
using engine::avatar::CaptureLocal;
using engine::avatar::PlayerMatrix;
using engine::avatar::Ctl;
using engine::avatar::Controllers;

}  // namespace v2::sdk::avatar
