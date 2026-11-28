#pragma once
namespace v2::combat {
void Init();                                   // init thread ([Coop] Combat=1; phase 3c)
void GuestHit(void* victim, bool victimAlive); // game tick, host: a guest hit on this guard was just applied here
}
