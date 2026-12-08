"""Flag tests of 2026-12-06 (pre-registered before their first runs; docs/v2/evidence/flags-2026-12-06.md).
   py -3.14 tools/flag_judge.py replicadie <host log> <guest log>
   py -3.14 tools/flag_judge.py ftype <host log> <guest log>
   py -3.14 tools/flag_judge.py nav <host log> <guest log>
replicadie ([Coop] ReplicaDie=2, beside S-kills-own -AsShipped):
  V    >= 2 "[Own] replica dies as its owner" lines on the two copies together (else INVALID: no replica death to judge)
  RD1  >= 75 % of them get "[Own] replica corpse <id>: held" (not "timeout") on the same copy within 10.5 s, host time
ftype ([Coop] FighterType=1, beside S-kills-own -AsShipped), from each copy's last "[Stats] ownedtype" line (2026-12-06 night; before it the fields were cut off "[Stats] owned", lesson 116):
  V    match + mismatch >= 5 on the two copies together (else INVALID: no paired body was type-checked)
  FT1  mismatch <= 5 % of match + mismatch
nav ([Coop] PuppetNav=1, beside S-combat-own arm 1), from each copy's last "[Stats] avatar" line of its peer:
  NV1  on both copies: nav start >= 1 and nav tick >= 100 (the puppet's nav service started and was ticked)
Each prints its counts, then one line of KEY=True/False."""
import re
import sys

DIES = re.compile(r'\[Own\] replica dies as its owner ([0-9A-F]{8}) body \S+ \(playing [0-9A-F]{8}\) host (\d+) us')
CORPSE = re.compile(r'\[Own\] replica corpse ([0-9A-F]{8}): (held|own|timeout), .*? host (\d+) us')
OWNED = re.compile(r'\[Stats\] owned(?:type)? .*?ftype match/mismatch/rej=(\d+)/(\d+)/(\d+) die copy/held/clip/timeout/replay=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)')
AVATAR = re.compile(r'\[Stats\] avatar peer=(\d+) .*?nav start/tick/skip=(\d+)/(\d+)/(\d+)')


def lines(p):
    return open(p, encoding='utf-8', errors='replace').read().splitlines()


def replicadie(logs):
    dies, held = 0, 0
    for name, p in logs:
        ls = lines(p)
        d = [(m.group(1), int(m.group(2))) for l in ls for m in [DIES.search(l)] if m]
        c = [(m.group(1), m.group(2), int(m.group(3))) for l in ls for m in [CORPSE.search(l)] if m]
        for nid, t in d:
            ok = any(cid == nid and how == 'held' and 0 <= ct - t <= 10500000 for cid, how, ct in c)
            got = [f'{how} +{(ct - t) / 1e6:.2f} s' for cid, how, ct in c if cid == nid and ct >= t][:1]
            print(f'  {name}: {nid} dies at {t}: {got[0] if got else "no corpse line"}{"" if ok else "  <- not held in 10.5 s"}')
            dies += 1; held += ok
        last = [OWNED.search(l) for l in ls]; last = [m for m in last if m]
        if last:
            print(f'  {name}: last stats die copy/held/clip/timeout/replay=' + '/'.join(last[-1].group(i) for i in range(4, 9)))
    print(f'replica deaths {dies}, held within 10.5 s {held}')
    return {'V': dies >= 2, 'RD1': dies >= 2 and held >= 0.75 * dies}


def ftype(logs):
    match = mis = 0
    for name, p in logs:
        ls = lines(p)
        last = [m for l in ls for m in [OWNED.search(l)] if m]
        mm = sum(1 for l in ls if '[Own] type mismatch ' in l and '[Config]' not in l)   # the [Config] description names it too
        if last:
            a, b, c = (int(last[-1].group(i)) for i in (1, 2, 3))
            match += a; mis += b
            print(f'  {name}: ftype match/mismatch/rej {a}/{b}/{c}, mismatch lines {mm}')
        else:
            print(f'  {name}: no owned stats line')
    n = match + mis
    print(f'type-checked {n}: match {match}, mismatch {mis}')
    return {'V': n >= 5, 'FT1': n >= 5 and mis <= 0.05 * n}


def nav(logs):
    ok = True
    for name, p in logs:
        last = [m for l in lines(p) for m in [AVATAR.search(l)] if m]
        if not last:
            print(f'  {name}: no avatar stats line'); ok = False; continue
        s, t, k = (int(last[-1].group(i)) for i in (2, 3, 4))
        print(f'  {name}: peer {last[-1].group(1)} nav start/tick/skip {s}/{t}/{k}')
        ok = ok and s >= 1 and t >= 100
    return {'NV1': ok}


def main():
    mode, hl, gl = sys.argv[1], sys.argv[2], sys.argv[3]
    logs = [('host', hl), ('guest', gl)]
    r = {'replicadie': replicadie, 'ftype': ftype, 'nav': nav}[mode](logs)
    print(' '.join(f'{k}={v}' for k, v in r.items()))


if __name__ == '__main__':
    main()
