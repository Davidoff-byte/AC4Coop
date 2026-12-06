#pragma once
// UPnP-IGD client for lobby host mode (docs/design/lobby-code.md, host step 2). A port of v1 src/upnp.{h,cpp} (v1-final:
// feat/lobby-ui plus PrimaryIPv4 / VpnLikeAdapters). Blocking calls: only the lobby host thread (net/lobby.cpp) uses
// them, never the game tick. Winsock + WinHTTP + IP Helper only; no engine calls (R4).
#include <cstddef>
#include <cstdint>

namespace v2::net::upnp {

struct Gateway {
    char     location[256];    // device description URL from the SSDP answer
    char     controlUrl[256];  // absolute control URL of the WAN*Connection service
    char     service[96];      // urn:schemas-upnp-org:service:WANIPConnection:1 (or :2, or WANPPPConnection:1)
    uint32_t lanIp;            // the local address the search was sent from (host order)
};

// SSDP M-SEARCH from `lanIp` (pinned with IP_MULTICAST_IF: v1 measured 2026-11-12 that an unpinned search left through a
// VPN adapter and no gateway answered), then fetch the description and pick the first WANIPConnection/WANPPPConnection
// service. ~3 s worst case.
bool Discover(uint32_t lanIp, Gateway* gw, char* err, size_t errN);

bool GetExternalIp(const Gateway& gw, uint32_t* ip, char* err, size_t errN);

// AddPortMapping UDP extPort -> gw.lanIp:intPort. Tries `leaseSec` first; on UPnP error 725 (OnlyPermanentLeasesSupported)
// retries with 0. *upnpErr = the gateway's errorCode (0 on success); *leaseUsed = the lease that was accepted.
bool AddUdpMapping(const Gateway& gw, uint16_t extPort, uint16_t intPort, uint32_t leaseSec, const char* desc,
                   int* upnpErr, uint32_t* leaseUsed, char* err, size_t errN);

// AddUdpMapping for intPort, trying external ports intPort .. intPort+9 while the gateway answers 718
// ConflictInMappingEntry (v1 measured 2026-11-12 on the owner's router: UDP 47801 -> 718 with no UPnP entry listing it,
// while 47811 mapped and deleted cleanly). The code carries the external port. *extPortUsed = the port that worked.
bool AddUdpMappingAny(const Gateway& gw, uint16_t intPort, uint32_t leaseSec, const char* desc,
                      uint16_t* extPortUsed, int* upnpErr, uint32_t* leaseUsed, char* err, size_t errN);

// GetSpecificPortMappingEntry: *client = internal client (host order), *intPort, desc copied (may be "").
bool GetUdpMapping(const Gateway& gw, uint16_t extPort, uint32_t* client, uint16_t* intPort,
                   char* desc, size_t descN, char* err, size_t errN);

bool DeleteUdpMapping(const Gateway& gw, uint16_t extPort, char* err, size_t errN);

// The local IPv4 of the default route (host order): PrimaryIPv4 first, then a connected UDP socket (sends nothing).
bool DefaultRouteIPv4(uint32_t* ip);

// The real adapter's IPv4 from the system routing table (best route to 8.8.8.8; the adapter must be up), or the first up
// adapter with an IPv4 default gateway. `name` gets the adapter's friendly name. Unaffected by per-application socket
// filtering (VPN split tunnelling) on this process.
bool PrimaryIPv4(uint32_t* ip, char* name, size_t nameN);

// Friendly names (comma-separated) of up adapters that look like a VPN / virtual tunnel; returns how many. A hint for
// the player and the log only.
int VpnLikeAdapters(char* out, size_t n);

// Every other up adapter's IPv4 (host order), not `skip`, loopback or link-local 169.254/16, with its friendly name in
// names[i] (64 bytes each). Two-machine run 1 (2026-12-06): the host's Radmin VPN address 26.113.208.88 had no code in
// the log; its code was worked out by hand. Returns how many (<= max).
int OtherIPv4(uint32_t skip, uint32_t* ips, char (*names)[64], int max);

}  // namespace v2::net::upnp
