"""Judge [Coop] PlayerStatus (S-status) and report [Coop] MissionObserve from two copies' logs.

Usage: py -3.14 tools/status_judge.py <hostLog> <guestLog>

Pre-registered 2026-12-07 (docs/v2/evidence/fixes-2026-12-07.md, S1), before the first run:
  ST1  each copy logs >= 1 "[Status] peer" line from the other
  ST2  each copy's last "[Stats] status" reads bad=0 and rx > 0
  ST3  >= 98 % of each copy's peer lines match the other copy's own state: some "[Status] self" state of the sender that
       was current at a host time within [t - 1 s, t] of the peer line (a self state is current from its line to the next)
  ST4  not vacuous: >= 1 matched peer line whose life differs from the sender's first logged life (a life change crossed)
  PASS = ST1-ST4. Mission: reported only (MO, a measurement): the last "[Stats] mission" of each copy and the ids.
"""
import re
import sys

SELF = re.compile(r"\[Status\] self life (-?\d+)/(-?\d+) dead (\d) noPlayer (\d) reloads (\d+) host (\d+) us")
PEER = re.compile(r"\[Status\] peer (\d+) life (-?\d+)/(-?\d+) dead (\d) noPlayer (\d) reloads (\d+) host (\d+) us")
STATS = re.compile(r"\[Stats\] status self .* tx=(\d+) rx=(\d+) bad=(\d+) changes=(\d+)")
MSTATS = re.compile(r"\[Stats\] mission .*")
MLINE = re.compile(r"\[Mission\] (self|peer) (\d+): .*mission ([0-9A-F]{16}) objective (-?\d+) of (\d+)")


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read().splitlines()


def parse(lines):
    selfs, peers, stats, mstats, mlines = [], [], None, None, []
    for ln in lines:
        m = SELF.search(ln)
        if m:
            selfs.append((int(m.group(6)), tuple(int(g) for g in m.groups()[:5])))
            continue
        m = PEER.search(ln)
        if m:
            peers.append((int(m.group(7)), tuple(int(g) for g in m.groups()[1:6])))
            continue
        m = STATS.search(ln)
        if m:
            stats = tuple(int(g) for g in m.groups())
        m = MSTATS.search(ln)
        if m:
            mstats = m.group(0)
        m = MLINE.search(ln)
        if m:
            mlines.append(m.groups())
    return selfs, peers, stats, mstats, mlines


def match(peers, sender_selfs):
    ok, changed = 0, 0
    first_life = sender_selfs[0][1][0] if sender_selfs else None
    for t, st in peers:
        hit = False
        for i, (ts, s) in enumerate(sender_selfs):
            end = sender_selfs[i + 1][0] if i + 1 < len(sender_selfs) else 1 << 62
            if s == st and ts <= t and end >= t - 1_000_000:
                hit = True
                break
        if hit:
            ok += 1
            if first_life is not None and st[0] != first_life:
                changed += 1
    return ok, changed


def main():
    h, g = parse(read(sys.argv[1])), parse(read(sys.argv[2]))
    res = {}
    res["ST1"] = len(h[1]) >= 1 and len(g[1]) >= 1
    res["ST2"] = all(s is not None and s[2] == 0 and s[1] > 0 for s in (h[2], g[2]))
    okh, ch = match(h[1], g[0])
    okg, cg = match(g[1], h[0])
    rh = okh / len(h[1]) if h[1] else 0.0
    rg = okg / len(g[1]) if g[1] else 0.0
    res["ST3"] = rh >= 0.98 and rg >= 0.98
    res["ST4"] = ch + cg >= 1
    print(f"host peer lines {len(h[1])} matched {okh} ({rh:.3f}) changed {ch}; guest peer lines {len(g[1])} matched {okg} ({rg:.3f}) changed {cg}")
    print(f"stats host {h[2]} guest {g[2]}")
    print("ST " + " ".join(f"{k}={v}" for k, v in res.items()) + f" PASS={all(res.values())}")
    for name, side in (("host", h), ("guest", g)):
        ids = sorted({m[2] for m in side[4] if m[0] == 'self'})
        print(f"MO {name}: self mission ids {ids[:6]} | {side[3]}")


if __name__ == "__main__":
    main()
