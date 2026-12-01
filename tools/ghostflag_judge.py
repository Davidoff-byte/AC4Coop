"""S-ghostflag judge (tools/scenarios/S-ghostflag.ps1; pre-registered 2026-12-01 before the first run).

usage: ghostflag_judge.py <host log> <host S line> <host F line>

On the host over S, split at "[Faction] ghost of peer N ... player-ship flag set: ok 1" (Tc):
  GF1  the flag was set (ok 1) inside S
  GF2  the AI hits on the ghost ("[Stats] naval host ... aiOnGhost=N", cumulative) per minute after Tc are <= 20 % of the
       rate before Tc; judged when the rate before is >= 1 per minute (else GF2=NA: the control did not show the problem)
Reported: the host's own hull ("self hull H/M" on the naval stats line) before and after.
"""
import re
import sys

T = r'^\s*([\d.]+)\s'
FLAG = re.compile(T + r'.*\[Faction\] ghost of peer \d+ \S+ (?:player-ship flag set|neutral on|stealth on): ok (\d)')   # S-ghostflag / S-ghostneutral / S-ghoststealth
NAV = re.compile(T + r'.*\[Stats\] naval host .*aiOnGhost=(\d+) .*self hull ([-\d.]+)/')


def main():
    lh, a, b = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    tc = None; ok = False; nav = []
    with open(lh, encoding='utf-8', errors='replace') as f:
        for i, line in enumerate(f, 1):
            if i < a or i > b:
                continue
            m = FLAG.search(line)
            if m and tc is None:
                tc = float(m.group(1)); ok = m.group(2) == '1'; continue
            m = NAV.search(line)
            if m:
                nav.append((float(m.group(1)), int(m.group(2)), float(m.group(3))))
    gf1 = tc is not None and ok
    gf2 = 'NA'
    if gf1 and len(nav) >= 3:
        pre = [x for x in nav if x[0] <= tc]; post = [x for x in nav if x[0] > tc]
        if len(pre) >= 2 and post:
            rb = (pre[-1][1] - pre[0][1]) / max(1e-6, (pre[-1][0] - pre[0][0]) / 60.0)
            ra = (post[-1][1] - pre[-1][1]) / max(1e-6, (post[-1][0] - pre[-1][0]) / 60.0)
            print(f'host ai hits on the ghost: {rb:.2f}/min before, {ra:.2f}/min after; host hull {pre[0][2]:.0f} -> {pre[-1][2]:.0f} -> {post[-1][2]:.0f}')
            if rb >= 1.0:
                gf2 = ra <= 0.2 * rb
    print(f'flag at {tc} ok {ok}')
    print(f'GF1={gf1} GF2={gf2}')


if __name__ == '__main__':
    main()
