"""S-regroup judge (tools/scenarios/S-regroup.ps1; pre-registered 2026-12-01 before the first run).

usage: regroup_judge.py <host log> <guest log> <guest presses sent> <host presses sent>

Per "[Regroup] moved to peer" line on copy A at host time T (B = the other copy):
  B's own position: its last "[Stats] regroup ... self=(...) have=1" line before T (within 6 s); B counts as standing when
  its next such line (within 6 s after T) is within 0.5 m of it (else the case is reported, not judged).
  R1  the target is within 3.0 m (planar) of B's position
  R2  A's read-back right after the move is within 0.5 m (planar) of the target
  R3  A's first stats line 3-9 s after T: ctx 4, within 2.0 m planar and 1.0 m in z of the target (it stood there)
G1  the guest moved on >= 5 of its presses and the host on all of its presses (moved = a "moved to peer" line)
G2  every judged move passes R1, R2 and R3
G3  each copy's last "[Stats] regroup press=N" equals the presses sent to that copy's window (the key acts only with focus)
Prints one line per move and "G1=.. G2=.. G3=.." last.
"""
import re
import sys

MOVE = re.compile(r'\[Regroup\] moved to peer \d+: from \(([-\d.]+), ([-\d.]+), ([-\d.]+)\) to \(([-\d.]+), ([-\d.]+), ([-\d.]+)\) '
                  r'spot (\d) ground [-\d.]+ \(read ([-\d.]+), ([-\d.]+), ([-\d.]+)\).* host (\d+) us')
STATS = re.compile(r'\[Stats\] regroup press=(\d+) done=(\d+) refused=(\d+) ctx=(-?\d+) self=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\) have=(\d) host (\d+) us')
REFUSE = re.compile(r'\[Regroup\] refused: (.*) host \d+ us')


def read(path):
    moves, stats, refusals = [], [], []
    with open(path, encoding='utf-8', errors='replace') as f:
        for line in f:
            m = MOVE.search(line)
            if m:
                g = m.groups()
                moves.append(dict(frm=tuple(map(float, g[0:3])), to=tuple(map(float, g[3:6])), spot=int(g[6]),
                                  read=tuple(map(float, g[7:10])), t=int(g[10])))
                continue
            m = STATS.search(line)
            if m:
                g = m.groups()
                stats.append(dict(press=int(g[0]), done=int(g[1]), refused=int(g[2]), ctx=int(g[3]),
                                  pos=tuple(map(float, g[4:7])), have=g[7] == '1', t=int(g[8])))
                continue
            m = REFUSE.search(line)
            if m:
                refusals.append(m.group(1))
    return moves, stats, refusals


def planar(a, b):
    return ((a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2) ** 0.5


def main():
    lh, lg, sent_g, sent_h = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
    copies = {'host': read(lh), 'guest': read(lg)}
    other = {'host': 'guest', 'guest': 'host'}
    sent = {'guest': sent_g, 'host': sent_h}
    g2 = True
    judged = 0
    for who in ('guest', 'host'):
        moves, stats, refusals = copies[who]
        ostats = copies[other[who]][1]
        for r in refusals:
            print(f'{who} refusal: {r}')
        for mv in moves:
            t = mv['t']
            before = [s for s in ostats if s['have'] and t - 6_000_000 <= s['t'] <= t]
            after = [s for s in ostats if s['have'] and t < s['t'] <= t + 6_000_000]
            if not before or not after:
                print(f'{who} move at {t}: no stats line of the {other[who]} around it: NOT JUDGED'); continue
            b, a2 = before[-1], after[0]
            if planar(b['pos'], a2['pos']) > 0.5:
                print(f'{who} move at {t}: the {other[who]} was moving ({planar(b["pos"], a2["pos"]):.2f} m): NOT JUDGED'); continue
            r1d = planar(mv['to'], b['pos'])
            r2d = planar(mv['read'], mv['to'])
            held = [s for s in stats if s['have'] and t + 3_000_000 <= s['t'] <= t + 9_000_000]
            if held:
                h = held[0]
                r3d, r3z = planar(h['pos'], mv['to']), abs(h['pos'][2] - mv['to'][2])
                r3 = h['ctx'] == 4 and r3d <= 2.0 and r3z <= 1.0
                r3s = f'ctx {h["ctx"]} {r3d:.2f} m / dz {r3z:.2f} m'
            else:
                r3, r3s = False, 'no stats line 3-9 s after'
            r1, r2 = r1d <= 3.0, r2d <= 0.5
            judged += 1
            ok = r1 and r2 and r3
            g2 = g2 and ok
            print(f'{who} move at {t}: spot {mv["spot"]}, from {planar(mv["frm"], mv["to"]):.1f} m, R1 {r1d:.2f} m {r1}, '
                  f'R2 {r2d:.2f} m {r2}, R3 {r3s} {r3}')
    mg = len(copies['guest'][0]); mh = len(copies['host'][0])
    g1 = mg >= min(5, sent_g) and sent_g >= 5 and mh >= sent_h and sent_h >= 1
    lastp = {w: (copies[w][1][-1]['press'] if copies[w][1] else -1) for w in ('guest', 'host')}
    g3 = lastp['guest'] == sent['guest'] and lastp['host'] == sent['host']
    print(f'moves: guest {mg} of {sent_g} presses, host {mh} of {sent_h}; judged {judged}; presses seen guest {lastp["guest"]} host {lastp["host"]}')
    print(f'G1={g1} G2={g2 and judged > 0} G3={g3}')


if __name__ == '__main__':
    main()
