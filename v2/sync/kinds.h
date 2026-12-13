#pragma once
// Every STATE record kind and EVENTS type on the wire, in one place (docs/v2/ARCHITECTURE.md s5). A number is never
// reused for something else; a receiver skips kinds it does not know (records are self-delimiting).
#include <cstdint>

namespace v2::wire {

// STATE record kinds
constexpr uint8_t kPresence = 1;     // sync/presence: tick count + host time, 20 Hz (link and latency oracle)
constexpr uint8_t kAvatarPose = 2;   // sync/avatar: worldId, position, rotation, context (every tick)
constexpr uint8_t kAvatarAnim = 3;   // sync/avatar: action alias, ratio, blend-in, time scale, blend factors (every tick)
constexpr uint8_t kGuard = 4;        // sync/guards: host guard pose, health, stage, action (20 Hz)
constexpr uint8_t kShip = 5;         // sync/ships: host AI ship class u8 | pos f32x3 | quat f32x4 (20 Hz)
constexpr uint8_t kWorldTime = 8;    // sync/worldtime: host -> guest, hours f32 (1 Hz)
constexpr uint8_t kWeather = 7;      // sync/weather: host -> guest, presets u16 | cur i8 | goal i8 | beaufort f32 (1 Hz)
constexpr uint8_t kPeerShip = 6;     // sync/peership: the sender's own Jackdaw pos f32x3 | quat f32x4 (20 Hz, while it has one)
constexpr uint8_t kPeerShipLook = 24;   // sync/shiplook ([Coop] PeerShipLook): every copy -> every peer, 1 Hz + on change: fmt u8 (1)
                                        // | ver u32 | template object id u64 | n u8 | group-tag keys u32 x n (n <= 52)
constexpr uint8_t kAvatarGear = 25;  // sync/avatar ([Coop] PuppetGear=2): every copy -> every peer, on change (<= 10 Hz) + 1 Hz: fmt u8 (1) |
                                     // n u8 (<= 7) | n x (WeaponType u8 | hier kind u8 | bone u8 | hidden u8 | local quat f32x4 | pos f32x3)
constexpr uint8_t kNotoriety = 12;  // sync/notoriety ([Coop] SharedNotoriety): every copy -> every peer, on change + 2 Hz: format u8 (1) |
                                     // land, naval: ver u32 | level i32 | points i32 | flags u8 (1 have, 2 free)
constexpr uint8_t kPlayerStatus = 26;  // sync/status ([Coop] PlayerStatus): every copy -> every peer, 2 Hz + on change: format u8 (1) |
                                       // life i16 | maxLife i16 | flags u8 (1 dead, 2 no player) | reloads u16
constexpr uint8_t kMission = 27;       // sync/mission ([Coop] MissionObserve): every copy -> every peer, 1 Hz + on change: format u8 (1) |
                                       // flags u8 (1 manager, 2 bound, 4 rebuilding) | missionId u64 | objCount u8 | objIndex i16 | objVt u32 | objState u8
constexpr uint8_t kPeerPaused = 28;    // sync/pausebeat ([Coop] PauseBeat): a copy whose world is paused -> every peer, from its
                                       // net thread every 500 ms (+ 3 end records): format u8 (1) | paused u8 | world count i16 | tick age ms u32
constexpr uint8_t kPuppetLook = 29;    // sync/puppetlook ([Coop] PuppetLook): every copy -> every peer, 1 Hz + on change: fmt u8 (1) |
                                       // ver u32 | builder object id u64 | n u8 | selector group-tag keys u32 x n (n <= 52)
                                       // [Coop] PuppetWeaponItems: a second record, fmt u8 (2) | ver u32 | ni u8 (<= 8) |
                                       // ni x (WeaponType u8, ItemSettings id u64); a build without it drops fmt 2
constexpr uint8_t kShipLook = 30;      // sync/ships ([Coop] ShipLook): host -> guests, per streamed AI ship on (re)track + every 5 s:
                                       // the template and row selection it was built from (sync/shipstate_wire.h)
constexpr uint8_t kShipDamage = 31;    // sync/ships ([Coop] ShipDamage): host -> guests, per streamed AI ship on change + 1 Hz: the
                                       // WatercraftDestruction stage of every element (sync/shipstate_wire.h)

// EVENTS types (< 64)
constexpr uint16_t kBeat = 1;        // sync/presence: a counter every second (reliable-channel oracle)
constexpr uint16_t kGuardSpawned = 2;   // sync/guards: host -> peers, a guard enters sync (objId, arch, position)
constexpr uint16_t kGuardRemoved = 3;   // sync/guards: host -> peers, the guard left sync (unseen 10 s)
constexpr uint16_t kGuardKilled = 4;    // sync/guards: host -> peers, the guard died on the host
constexpr uint16_t kGuardDamage = 5;    // sync/guards: guest -> host, damage on a copy {total permille u32, last u32}
constexpr uint16_t kFightIntent = 6;    // sync/combat: guest -> host, the guest's fight enter / attack / exit {op u8}, netId =
                                        // the guard it fights (0 for exit)
constexpr uint16_t kGuestLoud = 7;      // sync/combat: guest -> host, the guest fired its pistol {count u32}: the host
                                        // broadcasts 48 + 49 from the guest's body (v1 player-stimuli mode 2)
// sync/owners (ownership core, coop-model.md R-own-1..7); netId unused (0), the u64 Key is in the payload
constexpr uint16_t kOwnAnnounce = 8;    // key u64: "I loaded it, nobody owns it as far as I know, I take it" (epoch 0)
constexpr uint16_t kOwnClaim = 9;       // to the owner: key u64 | epoch u32 | why u8 | hasPos u8 | my player f32x3
constexpr uint16_t kOwnGrant = 10;      // key u64 | epoch u32 | owner u8 | life i32 | flags u8 (1 life known, 2 dead)
constexpr uint16_t kOwnDamage = 11;     // to the owner: key u64 | amount i32 | attacker u64 | hops u8
constexpr uint16_t kOwnOutcome = 12;    // from the owner: key u64 | epoch u32 | life i32 | flags u8
constexpr uint16_t kPvpHit = 14;      // sync/peership ([Coop] PvpShips): to the hit ship's owner: pos/dir/normal f32x3 each | collided u8 | ammo u8 | crewSide u8 | flags u8 | modifier f32 | volley u32
constexpr uint16_t kShipGone = 13;      // sync/ships: host -> peers, the ship left sync (netId); [Coop] ShipReentry: len 1, data[0] 1 = left the radius, still sails
constexpr uint16_t kNavalHit = 15;      // sync/ships ([Coop] Naval): guest -> host, our hit on the host's AI ship netId (sync/shiphit)
constexpr uint16_t kFortHit = 18;       // sync/forts ([Coop] Forts): to every peer, our hit on a fort tower: tower pos | pos | dir f32x3 each | damage f32 | ammo u8 | flag u8 | volley u32
constexpr uint16_t kSinkDrop = 51;     // sync/drops ([Coop] SinkDrops): to every peer, a sinking ship's drop passed here: ship NetId (ev.netId) | kind u8 (0 supplies, 1 survivors)
constexpr uint16_t kFortDown = 50;     // sync/forts ([Coop] FortTowers): host -> every peer, a tower down on the host: tower pos f32x3
constexpr uint16_t kFortCapture = 33;   // sync/forts ([Coop] FortCapture): to every peer, our copy's fort turned friendly: fort pos f32x3 | target type u32 | faction count u16 | action u8
constexpr uint16_t kShipFire = 19;      // sync/shipfire ([Coop] PeerShipFire): to every peer, our Jackdaw fired a broadside: side i32 | kind i32 | mode i32 | force i32 | flag i32
constexpr uint16_t kBoard = 17;         // sync/ships ([Coop] Boarding): either way, ship netId | phase u8 (1 start, 2 over) | outcome u8 (4 sink, 1 gone, 0 none)
constexpr uint16_t kNavalAiHit = 16;    // sync/ships ([Coop] Naval): host -> the ghost's owner, AI ship netId hit it (sync/shiphit)
// Phase 3E (feat/combat-parity-3e): 40 and 41 are far from the numbers parallel branches take next.
constexpr uint16_t kAssassin = 40;      // sync/owned ([Coop] AssassinPair): to every peer, our player assassinates guard netId:
                                        // a f32x4 | b f32x4 | type u32 | side u32 | f9 f32 | b8 u8 (engine/assassin Params)
constexpr uint16_t kHitFx = 41;         // sync/hitfx ([Coop] HitFx): to every peer, a native melee hit here: attacker ref u32 |
                                        // target ref u32 | weapon type u32 | a3 a4 a5 u8 (ref: a guard NetId, or 0xFF000000 | peer)
constexpr uint16_t kDartHit = 52;      // sync/darts ([Coop] DartObserve): to every peer, our player's dart effect on guard NetId (ev.netId): kind u8 (1 berserk, 2 sleep)
constexpr uint16_t kSmoke = 43;         // sync/smoke ([Coop] SmokeSync): to every peer, our player's smoke bomb: target pos f32x3
constexpr uint16_t kMissionState = 44;  // sync/mission ([Coop] MissionObserve): to every peer, an objective state change here (0x0072F370):
                                         // objectId u64 | vt u32 | from u8 | to u8 | bound missionId u64
// 45, 46, 47: net/blob begin / chunk / end (net/blob.h), taken on the net thread; first user sync/savefollow ([Coop] SaveFollow)
constexpr uint16_t kTravel = 42;        // sync/travel ([Coop] TravelFollow): to every peer, our fast travel: ReferenceEntity id u64 |
                                        // TargetWorld id u64 | seq u32 | flags u8 (1 map, 2 script, 4 other) | name len u8 | name (<= 40 B)
constexpr uint16_t kCollect = 48;       // sync/collect ([Coop] SharedCollect): to every peer, our player opened a chest / took a collectible:
                                        // seq u32 | kind u8 | n u8 (<= 11) | entity pos 3 x f32 | n x trigger-role global u32 (0 = unmapped)
constexpr uint16_t kOwnHello = 49;      // sync/owned ([Coop] OwnJoinResync): "my guard session started" (no payload): the
                                        // receiver re-sends its join resync to the sender (its NetIds' announces, its owner grants)
constexpr uint16_t kReward = 27;        // sync/rewards ([Coop] SharedRewards): to every peer, the plunder our engine gave for ship
                                        // netId: seq u32 | flags u8 (1 DevTools test) | n u8 (<= 9) | n x (type u16 | count u32)

}  // namespace v2::wire
