#pragma once
// Lobby UI (docs/design/lobby-code.md slice 6; v1 1cc7be2 src/lobby_ui.cpp): the code in the game window's title and on
// the clipboard, F7 (host: copy the code again) and F8 (join: join the code on the clipboard). Both builds: this is the
// lobby's user-facing input, not a test hotkey (R12), and it exists only in [Net] Mode=host / Mode=join.
// Threading (ARCHITECTURE.md s3, R4): one poll thread of its own, 20 Hz, Win32 only - key state, the clipboard through
// its own message-only window, the title through SendMessageTimeout (200 ms, so a busy game message pump never stalls
// it). It never calls the engine and never runs on the game tick; joining goes through net::JoinByCode (the net thread
// applies it).
namespace v2::net::lobbyui {

void Start(bool host);   // net::Start, Mode=host (host = true) or Mode=join
void Stop();             // puts the game's own title back

}  // namespace v2::net::lobbyui
