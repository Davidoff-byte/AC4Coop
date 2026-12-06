# The partner's ghost wears the partner's ship customization (`[Coop] PeerShipLook`)

Static RE 2026-12-01, `AC4BFSP.exe` (the pinned 1.08 build, imagebase 0x400000), IDA 9.3 on
`D:\AC4-RE\ida\AC4BFSP.exe.i64`. Every address is a VA in that binary. Nothing here was read on `AC4BFMP.exe`: the mod
targets the SP binary only, and no claim below is an absence claim about the engine.

## The question

`[Coop] PeerShip` builds the partner's Jackdaw ("ghost") from the player-ship template on a cloned AI ship spec
(`engine/spawnlib` `SetJackTemplate`). It does not look like the partner's Jackdaw (sails, figurehead, wheel, hull
upgrades). Where does the player's customization live, and how does the game put it on the Jackdaw?

## Answer in one paragraph

The customization is not applied to a built ship. The game picks the Jackdaw's parts **at build time** from a
`BuildTable` by a **`RowSelector`** whose `+0x1C` array holds `GroupTag` pointers. The player ship's RowSelector is made
from base tags plus the `GroupTag`s of every ship upgrade the player owns (each `ShipUpgradeSettings` carries an
`Array<GroupTag>` at `+0x10`), cached at `PlayerShipManager+0x438`, and handed to the spawn params at `params+0x14` right
after the template. Changing a sail, figurehead or wheel posts a `PlayerShipRespawnRequestEvent`: the game rebuilds its
own Jackdaw to change its look. The ghost's build calls the same `SetTemplate` (`sub_469CC0`), which **frees and clears
`params+0x14`**, and nothing sets it again: the ghost is built with no row selection. The fix is the engine's own next
step: give the ghost's params a RowSelector carrying the partner's group tags. A group tag has a stable 32-bit key
(entry `+0`) that a global registry maps back to the local entry, so the wire carries keys.

## Map

### Where the selection lives

| what | where | evidence |
|---|---|---|
| PlayerShipManager singleton | `[0x04DEEDDC]` | ctor `sub_13089C0` stores `this` at 0x01308EE9 (vt `0x026AF650`) |
| ShipUpgradeManager singleton | `[0x04E38124]` | getter `sub_1AFB080` (`return dword_4E38124`) |
| ShipUpgradeManager | vt `0x0271D008`, size 0xF8, ctor `0x01B1E400` (factory thunk `0x01B1FF50`), dtor `sub_1B1C490` | class map row `0x0271D008` (id 2192317073); ctor bytes at 0x01B1E400 (was undefined, `define_func`) |
| item id -> ShipUpgradeSettings | ShipUpgradeManager `+0xF4` map, keyed by the item handle's object id (`+0xC` / `+0x10` of the handle container) | `sub_1B0AC30`, `sub_1B17940` 0x01B179D0 |
| ShipUpgradeSettings | class id `0xBB96607D` (AC4Tweaker: "ManagedObject" is the parent hash at class info `+0x10`), size 0x1C, vt `0x0271C3A4`: `+0x8` category, `+0xC` item handle, `+0x10` `Array<GroupTag>`, `+0x18` byte | inline ctor at the factory `0x01B09FF0`; serializer `sub_1AFFA30` (array type `sub_649E20` -> `0x02786178`, type hash `0x5AA78F42` = "GroupTag"); clone `sub_1AFFA90` |
| ship upgrade item | InventoryItemSettings `+0x18 == 0x33`, subtype `+0x1C`: 17 SAIL, 18 FIGUREHEAD, 19 WHEEL, 9 RAMMING DEVICE, 5 HULL ARMOR, 1 BROADSIDE, 2 BOW CHASERS, 4 MORTARS, 11 SWIVEL, 12 FIRE BARRELS, 13 HARPOON, 14 ROWBOAT, 0 DIVING BELL | `sub_15D6340` (the item-type strings) |
| one item per cosmetic category | category `+0xC == 1` (exclusive): equipping removes the others from the inventory; `== 0` (levels): lower levels are added | `sub_1B0AB50` (`sub_17F1030` has, `sub_17F1440` remove, `sub_17F11E0` add) |
| the player's upgrade tags | `sub_1B17940(mgr, Array* out)`: every owned type-0x33 item (`sub_17F0890(51, owner, &list)` 0x01B1797A), its settings from `+0xF4`, the highest level per level category, then appends each settings' `+0x10` tags to `out` (`sub_6659C0` 0x01B17BA5) | decompile |
| **the player ship's RowSelector** | **PlayerShipManager `+0x438`** (0x4C bytes, class `RowSelector`, class info `0x027B0BD0`, id `0xF5BD7B8A`) | `sub_1307850`: base tags (`params+0x98`, else `psm+0x2EC`, else `psm+0x388`) + `sub_1B17940` -> builder `sub_7E7F60` / `sub_7E99B0` (adds zone tags by position) / `sub_7E9990`, result copied to `psm+0x438` by `sub_1305280` (0x01307975) |
| RowSelector layout | `+0x0` mask (recomputed from the tags, `sub_79DD50`), `+0x8` array, `+0x10` handle, `+0x14` array, **`+0x1C` `Array<GroupTag*>` (data `+0x1C`, cap/flags u16 `+0x20`, count u16 `+0x22`)**, `+0x40` resolved byte, `+0x44` array (lazy, `sub_7A3EF0`) | duplicate `sub_7A3BD0`; equality `sub_12CBF70` compares only `+0x1C` (count `+0x22`, each tag contained) |
| a GroupTag | a 12-byte registry entry: `+0x0` **key (u32)**, `+0x8` parent bits (`>> 1 & 0x7FFF`), `+0xA` u16 index | `sub_665760` (reads `+0xA` / `+0x8` of each array element), `sub_717B80` (map key = entry `+0`, value = entry pointer) |
| GroupTag registry | `[0x02AC2704]` (set by `sub_7220D0`); **`sub_717C30(registry, key)`** (thiscall, retn 4) -> entry pointer or 0 | disasm 0x00717C30..0x00717C67; `sub_65BB20` uses it for "array has tag `key`" |
| BuildTable | class `BuildTable` (class info `0x027B09F0`, id `0x22ECBE63`, size 0x80) embeds a default RowSelector at `+0x24` | `sub_7A9590`, `sub_7A1E70` |

### How a selection reaches the Jackdaw

| step | where | evidence |
|---|---|---|
| a cosmetic change | the manager's inventory handler `sub_1B1A810` (item type 0x33, event `+8 == 3`): enforces the category, sets `psm+0x3A4 = 1`, then posts **`PlayerShipRespawnRequestEvent`** (vt `0x0271614C`, class info `0x02A71EE0`, id `0xFA6F25A3`) with the ship's handle (`sub_12E7CE0` entry `+0xC8`) | `sub_1B17C20` -> `sub_1B14810` -> event ctor `sub_1A27D50`; class name string `0x02714428` |
| the player ship's spawn | `sub_13094F0(psm, params)` (only caller `sub_11F7D90`): template by base tags (`sub_13044C0`), RowSelector `sub_1307850` (-> `psm+0x438`); when the cached pair at `psm+0x484..0x494` differs, `sub_12F37D0` re-caches (template handle at `psm+0x48C`, a RowSelector copy at `psm+0x490`) | decompile |
| template | `sub_415E80(params+0x30)` (tags cleared, 0x0130960E), `sub_469CC0(params, &tpl)` (0x01309628) | the ghost already does both (`spawnlib.cpp` `SetJackTemplate`) |
| **template clears the selector** | **`sub_469CC0` frees `params+0x14` (0x00469CEB) and writes 0 (0x00469D02)** | decompile |
| **the selector** | **`DuplicationManager::Begin(1,0)` (0x01309653), `sub_7A3BD0(psm+0x438, 0, 0)` (0x01309662), `End` (0x01309669), `sub_872BF0(params, dup)` = `params+0x14 = dup` (0x01309671; `mov [ecx+14h], eax; retn 4`)** | disasm |
| the build's template step | SpawnShipParams vt `0x0270A538` slot 32 `sub_46D6F0`: with no tags, template `+0x88 = +0x10`, and **if `+0x14` is set it is copied into the embedded RowSelector `params+0x3C`** (`sub_7A3BD0(rs, params+0x3C, 0)` 0x0046D8B7). The same `+0x14 -> +0x3C` copy is in `sub_1888C40` (another params class) | disasm 0x0046D822..0x0046D8BC |
| prepare / build | slot 33 `sub_465820` -> `sub_5FD690(&out, params+0x3C)`: `sub_79DD50` / `sub_7A3EF0` resolve the RowSelector, `sub_5FAC60` picks the row; slot 31 `sub_1996AB0` builds | decompile |
| base params class | SpawningParams dtor `sub_469BE0` (vt `0x01E43BB0`): frees `+0x14` (owned RowSelector*), `+0x90`, `+0x88`, the embedded `+0x3C`, `+0x30` tags, `+0x1C`, `+0x08` | decompile |

## Design (built behind `[Coop] PeerShipLook`, default 0; needs `PeerShip`)

1. **Send** (each copy, `sync/shiplook`, 1 Hz and on change): our Jackdaw's selection = the keys of
   `psm+0x438`'s `+0x1C` tags (`*(u32*)entry`). Each key is checked on the sender with the registry
   (`sub_717C30(key) == entry`); a mismatch refuses the record (the key layout would be wrong). STATE kind
   `kPeerShipLook`: `fmt u8 (1) | ver u32 | tpl u64 (the template's object id, diagnostics) | n u8 | keys u32 x n`
   (n <= 52).
2. **Apply** (the other copy, `engine/spawnlib` `SetJackTemplate`, game tick, after `sub_469CC0`): the engine's own
   player step with the partner's tags. A 0x4C-byte copy of our own `psm+0x438` on the stack gets its `+0x1C` header
   pointed at a stack array of the partner's entries (`sub_717C30` per key; any key unknown here -> no selector, the
   ghost builds as before); `Begin(1,0)` / `sub_7A3BD0(tmp, 0, 0)` / `End` allocate an engine-owned RowSelector
   (the copy copies `+0x1C` through the GroupTag array type, `+8` / `+0x10` / `+0x14` from ours); `sub_872BF0(params,
   rs)`. The params own it from then on (`sub_469BE0` frees it); our stack copy is never released.
3. **Rebuild**: a ghost built with another selection than the partner's latest record is rebuilt
   (`peership::RebuildGhost`, at most once per 20 s): the partner changed its ship, or the look turned on.
4. **Read back** (corrected 2026-12-06): at the entry of the params build `sub_46D8E0` (thiscall(params, int), retn 4;
   detour `spawnlib` DetBuildParams, prologue `55 8B EC 83 EC 08`) for our ghost's params (`*(spec+0x2C)`): the keys of
   `params+0x3C`, the RowSelector the engine copied from `params+0x14` in slot 32. Slot 33 (`sub_5FD690` ->
   `sub_79DD50`) may append one key of its own, so a read with every partner key in order plus at most one extra counts
   as a match. Published to the tick with the build; logged `[Look] ghost readback`.
   The first design read in `OnBuiltJob`, after the build: `sub_46D8E0` clears the selector (`sub_469D10`) unless
   `params+0x94 & 1`, so S-appearance run 1 read 0 keys on every ghost (both copies) and was INVALID.

The source array on the stack is safe for that copy: the GroupTag array type (`sub_649E20` returns `*0x02786178` =
type `0x02788B48`; its copy slot `+0x38` = `0x006602E0`, not a defined function in the IDB) reads only the source's data
pointer and count (`src+0`, `src+6`), reserves the destination (`sub_A09AB0`) and copies the elements through the element
type (`sub_A275C0`, type `0x027861FC`); it never reads the source's capacity / ownership bits nor touches its storage.

UNVERIFIED until a live run: that the array elements are the registry's entry pointers (the sender's round trip checks
it); that `+8` / `+0x10` / `+0x14` taken from our own selector do not override the partner's tags (logged: their
counts); that the built Jackdaw shows the parts (the frame, the owner's eye); that a ghost RowSelector changes nothing
else (AI, physics).

## Oracle (S-appearance, pre-registered in `tools/scenarios/S-appearance.ps1`)

- A1: the guest's first ghost build after the look is on reports (read back from its params) the host's sent key
  sequence, within 30 s of that build; A2 the same after a forced rebuild.
- Control (negative, the detector): builds before `Dev.PeerShipLookAfterSec` read back a sequence that is **not** the
  host's.
- Own vs partner: `Dev.PeerShipLookTest=1` on the host rotates its sent key list by one (the same set, so the same look;
  another sequence). The guest's own sequence must differ from the host's sent one, and the ghost must read back the
  host's: a ghost carrying the guest's own selection fails. (Both copies run the same Havana save, so their sets are
  equal.)
- A frame of the guest's screen with the ghost (`pilot.py frame`), taken after S, for the owner's eye (the weakest
  oracle; it is the only one for the parts actually drawn).
