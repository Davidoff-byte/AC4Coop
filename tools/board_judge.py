"""S-board judge (tools/scenarios/S-board.ps1): phase S of a host and a guest log.
   py -3.14 tools/board_judge.py <host log> <guest log> <hostS> <hostE> <guestS> <guestE>
Prints B0..B3 and a JUDGE line (or INVALID when no ship was crippled in S). Checks as pre-registered in the scenario."""
import re
import sys

US = r'host (\d+) us'
HCRIP = re.compile(r'\[Naval\] host ship ([0-9A-F]{8}) crippled 0 -> 1 .*?' + US)
DEVON = re.compile(r'\[Board\] dev test: boarding ([0-9A-F]{8}) \(state [0-9A-F]+\) on: (\d) ' + US)
DEVOFF = re.compile(r'\[Board\] dev test: boarding ([0-9A-F]{8}) off (\d) sink (\d) ' + US)
GSTART = re.compile(r'\[Board\] guest boards ([0-9A-F]{8}) phase 1 outcome \d+ ok (\d) ' + US)
GOVER = re.compile(r'\[Board\] guest boarding over ([0-9A-F]{8}) phase 2 outcome (\d+) ok (\d) ' + US)
HRX = re.compile(r'\[Board\] guest \d+ boarding of host ship ([0-9A-F]{8}): phase (\d) outcome (\d+) applied (\d) state ([0-9A-F]+) ' + US)
HSTATE = re.compile(r'\[Board\] host ship ([0-9A-F]{8}) state ([0-9A-F]+) -> ([0-9A-F]+) ' + US)


def window(path, a, b):
    with open(path, encoding='utf-8', errors='replace') as f:
        return f.read().splitlines()[a:b]


def grab(rx, lines):
    return [m for l in lines for m in [rx.search(l)] if m]


def main():
    hp, gp, hs, he, gs, ge = sys.argv[1:7]
    hl, gl = window(hp, int(hs), int(he)), window(gp, int(gs), int(ge))
    crips = grab(HCRIP, hl)
    print(f'B0 precondition: host cripples in S: {len(crips)} {[m.group(1) for m in crips]}')
    if not crips:
        print('JUDGE INVALID (no ship crippled in S)')
        return
    res = {}
    on = [m for m in grab(DEVON, gl) if m.group(2) == '1']
    if not on:
        print('B1: the guest\'s dev test never posted a boarding start')
        res['B1'] = res['B2'] = res['B3'] = False
        print('JUDGE ' + ' '.join(f'{k}={v}' for k, v in res.items()))
        return
    sid, ton = on[0].group(1), int(on[0].group(3))
    gst = [int(m.group(3)) for m in grab(GSTART, gl) if m.group(1) == sid and m.group(2) == '1']
    hrx = [(int(m.group(2)), int(m.group(3)), m.group(4) == '1', int(m.group(5), 16), int(m.group(6))) for m in grab(HRX, hl) if m.group(1) == sid]
    h1 = [t for ph, o, ok, st, t in hrx if ph == 1]
    b1 = bool(gst) and 0 <= gst[0] - ton <= 1000000 and bool(h1) and 0 <= h1[0] - gst[0] <= 2000000
    res['B1'] = b1
    print(f'B1 start: dev start on {sid} at {ton}; the guest saw its boarding at {gst[:1]} (bar 1 s); the host got it at {h1[:1]} (bar 2 s) -> {b1}')
    h2 = [(o, ok, t) for ph, o, ok, st, t in hrx if ph == 2]
    hstates = [(int(m.group(3), 16), int(m.group(4))) for m in grab(HSTATE, hl) if m.group(1) == sid]
    t2 = h2[0][2] if h2 else 10 ** 18
    early = [(st, t) for st, t in hstates if h1 and h1[0] <= t < t2 and st & 0x06]
    res['B2'] = bool(h1) and not early
    print(f'B2 hold: the host\'s ship sank or reads sunk between the start and the outcome {len(early)} times (bar 0)')
    off = [m for m in grab(DEVOFF, gl) if m.group(1) == sid]
    gov = [(int(m.group(2)), int(m.group(4))) for m in grab(GOVER, gl) if m.group(1) == sid]
    toff = int(off[0].group(4)) if off else None
    b3 = False
    if toff is not None and gov and h2:
        o, tg = gov[0]
        ho, hok, th = h2[0]
        sunk = [t for st, t in hstates if st & 0x06 and t >= th]
        b3 = o == 4 and 0 <= tg - toff <= 4000000 and ho == 4 and hok and 0 <= th - tg <= 2000000 and bool(sunk) and sunk[0] - th <= 3000000
        print(f'B3 outcome: dev end at {toff}; the guest sent outcome {o} at {tg} (bar 4 s, outcome 4); the host applied {ho} ok {hok} at {th} (bar 2 s); '
              f'the host ship sinking/sunk at {sunk[:1]} (bar 3 s) -> {b3}')
    else:
        print(f'B3 outcome: missing lines (dev end {toff}, guest over {gov[:1]}, host over {h2[:1]})')
    res['B3'] = b3
    print('JUDGE ' + ' '.join(f'{k}={v}' for k, v in res.items()))


if __name__ == '__main__':
    main()
