#pragma once
namespace v2::combat {
void Init();                                   // init thread ([Coop] Combat=1; phase 3c)
void GuestHit(void* victim, bool victimAlive); // game tick, host: a guest hit on this guard was just applied here
// DevTools test harness (guest, game tick): send fight intent op (1 enter, 2 attack, 3 exit) for a bound copy as if our
// player fought it. False when not a guest, Combat=0, or the body is not a bound copy (enter / attack).
bool DevInjectIntent(unsigned char op, void* body);
}
