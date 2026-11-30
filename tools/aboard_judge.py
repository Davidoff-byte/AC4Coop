"""S-sea-aboard judge (tools/scenarios/S-sea-aboard.ps1): phases S and F..E of a host and a guest log.
   py -3.14 tools/aboard_judge.py <host log> <guest log> <hS> <hF> <hE> <gS> <gF> <gE> <delayMs>
Prints P1..P4, D, K, SA, H, R and a JUDGE line. Checks as pre-registered in the scenario header."""
import re
import sys

sys.path.insert(0, __file__.rsplit('\\', 1)[0].rsplit('/', 1)[0])
import peership_judge as pj  # noqa: E402

ABOARD = re.compile(r'\[Stats\] peership-aboard deck mode=(\d+) frames=(\d+) over5=(\d+) drawn=(\d+) .*? owner=(\d+) fallback=(\d+) \| '
                    r'selfDeck frames=(\d+) over5=(\d+) aboard=(-?\d+) \| sails self=(-?\d+) ghost=(-?\d+) target=(-?\d+) applies=(\d+) '
                    r'held=(\d+) of (\d+) writes=(\d+) \| captain self=(-?\d+) ghost=(-?\d+) \| water apply=(\d+) applied=(\d+) skip=(\d+) '
                    r'ownMean=([-\d.]+) ownN=(\d+) qdiff=([-\d.]+)')
XY = re.compile(r'\| xy frames=(\d+) over15=(\d+)')
WATER = re.compile(r'\[Stats\] peership-water (own|ghost|raw) n=(\d+) sum=([-\d.]+) hist=([\d,]+)')
SAILSELF = re.compile(r'\[PeerShip\] sail self (-?\d+) \(was (-?\d+)\) speed [-\d.]+ host (\d+) us')
SAILGHOST = re.compile(r'\[PeerShip\] sail ghost (\d+) (-?\d+) -> (-?\d+) \(read back (-?\d+)(, \w+)?\) host (\d+) us')
WEATHER = re.compile(r'\[Stats\] weather host=(\d) .*?\| self cur=(-?\d+) goal=(-?\d+) .*?\| host cur=(-?\d+) goal=(-?\d+) .*? host (\d+) us')
CYCLE = re.compile(r'\[Weather\] dev cycle: host requests preset (\d+) \(cur -?\d+ goal -?\d+\) ok (\d) host (\d+) us')
REQ = re.compile(r'\[Weather\] request preset (\d+) .*? host (\d+) us')
BIN = 0.05


def lines(path, a, b):
    return pj.window(path, a, b)


def aboard(ls):
    out = []
    for l in ls:
        m = ABOARD.search(l)
        if m:
            out.append([float(x) if '.' in x else int(x) for x in m.groups()])
    return out


def hists(ls, name):
    out = []
    for l in ls:
        m = WATER.search(l)
        if m and m.group(1) == name:
            out.append([int(x) for x in m.group(4).split(',')])
    return out


def p95(first, last):
    d = [b - a for a, b in zip(first, last)]
    n = sum(d)
    if n <= 0:
        return None, 0
    want, acc = 0.95 * n, 0
    for k, c in enumerate(d):
        acc += c
        if acc >= want:
            return (k + 1) * BIN, n   # upper edge of the bin
    return len(d) * BIN, n


def p4xy(hl, gl, delay):
    gt, ht = pj.tracks(gl, 'ghost'), pj.tracks(hl, 'self')
    e2, e3 = [], []
    for (t, x, y, z) in gt:
        h = pj.at(ht, t - int(delay) * 1000)
        if h:
            e2.append(((x - h[0]) ** 2 + (y - h[1]) ** 2) ** 0.5)
            e3.append(((x - h[0]) ** 2 + (y - h[1]) ** 2 + (z - h[2]) ** 2) ** 0.5)
    m2 = sum(e2) / len(e2) if e2 else 1e9
    m3 = sum(e3) / len(e3) if e3 else 1e9
    return m2, m3, len(e2)


def sails(sender, receiver, rname, delay):
    """Every SailState change of the sender's own ship in S reaches the receiver's ghost of it within delay + 2 s, and the
    receiver's own ship does not change within 3 s of it (no tie)."""
    ch = [(int(m.group(3)), int(m.group(1))) for l in sender for m in [SAILSELF.search(l)] if m and int(m.group(2)) >= 0 and int(m.group(1)) >= 0]
    ap = [(int(m.group(6)), int(m.group(3)), int(m.group(4))) for l in receiver for m in [SAILGHOST.search(l)] if m]
    own = [int(m.group(3)) for l in receiver for m in [SAILSELF.search(l)] if m and int(m.group(2)) >= 0]
    hit, miss, ties = 0, [], 0
    for (t, s) in ch:
        ok = any(t <= ta <= t + (delay + 2000) * 1000 and want == s and back == s for (ta, want, back) in ap)
        if ok:
            hit += 1
        else:
            miss.append((t, s))
        ties += sum(1 for to in own if abs(to - t) <= 3000000)
    print(f'SA {rname}: sender changes {len(ch)} {[s for _, s in ch]}, reached the ghost {hit}, missed {miss}, '
          f'receiver applies {len(ap)} (fights {sum(1 for l in receiver if ", fight)" in l and "sail ghost" in l)}), ties {ties}')
    if not ch:
        return None
    return hit == len(ch) and ties == 0


def main():
    hp, gp, hs, hf, he, gs, gf, ge, delay = sys.argv[1:10]
    hs, hf, he, gs, gf, ge, delay = int(hs), int(hf), int(he), int(gs), int(gf), int(ge), int(delay)
    hl, gl = lines(hp, hs, hf), lines(gp, gs, gf)
    res = {}
    # P1..P3 as S-sea-ghost (tools/peership_judge.py), P4 on x, y (the water drive owns z), 3D reported
    hst, gst = pj.stats(hl), pj.stats(gl)
    if len(hst) < 2 or len(gst) < 2:
        print(f'P0: too few stats lines (host {len(hst)}, guest {len(gst)})')
        print('JUDGE P1=False P2=False P3=False P4=False D=False K=False SA=False R=False'); return
    def in_range(ls):   # amendment 4: P1 counts the lines with the partner within 1000 m (the ghost's build range)
        out = []
        for l in ls:
            if '[Stats] peership tx' not in l:
                continue
            m = re.search(r'ghost=([0-9A-Fa-f]+) .*\| dist=(-?\d+)', l)
            if m and 0 <= int(m.group(2)) <= 1000:
                out.append(int(m.group(1), 16) != 0)
        return out
    rh, rg = in_range(hl), in_range(gl)
    p1h = sum(rh) / len(rh) if rh else 0.0; p1g = sum(rg) / len(rg) if rg else 0.0
    res['P1'] = p1h >= 0.9 and p1g >= 0.9 and len(rh) >= 0.5 * len(hst) and len(rg) >= 0.5 * len(gst)
    print(f'P1: ghost present on {p1g:.2f} of {len(rg)} guest lines in range, {p1h:.2f} of {len(rh)} host lines in range '
          f'(bar 0.90 each; in range on >= half of the {len(gst)} / {len(hst)} lines)')
    df, do = gst[-1]['frames'] - gst[0]['frames'], gst[-1]['over'] - gst[0]['over']
    sf, so = hst[-1]['sframes'] - hst[0]['sframes'], hst[-1]['sover'] - hst[0]['sover']
    gj = 100.0 * do / df if df else 100.0; sj = 100.0 * so / sf if sf else 0.0
    gsf, gso = gst[-1]['sframes'] - gst[0]['sframes'], gst[-1]['sover'] - gst[0]['sover']
    gsj = 100.0 * gso / gsf if gsf else 0.0
    res['P2'] = df > 0 and gj <= max(1.0, sj, gsj)   # amendment 3: the guest's own Jackdaw too (the ghost's height is its water)
    print(f'P2: guest ghost {do} of {df} frames over 15 m/s^2 ({gj:.2f} %); host own Jackdaw {so} of {sf} ({sj:.2f} %); '
          f'guest own Jackdaw {gso} of {gsf} ({gsj:.2f} %); bar max(1 %, host own, guest own)')
    xy = [(int(m.group(1)), int(m.group(2))) for l in gl for m in [XY.search(l)] if m and '[Stats] peership tx' in l]
    if len(xy) >= 2:
        fx, ox = xy[-1][0] - xy[0][0], xy[-1][1] - xy[0][1]
        print(f'P2 (reported): guest ghost on x, y only {ox} of {fx} ({100.0 * ox / fx if fx else 0:.2f} %)')
    pops = gst[-1]['pops'] - gst[0]['pops']
    res['P3'] = pops == 0
    print(f'P3: guest ghost steps over 1 m between frames in S: {pops}')
    gaps = [int(m.group(1)) for l in gl for m in [re.search(r'popsGap=(\d+)', l)] if m and '[Stats] peership tx' in l]
    if len(gaps) >= 2:
        print(f'P3 (reported): steps over 1 m across a measurement gap (> 42 ms, not between frames): {gaps[-1] - gaps[0]}')
    m2, m3, n = p4xy(hl, gl, delay)
    res['P4'] = n >= 100 and m2 <= 1.0
    print(f'P4: ghost vs host Jackdaw at t - {delay} ms: mean x,y {m2:.2f} m (3D {m3:.2f} m) over {n} pairs (bar x,y mean 1.0 m, >= 100 pairs)')
    # D: the partner's body on the ghost's deck, both copies (each player at its own helm all of S)
    dok = True
    for name, ls in (('guest', gl), ('host', hl)):
        a = aboard(ls)
        st = pj.stats(ls)
        if len(a) < 2 or len(st) < 2:
            print(f'D {name}: too few lines'); dok = False; continue
        fr, ov, dr = a[-1][1] - a[0][1], a[-1][2] - a[0][2], a[-1][3] - a[0][3]
        own, fb = a[-1][4] - a[0][4], a[-1][5] - a[0][5]
        sfr, sov = a[-1][6] - a[0][6], a[-1][7] - a[0][7]
        ws = [int(m.group(1)) for l in ls for m in [re.search(r'\[Stats\] peership tx.*? writes=(\d+)', l)] if m]
        writes = ws[-1] - ws[0] if len(ws) >= 2 else 0
        rate = 100.0 * ov / fr if fr else 100.0
        drawn = dr / writes if writes else 0.0
        ok = fr > 0 and rate <= 2.0 and drawn >= 0.9 and a[-1][0] == 1
        dok = dok and ok
        print(f'D {name}: deck mode {a[-1][0]}, slip > 5 cm on {ov} of {fr} frames ({rate:.2f} %, bar 2 %); drawn on deck {dr} of {writes} ghost writes '
              f'({drawn:.2f}, bar 0.90); ghost written by the body\'s own update {own}, by the tick after a missed plan {fb}; '
              f'sender control: own deck pose steps > 5 cm {sov} of {sfr}')
    res['D'] = dok
    # K: keel as drawn vs our own Jackdaw (same class), both copies
    kok = True
    for name, ls in (('guest', gl), ('host', hl)):
        ho, hg, hr = hists(ls, 'own'), hists(ls, 'ghost'), hists(ls, 'raw')
        if len(ho) < 2 or len(hg) < 2:
            print(f'K {name}: too few water lines'); kok = False; continue
        po, no = p95(ho[0], ho[-1]); pg, ng = p95(hg[0], hg[-1]); pr, nr = p95(hr[0], hr[-1]) if len(hr) >= 2 else (None, 0)
        bar = max(0.5, po or 0.0)
        ok = pg is not None and no > 0 and pg <= bar
        kok = kok and ok
        print(f'K {name}: ghost keel |rel - own mean| p95 {pg} m over {ng}; own Jackdaw p95 {po} m over {no}; bar max(0.5, own) = {bar:.2f}; '
              f'without the water drive (host z) p95 {pr} m over {nr}')
    res['K'] = kok
    # SA: sails both ways
    a = sails(hl, gl, 'host -> guest', delay)
    b = sails(gl, hl, 'guest -> host', delay)
    held_ok = True
    for name, ls in (('guest', gl), ('host', hl)):
        ab = aboard(ls)
        if len(ab) < 2:
            held_ok = False; continue
        hd, of = ab[-1][13] - ab[0][13], ab[-1][14] - ab[0][14]
        share = hd / of if of else 0.0
        held_ok = held_ok and of > 0 and share >= 0.95
        print(f'SA {name}: the written RequestedState still there at the next tick on {hd} of {of} frames ({share:.3f}, bar 0.95)')
    res['SA'] = (a is True and b is True and held_ok) if (a is not None and b is not None) else None
    # H: helm, report only
    for name, ls in (('guest', gl), ('host', hl)):
        ab = aboard(ls)
        if ab:
            print(f'H {name}: captain self {ab[-1][16]} ghost {ab[-1][17]}; sails self {ab[-1][9]} ghost {ab[-1][10]}; '
                  f'water query |ours - the ghost component| mean {ab[-1][23]} m; own draft {ab[-1][21]} m')
    # R: after the fast travels, each copy has its ghost again on its last stats line before E
    rok = True
    for name, p, f, e in (('guest', gp, gf, ge), ('host', hp, hf, he)):
        st = pj.stats(lines(p, f, e))
        if not st:
            print(f'R {name}: no stats lines in F..E'); rok = False; continue
        lost = re.findall(r'lost=(\d+)', ' '.join(l for l in lines(p, f, e) if '[Stats] peership tx' in l))
        ok = st[-1]['ghost'] != 0
        rok = rok and ok
        print(f'R {name}: ghost on the last line {ok}; builds {st[0]["builds"]} -> {st[-1]["builds"]}; lost {lost[0] if lost else "?"} -> {lost[-1] if lost else "?"}')
    res['R'] = rok
    # W (S-sea-soak, amendment 6): the guest's weather follows the host's. Judged only when sync/weather ran (its lines).
    wl = [m for l in gl for m in [WEATHER.search(l)] if m and m.group(1) == '0']
    changes = [(int(m.group(3)), int(m.group(1))) for l in hl for m in [CYCLE.search(l)] if m and m.group(2) == '1']   # (host us, preset)
    if wl:
        quiet = [m for m in wl if not any(0 <= int(m.group(6)) - t <= 120000000 for t, _ in changes)]
        same = sum(1 for m in quiet if m.group(2) == m.group(4))
        share = same / len(quiet) if quiet else 0.0
        reqs = [(int(m.group(2)), int(m.group(1))) for l in gl for m in [REQ.search(l)] if m]
        followed = sum(1 for t, p in changes if any(rp == p and t <= rt <= t + 10000000 for rt, rp in reqs))
        res['W'] = share >= 0.9 and len(changes) >= 1 and followed == len(changes)
        print(f'W: guest preset = host preset on {same} of {len(quiet)} weather lines outside 120 s after a host change ({share:.2f}, bar 0.90); '
              f'host changes {len(changes)}, the guest requested the same preset within 10 s for {followed}')
    print('JUDGE ' + ' '.join(f'{k}={v}' for k, v in res.items()))


if __name__ == '__main__':
    main()
