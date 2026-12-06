"""S-gear-fight judge (pre-registered 2026-12-06 before its first run; docs/v2/evidence/gear-fight-2026-12-06.md).
   py -3.14 tools/gearfight_judge.py <host log> <guest log>
[Coop] PuppetGear=2 during S-combat-own's real fight (the guest's player fights its owned guards natively). A worn weapon's
change = a "[Gear] self weapon type T" line whose kind / bone / hidden differs from the previous self line of that type.
  G1  the guest made >= 1 change (a real draw or sheath happened; else INVALID: nothing to mirror)
  G2  >= 90 % of the guest's changes show on the host as "[Gear] peer 1 weapon type T" with the same kind / bone / hidden
      within 1.0 s (host time)
Reported: the host's own changes and their mirror on the guest; the local translations of the drawn state."""
import re
import sys

SELF = re.compile(r'\[Gear\] self weapon type ([0-9A-F]{2}): kind (\d+) bone (\d+) hidden (\d+) local \(([-\d.]+), ([-\d.]+), ([-\d.]+)\) host (\d+) us')
PEER = re.compile(r'\[Gear\] peer (\d+) weapon type ([0-9A-F]{2}): kind (\d+) bone (\d+) hidden (\d+) local .*? host (\d+) us')


def changes(path):
    last, out = {}, []
    for l in open(path, encoding='utf-8', errors='replace'):
        m = SELF.search(l)
        if not m:
            continue
        t, k = m.group(1), (m.group(2), m.group(3), m.group(4))
        if t in last and last[t] != k:
            out.append((int(m.group(8)), t, k, (m.group(5), m.group(6), m.group(7))))
        last[t] = k
    return out


def peers(path, peer):
    return [(int(m.group(6)), m.group(2), (m.group(3), m.group(4), m.group(5)))
            for l in open(path, encoding='utf-8', errors='replace') for m in [PEER.search(l)] if m and int(m.group(1)) == peer]


def mirrored(ch, seen):
    ok = 0
    for t, ty, k, _ in ch:
        if any(ty == sy and k == sk and 0 <= st - t <= 1000000 for st, sy, sk in seen):
            ok += 1
    return ok


def main():
    hl, gl = sys.argv[1], sys.argv[2]
    gch, hch = changes(gl), changes(hl)
    gok = mirrored(gch, peers(hl, 1))
    hok = mirrored(hch, peers(gl, 0))
    for t, ty, k, loc in gch[:20]:
        print(f'  guest change t {t} type {ty} kind/bone/hidden {"/".join(k)} local ({", ".join(loc)})')
    print(f'guest changes {len(gch)}, on the host within 1 s {gok}; host changes {len(hch)} (reported), on the guest {hok}')
    r = {'G1': len(gch) >= 1, 'G2': len(gch) >= 1 and gok >= 0.9 * len(gch)}
    print(' '.join(f'{k}={v}' for k, v in r.items()))


if __name__ == '__main__':
    main()
