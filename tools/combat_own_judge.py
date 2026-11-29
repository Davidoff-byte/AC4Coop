"""S-combat-own judge: the guest's provocation window (phase S) of both copies' logs.

Usage: py -3.14 tools/combat_own_judge.py <host log> <guest log> <guest S line> <guest H line> <host S line> <host H line> <arm>
Prints the measures and a last line "JUDGE V=.. C1=.. C2=.. C3=.. C4=.. C6=.. C7=.." (arm 1) or "JUDGE V=.. N1=.." (arm 0).
C6/C7 (the replica side, from run 20) read the "[Own] track" lines (sync/owned.cpp Track, 20 Hz, both copies).
"""
import re
import sys

ENGAGE = re.compile(r"\[Own\] engage ([0-9A-F]{8}) by ([a-z ]+), role (\w+), host (\d+) us")
EDGE = re.compile(r"\[Own\] key ([0-9A-F]{16}) (\w+) -> (\w+) epoch \d+ host (\d+) us")
HIT = re.compile(r"\[Own\] our player hit \((\d+)\) by \S+ = ([0-9A-F]{8}) \((\w[\w ]*)\) host (\d+) us")
TRACK = re.compile(r"\[Own\] track ([0-9A-F]{8}) (\w+) pos (\S+) (\S+) (\S+) alias ([0-9A-F]{8}) played ([0-9A-F]{8}) "
                   r"stage (\d+) hp (\d+) dead (\d) host (\d+) us")
PAIR_GAP_US, MIN_PAIRS, MAX_M, ALIAS_LAG_US, ALIAS_EARLY_US = 200000, 100, 3.0, 500000, 100000
C2R_MIN = 2   # the fewest hits by any guard in the native baseline N5-N8 (7, 2, 7, 4): a native fight's floor


def tracks(lines, key, role, t0, t1):
    """(host us, (x, y, z), alias, played, dead) of one NetId's "[Own] track" lines with that role, t0 <= t <= t1."""
    out = []
    for m in (TRACK.search(l) for l in lines):
        if m and m.group(1) == key and m.group(2) == role:
            t = int(m.group(11))
            if t0 <= t <= t1:
                out.append((t, (float(m.group(3)), float(m.group(4)), float(m.group(5))), m.group(6), m.group(7), m.group(10) == "1"))
    return sorted(out)


def replica_side(gw, hw, k, t1, hits):
    """C6: on the host, the replica of k stays within 3 m of the guest's body of k (same host time), >= 100 pairs.
    C7: every guest-side attack of k (the alias its guest body plays at each C2 hit, from that alias's first sample) is
    played by the host's replica within 0.5 s."""
    t_end = t1 + 25000000
    g = tracks(gw, k, "owner", t1, t_end)
    h = tracks(hw, k, "replica", t1, t_end)
    deads = [t for t, _, _, _, d in g + h if d]
    t_dead = min(deads) if deads else None
    if t_dead is not None:
        g = [s for s in g if s[0] < t_dead]
        h = [s for s in h if s[0] < t_dead]
    dists = []
    j = 0
    for th, ph, _, _, _ in h:
        while j + 1 < len(g) and g[j + 1][0] <= th:
            j += 1
        if j + 1 >= len(g) or not (g[j][0] <= th <= g[j + 1][0]) or g[j + 1][0] - g[j][0] > PAIR_GAP_US:
            continue
        (ta, pa), (tb, pb) = (g[j][0], g[j][1]), (g[j + 1][0], g[j + 1][1])
        f = (th - ta) / (tb - ta) if tb > ta else 0.0
        pg = tuple(pa[i] + (pb[i] - pa[i]) * f for i in range(3))
        dists.append((sum((ph[i] - pg[i]) ** 2 for i in range(3)) ** 0.5, th))
    ds = sorted(d for d, _ in dists)
    c6 = len(ds) >= MIN_PAIRS and ds[-1] <= MAX_M
    if ds:
        worst = max(dists)
        print(f"  C6 {k}: {len(g)} guest / {len(h)} host track samples{' (cut at its death %.3f s)' % (t_dead / 1e6) if t_dead else ''}, "
              f"{len(ds)} pairs: p50 {ds[len(ds) // 2]:.2f} m, p95 {ds[min(len(ds) - 1, int(len(ds) * 0.95))]:.2f} m, "
              f"max {worst[0]:.2f} m at {worst[1] / 1e6:.3f} s")
    else:
        print(f"  C6 {k}: {len(g)} guest / {len(h)} host track samples, 0 pairs")
    asked = [s for s in h if s[3] != "00000000"]
    if asked:   # a diagnostic, not an oracle: how often the host body shows the alias its drive asked for
        print(f"  host replica shows the asked alias in {sum(s[2] == s[3] for s in asked)} of {len(asked)} samples")
    attacks = []
    for m in hits:
        th = int(m.group(4))
        prior = [i for i, s in enumerate(g) if s[0] <= th]
        if not prior or th - g[prior[-1]][0] > PAIR_GAP_US:
            attacks.append((None, th, th))
            continue
        i = prior[-1]
        a = g[i][2]
        while i > 0 and g[i - 1][2] == a and g[i][0] - g[i - 1][0] <= PAIR_GAP_US:
            i -= 1
        if all(x[1] != a or x[0] != g[i][0] for x in attacks):
            attacks.append((a, g[i][0], th))
    ok = 0
    for a, tg, th in attacks:
        if a is None or a == "00000000":
            print(f"  C7 hit at {th / 1e6:.3f} s: no guest track sample with an alias")
            continue
        m = [s for s in h if s[2] == a and tg - ALIAS_EARLY_US <= s[0] <= tg + ALIAS_LAG_US]
        pl = [s for s in h if s[3] == a and tg - ALIAS_EARLY_US <= s[0] <= tg + ALIAS_LAG_US]
        lag = f"+{(m[0][0] - tg) / 1e6:.3f} s" if m else "not within 0.5 s"
        print(f"  C7 attack {a} from {tg / 1e6:.3f} s (hit {th / 1e6:.3f} s): host replica plays it {lag}"
              f"{'' if m else ' (asked for: %s)' % ('+%.3f s' % ((pl[0][0] - tg) / 1e6) if pl else 'no')}")
        ok += bool(m)
    c7 = bool(attacks) and ok == len(attacks)
    replica_side.last = (len(ds), ds[-1] if ds else None, len(attacks), ok)   # for the revised checks (C6R/C7R)
    return c6, c7


def window(path, a, b):
    lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
    return lines[a:b]


def main():
    host, guest = sys.argv[1], sys.argv[2]
    gS, gH, hS, hH, arm = (int(x) for x in sys.argv[3:8])
    gw, hw = window(guest, gS, gH), window(host, hS, hH)
    engages = [ENGAGE.search(l) for l in gw]
    engages = [m for m in engages if m]
    hits = [m for m in (HIT.search(l) for l in gw) if m]
    owned_hits = [m for m in hits if m.group(3) == "owner"]
    print(f"guest window {gS}..{gH}: {len(engages)} engage lines, {len(hits)} hits on the guest's player "
          f"({len(owned_hits)} by a guard it owns)")
    for m in engages[:6]:
        print(f"  engage {m.group(1)} by {m.group(2)} ({m.group(3)}) at {int(m.group(4)) / 1e6:.3f} s")
    if arm == 0:
        n1 = len(owned_hits) == 0 and not engages
        print(f"JUDGE V={bool(hits) or True} N1={n1}")
        return
    v = bool(engages)
    c1 = c2 = c3 = c4 = c6 = c7 = c2r = c6r = c7r = False
    if v:
        k = engages[0].group(1)
        t0 = int(engages[0].group(4))
        key16 = k.rjust(16, "0")
        gedges = [(int(m.group(4)), m.group(2), m.group(3)) for m in (EDGE.search(l) for l in gw) if m and m.group(1) == key16]
        own_at = [t for t, a, b in gedges if b == "owner" and t >= t0 - 100000]
        t1 = own_at[0] if own_at else None
        c1 = t1 is not None and t1 - t0 <= 2000000
        print(f"  first engaged {k}: guest owner at {'%.3f s (+%.2f s)' % (t1 / 1e6, (t1 - t0) / 1e6) if t1 else 'never'}")
        if t1:
            later = [m for m in owned_hits if m.group(2) == k and t1 <= int(m.group(4)) <= t1 + 25000000]
            anyown = [m for m in owned_hits if t1 <= int(m.group(4)) <= t1 + 25000000]
            c2 = len(later) >= 3
            print(f"  hits on the guest's player by {k} within 25 s of the hand-over: {len(later)} (by any owned guard: {len(anyown)})")
            c6, c7 = replica_side(gw, hw, k, t1, later)
            # Revised checks (pre-registered 2026-11-29 after the native baseline N5-N8, before their first run): every
            # guard the provoker owns that hit its player in the window counts, each from when the provoker owned it
            c2r = len(anyown) >= C2R_MIN
            hitters = sorted({m.group(2) for m in anyown})
            npairs = 0; c6r = True; natt = 0; nok = 0
            for g in hitters:
                g16 = g.rjust(16, "0")
                ge = [int(m.group(4)) for m in (EDGE.search(l) for l in gw) if m and m.group(1) == g16 and m.group(3) == "owner" and int(m.group(4)) >= t0 - 100000]
                tg = ge[0] if ge else t1
                gh = [m for m in anyown if m.group(2) == g]
                print(f"  revised: owned hitter {g} ({len(gh)} hits), owner from {tg / 1e6:.3f} s")
                replica_side(gw, hw, g, tg, gh)
                n, mx, a, o = replica_side.last
                npairs += n; natt += a; nok += o
                if mx is not None and mx > MAX_M:
                    c6r = False
            c6r = c6r and npairs >= MIN_PAIRS
            c7r = natt >= 1 and nok == natt
            print(f"  revised: C2R {len(anyown)} hits by {len(hitters)} owned guards (>= {C2R_MIN}); C6R {npairs} pairs; C7R {nok} of {natt} attacks")
        real = 0; prev = None
        for _, a, b in gedges:
            if a != b:
                real += 1
        c3 = real <= 2
        print(f"  {k} role changes on the guest in phase S: {real}")
        hedges = [(int(m.group(4)), m.group(2), m.group(3)) for m in (EDGE.search(l) for l in hw) if m and m.group(1) == key16]
        c4 = any(b == "replica" and t >= t0 - 100000 for t, a, b in hedges)
        print(f"  {k} on the host in phase S: {[(round(t / 1e6, 3), a, b) for t, a, b in hedges][:6]}")
    print(f"JUDGE V={v} C1={c1} C2={c2} C3={c3} C4={c4} C6={c6} C7={c7} C2R={c2r} C6R={c6r} C7R={c7r}")


if __name__ == "__main__":
    main()
