"""S-sea-ai judge (phase 4a; tools/scenarios/S-sea-ai.ps1 header). Phase S window of both copies' logs.

Usage: py -3.14 tools/ship_judge.py <host log> <guest log> <host S> <host E> <guest S> <guest E> <delayMs> <rig log>
Last line: "JUDGE V=.. A1=.. A2=.. A3=.. C0=.." (C0: at least one guest-only hull within 1 km at some stats line; the
GuestShipTraffic=1 control expects it True, arm 1 does not judge it).
"""
import bisect
import math
import re
import sys

GSTAT = re.compile(r"\[Stats\] ships guest entries=(\d+) bound=(\d+) bound1k=(\d+) unbound1k=(\d+) local1k=(\d+) guestOnly1k=(\d+) .*"
                   r"jitter accFrames=(\d+) over15=(\d+) \S+ pops=(\d+) \| declined=(\d+)")
HSTAT = re.compile(r"\[Stats\] ships host tracked=(\d+)")
NAT = re.compile(r"natural jitter frames=\d+ over15=\d+ \S+ prevTick frames=(\d+) over15=(\d+)")
TRACK = re.compile(r"\[Ship\] track ([0-9A-F]{8}) (host|bound) pos (\S+) (\S+) (\S+) dist (\d+) host (\d+) us")


def window(path, a, b):
    return open(path, encoding="utf-8", errors="replace").read().splitlines()[a:b]


def main():
    hl, gl = sys.argv[1], sys.argv[2]
    hS, hE, gS, gE, delay = (int(x) for x in sys.argv[3:8])
    rig = open(sys.argv[8], encoding="utf-8", errors="replace").read()
    hw, gw = window(hl, hS, hE), window(gl, gS, gE)
    at_sea = rig.count("at sea host: yes") == 1 and rig.count("at sea guest: yes") == 1
    hid = re.search(r"sea_ai_rig: host (\d+) guest", rig)
    host_helm = bool(hid) and ("route: %s AT SEA" % hid.group(1)) in rig   # v3: the host at its helm by the route
    at_sea = at_sea and host_helm
    gs = [m for m in (GSTAT.search(l) for l in gw) if m]
    hs = [int(m.group(1)) for m in (HSTAT.search(l) for l in hw) if m]
    near = [int(m.group(3)) + int(m.group(4)) for m in gs]
    v = at_sea and bool(gs) and max(near or [0]) >= 1
    print(f"V: at sea both, host at its helm {at_sea}; guest stats lines {len(gs)}; host ships tracked {hs[:6]}; host ships within 1 km of the guest {near[:12]}")
    if not gs:
        print("JUDGE V=False A1=False A2=False A3=False C0=False"); return
    f0, f1 = gs[0], gs[-1]
    acc = int(f1.group(7)) - int(f0.group(7)); jit = int(f1.group(8)) - int(f0.group(8)); pops = int(f1.group(9)) - int(f0.group(9))
    # A1 (bar revised 2026-11-30 before run 16, owner: "u choose"): no jerkier than the host's natural engine ships in the
    # same S window, same metric (run 14: ours 2.32 %, natural 3.42 %; the old 1 % bar came from v1 at 30 fps). Runs 1-15
    # stay as judged; the 1 % figure is still printed.
    nat = [m for m in (NAT.search(l) for l in hw) if m]
    nf = int(nat[-1].group(1)) - int(nat[0].group(1)) if len(nat) >= 2 else 0
    no = int(nat[-1].group(2)) - int(nat[0].group(2)) if len(nat) >= 2 else 0
    ours = jit / acc if acc else 1.0
    natp = no / nf if nf else 0.0
    a1 = acc > 0 and nf > 0 and ours <= natp
    print(f"A1: {jit} of {acc} frames over 15 m/s^2 ({100.0 * ours:.2f} %; 1 % bar {'met' if ours <= 0.01 else 'not met'}), "
          f"natural ships {no} of {nf} ({100.0 * natp:.2f} %), steps over 1 m {pops}")
    frac = [int(m.group(3)) / (int(m.group(3)) + int(m.group(4))) for m in gs if int(m.group(3)) + int(m.group(4)) > 0]
    mean_frac = sum(frac) / len(frac) if frac else 0.0
    # error: the guest's bound hull at host time t against the host's ship at t - delay (what it is meant to show)
    ht = {}
    for m in (TRACK.search(l) for l in hw):
        if m and m.group(2) == "host":
            ht.setdefault(m.group(1), []).append((int(m.group(7)), (float(m.group(3)), float(m.group(4)), float(m.group(5)))))
    for k in ht: ht[k].sort()
    errs = []
    for m in (TRACK.search(l) for l in gw):
        if not m or m.group(2) != "bound" or m.group(1) not in ht:
            continue
        s = ht[m.group(1)]; ts = [x[0] for x in s]; t = int(m.group(7)) - delay * 1000
        i = bisect.bisect_right(ts, t)
        if i == 0 or i >= len(s) or s[i][0] - s[i - 1][0] > 1500000:
            continue
        (ta, pa), (tb, pb) = s[i - 1], s[i]
        f = (t - ta) / (tb - ta) if tb > ta else 0.0
        hp = [pa[k] + (pb[k] - pa[k]) * f for k in range(3)]
        g = (float(m.group(3)), float(m.group(4)), float(m.group(5)))
        errs.append(math.dist(hp, g))
    mean_err = sum(errs) / len(errs) if errs else float("nan")
    a2 = mean_frac >= 0.9 and bool(errs) and mean_err <= 1.0
    print(f"A2: bound share of host ships within 1 km, mean {mean_frac:.2f} over {len(frac)} lines; position error mean "
          f"{mean_err:.2f} m over {len(errs)} pairs (p95 {sorted(errs)[int(len(errs) * 0.95)] if errs else float('nan'):.2f} m)")
    go = [int(m.group(6)) for m in gs]
    a3 = all(x == 0 for x in go)
    c0 = any(x >= 1 for x in go)
    print(f"A3: guest-only hulls within 1 km per stats line {go[:24]}; declined naval requests {int(f1.group(10))}")
    print(f"JUDGE V={v} A1={a1} A2={a2} A3={a3} C0={c0}")


if __name__ == "__main__":
    main()
