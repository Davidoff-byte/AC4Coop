"""S-aim judge ([Coop] PuppetOverlay / PuppetBlendLerp; pre-registered 2026-12-06 before the first test run,
docs/v2/evidence/flags-2026-12-06.md). Needs [Log] Ctl=1 on both copies.
   py -3.14 tools/aim_judge.py probe <guest log> <rig log>
   py -3.14 tools/aim_judge.py test <host log> <guest log> [guest peer id, default 1]
A body's layer-1 set = the aliases of its [Ctl] controllers whose key has layer 1 (key = channel | layer << 28,
puppet_drive.cpp:32) and a non-zero alias. The guest's own set comes from "[Ctl] self" lines, the host's puppet of the
guest from "[Ctl] pup peer=<id>" lines (each logged on change, with the host time).
test:
  V    the guest's layer-1 set changed >= 6 times, >= 3 of them to a non-empty set (else INVALID: no overlay raised)
  OV1  >= 80 % of the guest's layer-1 changes (set S at host time t) show on the host's puppet: its layer-1 set is S at
       some moment in [t + delay - 0.1 s, t + delay + 1.0 s] (delay = the host's PuppetDelayMs)
  Amendment 1 (2026-12-06, after runs 1 (control, A, B), before run 2; OV1 kept and reported, not judged): OV1 also counted
  the guest's short primary actions (1E8A3028 / 1E8A301E / 1E8A302B: "[Aim] self ... ch=0 ly=0"), which [Ctl] lists on
  every controller key. OV2 judges the overlay controller alone, key 0x10000001 (channel 1 | layer 1 << 28, the (1, 1)
  controller of puppet_drive.cpp:32):
  [Ctl] reads the same current alias on every key, so an overlay action is one the guest's own "[Aim] self" lines show
  with ly >= 1 (in the probe and runs 1: 6E447019 only).
  OV2  of the guest's (1, 1) changes, (a) every change to an overlay action shows as that alias on the puppet's key
       10000001 at some moment in [t, t + 1.1 s], >= 80 %; (b) every change to 0 (the overlay released) reads 0 on the
       puppet's key 10000001 at every logged moment in [t + 0.6 s, t + 1.1 s], >= 80 %; V2 needs >= 4 of each (else INVALID)
  Reported (the PuppetBlendLerp differential across arms): the aim error, |puppet (1,1) blend i - the guest's overlay
  blend i| (i < 4) for every "[Aim] pup" line whose (1,1) alias is the guest's overlay alias at (host time - delay), the
  guest's blends interpolated between its "[Aim] self" lines; median and p90; and the host's lerps count."""
import bisect
import re
import statistics
import sys

CTL = re.compile(r'\[Ctl\] (self|pup) peer=(\d+) t=(\d+) n=(-?\d+)((?: [0-9A-F]+:[0-9A-F]{8})*)')
AIMSELF = re.compile(r'\[Aim\] self ov=([0-9A-F]{8}) .*?: ([-\d.]+) ([-\d.]+) ([-\d.]+) ([-\d.]+) \| primary .*? host (\d+) us')
AIMPUP = re.compile(r'\[Aim\] pup peer=(\d+) given .*? \| \(1,1\) ([0-9A-F]{8}) ([-\d.]+) ([-\d.]+) ([-\d.]+) ([-\d.]+) delay (-?\d+) ms host (\d+) us')
DELAY = re.compile(r'\[Config\] . \[Coop\] PuppetDelayMs=(\d+)')
LERPS = re.compile(r'\[Stats\] avatar peer=(\d+) .* lerps=(\d+)')


def layer1(pairs):
    out = set()
    for kv in pairs.split():
        k, a = kv.split(':')
        if (int(k, 16) >> 28) == 1 and int(a, 16) != 0:
            out.add(a)
    return frozenset(out)


def read(p):
    return open(p, encoding='utf-8', errors='replace').read().splitlines()


def timeline(ls, who, peer=None):
    out = []
    for l in ls:
        m = CTL.search(l)
        if m and m.group(1) == who and (peer is None or int(m.group(2)) == peer):
            out.append((int(m.group(3)), layer1(m.group(5))))
    return out


def probe(gl, rl):
    ls = read(gl)
    rig = read(rl)
    marks = [(l.split()[1], l.split()[3], int(re.search(r'guestLogLine (\d+)', l).group(1)), l.startswith('aim'))
             for l in rig if (l.startswith('aim ') or l.startswith('idle ')) and 'guestLogLine' in l]
    end = [int(m.group(1)) for l in rig for m in [re.search(r'phase E at guestLogLine (\d+)', l)] if m]
    bounds = [x[2] for x in marks] + (end or [len(ls)])
    for i, (inp, rep, a, hold) in enumerate(marks):
        seg = ls[a:bounds[i + 1]]
        ov = sorted({m.group(1) for l in seg for m in [AIMSELF.search(l)] if m})
        l1 = sorted({x for l in seg for m in [CTL.search(l)] if m and m.group(1) == 'self' for x in layer1(m.group(5))})
        print(f'{"hold" if hold else "idle"} {inp} rep {rep}: [Aim] self ov {ov or "-"}; [Ctl] self layer-1 {l1 or "-"}')


def test(hl, gl, peer):
    hls, gls = read(hl), read(gl)
    d = [int(m.group(1)) for l in hls for m in [DELAY.search(l)] if m]
    delay = (d[0] if d else 100) * 1000
    g = timeline(gls, 'self')
    h = timeline(hls, 'pup', peer)
    ch, prev = [], None
    for t, s in g:
        if s != prev:
            ch.append((t, s)); prev = s
    ch = ch[1:]   # the first line is the start state, not a change
    ht = [t for t, _ in h]
    ok = 0
    for t, s in ch:
        lo, hi = t + delay - 100000, t + delay + 1000000
        i = bisect.bisect_right(ht, lo) - 1
        states = ([h[i][1]] if i >= 0 else []) + [hs for tt, hs in h if lo < tt <= hi]
        ok += s in states
    busy = sum(1 for _, s in ch if s)
    print(f'delay {delay // 1000} ms; guest layer-1 changes {len(ch)} ({busy} to a non-empty set); on the puppet within 1 s {ok}; host pup ctl lines {len(h)}')
    for t, s in ch[:12]:
        print(f'  guest change t {t}: {sorted(s) or "-"}')
    # aim error (reported)
    sv = [(int(m.group(6)), m.group(1), [float(m.group(i)) for i in range(2, 6)]) for l in gls for m in [AIMSELF.search(l)] if m]
    st = [x[0] for x in sv]
    errs = []
    for l in hls:
        m = AIMPUP.search(l)
        if not m or int(m.group(1)) != peer:
            continue
        T = int(m.group(8)) - int(m.group(7)) * 1000
        i = bisect.bisect_right(st, T) - 1
        if i < 0 or sv[i][1] != m.group(2):
            continue
        b0 = sv[i][2]
        if i + 1 < len(sv) and sv[i + 1][1] == sv[i][1] and sv[i + 1][0] > sv[i][0]:
            f = (T - sv[i][0]) / (sv[i + 1][0] - sv[i][0])
            b0 = [x + (y - x) * f for x, y in zip(sv[i][2], sv[i + 1][2])]
        p = [float(m.group(i)) for i in range(3, 7)]
        errs.append(sum(abs(a - b) for a, b in zip(p, b0)) / 4)
    lerps = [int(m.group(2)) for l in hls for m in [LERPS.search(l)] if m and int(m.group(1)) == peer]
    if errs:
        e = sorted(errs)
        print(f'aim error (reported): n {len(e)} median {statistics.median(e):.3f} p90 {e[int(0.9 * (len(e) - 1))]:.3f}; host lerps {lerps[-1] if lerps else 0}')
    else:
        print(f'aim error (reported): no comparable [Aim] pup line; host lerps {lerps[-1] if lerps else 0}')
    # OV2 (amendment 1): the (1, 1) controller only
    def key1(ls, who, pr=None):
        out = []
        for l in ls:
            m = CTL.search(l)
            if m and m.group(1) == who and (pr is None or int(m.group(2)) == pr):
                kv = dict(x.split(':') for x in m.group(5).split())
                out.append((int(m.group(3)), kv.get('10000001', '00000000')))
        return out
    g1, h1 = key1(gls, 'self'), key1(hls, 'pup', peer)
    ova = {m.group(1) for l in gls for m in [re.search(r'\[Aim\] self ov=([0-9A-F]{8}) ch=\d+ ly=(\d+)', l)] if m and int(m.group(2)) >= 1}
    h1t = [t for t, _ in h1]
    def states(lo, hi):
        i = bisect.bisect_right(h1t, lo) - 1
        return ([h1[i][1]] if i >= 0 else []) + [a for t, a in h1 if lo < t <= hi]
    on = onok = off = offok = 0; prev = None
    for t, a in g1:
        if a != prev and prev is not None:
            if a in ova:
                on += 1; onok += a in states(t, t + 1100000)
            elif a == '00000000':
                off += 1; st = states(t + 600000, t + 1100000); offok += bool(st) and all(x == '00000000' for x in st)
        prev = a
    print(f'OV2: overlay actions {sorted(ova)}; (1,1) onsets {on}, shown within 1.1 s {onok}; releases {off}, puppet (1,1) empty 0.6-1.1 s after {offok}')
    v2 = on >= 4 and off >= 4
    return {'V': len(ch) >= 6 and busy >= 3, 'OV1': len(ch) >= 6 and busy >= 3 and ok >= 0.8 * len(ch),
            'V2': v2, 'OV2': v2 and onok >= 0.8 * on and offok >= 0.8 * off}


def main():
    if sys.argv[1] == 'probe':
        probe(sys.argv[2], sys.argv[3]); return
    r = test(sys.argv[2], sys.argv[3], int(sys.argv[4]) if len(sys.argv) > 4 else 1)
    print(' '.join(f'{k}={v}' for k, v in r.items()))


if __name__ == '__main__':
    main()
