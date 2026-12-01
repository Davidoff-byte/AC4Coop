"""S-faction judge (tools/scenarios/S-faction.ps1; pre-registered 2026-12-01 before the first run).

usage: faction_judge.py <host log> <guest log> <host S line> <host F line> <guest S line> <guest F line>

On each copy, over S, split at its "[Faction] ghost of peer N ... given our ship's faction: path X" line (Tc):
  FA1  the copy wrote a path (a, 1 or 2) on both copies, and the first probe pair after Tc has the ghost's faction equal to
       our own ship's ("[Faction] own ... faction F" / "[Faction] ghost ... faction G")
  FA2  after Tc, on the "[Faction] ai ship" rows (AI ships within 600 m): enemyOf(ai, ghost) == enemyOf(ai, own) on >= 90 %
       of >= 10 rows (both copies together)
  FA3  on the host, the AI hits on the ghost ("[Stats] naval host ... aiOnGhost=N", cumulative) per minute after Tc are
       <= 20 % of the rate before Tc; judged only when the rate before is >= 1 per minute (else reported, FA3=NA)
Reported: the rows before Tc where the two enemyOf differ, the paths, the faction values.
Prints one line per copy and "FA1=.. FA2=.. FA3=.." last.
"""
import re
import sys

T = r'^\s*([\d.]+)\s'
COPY = re.compile(T + r'.*\[Faction\] ghost of peer \d+ \S+ given our ship\'s faction: path (\S)')
OWN = re.compile(T + r'.*\[Faction\] own \S+: faction ([0-9A-F]{8})')
GHOST = re.compile(T + r'.*\[Faction\] ghost \S+: faction ([0-9A-F]{8})')
AI = re.compile(T + r'.*\[Faction\] ai ship .* enemyOf\(ai, own\) (-?\d) enemyOf\(ai, ghost\) (-?\d)')
NAV = re.compile(T + r'.*\[Stats\] naval host .*aiOnGhost=(\d+)')


def read(path, a, b):
    out = dict(copy=None, own=[], ghost=[], ai=[], nav=[])
    with open(path, encoding='utf-8', errors='replace') as f:
        for i, line in enumerate(f, 1):
            if i < a or i > b:
                continue
            for key, rx in (('copy', COPY), ('own', OWN), ('ghost', GHOST), ('ai', AI), ('nav', NAV)):
                m = rx.search(line)
                if not m:
                    continue
                t = float(m.group(1))
                if key == 'copy':
                    if out['copy'] is None:
                        out['copy'] = (t, m.group(2))
                elif key in ('own', 'ghost'):
                    out[key].append((t, m.group(2)))
                elif key == 'ai':
                    out['ai'].append((t, int(m.group(2)), int(m.group(3))))
                else:
                    out['nav'].append((t, int(m.group(2))))
                break
    return out


def main():
    lh, lg = sys.argv[1], sys.argv[2]
    sh, fh, sg, fg = (int(x) for x in sys.argv[3:7])
    c = {'host': read(lh, sh, fh), 'guest': read(lg, sg, fg)}
    fa1 = True; same = total = 0
    for who, d in c.items():
        if not d['copy'] or d['copy'][1] not in 'a12':
            print(f'{who}: no faction copy in S ({d["copy"]})'); fa1 = False; continue
        tc, path = d['copy']
        own_after = [x for x in d['own'] if x[0] > tc]
        gh_after = [x for x in d['ghost'] if x[0] > tc]
        eq = bool(own_after and gh_after and own_after[0][1] == gh_after[0][1])
        fa1 &= eq
        own_before = [x for x in d['own'] if x[0] <= tc]; gh_before = [x for x in d['ghost'] if x[0] <= tc]
        before_diff = sum(1 for r in d['ai'] if r[0] <= tc and r[1] != r[2])
        before_rows = sum(1 for r in d['ai'] if r[0] <= tc)
        after = [r for r in d['ai'] if r[0] > tc and r[1] >= 0 and r[2] >= 0]
        s = sum(1 for r in after if r[1] == r[2]); same += s; total += len(after)
        print(f'{who}: copy at {tc:.0f} s path {path}; factions before own {own_before[-1][1] if own_before else "-"} ghost '
              f'{gh_before[-1][1] if gh_before else "-"}; after own {own_after[0][1] if own_after else "-"} ghost '
              f'{gh_after[0][1] if gh_after else "-"} (equal {eq}); ai rows before {before_rows} differing {before_diff}; after {len(after)} equal {s}')
    fa2 = total >= 10 and same >= 0.9 * total
    h = c['host']
    fa3 = 'NA'
    if h['copy'] and len(h['nav']) >= 2:
        tc = h['copy'][0]
        pre = [x for x in h['nav'] if x[0] <= tc]; post = [x for x in h['nav'] if x[0] > tc]
        if len(pre) >= 2 and len(post) >= 1:
            rb = (pre[-1][1] - pre[0][1]) / max(1e-6, (pre[-1][0] - pre[0][0]) / 60.0)
            ra = (post[-1][1] - pre[-1][1]) / max(1e-6, (post[-1][0] - pre[-1][0]) / 60.0)
            print(f'host ai hits on the ghost: {rb:.2f}/min before, {ra:.2f}/min after')
            if rb >= 1.0:
                fa3 = ra <= 0.2 * rb
    print(f'FA1={fa1} FA2={fa2} FA3={fa3}')


if __name__ == '__main__':
    main()
