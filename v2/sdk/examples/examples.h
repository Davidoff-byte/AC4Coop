#pragma once
// SDK example plugins and the world census (DevTools builds only). Init thread, from modules::Init.
namespace v2::sdk::examples {

void Init();         // [Dev] SdkExamples bitmask; calls InitCensus
void InitCensus();   // [Dev] SdkCensusSec

}  // namespace v2::sdk::examples
