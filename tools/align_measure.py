"""3E alignment measure (docs/v2/design/coop-model.md 3E): how a replica guard on the watcher's copy stands relative to
the body it fights (the owner's player's puppet there), against how the owner's guard stands relative to the owner's
player. A measurement, not a verdict.

Usage: py -3.14 tools/align_measure.py <owner log> <watcher log> [NetId] [--guard-delay-ms 150] [--puppet-delay-ms 100]
NetId default: the first "[Own] engage" in the owner's log. Window: that engage + 25 s, cut at the first dead sample.
Per watcher "[Own] track K replica" sample at host time t:
  v_w  = replica(t) - puppet_actual(t)                        (watcher: "[Pose] pup ... actual=")
  v_o  = guard_o(t) - player_o(t)                             (owner, same host time: raw)
  v_oc = guard_o(t - guardDelay) - player_o(t - puppetDelay)  (owner, at the times the watcher shows: delay-matched)
  e = |v_w - v_o| and e_c = |v_w - v_oc|, planar (x, y), and the distance difference | |v_w| - |v_o| |.
  e_s = |v_w - v_os|, v_os = guard_o(t - guardDelay) - player_o(t - guardDelay): is the geometry the watcher shows one
  that existed on the owner (consistent time)? Added 2026-11-30 after P1/P3: raw e charges the display delay itself.
"""
import bisect
import math
import re
import sys

TRACK = re.compile(r"\[Own\] track ([0-9A-F]{8}) (\w+) pos (\S+) (\S+) (\S+) alias ([0-9A-F]{8}) played ([0-9A-F]{8}) "
                   r"stage (\d+) hp (\d+) dead (\d) host (\d+) us")
SELF = re.compile(r"\[Pose\] self t=(\d+) pos=([-\d.]+),([-\d.]+),([-\d.]+)")
PUP = re.compile(r"\[Pose\] pup peer=\d+ t=(\d+) target=\S+ actual=([-\d.]+),([-\d.]+),([-\d.]+)")
ENGAGE = re.compile(r"\[Own\] engage ([0-9A-F]{8}) by [a-z ]+, role \w+, host (\d+) us")


def series(lines, rx, tgrp, xyz):
    out = []
    for m in (rx.search(l) for l in lines):
        if m:
            out.append((int(m.group(tgrp)), tuple(float(m.group(g)) for g in xyz)))
    out.sort()
    return out


def at(s, t, gap=300000):
    """Linear interpolation of series s at t; None outside or across a gap."""
    ts = [x[0] for x in s]
    i = bisect.bisect_right(ts, t)
    if i == 0 or i >= len(s):
        return None
    (ta, pa), (tb, pb) = s[i - 1], s[i]
    if tb - ta > gap:
        return None
    f = (t - ta) / (tb - ta) if tb > ta else 0.0
    return tuple(pa[k] + (pb[k] - pa[k]) * f for k in range(3))


def pct(v, q):
    v = sorted(v)
    return v[min(len(v) - 1, int(len(v) * q))] if v else float("nan")


def main():
    args, opts, it = [], {}, iter(sys.argv[1:])
    for a in it:   # "--name value" options; everything else is positional (2026-11-30: values were taken as the NetId)
        if a.startswith("--"):
            opts[a] = next(it, "")
        else:
            args.append(a)
    gd = int(opts.get("--guard-delay-ms", 150)) * 1000
    pd = int(opts.get("--puppet-delay-ms", 100)) * 1000
    ol = open(args[0], encoding="utf-8", errors="replace").read().splitlines()
    wl = open(args[1], encoding="utf-8", errors="replace").read().splitlines()
    eng = [m for m in (ENGAGE.search(l) for l in ol) if m]
    k = args[2] if len(args) > 2 else (eng[0].group(1) if eng else None)
    if not k:
        print("no engage line in the owner's log"); return
    t0 = next((int(m.group(2)) for m in eng if m.group(1) == k), None)
    tr_o = [(int(m.group(11)), (float(m.group(3)), float(m.group(4)), float(m.group(5))), m.group(10) == "1")
            for m in (TRACK.search(l) for l in ol) if m and m.group(1) == k and m.group(2) == "owner"]
    tr_w = [(int(m.group(11)), (float(m.group(3)), float(m.group(4)), float(m.group(5))), m.group(10) == "1")
            for m in (TRACK.search(l) for l in wl) if m and m.group(1) == k and m.group(2) == "replica"]
    if t0 is None:
        t0 = min(t for t, _, _ in tr_o) if tr_o else 0
    t1 = t0 + 25000000
    dead = [t for t, _, d in tr_o + tr_w if d and t >= t0]
    if dead:
        t1 = min(t1, min(dead))
    guard_o = sorted((t, p) for t, p, _ in tr_o)
    me_o = series(ol, SELF, 1, (2, 3, 4))
    pup_w = series(wl, PUP, 1, (2, 3, 4))
    e, ec, es, dd, dist_o = [], [], [], [], []
    for t, pw, _ in tr_w:
        if not (t0 <= t <= t1):
            continue
        qw = at(pup_w, t)
        go, mo = at(guard_o, t), at(me_o, t)
        goc, moc = at(guard_o, t - gd), at(me_o, t - pd)
        mos = at(me_o, t - gd)   # consistent time: the owner's player at the replica's display time
        if None in (qw, go, mo, goc, moc, mos):
            continue
        vw = (pw[0] - qw[0], pw[1] - qw[1])
        vo = (go[0] - mo[0], go[1] - mo[1])
        voc = (goc[0] - moc[0], goc[1] - moc[1])
        e.append(math.hypot(vw[0] - vo[0], vw[1] - vo[1]))
        ec.append(math.hypot(vw[0] - voc[0], vw[1] - voc[1]))
        vos = (goc[0] - mos[0], goc[1] - mos[1])
        es.append(math.hypot(vw[0] - vos[0], vw[1] - vos[1]))
        dd.append(abs(math.hypot(*vw) - math.hypot(*vo)))
        dist_o.append(math.hypot(*vo))
    print(f"guard {k}: window {t0 / 1e6:.3f} .. {t1 / 1e6:.3f} s ({(t1 - t0) / 1e6:.1f} s), {len(tr_w)} watcher track samples, "
          f"{len(e)} paired (owner self {len(me_o)} poses, watcher puppet {len(pup_w)} poses)")
    if not e:
        return
    print(f"  owner guard-to-player distance: p50 {pct(dist_o, .5):.2f} m, min {min(dist_o):.2f} m")
    print(f"  offset error raw        e:   p50 {pct(e, .5):.2f} m, p95 {pct(e, .95):.2f} m, max {max(e):.2f} m")
    print(f"  offset error delay-match e_c: p50 {pct(ec, .5):.2f} m, p95 {pct(ec, .95):.2f} m, max {max(ec):.2f} m")
    print(f"  offset error consistent e_s: p50 {pct(es, .5):.2f} m, p95 {pct(es, .95):.2f} m, max {max(es):.2f} m  (owner geometry at t - guardDelay)")
    print(f"  distance difference:          p50 {pct(dd, .5):.2f} m, p95 {pct(dd, .95):.2f} m, max {max(dd):.2f} m")
    print(f"ALIGN k={k} n={len(e)} e_p95={pct(e, .95):.2f} ec_p95={pct(ec, .95):.2f} es_p95={pct(es, .95):.2f} dd_p95={pct(dd, .95):.2f}")


if __name__ == "__main__":
    main()
