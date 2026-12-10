#pragma once
// engine/scguard ([Coop] StatechartGuard, default 0; docs/v2/re/r6-statechart.md G1): a check on every statechart
// transition (0x00A01BA0) that skips one whose state descriptors are not valid, instead of walking garbage (R6 crash
// 0x009F9444). Any thread. See scguard.cpp for the engine facts.
#include <cstdint>

namespace v2::engine::scguard {
bool     Install();
uint32_t Calls();
uint32_t Skipped();
}
