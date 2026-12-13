# AC4Hotswap: debug panel to equip any item live

Standalone ASI plugin for `AC4BFSP.exe` 1.08. It does not need co-op and works in single player.
You can wear any outfit and give any weapon, tool or ship part without a shop or a menu.

## Install / build
- Build: run `build.cmd` (VS 2022 Build Tools, x86). It writes `out\AC4Hotswap.asi`.
- Install: copy `out\AC4Hotswap.asi` and `AC4Hotswap.ini` into `<game>\plugins\`. This needs the ASI loader `dinput8.dll` that is already in the copies.
- Own test copy: `tools\make_hotswap_install.ps1` builds `D:\AC4-HOTSWAP\game`.
  - Data files are hard links. The exe and small files are real copies.
  - Then `launch_hotswap_copy.ps1` starts it. It refuses if any AC4 process is running.
- Log: `<game>\plugins\AC4Hotswap.log`.

## Controls
| Control | What it does |
|---|---|
| **F11** | Opens or closes the panel. Change it with `[Hotswap] Key` (virtual-key code). The game gets no input while the panel is open. |
| Tabs: Outfits / Weapons / Ship / Upgrades / Collectibles / Other / All | Every item in the player's item repository, listed by category with its in-game name. |
| filter box | Matches the name, kind (`sail`, `figurehead`, `gun`, ...) or id. |
| Locked only | Shows only items that are locked or unavailable. |
| Ids | Shows the repository pointer and object id of each row (for bug reports). |
| Count | How many items one Equip/Remove click gives or takes. |
| **Wear / Equip** | Gives the item with the game's own inventory add, run on the game thread. For outfits, the game's outfit listener then swaps the model. |
| **Remove** | Takes the item out of the inventory with the game's own remove. |
| **+Rebuild** (not on outfits) | Equips the item, then asks the game to rebuild the player (`sub_12F2D30(world,1,info)`, with the same arguments as the outfit swap). The rebuild reloads weapon templates, so the item may then be drawn in hand. **Not tested live.** |
| **Rebuild player** | Asks the game for a player rebuild on its own, without equipping anything. |
| **Unlock** (row) | Sets Locked to 0 and Available to 1 for that one item. |
| **Unlock everything** | Tick the box first, then click. Sets Locked to 0 and Available to 1 on every item and category. |
| Refresh | Reads the list again. This also happens after every action. |
| log (bottom) | The last 5 actions, with the item and whether the game call threw. |

**Unlock** and **Unlock everything** change your save once the game saves. Back up your save first.

## Status
- Built: `out\AC4Hotswap.asi`.
- **Not tested live yet.** See `RE-NOTES.md` for what is proven statically and for the live test plan.

## Adding it to AC4Main / co-op later
- **AC4Main:** leave out `hs_overlay.cpp`, and call `Hotswap_Init(ini)` once at startup. In the host overlay, call `Hotswap_Key / Hotswap_Shown / Hotswap_Toggle / Hotswap_Panel` the same way as the F9 combat panel (see `D:\AC4-MAIN\tools\sync.ps1`).
- **Co-op:** the game-thread pump is a jmp at `0x016FAACD`, the same site as the co-op v2 tick. If anything has already patched that site, the plugin turns its actions off and writes that to the log; it never chains. In a co-op build, call the `hs::` actions from the co-op tick instead.

## Agent test bridge (off by default)
If you set `[Hotswap] CmdFile=1` (or run `launch_hotswap_copy.ps1 -TestBridge`), the plugin reads `plugins\AC4Hotswap.cmd` every 250 ms. It runs each line and then deletes the file. Every command goes through the same game-thread queue as the panel buttons.

Commands:
- `refresh`
- `dump`: writes `plugins\AC4Hotswap.items.txt`
- `open` / `close`: open or close the panel
- `add <data-hex | name text> [n]`
- `addrebuild <...> [n]`
- `rebuild`
- `remove <...> [n]`
- `unlock <data-hex>`

The results are written to `AC4Hotswap.log`.

## Status: PAUSED 2026-12-13 (focus moved to co-op)
Proven live (own copy, build 48975f1, run 15:54–15:57):
- The F11 panel draws over the game and is usable with the mouse. Names come from the game's own text.
- **273 items** are listed: outfits, weapons, ship parts, upgrades and collectibles.
- **Outfit swap works.** One click put Edward in the pirate captain outfit, and the game rebuilt him by itself (`docs/live-20261213-outfit-after.png`).
- Owner = the player cell from `sub_12C20A0`, which passed the game's own `sub_12E7CE0` check every time.
- Rebuild player (`sub_12F2D30`) runs with no crash.

Accepted but not yet seen on screen:
- Sails and figurehead were added; Edward was on land, so they were not visible.
- A weapon add (Ezio's swords) followed by a rebuild: not checked whether he holds them.

Next, when this is resumed:
- Set the selected-weapon slot (PlayerProgressionCharacterData +0x78 SelectedWeapon) so that an equipped sword is the one held.
- Label weapons by SubCategory (= WeaponType).
- Find the rope dart. It is not in the 273 rows; the full catalogue is EconomicSystemSettings +0x3C, and how the game reaches that instance has not been found.
- Test sails and figurehead while on the ship.

Details: `RE-NOTES.md`.

## Characters tab (co-op build) and credits

The co-op build's F11 panel has a **Characters** tab. `[Hotswap] CharacterProbe=1` lists the model (EntityBuilder) ids of NPCs built near you. `CharacterSwap=1` enables Wear / Restore Edward / Control. Both are off by default, and the tab is **untested live** (see RE-NOTES.md).

Credits: the "Player builders" id list and the forge-presence check before a load come from **Kamzik123**'s
[AC4BFCommunityPatches](https://github.com/Kamzik123/AC4BFCommunityPatches) (Cheats module, sdk `LoadingThread`), used with the author's permission. Kamzik123 also made AnvilToolkit and AC4Tweaker.
