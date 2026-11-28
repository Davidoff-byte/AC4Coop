#pragma once
namespace v2::avatar {
void Init();   // init thread, after net::Start: the avatar record handlers and the capture tick
// Game tick: the local player's position as of this tick's capture, and a peer's newest received position.
bool LocalPos(float out[3]);
bool PeerPos(unsigned char peer, float out[3]);
// Any thread: the entity of a peer's puppet on this machine (null when none). Published on spawn / removal.
void* PuppetEntity(unsigned char peer);
}
