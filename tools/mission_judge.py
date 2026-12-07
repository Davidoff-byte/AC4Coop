"""Judge S2 ([Coop] MissionObserve's objective watch, 0x0072F370) from two copies' logs of one save.

Usage: py -3.14 tools/mission_judge.py <hostLog> <guestLog>

Pre-registered 2026-12-07 (docs/v2/evidence/fixes-2026-12-07.md, S2), before the first run:
  W   "[Mission] objective watch (0x0072F370) installed" on both copies
  V   context valid: >= 1 "[Mission] self change" with a nonzero objective id on each copy; else INVALID
  P1  same save, same ids: the sets of nonzero objective ids in each copy's self changes are equal
  P2  no missed names: on each copy, self changes with id 0 (the object no longer had its vtable at the tick) <= 10 %
  PASS = W, V, P1, P2. Reported only: the (from -> to) sequences, peer change lines known / unknown, [Stats] missionchange.
"""
import re
import sys

SELF = re.compile(r"\[Mission\] self change objective ([0-9A-F]{16}) \(([0-9A-Fa-fx]+)\) vt ([0-9A-F]{8}) state (\d+) -> (\d+)")
PEER = re.compile(r"\[Mission\] peer (\d+) change objective ([0-9A-F]{16}) vt ([0-9A-F]{8}) state (\d+) -> (\d+) .*here: (known, state|unknown) (-?\d+)")
WATCH = "[Mission] objective watch (0x0072F370) installed"
STATS = re.compile(r"\[Stats\] missionchange .*")


def parse(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        lines = f.read().splitlines()
    selfs, peers, watch, stats = [], [], False, None
    for ln in lines:
        if WATCH in ln:
            watch = True
        m = SELF.search(ln)
        if m:
            selfs.append((m.group(1), m.group(3), int(m.group(4)), int(m.group(5))))
        m = PEER.search(ln)
        if m:
            peers.append((m.group(2), m.group(6) != "unknown", int(m.group(7)), int(m.group(5))))
        m = STATS.search(ln)
        if m:
            stats = m.group(0)
    return selfs, peers, watch, stats


def main():
    h, g = parse(sys.argv[1]), parse(sys.argv[2])
    res = {"W": h[2] and g[2]}
    ids = []
    for side in (h, g):
        ids.append({s[0] for s in side[0] if s[0] != "0" * 16})
    res["V"] = all(len(x) >= 1 for x in ids)
    res["P1"] = res["V"] and ids[0] == ids[1]
    p2 = True
    for side in (h, g):
        n = len(side[0])
        z = sum(1 for s in side[0] if s[0] == "0" * 16)
        if n and z / n > 0.10:
            p2 = False
    res["P2"] = p2
    for name, side, x in (("host", h, ids[0]), ("guest", g, ids[1])):
        known = sum(1 for p in side[1] if p[1])
        print(f"{name}: self changes {len(side[0])}, ids {len(x)}, zero-id {sum(1 for s in side[0] if s[0] == '0' * 16)}; "
              f"peer changes {len(side[1])}, known here {known}")
        print(f"  first changes: {[(s[0][-6:], s[2], s[3]) for s in side[0][:8]]}")
        print(f"  {side[3]}")
    print(f"ids only on host {sorted(ids[0] - ids[1])[:5]} only on guest {sorted(ids[1] - ids[0])[:5]}")
    verdict = "INVALID" if not res["V"] else str(all(res.values()))
    print("S2 " + " ".join(f"{k}={v}" for k, v in res.items()) + f" PASS={verdict}")


if __name__ == "__main__":
    main()
