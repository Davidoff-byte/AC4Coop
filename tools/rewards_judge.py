"""S-rewards judge (tools/scenarios/S-rewards.ps1): phase S of a host and a guest log.
   py -3.14 tools/rewards_judge.py <host log> <guest log> <hostS> <hostE> <guestS> <guestE>
Prints G1..G4, P1, P2, D and a JUDGE line. Checks as pre-registered in the scenario header. Eligibility is derived from
each copy's own hit lines (never from the module's verdict)."""
import re
import sys

WIN = 180_000_000          # SharedRewardsWindowSec 180 (the scenario's ini)
GUARD_IN, GUARD_OUT = 1_000_000, 1_000_000
US = r'host (\d+) us'
GATE = re.compile(r'\[Rewards\] gate (supply|survivors) ship ([0-9A-F]{8}) att (\w+) peer (-?\d+) our hit (none|\d+ ms ago) swapped (\d) '
                  r'rolled (\d) roll ([-\d.]+) p ([-\d.]+) ' + US)
HOSTHIT = re.compile(r'\[Rewards\] dev host hit ship ([0-9A-F]{8}) \(target #\d+\) hull \S+ ok 1 ' + US)
GUESTHIT = re.compile(r'\[Naval\] hit relayed to the host: peer \d+ ship ([0-9A-F]{8}) .*? ok 1 ' + US)
DECIDE = re.compile(r'\[Rewards\] plunder from peer (\d+) seq (\d+) ship ([0-9A-F]{8}) test (\d): eligible (\d) \(our hit [^)]*\)(.*?)' + US)
GRANT = re.compile(r'type (\d+) count (\d+) granted (\d) before (\d+) after (\d+) read (\d)')
# amendment 1 (2026-12-05, after run 1): the give lands after its call; the module reads the count again until it moves
# (up to 3 s) and logs it, so the count check uses that line (same rule: the count rose by exactly count)
LANDED = re.compile(r'\[Rewards\] plunder from peer (\d+) seq (\d+) landed (\d): type (\d+) count (\d+) before (\d+) now (\d+) read (\d)')
DUP = re.compile(r'\[Rewards\] plunder from peer (\d+) seq (\d+) ship ([0-9A-F]{8}): a duplicate, not applied')
SENT = re.compile(r'\[Rewards\] plunder (.*?) ship ([0-9A-F]{8}) seq (\d+) test (\d) items(.*?) sent (\d) of (\d) ' + US)
SELFID = re.compile(r'\[Net\] .*?\b(?:self|id) (\d+)')
DEVTGT = re.compile(r'\[Rewards\] dev target ([0-9A-F]{8}) #(\d+) host hits (\d)')


def window(path, a, b):
    with open(path, encoding='utf-8', errors='replace') as f:
        return f.read().splitlines()[a:b]


def grab(rx, lines):
    return [m for l in lines for m in [rx.search(l)] if m]


def expect(hits, ship, t):
    """True eligible, False not eligible, None ambiguous (a hit near a window edge)."""
    ts = hits.get(ship, [])
    if any(t - WIN + GUARD_IN <= h <= t - 100_000 for h in ts):
        return True
    if not any(t - WIN - GUARD_OUT <= h <= t + 500_000 for h in ts):
        return False
    return None


def main():
    hp, gp, hs, he, gs, ge = sys.argv[1:7]
    hl, gl = window(hp, int(hs), int(he)), window(gp, int(gs), int(ge))
    # hits from the whole log before E (a hit just before S still counts for a decision in S)
    hall, gall = window(hp, 0, int(he)), window(gp, 0, int(ge))
    hhits, ghits = {}, {}
    for m in grab(HOSTHIT, hall):
        hhits.setdefault(m.group(1), []).append(int(m.group(2)))
    for m in grab(GUESTHIT, gall):
        ghits.setdefault(m.group(1), []).append(int(m.group(2)))
    print(f'hits: host {sum(map(len, hhits.values()))} on {len(hhits)} ship(s), guest {sum(map(len, ghits.values()))} on {len(ghits)} ship(s); '
          f'host targets seen {len(grab(DEVTGT, hl))}')
    res = {}
    # G1 / G2: the host's supply gates with a ghost attacker, split by the host's own hits
    eng = ctl = amb = 0
    g1bad = g2bad = 0
    gates = {'host': grab(GATE, hl), 'guest': grab(GATE, gl)}
    for m in gates['host']:
        kind, ship, att, sw, ro, t = m.group(1), m.group(2), m.group(3), int(m.group(6)), int(m.group(7)), int(m.group(10))
        if kind != 'supply' or att != 'ghost':
            continue
        e = expect(hhits, ship, t)
        if e is None:
            amb += 1
            print(f'  gate {ship} at {t}: ambiguous (a host hit near the window edge), swapped {sw} rolled {ro}')
        elif e:
            eng += 1
            ok = sw == 1 and ro == 1
            g1bad += 0 if ok else 1
            print(f'  G1 gate {ship} at {t}: host hit it, swapped {sw} rolled {ro} roll {m.group(8)} p {m.group(9)} -> {ok}')
        else:
            ctl += 1
            ok = sw == 0 and ro == 0
            g2bad += 0 if ok else 1
            print(f'  G2 gate {ship} at {t}: host never hit it, swapped {sw} rolled {ro} -> {ok}')
    res['G1'] = eng >= 2 and g1bad == 0
    res['G2'] = ctl >= 1 and g2bad == 0
    print(f'G1 engaged arm: {eng - g1bad} of {eng} host supply gates (ghost attacker, host hit) swapped and rolled (bar all, >= 2)')
    print(f'G2 control arm: {ctl - g2bad} of {ctl} host supply gates (ghost attacker, no host hit) left as they were (bar all, >= 1); ambiguous {amb}')
    # G3: only ghosts are ever swapped
    g3bad = sum(1 for side in gates.values() for m in side if m.group(3) != 'ghost' and m.group(6) == '1')
    res['G3'] = g3bad == 0
    for side, ms in gates.items():
        by = {}
        for m in ms:
            by[(m.group(1), m.group(3))] = by.get((m.group(1), m.group(3)), 0) + 1
        print(f'  reported {side} gates by (kind, attacker): {by}; drops (roll < p) {sum(1 for m in ms if m.group(7) == "1" and float(m.group(8)) < float(m.group(9)))}')
    print(f'G3 only ghosts: {g3bad} gate line(s) with another attacker swapped (bar 0)')
    # G4: one gate line per (ship, kind) per copy
    g4bad = 0
    for side, ms in gates.items():
        seen = {}
        for m in ms:
            seen[(m.group(1), m.group(2))] = seen.get((m.group(1), m.group(2)), 0) + 1
        g4bad += sum(1 for v in seen.values() if v > 1)
    res['G4'] = g4bad == 0
    print(f'G4 once: {g4bad} (ship, kind) gate(s) entered twice on one copy (bar 0)')

    # P1 / P2: decisions against the receiver's own hits; grants by the engine's count before / after
    def plunder(lines, hits, name, need_not, land):
        dec = grab(DECIDE, lines)
        good = bad = granted = notel = ambig = 0
        decided = {}
        for m in dec:
            peer, seq, ship, el, rest, t = m.group(1), m.group(2), m.group(3), int(m.group(5)), m.group(6), int(m.group(7))
            decided[(peer, seq)] = decided.get((peer, seq), 0) + 1
            e = expect(hits, ship, t)
            g = GRANT.search(rest)
            if e is None:
                ambig += 1
                continue
            ok = (el == 1) == e
            if el == 1:
                ld = land.get((peer, seq, g.group(1) if g else None))
                ok = (ok and g is not None and g.group(3) == '1' and ld is not None and ld.group(3) == '1' and ld.group(8) == '1'
                      and ld.group(5) == g.group(2) and int(ld.group(7)) - int(ld.group(6)) == int(g.group(2)))
                if ok:
                    granted += 1
            else:
                notel += 1 if ok else 0
            if ok:
                good += 1
            else:
                bad += 1
                ld = land.get((peer, seq, g.group(1) if g else None))
                print(f'  {name} mismatch: peer {peer} seq {seq} ship {ship} at {t}: eligible {el}, expected {e}, grant {g.group(0) if g else None}, '
                      f'landed {ld.group(0) if ld else None}')
        okp = bad == 0 and granted >= (2 if need_not else 1) and (notel >= 1 if need_not else True)
        print(f'{name}: {good} of {good + bad} decisions match the receiver\'s own hits; granted and landed with the engine count +count {granted}; '
              f'not eligible {notel}; ambiguous {ambig} (bar 0 mismatches, granted >= {2 if need_not else 1}{", not eligible >= 1" if need_not else ""})')
        return okp, decided
    # landing lines from the whole log (a grant decided at the end of S lands up to 3 s later)
    gland = {(m.group(1), m.group(2), m.group(4)): m for m in grab(LANDED, window(gp, 0, None))}
    hland = {(m.group(1), m.group(2), m.group(4)): m for m in grab(LANDED, window(hp, 0, None))}
    res['P1'], gdec = plunder(gl, ghits, 'P1 host -> guest', True, gland)
    res['P2'], hdec = plunder(hl, hhits, 'P2 guest -> host', False, hland)
    # D: each test plunder sent twice in S -> one decision and one duplicate on the receiver (its lines up to E: a plunder
    # sent at the end of S is decided a moment later)
    gdec, hdec = {}, {}
    for m in grab(DECIDE, gall):
        gdec[(m.group(1), m.group(2))] = gdec.get((m.group(1), m.group(2)), 0) + 1
    for m in grab(DECIDE, hall):
        hdec[(m.group(1), m.group(2))] = hdec.get((m.group(1), m.group(2)), 0) + 1
    dups = {'host': {(m.group(1), m.group(2)) for m in grab(DUP, hall)}, 'guest': {(m.group(1), m.group(2)) for m in grab(DUP, gall)}}
    dupc = {'host': grab(DUP, hall), 'guest': grab(DUP, gall)}
    checked = dbad = 0
    for sender, recv, dec, sid in (('host', 'guest', gdec, None), ('guest', 'host', hdec, None)):
        lines = hl if sender == 'host' else gl
        for m in grab(SENT, lines):
            if m.group(4) != '1' or m.group(6) != '2':
                continue
            seq = m.group(3)
            keys = [k for k in dec if k[1] == seq]
            dk = [k for k in dups[recv] if k[1] == seq]
            ndup = sum(1 for x in dupc[recv] if x.group(2) == seq)
            checked += 1
            if len(keys) != 1 or dec[keys[0]] != 1 or len(dk) != 1 or ndup != 1:
                dbad += 1
                print(f'  D {sender} seq {seq}: decisions {[dec[k] for k in keys]} duplicates {ndup}')
    res['D'] = checked >= 3 and dbad == 0
    print(f'D dedup: {checked - dbad} of {checked} test plunders sent twice decided once and dropped once (bar all, >= 3)')
    print('JUDGE ' + ' '.join(f'{k}={v}' for k, v in res.items()))


if __name__ == '__main__':
    main()
