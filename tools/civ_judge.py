"""civ_judge.py <host log> <guest log> [--control] - S-civ checks (tools/scenarios/S-civ.ps1, docs/v2/design/civilian-relay.md s6).

Pre-registered 2026-12-13, before any run. Input: the [CivC] census ([Log] CivCensus=1, 5 Hz, host time) and the
'[Stats] civ' lines of both copies. Samples before W = (first host '[CivC] id ... owner body 1' line) + 30 s are left out.
  V   the host named >= 5 civilians/animals (max 'ours=' of the host's '[Stats] civ' lines); else INVALID
  P1  coverage: of the host's owner samples within 30 m of the guest's player (guest '[CivC] tick' within 0.3 s) whose
      NetId is older than 5 s on the host, the share with a guest replica sample of that NetId, body 1 taken 1, within
      0.3 s: >= 0.90
  P2  position: every guest replica sample (body 1, taken 1) vs the host's owner position of that NetId at its host time
      minus GuardDelayMs (150 ms), linear between the two nearest owner samples no more than 0.5 s apart: p95 <= 0.5 m
  X   extras: the guest's '[CivC] loose visible N' counts: median 0 and p95 <= 2
  D   life: a NetId dead on the host at t and a guest replica sample alive (dead 0, body 1) after t + 1.5 s: 0 cases
Amendment 1 (2026-12-13, after the integrator's arm 0 read CONTROL BLIND on c7a162e: host 11 civilians, coverage 1.0,
so every guest crowd body near the host was taken and none was left over): S-civ runs both arms with CivMax=6, below the
crowd, so the guest keeps unpaired bodies. New check, arm 1 only:
  H   hiding acted: the median of the guest's '[CivC] loose ... hidden M' after W is >= 1 (else X passes on an empty area)
Amendment 2 (2026-12-13, after the -Animals run civhide-arm2 on 0ecd7e0 logged '(animals 0)' on both copies all run, so
the animal lane was never exercised): --animals (S-civ -Animals, players teleported beside the nearest role-19 entity by
tools/scenarios/animal_rig.ps1) replaces V with
  VA  the host named >= 2 animals (max '(animals N)' of its '[Stats] civ' lines); else INVALID
and drops H (the hiding is credited by the civilian arms); P1 P2 X D are unchanged.
Amendment 3 (2026-12-13, after civ-animals2 on 44258b1: the host's world held one role-19 entity near the Havana spawn;
it was named (00000024) and paired on the guest but never taken, so VA >= 2 could not be met and the drive was not
tested): with --animals, VA is >= 1 animal NetId and P1 and P2 count animal NetIds only (role 19; the civilian arms test
civilians). Justification for 1: the checks are per NetId; one animal sampled at 5 Hz over the run gives > 1000 samples
of P1 and P2, enough to show the lane drives an animal body; it does not test telling several animals of one class apart
(stays open). The judge also prints the owner's path length per animal; under 2 m the P2 line says 'static' (P2 cannot
see a drive error on an animal that never moves), which is reported, not a FAIL.
Amendment 4 (2026-12-13, after krys's live session (DevTools e9ae797b, host 22468, guest 28440): at CivMax 32 the host was
at its cap (alloc 42, far 10) and the guest hid 34-35 of its own civilians, which krys saw vanish; pairs p50 0.0 m same
class, so the guest's spare bodies are the host's unnamed civilians). CivHideSurplus is now 0 by default and, when on,
never hides at the cap or within 25 m of the guest's player. X and H are printed but leave the verdict (the hiding is an
off-by-default safety net, not a relay behaviour); --control prints CONTROL OK / BLIND from X for information only.
The verdict is V (or VA) P1 P2 D.
Last line: VERDICT=PASS|FAIL|INVALID. With --control (the CivHideSurplus=0 arm) the last line is CONTROL OK when X is
False (the extras check sees the guest's own crowd), else CONTROL BLIND.
--selftest runs the judge on synthetic logs, once passing and once with each check broken.
"""
import bisect
import re
import statistics
import sys

TICK = re.compile(r"\[CivC\] tick self (\d+) me (\d) (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) hostp (\d) (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) host (\d+) us")
ID = re.compile(r"\[CivC\] id ([0-9A-F]{8}) role (\d+) (owner|replica|unowned) body (\d) taken (\d) pos (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) dead (\d+) host (\d+) us")
LOOSE = re.compile(r"\[CivC\] loose visible (\d+) hidden (\d+) within 30 m of the host host (\d+) us")
STATS = re.compile(r"\[Stats\] civ ours=(\d+) theirs=\d+ \(animals (\d+)\)")
DELAY_US = 150000
WARM_US = 30000000
PAIR_US = 300000


def parse(lines):
    ticks, ids, loose, ours, animals = [], [], [], 0, 0
    aids = set()
    for ln in lines:
        m = ID.search(ln)
        if m:
            if int(m.group(2)) == 19:
                aids.add(m.group(1))
            ids.append((int(m.group(10)), m.group(1), m.group(3), int(m.group(4)), int(m.group(5)),
                        (float(m.group(6)), float(m.group(7)), float(m.group(8))), int(m.group(9))))
            continue
        m = TICK.search(ln)
        if m:
            ticks.append((int(m.group(10)), int(m.group(2)) == 1, (float(m.group(3)), float(m.group(4)), float(m.group(5)))))
            continue
        m = LOOSE.search(ln)
        if m:
            loose.append((int(m.group(3)), int(m.group(1)), int(m.group(2))))
            continue
        m = STATS.search(ln)
        if m:
            ours = max(ours, int(m.group(1)))
            animals = max(animals, int(m.group(2)))
    return ticks, ids, loose, ours, animals, aids


def d3(a, b):
    return ((a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2 + (a[2] - b[2]) ** 2) ** 0.5


def p95(xs):
    if not xs:
        return None
    s = sorted(xs)
    return s[min(len(s) - 1, int(0.95 * (len(s) - 1) + 0.5))]


def judge(host_lines, guest_lines, control=False, animals=False):
    out = []
    _, hids, _, hours, hanimals, haids = parse(host_lines)
    gticks, gids, gloose, _, _, _ = parse(guest_lines)
    if animals:   # amendment 3: P1 / P2 on animal NetIds only
        hids = [x for x in hids if x[1] in haids]
        gids = [x for x in gids if x[1] in haids]
    owner = {}
    first = {}
    dead_at = {}
    for t, i, role, body, taken, pos, dead in hids:
        if role != "owner" or not body:
            continue
        owner.setdefault(i, []).append((t, pos))
        first.setdefault(i, t)
        if dead and i not in dead_at:
            dead_at[i] = t
    starts = [v for v in first.values()]
    if animals and (len(haids) < 1 or not starts):
        out.append(f"VA False: host animals max {hanimals}, owner NetIds {len(owner)}")
        out.append("VERDICT=INVALID")
        return out
    if not animals and (hours < 5 or not starts):
        out.append(f"V False: host ours max {hours}, owner NetIds {len(owner)}")
        out.append("VERDICT=INVALID")
        return out
    w = min(starts) + WARM_US
    rep = {}
    for t, i, role, body, taken, pos, dead in gids:
        if role == "replica" and body and taken:
            rep.setdefault(i, []).append((t, pos, dead))
    for v in owner.values():
        v.sort()
    for v in rep.values():
        v.sort()
    gt = sorted((t, have, pos) for t, have, pos in gticks if have)
    gtt = [x[0] for x in gt]
    r = {}
    # P1
    num = den = 0
    for i, samples in owner.items():
        rt = [x[0] for x in rep.get(i, [])]
        for t, pos in samples:
            if t < w or t - first[i] < 5000000:
                continue
            k = bisect.bisect_left(gtt, t)
            near = [gt[j] for j in (k - 1, k) if 0 <= j < len(gt) and abs(gt[j][0] - t) <= PAIR_US]
            if not near or d3(near[0][2], pos) > 30.0:
                continue
            den += 1
            q = bisect.bisect_left(rt, t - PAIR_US)
            if q < len(rt) and rt[q] <= t + PAIR_US:
                num += 1
    cov = num / den if den else None
    r["P1"] = cov is not None and cov >= 0.90
    # P2
    errs = []
    for i, samples in rep.items():
        ow = owner.get(i, [])
        ot = [x[0] for x in ow]
        for t, pos, _ in samples:
            if t < w:
                continue
            tt = t - DELAY_US
            k = bisect.bisect_left(ot, tt)
            if k == 0 or k >= len(ow):
                continue
            (t0, a), (t1, b) = ow[k - 1], ow[k]
            if t1 - t0 > 500000 or t1 == t0:
                continue
            f = (tt - t0) / (t1 - t0)
            errs.append(d3(pos, tuple(a[c] + (b[c] - a[c]) * f for c in range(3))))
    e95 = p95(errs)
    r["P2"] = e95 is not None and e95 <= 0.5
    # X
    xs = [n for t, n, _ in gloose if t >= w]
    hs = [hd for t, _, hd in gloose if t >= w]
    hmed = statistics.median(hs) if hs else None
    xmed = statistics.median(xs) if xs else None
    x95 = p95(xs)
    r["X"] = xs != [] and xmed == 0 and x95 <= 2
    # D
    bad = 0
    for i, td in dead_at.items():
        for t, pos, dead in rep.get(i, []):
            if t > td + 1500000 and not dead:
                bad += 1
                break
    r["D"] = bad == 0
    out.append(f"{'VA' if animals else 'V'} True: host ours max {hours}, animals max {hanimals}, owner NetIds {len(owner)}, replica NetIds {len(rep)}")
    out.append(f"P1 coverage {num}/{den} = {cov if cov is None else round(cov, 4)}")
    if animals:
        for i in sorted(owner):
            ps = [p for _, p in owner[i]]
            path = sum(d3(ps[k], ps[k + 1]) for k in range(len(ps) - 1))
            rs = rep.get(i, [])
            tk = sum(1 for t, _, _ in rs)
            out.append(f"animal {i}: owner path {path:.1f} m{' (static)' if path < 2.0 else ''}, guest samples taken {tk}")
    out.append(f"P2 position n={len(errs)} p95={None if e95 is None else round(e95, 3)} m "
               f"p50={None if not errs else round(statistics.median(errs), 3)} m")
    out.append(f"X extras n={len(xs)} median={xmed} p95={x95}")
    out.append(f"H hidden median={hmed} max={max(hs) if hs else None}")
    out.append(f"D life mismatches {bad} (host deaths {len(dead_at)})")
    out.append("checks: " + " ".join(f"{k}={v}" for k, v in r.items()))
    info = {"X": r.pop("X"), "H": hmed is not None and hmed >= 1}   # amendment 4: reported, not in the verdict
    out[-1] = "checks: " + " ".join(f"{k}={v}" for k, v in r.items()) + " | info: " + " ".join(f"{k}={v}" for k, v in info.items())
    if control:
        out.append("VERDICT=CONTROL OK" if not info["X"] else "VERDICT=CONTROL BLIND")
    else:
        out.append("VERDICT=" + ("PASS" if all(r.values()) else "FAIL"))
    return out


def synth(break_=None):
    """Two synthetic logs: 8 host civilians walking 1 m/s for 120 s at 5 Hz; the guest's replicas trail by 150 ms."""
    h, g = [], []
    t0 = 1_000_000_000
    for step in range(600):
        t = t0 + step * 200000
        g.append(f"[CivC] tick self 1 me 1 0.00 0.00 0.00 hostp 1 1.00 0.00 0.00 host {t} us")
        h.append(f"[Stats] civ ours=8 theirs=0 (animals {0 if break_ == 'VA' else 3}) driven=0")
        for n in range(8):
            i = f"000000{n:02X}"
            x = 5.0 + n + (t - t0) / 1e6
            if x > 25:
                x = 25 - (x - 25)
            dead = 1 if (n == 0 and step > 400) else 0
            cr = 19 if (n == 7 and break_ != "VA") else 2   # NetId 07 is an animal (amendment 3)
            h.append(f"[CivC] id {i} role {cr} owner body 1 taken 0 pos {x:.2f} 3.00 0.00 dead {dead} host {t} us")
            gx = 5.0 + n + (t - DELAY_US - t0) / 1e6
            if gx > 25:
                gx = 25 - (gx - 25)
            if break_ == "P2":
                gx += 2.0
            gdead = dead
            if break_ == "D" and n == 0:
                gdead = 0
            if break_ == "P1" and n < 2:
                continue
            tk = 0 if (break_ == "AT" and n == 7) else 1   # AT: the animal is paired but never taken (civ-animals2)
            g.append(f"[CivC] id {i} role {cr} replica body 1 taken {tk} pos {gx:.2f} 3.00 0.00 dead {gdead} host {t} us")
        g.append(f"[CivC] loose visible {3 if break_ == 'X' else 0} hidden {0 if break_ == 'H' else 4} within 30 m of the host host {t} us")
    if break_ == "V":
        h = [ln for ln in h if "[Stats]" not in ln]
    return h, g


def selftest():
    ok = True
    v = judge(*synth())[-1]
    print("selftest pass ->", v)
    ok &= v == "VERDICT=PASS"
    for b, want in (("P1", "FAIL"), ("P2", "FAIL"), ("X", "PASS"), ("D", "FAIL"), ("H", "PASS"), ("V", "INVALID")):   # X, H: info only (amendment 4)
        v = judge(*synth(b))[-1]
        print(f"selftest broken {b} ->", v)
        ok &= v == f"VERDICT={want}"
    v = judge(*synth("X"), control=True)[-1]
    print("selftest control with extras ->", v)
    ok &= v == "VERDICT=CONTROL OK"
    v = judge(*synth(), animals=True)[-1]
    print("selftest animals ->", v)
    ok &= v == "VERDICT=PASS"
    v = judge(*synth("VA"), animals=True)[-1]
    print("selftest animals broken VA ->", v)
    ok &= v == "VERDICT=INVALID"
    v = judge(*synth("AT"), animals=True)[-1]
    print("selftest animals, animal never taken ->", v)
    ok &= v == "VERDICT=FAIL"
    v = judge(*synth("AT"))[-1]
    print("selftest civilians, animal never taken (civilian mode, 7/8 NetIds) ->", v)
    v = judge(*synth("H"), animals=True)[-1]
    print("selftest animals with H broken (H not applied) ->", v)
    ok &= v == "VERDICT=PASS"
    v = judge(*synth(), control=True)[-1]
    print("selftest control without extras ->", v)
    ok &= v == "VERDICT=CONTROL BLIND"
    print("SELFTEST", "PASS" if ok else "FAIL")
    return 0 if ok else 1


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read().splitlines()


if __name__ == "__main__":
    if "--selftest" in sys.argv:
        sys.exit(selftest())
    for ln in judge(read(sys.argv[1]), read(sys.argv[2]), control="--control" in sys.argv, animals="--animals" in sys.argv):
        print(ln)
