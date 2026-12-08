#pragma once
// The EOS lobby's VER attribute (docs/v2/design/eos-core.md): copies list and join only lobbies with the same value.
// Shared by the ASI (v2/net/eosbridge_ctl.cpp), the bridge (v2/eosbridge) and the launcher's browser. Bump it with every
// wire change (v2/net/codec.h kProto, kMaxDatagram).
#define AC4COOP_EOS_VER "v2.1-1170"
#define AC4COOP_EOS_BUCKET "ac4coop:v2"
