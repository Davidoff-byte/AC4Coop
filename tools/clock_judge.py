"""S-clock judge (docs/v2/evidence/two-machine.md, amendment 3; pre-registered 2026-12-06 before the runs).
   py -3.14 tools/clock_judge.py <host log> <guest log> control|fix
Sums the how hold/lin/spl/step/ext samples of each side's "[Stats] avatar peer=<partner>" lines (guest: peer 0, host:
peer 1), and reads the guest's first pose / puppet spawned / host clock synced lines.
  control: VALID iff the guest has a first pose, no "puppet of peer 0 spawned" and ext == all of its samples (> 0)
  fix:     S1 the guest logs "[Net] host clock synced"; H1 / G1 lin + spl >= 50 % of the host's / guest's samples"""
import re
import sys

HOW = re.compile(r'\[Stats\] avatar peer=(\d+) .*?how hold/lin/spl/step/ext=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)')


def read(p):
    return open(p, encoding='utf-8', errors='replace').read().splitlines()


def how(ls, peer):
    s = [0] * 5
    for l in ls:
        m = HOW.search(l)
        if m and int(m.group(1)) == peer:
            for i in range(5):
                s[i] += int(m.group(i + 2))
    return s


def main():
    hl, gl, mode = read(sys.argv[1]), read(sys.argv[2]), sys.argv[3]
    g, h = how(gl, 0), how(hl, 1)
    first = any('[Avatar] first pose from peer 0' in l for l in gl)
    spawned = sum('[Avatar] puppet of peer 0 spawned' in l for l in gl)
    synced = [l.strip() for l in gl if '[Net] host clock synced' in l]
    steps = [l.strip() for l in gl if '[Net] host time stepped back' in l]
    print(f'guest how hold/lin/spl/step/ext {"/".join(map(str, g))}; host how {"/".join(map(str, h))}')
    print(f'guest: first pose {first}, puppet spawned {spawned}, host clock synced {len(synced)}, stepped back {len(steps)}')
    for l in (synced + steps)[:4]:
        print('  ' + l)
    if mode == 'control':
        valid = first and spawned == 0 and sum(g) > 0 and g[4] == sum(g)
        print(f'control VALID={valid}')
        return
    frac = lambda s: (s[1] + s[2]) / sum(s) if sum(s) else 0.0
    r = {'S1': bool(synced), 'H1': frac(h) >= 0.5, 'G1': frac(g) >= 0.5}
    print(f'lin+spl host {frac(h):.3f} guest {frac(g):.3f}')
    print(' '.join(f'{k}={v}' for k, v in r.items()))


if __name__ == '__main__':
    main()
