"""S-forts judge (tools/scenarios/S-forts.ps1; pre-registered 2026-12-01 before the first run).

usage: forts_judge.py <host log> <guest log> <host S line> <host F line> <guest S line> <guest F line>

Over phase S of each copy (host-time stamps "host <us> us" on every line):
  V   at the fort: both copies log a census fort (its FortTowerManager: "[Fort] fort .. at x y z") within 5 m of the same
      position, and >= 1 tracked tower ("[Fort] track tower at ..")
  T1  capture: >= 90 % of the host's dev test hits with ok 1 (>= 8) are followed within 1 s by the host's own
      "[Fort] hit sent" with the same volley (the tower handler detour saw the host's own hit)
  T2  replay: >= 90 % of the host's sent hits (>= 8) are followed within 2 s on the guest by "[Fort] hit replayed from
      peer 0: .. volley <same> ok 1"
  T3  health: at each copy's last track sample in S, every tower tracked on both copies (matched by position <= 2 m)
      has |health(host) - health(guest)| <= 1 % of its max, and >= 1 of them was hit (health < max) on both
  T4  destroyed: each copy's last census line in S for that fort has destroyed 1 (FortTowerManager +0x83 FortIsDestroyed),
      and its last track sample of every matched tower says disabled 1
  N0  control: on the guest, every track sample from the start of its log to its first replay (>= 1 sample) has health
      = max (+-1 %): its towers do not lose health without a replayed hit
Reported: towers tracked, hits, replays failed, noGhost, the fort's detection ranges.
Prints one line per check and "V=.. T1=.. T2=.. T3=.. T4=.. N0=.." last.
"""
import math
import re
import sys

F = r'(-?[\d.]+)'
TEST = re.compile(r'\[Fort\] dev test hit on tower \S+ at ' + F + ' ' + F + ' ' + F + r' \(health ' + F + ' / ' + F + r'\) volley ([0-9A-F]+) ok (\d) host (\d+) us')
SENT = re.compile(r'\[Fort\] hit sent: tower at ' + F + ' ' + F + ' ' + F + ' damage ' + F + r' ammo \d+ volley ([0-9A-F]+) ok (\d) host (\d+) us')
REPL = re.compile(r'\[Fort\] hit replayed from peer (\d+): tower at ' + F + ' ' + F + ' ' + F + ' damage ' + F + r' volley ([0-9A-F]+)(?: attacker \S+ waited \d+ ms)? ok (\d) health before ' + F + r' host (\d+) us')
FORT = re.compile(r'\[Fort\] fort (\S+) at ' + F + ' ' + F + ' ' + F + ' range ' + F + r' towers (\d+) inRange (\d) destroyed (\d) target (\d+)(?: friendly -?\d+)? playerHits (\d+) playerDamage ' + F + r' naval \S+ remaining (-?\d+) host (\d+) us')
TRACK = re.compile(r'\[Fort\] track tower at ' + F + ' ' + F + ' ' + F + ' health ' + F + ' / ' + F + ' min ' + F + r' disabled (\d) host (\d+) us')
STATS = re.compile(r'\[Stats\] forts .*replayFail=(\d+) noGhost=(\d+) ')


def read(path, a, b):
    o = dict(test=[], sent=[], repl=[], fort=[], track=[], stats=[])
    with open(path, encoding='utf-8', errors='replace') as f:
        for i, line in enumerate(f, 1):
            if i < a or i > b:
                continue
            m = TEST.search(line)
            if m:
                o['test'].append(dict(pos=tuple(map(float, m.group(1, 2, 3))), volley=m.group(6), ok=m.group(7) == '1', t=int(m.group(8)))); continue
            m = SENT.search(line)
            if m:
                o['sent'].append(dict(pos=tuple(map(float, m.group(1, 2, 3))), volley=m.group(5), ok=m.group(6) == '1', t=int(m.group(7)))); continue
            m = REPL.search(line)
            if m:
                o['repl'].append(dict(pos=tuple(map(float, m.group(2, 3, 4))), volley=m.group(6), ok=m.group(7) == '1', t=int(m.group(9)))); continue
            m = FORT.search(line)
            if m:
                o['fort'].append(dict(pos=tuple(map(float, m.group(2, 3, 4))), range=float(m.group(5)), towers=int(m.group(6)),
                                      inRange=m.group(7) == '1', destroyed=m.group(8) == '1', t=int(m.group(13)))); continue
            m = TRACK.search(line)
            if m:
                o['track'].append(dict(pos=tuple(map(float, m.group(1, 2, 3))), hp=float(m.group(4)), mx=float(m.group(5)),
                                       mn=float(m.group(6)), dis=m.group(7) == '1', t=int(m.group(8)))); continue
            m = STATS.search(line)
            if m:
                o['stats'].append((int(m.group(1)), int(m.group(2))))
    return o


def near(p, q, r):
    return math.dist(p, q) <= r


def last_by_tower(track):
    out = []   # [(pos, last sample)]
    for s in track:
        for k, (p, _) in enumerate(out):
            if near(p, s['pos'], 2.0):
                out[k] = (p, s); break
        else:
            out.append((s['pos'], s))
    return out


def main():
    h = read(sys.argv[1], int(sys.argv[3]), int(sys.argv[4]))
    g = read(sys.argv[2], int(sys.argv[5]), int(sys.argv[6]))
    r = {}
    # V
    fort = None
    for fh in h['fort']:
        if any(near(fh['pos'], fg['pos'], 5.0) for fg in g['fort']):
            fort = fh['pos']; break
    r['V'] = bool(fort) and bool(h['track']) and bool(g['track'])
    print(f"V: forts host {len({x['pos'] for x in h['fort']})} guest {len({x['pos'] for x in g['fort']})} common {fort}; "
          f"track samples host {len(h['track'])} guest {len(g['track'])}; range {h['fort'][-1]['range'] if h['fort'] else '-'} "
          f"inRange (host, any sample in S) {any(x['inRange'] for x in h['fort'])} (guest) {any(x['inRange'] for x in g['fort'])}")
    # T1
    tests = [x for x in h['test'] if x['ok']]
    t1 = [x for x in tests if any(s['volley'] == x['volley'] and 0 <= s['t'] - x['t'] <= 1000000 for s in h['sent'])]
    r['T1'] = len(tests) >= 8 and len(t1) >= 0.9 * len(tests)
    print(f"T1: dev test hits ok {len(tests)} (of {len(h['test'])}), sent within 1 s {len(t1)}")
    # T2
    sent = [x for x in h['sent'] if x['ok']]
    t2 = [x for x in sent if any(p['volley'] == x['volley'] and p['ok'] and 0 <= p['t'] - x['t'] <= 2000000 for p in g['repl'])]
    lag = sorted(min(p['t'] - x['t'] for p in g['repl'] if p['volley'] == x['volley']) / 1000.0 for x in t2)
    r['T2'] = len(sent) >= 8 and len(t2) >= 0.9 * len(sent)
    print(f"T2: host sent {len(sent)}, replayed ok on the guest within 2 s {len(t2)}; replays failed {sum(1 for p in g['repl'] if not p['ok'])}; "
          f"lag ms median {lag[len(lag) // 2] if lag else '-'} max {lag[-1] if lag else '-'}")
    # T3 / T4
    lh, lg = last_by_tower(h['track']), last_by_tower(g['track'])
    pairs = [(sh, next((sg for pg, sg in lg if near(ph, pg, 2.0)), None)) for ph, sh in lh]
    pairs = [(a, b) for a, b in pairs if b]
    diffs = [abs(a['hp'] - b['hp']) / a['mx'] for a, b in pairs if a['mx'] > 0]
    hit = [(a, b) for a, b in pairs if a['hp'] < a['mx'] * 0.99 and b['hp'] < b['mx'] * 0.99]
    r['T3'] = bool(pairs) and all(d <= 0.01 for d in diffs) and len(hit) >= 1
    print(f"T3: towers tracked host {len(lh)} guest {len(lg)} matched {len(pairs)}; hit on both {len(hit)}; max |dh|/max "
          f"{max(diffs) if diffs else '-'}")
    for a, b in pairs:
        print(f"    tower ({a['pos'][0]:.1f}, {a['pos'][1]:.1f}, {a['pos'][2]:.1f}) host {a['hp']:.2f}/{a['mx']:.2f} dis {int(a['dis'])}  "
              f"guest {b['hp']:.2f}/{b['mx']:.2f} dis {int(b['dis'])}")
    def last_fort(o):
        xs = [x for x in o['fort'] if fort and near(x['pos'], fort, 5.0)]
        return xs[-1] if xs else None
    fh, fg = last_fort(h), last_fort(g)
    r['T4'] = bool(fh and fg and fh['destroyed'] and fg['destroyed'] and pairs and all(a['dis'] and b['dis'] for a, b in pairs))
    print(f"T4: last FortIsDestroyed host {int(fh['destroyed']) if fh else '-'} guest {int(fg['destroyed']) if fg else '-'}; "
          f"disabled host {sum(1 for a, _ in pairs if a['dis'])} guest {sum(1 for _, b in pairs if b['dis'])} of {len(pairs)}")
    # N0
    ga = read(sys.argv[2], 1, int(sys.argv[6]))   # from the start of the guest's log (hits may begin before S)
    first = min((p['t'] for p in ga['repl']), default=None)
    before = [s for s in ga['track'] if first is None or s['t'] < first]
    bad = [s for s in before if s['mx'] > 0 and abs(s['hp'] - s['mx']) > 0.01 * s['mx']]
    r['N0'] = bool(before) and not bad
    print(f"N0: guest track samples before its first replay {len(before)}, below max {len(bad)}")
    print(f"reported: guest replayFail/noGhost (last stats) {g['stats'][-1] if g['stats'] else '-'}")
    print(' '.join(f'{k}={v}' for k, v in r.items()))


if __name__ == '__main__':
    main()
