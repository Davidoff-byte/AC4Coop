"""S-pause judge ([Coop] PuppetPauseIdle). Host silences = gaps >= 2 s between the host's own '[Pose] self t=' lines (its
tick stops while its map is open). For each silence, the guest must log '[Avatar] peer 0 silent N ms: idle pose' with host
time within 1.0 s of the silence's start and N <= 600, and '[Avatar] peer 0 back after' within 2 s of its end.

  py -3.14 tools/pause_judge.py HOST_LOG GUEST_LOG [--arm 1|0]
Last line: 'PAUSE P0=<bool> P1=<bool> C0=<bool> silences=N idles=M'
"""
import argparse
import re
import sys

SELF = re.compile(r'\[Pose\] self t=(\d+) .* ctx=(-?\d+)')
IDLE = re.compile(r'\[Avatar\] peer 0 silent (\d+) ms: idle pose .* host (\d+) us')
PUP = re.compile(r'\[Pose\] pup peer=0 t=(\d+) .* ctx=(-?\d+) rx=')
BACK = re.compile(r'\[Avatar\] peer 0 back after (\d+) ms of idle pose host (\d+) us')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('host_log'); ap.add_argument('guest_log'); ap.add_argument('--arm', type=int, default=1)
    a = ap.parse_args()
    rows = [(int(m[1]), int(m[2])) for m in (SELF.search(l) for l in open(a.host_log, encoding='utf-8', errors='replace')) if m]
    ts = [r[0] for r in rows]
    # amendment 1 (after run 1, before run 2): judged are the silences that start with the host on foot (ctx 4, the
    # feature's scope as configured); the others (a load, a climb) are reported
    # the context is the one the guest holds for the host when the idle would start (its pup line 0.4-1.0 s into the
    # silence): the host's 10 Hz self line can miss its last sent pose (run 1: a teleport, then 28 Hz poses falling, ctx 6)
    pups = [(int(m[1]), int(m[2])) for m in (PUP.search(l) for l in open(a.guest_log, encoding='utf-8', errors='replace')) if m]

    def held_ctx(g0):
        c = [p[1] for p in pups if g0 + 400000 <= p[0] <= g0 + 1000000]
        return c[0] if c else -1
    allgaps = [(ts[i - 1], ts[i], held_ctx(ts[i - 1])) for i in range(1, len(ts)) if ts[i] - ts[i - 1] >= 2000000]
    gaps = [(g0, g1) for g0, g1, c in allgaps if c == 4]
    for g0, g1, c in allgaps:
        if c != 4:
            print(f'silence {(g1 - g0) / 1e6:.1f} s from host {g0}: ctx {c}, not judged')
    idles, backs = [], []
    for l in open(a.guest_log, encoding='utf-8', errors='replace'):
        m = IDLE.search(l)
        if m:
            idles.append((int(m[2]), int(m[1])))
            continue
        m = BACK.search(l)
        if m:
            backs.append(int(m[2]))
    ok_all = True
    for g0, g1 in gaps:
        i = [x for x in idles if g0 <= x[0] <= g0 + 1000000 and x[1] <= 600]
        b = [x for x in backs if g1 <= x <= g1 + 2000000]
        ok = bool(i) and bool(b)
        ok_all &= ok
        print(f'silence {(g1 - g0) / 1e6:.1f} s from host {g0}: idle {"%d ms after" % ((i[0][0] - g0) // 1000) if i else "none"}, '
              f'back {"%d ms after its end" % ((b[0] - g1) // 1000) if b else "none"} -> {ok}')
    p0 = len(gaps) >= 2
    p1 = p0 and ok_all if a.arm == 1 else None
    c0 = (len(idles) == 0) if a.arm == 0 else None
    print(f'PAUSE P0={p0} P1={p1} C0={c0} silences={len(gaps)} idles={len(idles)}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
