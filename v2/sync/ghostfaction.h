#pragma once
// sync/ghostfaction ([Coop] GhostFaction, default 0): a partner's ghost takes our own ship's faction, so this copy's AI
// ships judge it as they judge our player ship (ghostfaction.cpp, engine/faction.h). Game tick only.
namespace v2::ghostfaction {
void Init();
}
