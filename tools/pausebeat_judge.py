"""PauseProbe run 3 / [Coop] PauseBeat judge (docs/v2/evidence/pause-2026-12-08.md, pre-registered PF0 / PF1 / PB0 / PB1).
Host silences: gaps >= 2 s of host time between the host's own '[Pose] self t=' lines (as tools/pause_judge.py).
Short gaps: gaps >= 0.3 s between them (any stop of the host's tick).
PF1 (host): every '[Pause] engine frames +N ticks +M in X ms' window that lies inside a silence (log clock, from the
  silence's start + 0.4 s to its end) has N >= 10 and M == 0; and there is at least one such window.
PF0 (host, control): of the frames windows that do not touch a short gap, >= 90 % have N > 0 and M > 0.
PB1 (guest): for every silence, a '[Status] peer 0 paused 1' whose host stamp is in [start, start + 1.0 s] and a
  '[Status] peer 0 paused 0' whose host stamp is in [end, end + 1.5 s] (start/end: the host stamps of the pose lines
  around the gap).
PB0 (guest, control): every 'peer 0 paused 1' has a host stamp before the host's first pose line or inside a short gap
  [start, end + 0.5 s].
Last line: 'PAUSEBEAT PF0= PF1= PB0= PB1= silences=N windows=W paused1=K VERDICT=<PASS|FAIL>'
usage: py -3.14 tools/pausebeat_judge.py <host phase1_log> <guest phase1_log>
"""
import re
import sys

POSE = re.compile(r'^\s*([\d.]+)\s+\d+\s+\w\s+\[Pose\] self t=(\d+)')
FRAMES = re.compile(r'^\s*([\d.]+)\s+\d+\s+\w\s+\[Pause\] engine frames \+(\d+) ticks \+(\d+) in (\d+) ms')
STATUS = re.compile(r'^\s*([\d.]+)\s+\d+\s+\w\s+\[Status\] peer 0 paused (\d) \((.*)\) host (\d+) us')


def main():
    poses, frames, status = [], [], []
    with open(sys.argv[1], encoding='utf-8', errors='replace') as f:
        for line in f:
            m = POSE.match(line)
            if m:
                poses.append((float(m.group(1)), int(m.group(2))))
                continue
            m = FRAMES.match(line)
            if m:
                frames.append((float(m.group(1)), int(m.group(2)), int(m.group(3)), int(m.group(4)) / 1000.0))
    with open(sys.argv[2], encoding='utf-8', errors='replace') as f:
        for line in f:
            m = STATUS.match(line)
            if m:
                status.append((float(m.group(1)), int(m.group(2)), m.group(3), int(m.group(4))))
    sil, short = [], []
    for (l0, h0), (l1, h1) in zip(poses, poses[1:]):
        if h1 - h0 >= 300000:
            short.append((l0, l1, h0, h1))
        if h1 - h0 >= 2000000:
            sil.append((l0, l1, h0, h1))
    # PF1
    inside = [w for w in frames if any(l0 + 0.4 <= w[0] - w[3] and w[0] <= l1 for l0, l1, _, _ in sil)]
    bad = [w for w in inside if w[1] < 10 or w[2] != 0]
    pf1 = bool(inside) and not bad
    # PF0
    clear = [w for w in frames if poses and w[0] - w[3] >= poses[0][0]
             and not any(w[0] - w[3] <= l1 and w[0] >= l0 for l0, l1, _, _ in short)]
    good = [w for w in clear if w[1] > 0 and w[2] > 0]
    pf0 = bool(clear) and len(good) >= 0.9 * len(clear)
    # PB1
    pb1 = bool(sil)
    for l0, l1, h0, h1 in sil:
        up = [s for s in status if s[1] == 1 and h0 <= s[3] <= h0 + 1000000]
        dn = [s for s in status if s[1] == 0 and h1 <= s[3] <= h1 + 1500000]
        ok = bool(up) and bool(dn)
        pb1 = pb1 and ok
        near = [(round((s[3] - h0) / 1e6, 3), s[1], s[2][:40]) for s in status if h0 - 2000000 <= s[3] <= h1 + 3000000]
        print(f'silence {(h1 - h0) / 1e6:.1f} s host {h0}: up {"%+.3f" % ((up[0][3] - h0) / 1e6) if up else "none"}, '
              f'down {"%+.3f" % ((dn[0][3] - h1) / 1e6) if dn else "none"} after end, lines {near} -> {ok}')
    # PB0
    first = poses[0][1] if poses else 0
    stray = [s for s in status if s[1] == 1 and s[3] >= first
             and not any(h0 <= s[3] <= h1 + 500000 for _, _, h0, h1 in short)]
    pb0 = not stray
    for s in stray:
        print(f'stray paused 1 at guest log {s[0]:.3f} host {s[3]} ({s[2]})')
    for w in bad:
        print(f'bad window at host log {w[0]:.3f}: frames +{w[1]} ticks +{w[2]} in {w[3]:.3f} s')
    print(f'frames windows: {len(frames)} total, {len(inside)} inside silences, {len(clear)} clear ({len(good)} advancing)')
    if inside:
        print(f'inside silences: frames per window min {min(w[1] for w in inside)} max {max(w[1] for w in inside)}')
    verdict = 'PASS' if (pf0 and pf1 and pb0 and pb1) else 'FAIL'
    print(f'PAUSEBEAT PF0={pf0} PF1={pf1} PB0={pb0} PB1={pb1} silences={len(sil)} windows={len(inside)} '
          f'paused1={sum(1 for s in status if s[1] == 1)} VERDICT={verdict}')


if __name__ == '__main__':
    main()
