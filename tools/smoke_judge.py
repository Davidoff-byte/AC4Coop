"""S-smoke judge (written 2026-12-09, before the first run). Reads both copies' phase1 logs from the line where the rig's
phase T started; every time is the copy's "host <us> us" stamp (one timeline).

  V    each copy logs >= 3 "[Smoke] ours ... sent 1" (else INVALID)
  SM1  every such throw has a "[Smoke] replay from peer" on the other copy within 0.1 m of its point, within 1.0 s,
       with a non-null smoke
  SM2  >= 2 of the guest's throws are followed within 3 s (amendment 2; was 6 s) by a "[Smoke] daze body ... (ours)" line on the host (the host
       owns the group: the guards the guest's smoke hits are dazed by the host's own copy of that smoke)
  T    (amendment 3, reported) the guest's throws seen, sent or not: arm 0 runs with [Dev] SmokeWatch=1, which logs
       'sent 0' throws, so SM2 is timed from every guest throw and the control can see a host daze

usage: smoke_judge.py <host log> <guest log> <host start line> <guest start line> | test
Last line: "JUDGE V=.. SM1=.. SM2=.. T=..".
"""
import re
import sys

OURS = re.compile(r'\[Smoke\] ours at ([-\d.]+) ([-\d.]+) ([-\d.]+) smoke ([0-9A-Fa-fx]+) sent (\d) host (\d+) us')
REPLAY = re.compile(r'\[Smoke\] replay from peer \d+ at ([-\d.]+) ([-\d.]+) ([-\d.]+) via \w+ -> smoke ([0-9A-Fa-fx(nil)]+) .*host (\d+) us')
DAZE = re.compile(r'\[Smoke\] daze body \S+ netId ([0-9A-F]{8}) \((\w+)\) host (\d+) us')
REPLAY_US, DAZE_US = 1000000, 3000000   # DAZE 6 s -> 3 s: amendment 2 (smoke-2026-12-09.md)


def parse(lines):
    ours, rep, daze = [], [], []
    for ln in lines:
        m = OURS.search(ln)
        if m:   # amendment 3: 'sent 0' lines (arm 0, [Dev] SmokeWatch) are throws too; V and SM1 count only 'sent 1'
            ours.append((int(m.group(6)), float(m.group(1)), float(m.group(2)), float(m.group(3)), m.group(5) == '1'))
            continue
        m = REPLAY.search(ln)
        if m:
            rep.append((int(m.group(5)), float(m.group(1)), float(m.group(2)), float(m.group(3)), m.group(4).strip('0x').strip('0') != ''))
            continue
        m = DAZE.search(ln)
        if m:
            daze.append((int(m.group(3)), m.group(1), m.group(2)))
    return ours, rep, daze


def judge(host, guest):
    hall, hr, hd = parse(host)
    gall, gr, gd = parse(guest)
    ho = [t[:4] for t in hall if t[4]]
    go = [t[:4] for t in gall if t[4]]
    v = len(ho) >= 3 and len(go) >= 3
    sm1 = True
    for who, throws, reps in (('host', ho, gr), ('guest', go, hr)):
        for t, x, y, z in throws:
            hit = [r for r in reps if 0 <= r[0] - t <= REPLAY_US and abs(r[1] - x) < 0.1 and abs(r[2] - y) < 0.1 and r[4]]
            print(f'  {who} throw at ({x:.2f}, {y:.2f}) {t / 1e6:.3f} s: replay {"+%.3f s" % ((hit[0][0] - t) / 1e6) if hit else "none"}')
            sm1 = sm1 and bool(hit)
    dz = 0
    for t, x, y, z, _ in gall:
        d = [e for e in hd if 0 <= e[0] - t <= DAZE_US and e[2] == 'ours']
        print(f'  guest throw {t / 1e6:.3f} s: host dazes of its own guards within 3 s: {len(d)} {sorted({e[1] for e in d})}')
        dz += 1 if d else 0
    sm2 = dz >= 2
    print(f'  throws host {len(ho)} guest {len(go)}; dazes host ours/replica/unsynced '
          f'{sum(e[2] == "ours" for e in hd)}/{sum(e[2] == "replica" for e in hd)}/{sum(e[2] == "unsynced" for e in hd)}, guest '
          f'{sum(e[2] == "ours" for e in gd)}/{sum(e[2] == "replica" for e in gd)}/{sum(e[2] == "unsynced" for e in gd)}')
    return {'V': v, 'SM1': v and sm1, 'SM2': sm2, 'T': len(gall)}


def selftest():
    def o(t, x): return f'1.0 1 I [Smoke] ours at {x:.2f} 2.00 3.00 smoke 1234ABCD sent 1 host {t} us'
    def r(t, x): return f'1.0 1 I [Smoke] replay from peer 1 at {x:.2f} 2.00 3.00 via puppet -> smoke 5678ABCD (puppet 3.0 m away) host {t} us'
    def d(t): return f'1.0 1 I [Smoke] daze body 1111 netId 00000016 (ours) host {t} us'
    host = [o(10_000_000, 1), o(20_000_000, 2), o(30_000_000, 3), r(5_300_000, 4), r(15_300_000, 5), r(25_300_000, 6), d(7_000_000), d(17_000_000)]
    guest = [o(5_000_000, 4), o(15_000_000, 5), o(25_000_000, 6), r(10_200_000, 1), r(20_200_000, 2), r(30_200_000, 3)]
    ok = judge(host, guest)
    assert ok == {'V': True, 'SM1': True, 'SM2': True, 'T': 3}, ok
    bad = judge(host, guest[:-1])                         # the host's third throw never replayed on the guest
    assert bad['SM1'] is False, bad
    nod = judge([x for x in host if 'daze' not in x], guest)   # no daze on the host
    assert nod['SM2'] is False, nod
    late = judge([x for x in host if 'daze' not in x] + [d(10_500_000), d(20_500_000)], guest)   # dazes 5.5 s on: the host's own throws
    assert late['SM2'] is False, late
    # amendment 3: arm 0 with [Dev] SmokeWatch logs 'sent 0' throws and no replays. They time SM2 but are not V's throws.
    def o0(t, x): return o(t, x).replace('sent 1', 'sent 0')
    h0 = [o0(10_000_000, 1), o0(20_000_000, 2), o0(30_000_000, 3)]
    g0 = [o0(5_000_000, 4), o0(15_000_000, 5), o0(25_000_000, 6)]
    quiet = judge(h0, g0)                                  # the control as it should read: throws seen, no host daze
    assert quiet == {'V': False, 'SM1': False, 'SM2': False, 'T': 3}, quiet
    leak = judge(h0 + [d(6_000_000), d(16_000_000)], g0)   # a host daze 1 s after the guest's unsent throw: the control sees it
    assert leak['SM2'] is True and leak['T'] == 3, leak
    print('smoke_judge self-test: PASS')


def main():
    if len(sys.argv) == 2 and sys.argv[1] == 'test':
        selftest(); return
    hl, gl, hs, gs = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
    host = open(hl, encoding='utf-8', errors='replace').read().splitlines()[hs:]
    guest = open(gl, encoding='utf-8', errors='replace').read().splitlines()[gs:]
    r = judge(host, guest)
    print('JUDGE ' + ' '.join(f'{k}={v}' for k, v in r.items()))


if __name__ == '__main__':
    main()
