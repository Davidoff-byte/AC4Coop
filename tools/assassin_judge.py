"""S-assassin measures (3E assassination pairs; tools/scenarios/S-assassin.ps1 header). Not a verdict.

Usage: py -3.14 tools/assassin_judge.py <host log> <guest log> <host S> <host E> <guest S> <guest E>
The guest assassinates guard K. t_tp = the guest's teleport (host time). K = the first NetId the guest's copy reads dead
after t_tp ("[Own] body K dead here"). t_k = that time. Measures, both copies' "[Own] track K" lines (alias per sample):
  owner   = K's role on the guest's copy at t_k (owner: the guest killed its own guard; replica: a host guard)
  victim  = the distinct aliases K's body on the guest's copy shows from t_k - 4 s to t_k (the paired victim animation)
  M-a     = of those victim aliases (the first, a stand alias before the kill, dropped), how many the host's body of K shows
            within +0.6 s of their first guest-side sample
  M-b     = the host's "body K dead here" time - t_k
  M-c     = the host's puppet of the guest: its streamed alias ("[Pose] pup ... rx=") at t_k +- 0.3 s against the guest's own
            "[Pose] self ... alias=" there (the assassin animation shown on the watcher)
Last line: "MEASURE V=.. owner=.. victim=N Ma=x/N Mb=<s>|none Mc=True|False"
"""
import re
import sys

TELE = re.compile(r"\[Pilot\] teleport -> .* host (\d+) us")
DEAD = re.compile(r"\[Own\] body ([0-9A-F]{8}) dead here: role (\w+), .* host (\d+) us")
TRACK = re.compile(r"\[Own\] track ([0-9A-F]{8}) (\w+) pos \S+ \S+ \S+ alias ([0-9A-F]{8}) played ([0-9A-F]{8}) stage (\d+) hp (\d+) dead (\d) host (\d+) us")
SELF = re.compile(r"\[Pose\] self t=(\d+) pos=\S+ ctx=-?\d+ alias=([0-9A-F]{8})")
PUP = re.compile(r"\[Pose\] pup peer=\d+ t=(\d+) .* rx=([0-9A-F]{8})")


def window(path, a, b):
    return open(path, encoding="utf-8", errors="replace").read().splitlines()[a:b]


def main():
    hl, gl = sys.argv[1], sys.argv[2]
    hS, hE, gS, gE = (int(x) for x in sys.argv[3:7])
    hw, gw = window(hl, hS, hE), window(gl, gS, gE)
    tele = [int(m.group(1)) for m in (TELE.search(l) for l in gw) if m]
    t_tp = tele[0] if tele else None
    deads = [(int(m.group(3)), m.group(1), m.group(2)) for m in (DEAD.search(l) for l in gw) if m]
    deads = [d for d in deads if t_tp is not None and d[0] >= t_tp]
    v = bool(deads) and deads[0][0] - t_tp <= 15000000
    print(f"t_tp {t_tp / 1e6 if t_tp else None}; deaths on the guest's copy after it: {[(k, r, round((t - t_tp) / 1e6, 2)) for t, k, r in deads][:6]}")
    if not v:
        print("MEASURE V=False owner=none victim=0 Ma=0/0 Mb=none Mc=False")
        return
    t_k, k, role = deads[0]
    gtr = [(int(m.group(8)), m.group(3)) for m in (TRACK.search(l) for l in gw) if m and m.group(1) == k]
    htr = [(int(m.group(8)), m.group(3)) for m in (TRACK.search(l) for l in hw) if m and m.group(1) == k]
    first = {}
    for t, a in sorted(gtr):
        if t_k - 4000000 <= t <= t_k and a not in first:
            first[a] = t
    victim = sorted(first.items(), key=lambda x: x[1])[1:]   # drop the stand alias the body showed before the kill
    shown = 0
    for a, t0 in victim:
        hit = [t for t, ha in htr if ha == a and t0 - 100000 <= t <= t0 + 600000]
        print(f"  victim alias {a} from {(t0 - t_k) / 1e6:+.2f} s: host body {'+%.2f s' % ((hit[0] - t0) / 1e6) if hit else 'never within 0.6 s'}")
        shown += bool(hit)
    hd = [int(m.group(3)) for m in (DEAD.search(l) for l in hw) if m and m.group(1) == k]
    mb = (hd[0] - t_k) / 1e6 if hd else None
    selfa = [(int(m.group(1)), m.group(2)) for m in (SELF.search(l) for l in gw) if m]
    pup = [(int(m.group(1)), m.group(2)) for m in (PUP.search(l) for l in hw) if m]
    sa = [a for t, a in selfa if abs(t - t_k) <= 300000]
    pa = [a for t, a in pup if abs(t - t_k) <= 300000]
    mc = bool(sa) and any(a in pa for a in sa)
    print(f"  guest track samples of {k}: {len(gtr)}, host: {len(htr)}; guest self aliases at t_k: {sorted(set(sa))}; host puppet rx: {sorted(set(pa))}")
    print(f"MEASURE V={v} owner={role} victim={len(victim)} Ma={shown}/{len(victim)} Mb={'%.3f' % mb if mb is not None else 'none'} Mc={mc}")


if __name__ == "__main__":
    main()
