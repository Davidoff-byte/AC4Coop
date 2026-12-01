"""S-shipfire judge (tools/scenarios/S-shipfire.ps1; pre-registered 2026-12-01 before the first run).

usage: shipfire_judge.py <host log> <guest log> <host S line> <host F line> <guest S line> <guest F line>

Over phase S of each copy A (B = the other copy), with host-time stamps:
  F1  capture: >= 90 % of A's dev test orders ("dev test: our Jackdaw ordered to fire side k ok 1", >= 8) are followed
      within 1 s by A's own "[ShipFire] our broadside side k ... sent 1" with the same side (the fire signal detour saw
      our own ship fire)
  F2  relay: >= 90 % of A's sent broadsides (>= 8) are followed within 2 s on B by "[ShipFire] peer <A> broadside side k:
      ... ordered 1" with the same side (B ordered its ghost of A's Jackdaw to fire)
  F3  ghost fired: on B, the ghost fire signals counted over S ([Stats] shipfire ghostSignals, last minus first line in S)
      reach >= 90 % of B's orders in S (the ghost's own fire signal ran: it fired)
Reported: ghostHitsDropped (hits by a ghost applied nothing), ring drops, test failures.
Prints one line per copy and "F1=.. F2=.. F3=.." last.
"""
import re
import sys

TEST = re.compile(r'\[ShipFire\] dev test: our Jackdaw ordered to fire side (\d) ok (\d) host (\d+) us')
OWN = re.compile(r'\[ShipFire\] our broadside side (-?\d+) .* sent (\d) host (\d+) us')
ORD = re.compile(r'\[ShipFire\] peer (\d+) broadside side (-?\d+): ghost \S+ ordered (\d) \(ghost signals (\d+)\) host (\d+) us')
STATS = re.compile(r'\[Stats\] shipfire .*ghostSignals=(\d+) .*ghostHitsDropped=(\d+) ')


def read(path, a, b):
    out = dict(test=[], own=[], ord=[], stats=[])
    with open(path, encoding='utf-8', errors='replace') as f:
        for i, line in enumerate(f, 1):
            if i < a or i > b:
                continue
            m = TEST.search(line)
            if m:
                out['test'].append((int(m.group(1)), m.group(2) == '1', int(m.group(3)))); continue
            m = OWN.search(line)
            if m:
                out['own'].append((int(m.group(1)), m.group(2) == '1', int(m.group(3)))); continue
            m = ORD.search(line)
            if m:
                out['ord'].append((int(m.group(1)), int(m.group(2)), m.group(3) == '1', int(m.group(4)), int(m.group(5)))); continue
            m = STATS.search(line)
            if m:
                out['stats'].append((int(m.group(1)), int(m.group(2))))
    return out


def main():
    lh, lg = sys.argv[1], sys.argv[2]
    sh, fh, sg, fg = (int(x) for x in sys.argv[3:7])
    c = {'host': read(lh, sh, fh), 'guest': read(lg, sg, fg)}
    peer_id = {'host': 0, 'guest': 1}
    other = {'host': 'guest', 'guest': 'host'}
    f1 = f2 = f3 = True
    for a in ('host', 'guest'):
        A, B = c[a], c[other[a]]
        tests = [t for t in A['test'] if t[1]]
        cap = sum(1 for side, _, t in tests if any(o[0] == side and o[1] and t <= o[2] <= t + 1_000_000 for o in A['own']))
        sent = [o for o in A['own'] if o[1]]
        rel = sum(1 for side, _, t in sent if any(r[0] == peer_id[a] and r[1] == side and r[2] and t <= r[4] <= t + 2_000_000 for r in B['ord']))
        ok1 = len(tests) >= 8 and cap >= 0.9 * len(tests)
        ok2 = len(sent) >= 8 and rel >= 0.9 * len(sent)
        f1 &= ok1; f2 &= ok2
        print(f'{a}: tests {len(tests)} (failed {len(A["test"]) - len(tests)}), captured {cap} F1 {ok1}; sent {len(sent)}, ordered on the {other[a]} {rel} F2 {ok2}')
    for b in ('host', 'guest'):
        B = c[b]
        orders = sum(1 for r in B['ord'] if r[2])
        sig = (B['stats'][-1][0] - B['stats'][0][0]) if len(B['stats']) >= 2 else 0
        drops = B['stats'][-1][1] if B['stats'] else -1
        ok3 = orders >= 8 and sig >= 0.9 * orders
        f3 &= ok3
        print(f'{b}: ghost orders {orders}, ghost fire signals over S {sig} F3 {ok3}; ghost hits dropped (total) {drops}')
    print(f'F1={f1} F2={f2} F3={f3}')


if __name__ == '__main__':
    main()
