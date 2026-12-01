"""S-assassin judge (3E assassination pairs; tools/scenarios/S-assassin.ps1 header).

Usage: py -3.14 tools/assassin_judge.py <host log> <guest log> <host S> <host E> <guest S> <guest E>
The guest assassinates guard K. t_tp = the guest's teleport (host time).

v1 measures (2026-11-30, kept for comparison; they key on the death time t_k, the first NetId the guest reads dead):
  victim/Ma = the aliases K's guest body shows in [t_k - 4 s, t_k] (first dropped) and how many the host's body shows
  within +0.6 s; Mb = the host's dead time - t_k; Mc = the host's puppet rx at t_k +- 0.3 s against the guest's self alias.

v2 (amended 2026-12-01, pre-registered in docs/v2/evidence/combat3e-2026-12-01.md before its first run). The rig starts
the assassination with `pilot assassinate` (engine/assassin), whose "[Pilot] assassinate ... step 0" line is t_a. The pair
plays from t_a whatever time the dead flag goes, so the windows key on t_a:
  A   an assassination started: a "[Pilot] assassinate ... step 0" line on the guest after t_tp (else INVALID)
  K   the victim's NetId: the guest's first "[Asn] seen killer self victim K ... test 0" line at or after t_a - 0.1 s with
      answer 1 or 2 (else the first NetId the guest reads dead after t_a)
  V   the guest reads K dead within 10 s of t_a
  N   the victim's aliases: the distinct aliases K's guest body shows in [t_a, t_a + 6 s], in order of first sample, less
      the alias of its last sample before t_a (the stand it was in)
  Ma  how many of the N the host's body of K shows within [t0 - 0.1 s, t0 + 0.6 s] (t0 = its first guest sample)
  Mb  the host's "body K dead here" time - the guest's
  Mc  the host's puppet of the guest plays (rx) one of the guest's own self aliases of [t_a, t_a + 1.5 s] in that window
  PASS (v2) = A and V and N >= 2 and Ma >= 0.8 N and -0.5 <= Mb <= 1.5 s and Mc (L is added by the scenario)
Last lines: "MEASURE ..." (v1) and "VERDICT2 A=.. V=.. K=.. N=.. Ma=.. Mb=.. Mc=.. PASS=.."
"""
import re
import sys

TELE = re.compile(r"\[Pilot\] teleport -> .* host (\d+) us")
ASN = re.compile(r"\[Pilot\] assassinate victim ([0-9A-F]{8}): step (-?\d+) answer (-?\d+) type (\d+) host (\d+) us")
SEEN = re.compile(r"\[Asn\] seen killer self victim ([0-9A-F]{8}) \(\w+\) answer (-?\d+) type (\d+) test (\d+) force (\d+) host (\d+) us")
DEAD = re.compile(r"\[Own\] body ([0-9A-F]{8}) dead here: role (\w+), .* host (\d+) us")
TRACK = re.compile(r"\[Own\] track ([0-9A-F]{8}) (\w+) pos \S+ \S+ \S+ alias ([0-9A-F]{8}) played ([0-9A-F]{8}) stage (\d+) hp (\d+) dead (\d) host (\d+) us")
SELF = re.compile(r"\[Pose\] self t=(\d+) pos=\S+ ctx=-?\d+ alias=([0-9A-F]{8})")
PUP = re.compile(r"\[Pose\] pup peer=\d+ t=(\d+) .* rx=([0-9A-F]{8})")


def window(path, a, b):
    return open(path, encoding="utf-8", errors="replace").read().splitlines()[a:b]


def tracks(lines, k):
    return sorted((int(m.group(8)), m.group(3)) for m in (TRACK.search(l) for l in lines) if m and m.group(1) == k)


def v1(hw, gw, t_tp):
    deads = [(int(m.group(3)), m.group(1), m.group(2)) for m in (DEAD.search(l) for l in gw) if m]
    deads = [d for d in deads if t_tp is not None and d[0] >= t_tp]
    v = bool(deads) and deads[0][0] - t_tp <= 15000000
    print(f"t_tp {t_tp / 1e6 if t_tp else None}; deaths on the guest's copy after it: {[(k, r, round((t - t_tp) / 1e6, 2)) for t, k, r in deads][:6]}")
    if not v:
        print("MEASURE V=False owner=none victim=0 Ma=0/0 Mb=none Mc=False")
        return
    t_k, k, role = deads[0]
    gtr, htr = tracks(gw, k), tracks(hw, k)
    first = {}
    for t, a in gtr:
        if t_k - 4000000 <= t <= t_k and a not in first:
            first[a] = t
    victim = sorted(first.items(), key=lambda x: x[1])[1:]
    shown = sum(1 for a, t0 in victim if any(ha == a and t0 - 100000 <= t <= t0 + 600000 for t, ha in htr))
    hd = [int(m.group(3)) for m in (DEAD.search(l) for l in hw) if m and m.group(1) == k]
    mb = (hd[0] - t_k) / 1e6 if hd else None
    selfa = [(int(m.group(1)), m.group(2)) for m in (SELF.search(l) for l in gw) if m]
    pup = [(int(m.group(1)), m.group(2)) for m in (PUP.search(l) for l in hw) if m]
    sa = [a for t, a in selfa if abs(t - t_k) <= 300000]
    pa = [a for t, a in pup if abs(t - t_k) <= 300000]
    mc = bool(sa) and any(a in pa for a in sa)
    print(f"MEASURE V={v} owner={role} victim={len(victim)} Ma={shown}/{len(victim)} Mb={'%.3f' % mb if mb is not None else 'none'} Mc={mc}")


def v2(hw, gw, t_tp):
    starts = [(int(m.group(5)), m.group(1), int(m.group(2)), int(m.group(3)), int(m.group(4))) for m in (ASN.search(l) for l in gw) if m]
    print(f"pilot assassinate lines: {[(e, s, a, ty, round((t - (t_tp or t)) / 1e6, 2)) for t, e, s, a, ty in starts][:6]}")
    ok = [s for s in starts if s[2] == 0 and (t_tp is None or s[0] >= t_tp)]
    if not ok:
        print("VERDICT2 A=False V=False K=none N=0 Ma=0/0 Mb=none Mc=False PASS=False")
        return
    t_a = ok[0][0]
    seen = [(int(m.group(6)), m.group(1), int(m.group(2))) for m in (SEEN.search(l) for l in gw) if m and m.group(4) == "0"]
    seen = [s for s in seen if s[0] >= t_a - 100000 and s[2] in (1, 2) and s[1] != "00000000"]
    deads = [(int(m.group(3)), m.group(1)) for m in (DEAD.search(l) for l in gw) if m and int(m.group(3)) >= t_a]
    k = seen[0][1] if seen else (deads[0][1] if deads else None)
    if not k:
        print(f"VERDICT2 A=True V=False K=none N=0 Ma=0/0 Mb=none Mc=False PASS=False")
        return
    gd = [t for t, kk in deads if kk == k]
    v = bool(gd) and gd[0] - t_a <= 10000000
    gtr, htr = tracks(gw, k), tracks(hw, k)
    before = [a for t, a in gtr if t < t_a]
    stand = before[-1] if before else None
    first = {}
    for t, a in gtr:
        if t_a <= t <= t_a + 6000000 and a not in first and a != stand:
            first[a] = t
    victim = sorted(first.items(), key=lambda x: x[1])
    shown = 0
    for a, t0 in victim:
        hit = [t for t, ha in htr if ha == a and t0 - 100000 <= t <= t0 + 600000]
        print(f"  victim alias {a} from {(t0 - t_a) / 1e6:+.2f} s: host body {'+%.2f s' % ((hit[0] - t0) / 1e6) if hit else 'never within 0.6 s'}")
        shown += bool(hit)
    hseen = []
    for t, a in htr:
        if t_a <= t <= t_a + 6000000 and a not in hseen:
            hseen.append(a)
    print(f"  stand {stand}; host body's aliases in the window: {hseen[:12]}")
    hd = [int(m.group(3)) for m in (DEAD.search(l) for l in hw) if m and m.group(1) == k and int(m.group(3)) >= t_a - 1000000]
    mb = (hd[0] - gd[0]) / 1e6 if hd and gd else None
    selfa = [(int(m.group(1)), m.group(2)) for m in (SELF.search(l) for l in gw) if m]
    pup = [(int(m.group(1)), m.group(2)) for m in (PUP.search(l) for l in hw) if m]
    sa = {a for t, a in selfa if t_a <= t <= t_a + 1500000}
    pa = {a for t, a in pup if t_a <= t <= t_a + 1500000}
    mc = bool(sa & pa)
    print(f"  guest self aliases [t_a, +1.5 s]: {sorted(sa)}; host puppet rx: {sorted(pa)}")
    n = len(victim)
    passed = v and n >= 2 and shown >= 0.8 * n and mb is not None and -0.5 <= mb <= 1.5 and mc
    print(f"VERDICT2 A=True V={v} K={k} N={n} Ma={shown}/{n} Mb={'%.3f' % mb if mb is not None else 'none'} Mc={mc} PASS={passed}")


def main():
    hl, gl = sys.argv[1], sys.argv[2]
    hS, hE, gS, gE = (int(x) for x in sys.argv[3:7])
    hw, gw = window(hl, hS, hE), window(gl, gS, gE)
    tele = [int(m.group(1)) for m in (TELE.search(l) for l in gw) if m]
    t_tp = tele[0] if tele else None
    v1(hw, gw, t_tp)
    v2(hw, gw, t_tp)


if __name__ == "__main__":
    main()
