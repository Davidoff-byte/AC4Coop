#pragma once
// sdk::coop - co-op classes (engine/coopclass.h, docs/v2/re/coop-classes.md). A body co-op drives becomes an engine class
// of its own, CoopHuman / CoopAnimal: the engine calls that class's per-frame update, which runs the engine's update and
// then the body's own-update work (tick::RegisterOwnUpdate handlers), instead of the shared Human update detour.
// [Coop] CoopClasses=0 (default): Adopt returns false and nothing changes. Static only; UNVERIFIED live.
//
// Rule: adopt a body where the module binds it (it holds the handle); release it only while it is alive (StillIs) when
// it goes back to the engine. A freed body needs nothing: the engine's destructor restores the base class.
#include "../engine/coopclass.h"

namespace v2::sdk::coop {

using engine::coopclass::Kind;
using engine::coopclass::kHuman;
using engine::coopclass::kAnimal;
using engine::coopclass::Adopt;       // any thread, body alive: becomes CoopHuman / CoopAnimal
using engine::coopclass::Release;     // any thread, body alive: back to the base class
using engine::coopclass::KindOf;      // kHuman / kAnimal for a co-op body, -1 otherwise
using engine::coopclass::ClassName;
using engine::coopclass::Enabled;     // the gate passed and [Coop] CoopClasses is on
using engine::coopclass::Stats;
using engine::coopclass::Counters;

}  // namespace v2::sdk::coop
