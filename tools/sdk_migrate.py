"""Move sync code onto the co-op SDK (v2/sdk): rewrite engine:: names of the SDK's domains to their sdk:: names and the
engine includes to SDK includes. Mechanical; prove the result with tools/text_identity.py (same .text before and after).

    py -3.14 tools/sdk_migrate.py [--check]     --check: report what would change, write nothing (exit 1 if anything)
"""
from __future__ import annotations

import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# engine::npc symbols by SDK domain (v2/sdk/entity.h, ai.h, drive.h)
NPC = {
    "entity": "HandleOf StillIs Alive Position Facing HumanOf BhvAi ArchOf FighterType",
    "ai": "Guard Body IsFighterRole Scan Bodies AnimalScanStages LaneExtent CountRole SetAnimalBodies Aware AwarenessOf "
          "Take Release LifeFilter InstallLifeHook HealthService PlayerHealthService Life MaxLife SetLifeOwned "
          "SetLifeLikeCombat Kill Die DeadContext InstallActionHold HoldDead UnholdAc HoldStats HoldCounters HoldBlocked",
    "drive": "Drive PlayAlias CurrentAlias CurrentRatio Freeze SetRatio",
}
NPC_MAP = {s: d for d, names in NPC.items() for s in names.split()}
WORLD = "CurrentWorld LocalPlayerEntity LocalPlayerHuman GroundZ WorldPauseCount EngineFrames".split()

MODULE_NS = {           # whole engine modules -> SDK namespaces
    "spawnlib": "sdk::spawn",
    "spawnkey": "sdk::spawn::keys",
    "objsdk": "sdk::spawn::object",
    "movesdk": "sdk::drive::nav",
    "puppet": "sdk::puppet",
    "avatar": "sdk::avatar",
    "ship": "sdk::naval::ship", "naval": "sdk::naval::rules", "shipstate": "sdk::naval::state",
    "shipfire": "sdk::naval::fire", "shiplook": "sdk::naval::look", "pvp": "sdk::naval::pvp", "fort": "sdk::naval::fort",
    "fight": "sdk::combat::fight", "stim": "sdk::combat::stim", "sense": "sdk::combat::sense", "hitfx": "sdk::combat::hitfx",
    "assassin": "sdk::combat::assassin", "darts": "sdk::combat::darts", "smoke": "sdk::combat::smoke",
    "coord": "sdk::combat::coord", "coordgate": "sdk::combat::coordgate", "scguard": "sdk::combat::scguard",
    "gear": "sdk::player::gear", "itemtable": "sdk::player::items", "buildlock": "sdk::player::buildlock",
    "savegame": "sdk::player::save", "rewards": "sdk::player::rewards", "notoriety": "sdk::player::notoriety",
    "collect": "sdk::player::collect", "mission": "sdk::player::mission", "travel": "sdk::player::travel",
    "mapicon": "sdk::player::mapicon", "faction": "sdk::player::faction",
    "crowdkeep": "sdk::crowd::keep", "crowdload": "sdk::crowd::load", "weather": "sdk::env::weather",
}
INCLUDES = {            # engine header -> SDK header
    "npc.h": None,      # decided per file from the domains it uses
    "world.h": "world.h",
    "spawnlib.h": "spawn.h",
    "spawnkey.h": "spawn.h",
    "objsdk.h": "spawn.h",
    "movesdk.h": "drive.h",
    "puppet.h": "puppet.h",
    "avatar.h": "avatar.h",
    "HookMath.h": "math.h",
}
for _m, _ns in MODULE_NS.items():
    _dom = _ns.split("::")[1]
    if _dom in ("naval", "combat", "player", "crowd", "env"):
        INCLUDES[_m + ".h"] = _dom + ".h"


def migrate(text: str) -> tuple[str, list[str]]:
    notes = []
    eol = "\r\n" if "\r\n" in text else "\n"
    used = set()

    def npc(m):
        sym = m.group(1)
        dom = NPC_MAP.get(sym)
        if dom is None:
            raise SystemExit(f"engine::npc::{sym} has no SDK domain: add it to v2/sdk and NPC in this script")
        used.add(dom + ".h")
        return f"sdk::{dom}::{sym}"

    text = re.sub(r"\bengine::npc::(\w+)", npc, text)
    for mod, ns in MODULE_NS.items():
        text, n = re.subn(rf"\bengine::{mod}\b(?=::|\s*;)", ns, text)
        if n:
            used.add(INCLUDES[mod + ".h"])
    for fn in WORLD:
        text, n = re.subn(rf"\bengine::{fn}\b", f"sdk::world::{fn}", text)
        if n:
            used.add("world.h")

    def inc(m):
        hdr = m.group(1)
        if hdr not in INCLUDES:
            return m.group(0)
        if hdr == "npc.h":
            doms = sorted(d for d in used if d in ("entity.h", "ai.h", "drive.h")) or ["ai.h"]
            notes.append(f"npc.h -> {', '.join(doms)}")
            return eol.join(f'#include "../sdk/{d}"' for d in doms)
        notes.append(f"{hdr} -> {INCLUDES[hdr]}")
        return f'#include "../sdk/{INCLUDES[hdr]}"'

    text = re.sub(r'#include "\.\./engine/([\w.]+)"', inc, text)
    # one include line per SDK header
    seen, out = set(), []
    for line in text.split("\n"):
        m = re.match(r'#include "\.\./sdk/([\w.]+)"\s*$', line.rstrip("\r"))
        if m:
            if m.group(1) in seen:
                continue
            seen.add(m.group(1))
        out.append(line)
    return "\n".join(out), notes


def main() -> int:
    check = "--check" in sys.argv
    changed = 0
    for path in sorted(glob.glob(os.path.join(ROOT, "v2", "sync", "*.*"))):
        if not path.endswith((".cpp", ".h")):
            continue
        raw = open(path, "rb").read().decode("utf-8")
        new, notes = migrate(raw)
        if new != raw:
            changed += 1
            print(f"{os.path.relpath(path, ROOT)}: {'; '.join(notes) or 'names only'}")
            if not check:
                open(path, "wb").write(new.encode("utf-8"))
    print(f"{changed} file(s) {'would change' if check else 'changed'}")
    return 1 if (check and changed) else 0


if __name__ == "__main__":
    sys.exit(main())
