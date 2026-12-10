#pragma once
// [Net] Transport=eos (docs/v2/design/eos-core.md): starts and watches eos\eos_bridge.exe (x64, EOS SDK) next to the ASI.
// The game's session talks to it over 127.0.0.1; the bridge carries the datagrams over EOS P2P (NAT punch-through, Epic's
// relay as the fallback) and owns the lobby (the server browser's entry).
// Threading (ARCHITECTURE.md s3, R4): one watcher thread of its own (500 ms): it reads the bridge's status file, logs
// changes and restarts a bridge that died. It never calls the engine and never runs on the game tick.
#include <cstddef>
#include <cstdint>

namespace v2::net::eosctl {

struct Params {
    bool        host = false;
    int         players = 2;          // host: lobby slots, itself included
    uint16_t    gamePort = 0;         // host: the game socket's port (the bridge sends each guest's datagrams there)
    uint16_t    bridgePort = 0;       // joiner: the bridge's loopback port (the session's host address)
    const char* name = "";            // host: ServerName
    bool        priv = false;         // host: Public=0
    const char* lobby = "";           // joiner: EosLobby
    const char* code = "";            // joiner: the 6-character code
    const char* relay = "allow";
    int         redundant = 0;        // EosRedundant: the bridge's --redundant (0 off, 1 relayed links, 2 every link)
    bool        jamGuard = false;     // EosJamGuard: the bridge's --jam-guard (eos-core.md K5)
    bool        timerOptOut = false;  // EosTimerOptOut: the bridge's --timer-optout (timer-2026-12-10.md)
    bool        manual = false;       // Mode=manual (same PC): the host shares its code in eos\manual_code.txt and the
                                      // joiner waits for it, with a fresh EOS identity (one Windows user = one EOS user)
};

bool Available();                     // <ModuleDir>\eos\eos_bridge.exe and eos\eos.ini both exist
bool Start(const Params& p);          // false = the bridge is missing or did not start (logged)
void Stop();                          // ends the bridge (it leaves / closes its lobby) and the watcher
bool Active();

bool Code(char out[16]);              // host: the 6-character code once the lobby exists
void StatusText(char* out, size_t n); // "hosting" / "connected DIRECT" / "failed-full" ... for the window title
bool ValidCode(const char* text, char out[8]);   // 6 symbols of the code alphabet (case and spaces ignored)
bool JoinCode(const char* code);      // joiner: restart the bridge as join --code (F8)

}  // namespace v2::net::eosctl
