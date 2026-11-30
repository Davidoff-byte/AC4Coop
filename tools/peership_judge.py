"""S-sea-ghost judge (tools/scenarios/S-sea-ghost.ps1): phase S of a host and a guest log.
   py -3.14 tools/peership_judge.py <host log> <guest log> <hostS> <hostE> <guestS> <guestE> <delayMs>
Prints P1..P4 and a JUDGE line. Checks as pre-registered in the scenario header."""
import re
import sys

STATS = re.compile(r'\[Stats\] peership tx=(\d+) rx=(\d+) ghost=([0-9A-Fa-f]+) .*? builds=(\d+) .*?\| jitter frames=(\d+) over15=(\d+) '
                   r'\([\d.]+%\) pops=(\d+) \| self frames=(\d+) over15=(\d+)')
TRACK = re.compile(r'\[PeerShip\] track (self|ghost \d+) pos ([-\d.]+) ([-\d.]+) ([-\d.]+) host (\d+) us')


def window(path, a, b):
    with open(path, encoding='utf-8', errors='replace') as f:
        lines = f.read().splitlines()
    return lines[a:b]


def stats(lines):
    out = []
    for l in lines:
        m = STATS.search(l)
        if m:
            out.append(dict(ghost=int(m.group(3), 16), builds=int(m.group(4)), frames=int(m.group(5)), over=int(m.group(6)),
                            pops=int(m.group(7)), sframes=int(m.group(8)), sover=int(m.group(9))))
    return out


def tracks(lines, who):
    out = []
    for l in lines:
        m = TRACK.search(l)
        if m and m.group(1).startswith(who):
            out.append((int(m.group(5)), float(m.group(2)), float(m.group(3)), float(m.group(4))))
    return sorted(out)


def at(tr, t):
    for i in range(1, len(tr)):
        if tr[i - 1][0] <= t <= tr[i][0]:
            t0, t1 = tr[i - 1][0], tr[i][0]
            f = 0.0 if t1 == t0 else (t - t0) / (t1 - t0)
            return tuple(tr[i - 1][k] + (tr[i][k] - tr[i - 1][k]) * f for k in (1, 2, 3))
    return None


def main():
    hp, gp, hs, he, gs, ge, delay = sys.argv[1:8]
    hl, gl = window(hp, int(hs), int(he)), window(gp, int(gs), int(ge))
    hst, gst = stats(hl), stats(gl)
    if len(hst) < 2 or len(gst) < 2:
        print(f'P0: too few stats lines (host {len(hst)}, guest {len(gst)})'); print('JUDGE P1=False P2=False P3=False P4=False'); return
    p1h = sum(1 for s in hst if s['ghost']) / len(hst); p1g = sum(1 for s in gst if s['ghost']) / len(gst)
    p1 = p1h >= 0.9 and p1g >= 0.9
    print(f'P1: ghost present on {p1g:.2f} of guest lines, {p1h:.2f} of host lines (bar 0.90 each); builds guest {gst[-1]["builds"]} host {hst[-1]["builds"]}')
    df, do = gst[-1]['frames'] - gst[0]['frames'], gst[-1]['over'] - gst[0]['over']
    sf, so = hst[-1]['sframes'] - hst[0]['sframes'], hst[-1]['sover'] - hst[0]['sover']
    gj = 100.0 * do / df if df else 100.0
    sj = 100.0 * so / sf if sf else 0.0
    p2 = df > 0 and gj <= max(1.0, sj)
    print(f'P2: guest ghost {do} of {df} frames over 15 m/s^2 ({gj:.2f} %); host own Jackdaw {so} of {sf} ({sj:.2f} %); bar max(1 %, host own)')
    pops = gst[-1]['pops'] - gst[0]['pops']
    p3 = pops == 0
    print(f'P3: guest ghost steps over 1 m in S: {pops}')
    gt, ht = tracks(gl, 'ghost'), tracks(hl, 'self')
    errs = []
    for (t, x, y, z) in gt:
        h = at(ht, t - int(delay) * 1000)
        if h:
            errs.append(((x - h[0]) ** 2 + (y - h[1]) ** 2 + (z - h[2]) ** 2) ** 0.5)
    mean = sum(errs) / len(errs) if errs else 1e9
    errs.sort()
    p95 = errs[int(0.95 * (len(errs) - 1))] if errs else 1e9
    p4 = len(errs) >= 100 and mean <= 1.0
    print(f'P4: ghost vs host Jackdaw at t - {delay} ms: mean {mean:.2f} m, p95 {p95:.2f} m over {len(errs)} pairs (bar mean 1.0 m, >= 100 pairs)')
    print(f'JUDGE P1={p1} P2={p2} P3={p3} P4={p4}')


if __name__ == '__main__':
    main()
