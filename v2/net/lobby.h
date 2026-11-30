#pragma once
// Lobby host mode (docs/design/lobby-code.md, host steps 2-6; v1 c9a8e07 HostThread). net::Start starts it in
// [Net] Mode=host. One background thread: it never runs on the game tick and never calls the engine (R4); the STUN
// request goes through the net thread's game socket (net.h StunPost).
#include <cstdint>

namespace v2::net::lobby {

void StartHost(uint16_t localPort);   // the game socket's bound port
void Stop();                          // remove the UPnP mapping (waits up to 3 s); safe to call when never started

// The code to share now: the internet code once the host thread has one, else the LAN code. False = none yet.
bool HostCode(char out[16]);

// The game window (an HWND): this process's largest visible unowned top-level window, or null. Win32 only, no engine
// handle (v1 lobby_ui.cpp). Used by the host thread (exit = the window is gone) and the lobby UI thread (the title).
void* FindGameWindow();

}  // namespace v2::net::lobby
