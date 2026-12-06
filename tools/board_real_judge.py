"""S-board-real judge (pre-registered 2026-12-06, before the first run; tools/scenarios/S-board-real.ps1).

  py -3.14 tools/board_real_judge.py <rig log> <host log> <guest log> <hostP> <hostF> <guestP> <guestF>

  R0  precondition: the rig found a crippled host ship ("crippled <id>") before P (else INVALID)
  R1  real start: in P..F the host logs that ship's state gaining the Boarded bit (16): "[Board] host ship <id> state
      .. -> st" with st & 16 (the engine's own boarding sub-chart idx 49, entered by the host player's press)
  R2  crossed: the guest logs "[Board] host boarding of <id>: phase 1" within 2 s (host clock) of R1's line
  R3  hold: the guest's bound copy of <id> reads no Sinking / Sunk (state & 6) from R1 until F unless the host's ship
      read it first
Prints one line per check, "R0=.. R1=.. R2=.. R3=.." last.
"""
import re
import sys

HOST = re.compile(r'\[Board\] host ship ([0-9A-F]{8}) state ([0-9A-F]{2}) -> ([0-9A-F]{2}) host (\d+) us')
GOUT = re.compile(r'\[Board\] host boarding of ([0-9A-F]{8}): phase (\d) outcome (\d) applied (\d) .* host (\d+) us')
GB = re.compile(r'\[Board\] bound ship ([0-9A-F]{8}) state ([0-9A-F]{2}) -> ([0-9A-F]{2}) host (\d+) us')


def read(path, a, b):
    with open(path, encoding='utf-8', errors='replace') as f:
        return [ln for i, ln in enumerate(f, 1) if a <= i <= b]


def main():
    rig = open(sys.argv[1], encoding='utf-8', errors='replace').read().splitlines()
    hp, hf, gp, gf = map(int, sys.argv[4:8])
    r = {}
    m = next((re.match(r'^crippled ([0-9A-F]{8})', ln) for ln in rig if ln.startswith('crippled ')), None)
    sid = m.group(1) if m else None
    r['R0'] = sid is not None
    print(f'R0: crippled host ship {sid}')
    h = [HOST.search(ln) for ln in read(sys.argv[2], hp, hf)]
    h = [x for x in h if x and x.group(1) == sid]
    start = next((int(x.group(4)) for x in h if int(x.group(3), 16) & 16), None)
    hsink = next((int(x.group(4)) for x in h if int(x.group(3), 16) & 6), None)
    r['R1'] = start is not None
    print(f'R1: host Boarded at {start}; host states {[x.group(2) + "->" + x.group(3) for x in h]}')
    gl = read(sys.argv[3], gp, gf)
    go = [x for x in (GOUT.search(ln) for ln in gl) if x and x.group(1) == sid and x.group(2) == '1']
    gt = int(go[0].group(5)) if go else None
    r['R2'] = start is not None and gt is not None and abs(gt - start) <= 2000000
    print(f'R2: guest phase 1 at {gt} ({"%.2f s" % ((gt - start) / 1e6) if gt and start else "-"})')
    gb = [x for x in (GB.search(ln) for ln in gl) if x and x.group(1) == sid]
    gs = next((int(x.group(4)) for x in gb if start and int(x.group(4)) >= start and int(x.group(3), 16) & 6), None)
    r['R3'] = start is not None and (gs is None or (hsink is not None and hsink <= gs))
    print(f'R3: guest sink/sunk at {gs}, host at {hsink}; guest states {[x.group(2) + "->" + x.group(3) for x in gb]}')
    print(' '.join(f'{k}={v}' for k, v in r.items()))


if __name__ == '__main__':
    main()
