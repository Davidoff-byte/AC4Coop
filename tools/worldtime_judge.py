"""S-world judge (tools/scenarios/S-world.ps1): a host and a guest log, whole.
   py -3.14 tools/worldtime_judge.py <host log> <guest log>
Prints T1, T2 and a JUDGE line. Checks as pre-registered in the scenario header."""
import re
import sys

JUMP = re.compile(r'\[ToD\] dev jump host ([-\d.]+) -> ([-\d.]+) \(read ([-\d.]+)\) ok (\d) host (\d+) us')
APPLY = re.compile(r'\[ToD\] apply host ([-\d.]+) before ([-\d.]+) after ([-\d.]+) ok (\d) age \d+ ms host (\d+) us')
STATS = re.compile(r'\[Stats\] worldtime host=0 self=([-\d.]+) hostValue=([-\d.]+) d=([-\d.]+) tx=\d+ rx=(\d+) applied=\d+ refused=\d+ host (\d+) us')


def circ(a, b):
    return (a - b + 36.0) % 24.0 - 12.0


def lines(p):
    with open(p, encoding='utf-8', errors='replace') as f:
        return f.read().splitlines()


def main():
    hl, gl = lines(sys.argv[1]), lines(sys.argv[2])
    st = [(float(m.group(1)), float(m.group(2)), float(m.group(3)), int(m.group(4)), int(m.group(5))) for l in gl for m in [STATS.search(l)] if m]
    first = next((t for s, h, d, rx, t in st if rx > 0), None)
    jumps = [(float(m.group(3)), int(m.group(5))) for l in hl for m in [JUMP.search(l)] if m and m.group(4) == '1']
    jumps = [(v, t) for v, t in jumps if first is not None and t > first]
    applies = [(float(m.group(1)), float(m.group(3)), m.group(4) == '1', int(m.group(5))) for l in gl for m in [APPLY.search(l)] if m]
    followed = 0
    for v, t in jumps:
        ok = any(a_ok and 0 <= at - t <= 3000000 and abs(circ(h, v)) <= 0.05 and abs(circ(after, v)) <= 0.05 for h, after, a_ok, at in applies)
        followed += 1 if ok else 0
        print(f'  T1 jump to {v:.3f} at host {t}: the guest took it within 3 s {ok}')
    res = {'T1': len(jumps) >= 3 and followed == len(jumps)}
    print(f'T1 follow: {followed} of {len(jumps)} host jumps (after the guest\'s first host value) taken on the guest within 3 s (bar all, >= 3)')
    held = [d for s, h, d, rx, t in st if rx > 0 and not any(0 <= t - jt <= 3000000 for v, jt in jumps)]
    within = sum(1 for d in held if abs(d) <= 0.05)
    res['T2'] = len(held) >= 20 and within >= 0.95 * len(held)
    print(f'T2 hold: the guest within 0.05 h of the host\'s last value on {within} of {len(held)} stats lines outside 3 s after a jump (bar >= 95 %, >= 20)')
    print('JUDGE ' + ' '.join(f'{k}={v}' for k, v in res.items()))


if __name__ == '__main__':
    main()
