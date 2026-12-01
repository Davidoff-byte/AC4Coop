"""S-board-ghost judge (tools/scenarios/S-board-ghost.ps1; written 2026-12-01 before the first run).

  py -3.14 tools/board_ghost_judge.py <host log> <guest log>

Reads the guest's sync/walkship lines:
  [WalkShip] board mode 2 ...                      the board command (TestBoard)
  [WalkShip] board mode 3 ...                      the leave command
  [WalkShip] pos peer P ride R tb MS local x y z world x y z ghost x y z gspeed S onShip O father ... hier H
  [Stats] walkship ... | writes native=N kick=K unknown=U noHier=H fail=F maxLag=M | pos=... exclusions=E riding=D
Checks (N = 2.0 m):
  S0  settle: the pos lines 3.0-5.0 s after the board command (>= 3) give the deck spot (their mean, in the ghost's frame);
      it lies on the hull: |x| <= 6, |y| <= 22, 1.0 <= z <= 9.0 (above the ghost's origin, not in the sea)
  W1  hold: every pos line 5-65 s after the board command is within N of the spot (3D, the ghost's frame); >= 100 lines
  W2  the ghost moved: >= 100 m planar between the first and the last W1 line (else the hold proves nothing: INVALID)
  LV  left, not dragged: the leave point = the mean of the pos lines 0-1.0 s after the leave command (the ghost's frame);
      a pos line 3-15 s later is >= 10 m (planar, the ghost's frame) from it (the ghost sailed away from the swimmer), or
      there is no pos line after 5 s (beyond 60 m of every ghost) and a later "[Stats] walkship" says riding=-1
Reported: ride and onShip fractions on the W1 lines, the deviation p50/p95/max, the ghost's mean speed, the writes
counters (native = the ghost write's own slot 47 update had already moved our father; kick = our extra update did),
exclusions. The last line is machine-read: "BG V1=... S0=... W1=... W2=... LV=... lines=N".
"""
import math
import re
import sys

POS = re.compile(r'\[WalkShip\] pos peer (\d+) ride (\d) tb (-?\d+) local (\S+) (\S+) (\S+) world (\S+) (\S+) (\S+) '
                 r'ghost (\S+) (\S+) (\S+) gspeed (\S+) onShip (\d)')
BOARD = re.compile(r'\[WalkShip\] board mode (\d)')
STATS = re.compile(r'\[Stats\] walkship .*native=(\d+) kick=(\d+) unknown=(\d+) noHier=(\d+) fail=(\d+) maxLag=(\S+) \| '
                   r'pos=\d+ boards=(\d+) exclusions=(\d+) riding=(-?\d+)')
N = 2.0


def main(host_log, guest_log):
    lines = open(guest_log, encoding='utf-8', errors='replace').read().splitlines()
    seg = None   # None before the board, 'ride' after mode 2, 'leave' after mode 3
    ride, leave, stats_after_leave, last_stats = [], [], [], None
    for ln in lines:
        m = BOARD.search(ln)
        if m:
            seg = 'ride' if m.group(1) == '2' and seg is None else ('leave' if m.group(1) == '3' and seg == 'ride' else seg)
            continue
        m = POS.search(ln)
        if m and seg:
            v = dict(ride=int(m.group(2)), tb=int(m.group(3)), l=tuple(float(m.group(k)) for k in (4, 5, 6)),
                     g=tuple(float(m.group(k)) for k in (10, 11, 12)), sp=float(m.group(13)), on=int(m.group(14)))
            (ride if seg == 'ride' else leave).append(v)
            continue
        m = STATS.search(ln)
        if m:
            last_stats = m
            if seg == 'leave':
                stats_after_leave.append(m)
    out = {}
    settle = [v for v in ride if 3000 <= v['tb'] <= 5000]
    if len(settle) >= 3:
        spot = tuple(sum(v['l'][k] for v in settle) / len(settle) for k in range(3))
        out['S0'] = abs(spot[0]) <= 6 and abs(spot[1]) <= 22 and 1.0 <= spot[2] <= 9.0
    else:
        spot, out['S0'] = None, False
    hold = [v for v in ride if 5000 < v['tb'] <= 65000]
    dev = [math.dist(v['l'], spot) for v in hold] if spot else []
    out['W1'] = bool(spot) and len(hold) >= 100 and max(dev) <= N
    moved = math.hypot(hold[-1]['g'][0] - hold[0]['g'][0], hold[-1]['g'][1] - hold[0]['g'][1]) if len(hold) >= 2 else 0.0
    out['W2'] = moved >= 100.0
    lv_how = 'none'
    first = [v for v in leave if 0 <= v['tb'] <= 1000]
    late = [v for v in leave if v['tb'] > 5000]
    if first:
        lp = tuple(sum(v['l'][k] for v in first) / len(first) for k in range(3))
        far = [v for v in leave if 3000 <= v['tb'] <= 15000 and math.hypot(v['l'][0] - lp[0], v['l'][1] - lp[1]) >= 10.0]
        if far:
            lv_how = f'pos line at {far[0]["tb"]} ms is {math.hypot(far[0]["l"][0] - lp[0], far[0]["l"][1] - lp[1]):.1f} m from the leave point'
    if lv_how == 'none' and not late and any(int(m.group(9)) == -1 for m in stats_after_leave):
        lv_how = 'no ghost within 60 m after 5 s, riding=-1'
    out['LV'] = lv_how != 'none'
    if spot:
        print(f'spot (ghost frame) {spot[0]:.2f} {spot[1]:.2f} {spot[2]:.2f} from {len(settle)} settle lines')
    if dev:
        ds = sorted(dev)
        print(f'hold: {len(hold)} lines, deviation p50 {ds[len(ds) // 2]:.3f} p95 {ds[min(len(ds) - 1, int(len(ds) * 0.95))]:.3f} '
              f'max {ds[-1]:.3f} m; ride {sum(v["ride"] for v in hold)}/{len(hold)}, onShip=ghost {sum(v["on"] == 1 for v in hold)}/{len(hold)}')
        sp = [v['sp'] for v in hold if v['sp'] >= 0]
        print(f'ghost moved {moved:.1f} m planar, mean speed {sum(sp) / len(sp) if sp else -1:.2f} m/s')
        worst = max(range(len(hold)), key=lambda i: dev[i])
        print(f'worst line: tb {hold[worst]["tb"]} local {hold[worst]["l"]}')
    print(f'leave: {lv_how}; {len(leave)} pos lines after the leave command')
    if last_stats:
        g = last_stats.groups()
        print(f'writes native={g[0]} kick={g[1]} unknown={g[2]} noHier={g[3]} fail={g[4]} maxLag={g[5]} boards={g[6]} exclusions={g[7]}')
    print(f"BG S0={out['S0']} W1={out['W1']} W2={out['W2']} LV={out['LV']} lines={len(hold)}")


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
