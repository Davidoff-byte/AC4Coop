"""[Log] PauseProbe judge (docs/v2/evidence/pause-2026-12-08.md, pre-registered PP0 / PP1). Host log only.
Silences: gaps >= 2 s of host time between the host's own '[Pose] self t=' lines (as tools/pause_judge.py), mapped to the
log's own clock (the line prefix, seconds since start), since '[Pause]' lines carry only that clock.
PP1: each silence has a '[Pause] world pause count A -> B' with B > 0 logged in [start, start + 0.5 s] and one with B == 0
in [end - 0.5 s, end + 0.5 s] (start = the last pose line before the gap, end = the first after it).
PP0: no change from 0 outside the silences' [start, end + 0.5 s] and outside world loads. A world load is the span from a
change involving -1 (no world) to 10 s after the last change from -1 (written after the boot lines showed a 0.3 s rise
4 s after the world came up, before any silence was judged).
Last line: 'PAUSEPROBE PP0=<bool> PP1=<bool> silences=N changes=M VERDICT=<PROVEN|DISPROVEN|INCONCLUSIVE>'
usage: py -3.14 tools/pause_probe_judge.py <host phase1_log>
"""
import re
import sys

POSE = re.compile(r'^\s*([\d.]+)\s+\d+\s+\w\s+\[Pose\] self t=(\d+)')
PAUSE = re.compile(r'^\s*([\d.]+)\s+\d+\s+\w\s+\[Pause\] world pause count (-?\d+) -> (-?\d+)')
LOOP = re.compile(r'^\s*([\d.]+)\s+\d+\s+\w\s+\[Pause\] engine loop \+0x([0-9A-F]{2}) (\d+) -> (\d+)')


def main():
    poses, changes, loop = [], [], {}
    with open(sys.argv[1], encoding='utf-8', errors='replace') as f:
        for line in f:
            m = POSE.match(line)
            if m:
                poses.append((float(m.group(1)), int(m.group(2))))
                continue
            m = PAUSE.match(line)
            if m:
                changes.append((float(m.group(1)), int(m.group(2)), int(m.group(3))))
                continue
            m = LOOP.match(line)
            if m:
                loop.setdefault(m.group(2), []).append((float(m.group(1)), int(m.group(3)), int(m.group(4))))
    sil = []
    for (l0, h0), (l1, h1) in zip(poses, poses[1:]):
        if h1 - h0 >= 2000000:
            sil.append((l0, l1, (h1 - h0) / 1e6))
    loads = []
    minus = [c for c in changes if c[1] == -1 or c[2] == -1]
    if minus:
        # group: each change into -1 opens a load, the next change out of -1 + 10 s closes it
        start = None
        for t, a, b in changes:
            if b == -1 and start is None:
                start = t
            if a == -1:
                loads.append((start if start is not None else t, t + 10.0))
                start = None
    pp1 = bool(sil)
    for l0, l1, d in sil:
        up = [c for c in changes if l0 <= c[0] <= l0 + 0.5 and c[2] > 0]
        down = [c for c in changes if l1 - 0.5 <= c[0] <= l1 + 0.5 and c[2] == 0]
        ok = bool(up) and bool(down)
        pp1 = pp1 and ok
        inside = [c for c in changes if l0 - 1.0 <= c[0] <= l1 + 1.0]
        print(f'silence {d:.1f} s log {l0:.3f}..{l1:.3f}: up {"%.3f" % up[0][0] if up else "none"}, '
              f'down {"%.3f" % down[0][0] if down else "none"}, changes near {[(round(t, 3), a, b) for t, a, b in inside]} -> {ok}')
    stray = []
    for t, a, b in changes:
        if a != 0:
            continue
        if any(l0 <= t <= l1 + 0.5 for l0, l1, _ in sil) or any(s <= t <= e for s, e in loads):
            continue
        stray.append((t, a, b))
    pp0 = not stray
    for t, a, b in stray:
        print(f'stray change at log {t:.3f}: {a} -> {b}')
    held0 = any(not [c for c in changes if l0 <= c[0] <= l1 and c[2] > 0] for l0, l1, _ in sil)
    verdict = 'PROVEN' if (pp1 and pp0) else ('DISPROVEN' if held0 and not pp1 else 'INCONCLUSIVE')
    print(f'loads {[(round(s, 3), round(e, 3)) for s, e in loads]}')
    # probe run 2: per EngineLoop byte, the same rule (a change at every silence start, one back at every end, none else)
    flags = []
    for off, ch in sorted(loop.items()):
        okb = bool(sil)
        for l0, l1, _ in sil:
            st = [c for c in ch if l0 <= c[0] <= l0 + 0.5]
            en = [c for c in ch if l1 - 0.5 <= c[0] <= l1 + 0.5]
            okb = okb and bool(st) and bool(en)
        strayb = [c for c in ch if not any(l0 <= c[0] <= l1 + 0.5 for l0, l1, _ in sil) and not any(s0 <= c[0] <= e0 for s0, e0 in loads)]
        print(f'loop +0x{off}: {len(ch)} changes, silences {okb}, stray {len(strayb)} {[(round(t, 3), a, b) for t, a, b in ch[:12]]}')
        if okb and not strayb:
            flags.append(off)
    print(f'LOOPFLAG {"+0x" + ",+0x".join(flags) if flags else "none"}')
    print(f'PAUSEPROBE PP0={pp0} PP1={pp1} silences={len(sil)} changes={len(changes)} VERDICT={verdict}')


if __name__ == '__main__':
    main()
