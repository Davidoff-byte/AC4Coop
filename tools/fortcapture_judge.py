"""S-fortcapture judge (tools/scenarios/S-fortcapture.ps1; pre-registered 2026-12-01 before the first run).

usage: fortcapture_judge.py <host log> <guest log> <host K line> <host F line> <guest K line> <guest F line>

"Friendly" is the engine's own test of a captured fort (sub_1B84CC0 on its FortTowerManager: its towers spare the
player), logged by the census ("[Fort] fort .. friendly f") every 5 s and around each ActionFortTowerManager::Execute
("[Fort] action .. friendly a -> b"). All times are host time.
  K0  precondition: before phase K both copies log the fort's naval end: "[Fort] fort .. destroyed (FortIsDestroyed 1)"
      or "[Fort] fort .. left the world (its manager is gone) dist D" with D <= 1000 (S-forts run 4: the engine takes
      the fort's manager and towers out of the world once the 7 normal towers fall), or a census line "destroyed 1"
  K1  the host captured: in K..F the host logs the fort friendly (an action 0 -> 1 or a census friendly 1); T = the first
  K2  the guest's fort is friendly (census friendly 1, or its capture line "-> 1") at or before T + 30 s
  K3  the guest logged the outcome of the host's capture message ("[Fort] capture from peer 0: .. own chain | applied")
  C0  control: every guest census sample from K to T says friendly 0 (>= 1 sample): the guest is not friendly before a capture
Reported: every Execute seen on each copy, which path made the guest friendly (its own chain or the sync).
Owner mode (8th argument "owner"; amendment 2026-12-06 for S-fortcapture-owner, before its run 2): the owner's save
starts with the fort's defences down, so neither copy has its FortTowerManager in the world before the land capture:
  K0  both copies' "[Stats] forts" lines before K read forts=0 (no manager: the defences are down), >= 1 each
  K1  as above (the host's census sees the fort friendly in K..F: the manager the capture brings in)
  KS  the host logs "[Fort] capture sent ... ok 1" in K..F within 10 s of K1 (amendment 2, after run 2: either side; the
      send is logged in the same census pass just before the census line)
  K3  the guest logs the outcome of that capture message ("capture from peer ... friendly .. -> .. after N ms")
  K2, C0  n/a (the guest has no manager to read; its late apply when the fort shows hostile there is not staged)
Prints one line per check and "K0=.. K1=.. K2=.. K3=.. C0=.." last.
"""
import math
import re
import sys

F = r'(-?[\d.]+)'
FORT = re.compile(r'\[Fort\] fort (\S+) at ' + F + ' ' + F + ' ' + F + r' range \S+ towers \d+ inRange \d destroyed (\d) target (\d+) friendly (-?\d+) .* host (\d+) us')
ACT = re.compile(r'\[Fort\] action (\d+) on fort \S+ at ' + F + ' ' + F + ' ' + F + r' applyAll (\d) target type (\d+) factions (\d+) friendly (\d) -> (\d) host (\d+) us')
SENT = re.compile(r'\[Fort\] capture sent: fort at ' + F + ' ' + F + ' ' + F + r' target type (\d+) factions (\d+) ok (\d) host (\d+) us')
GONE = re.compile(r'\[Fort\] fort \S+ at ' + F + ' ' + F + ' ' + F + r' (destroyed \(FortIsDestroyed 1\)|left the world \(its manager is gone\)) dist ' + F + r' host (\d+) us')
OUT = re.compile(r'\[Fort\] capture from peer (\d+): fort at ' + F + ' ' + F + ' ' + F + r' \(here \S+ \S+\) (.*) friendly (-?\d+) -> (-?\d+) after (\d+) ms host (\d+) us')


def read(path, a, b):
    o = dict(fort=[], act=[], sent=[], out=[], gone=[])
    with open(path, encoding='utf-8', errors='replace') as f:
        for i, line in enumerate(f, 1):
            if i > b:
                break
            for key, rx in (('fort', FORT), ('act', ACT), ('sent', SENT), ('out', OUT), ('gone', GONE)):
                m = rx.search(line)
                if m:
                    o[key].append((i, m)); break
    return o


def main():
    hk, hf, gk, gf = map(int, sys.argv[3:7])
    owner = len(sys.argv) > 7 and sys.argv[7] == 'owner'
    h = read(sys.argv[1], 1, hf)
    g = read(sys.argv[2], 1, gf)
    r = {}
    forts = [(float(m.group(2)), float(m.group(3))) for _, m in h['fort']]
    fort = forts[-1] if forts else None
    def at(m, i0=2):
        return fort and math.dist((float(m.group(i0)), float(m.group(i0 + 1))), fort) <= 50.0
    def down(o, k):
        census = any(i < k and at(m) and m.group(5) == '1' for i, m in o['fort'])
        gone = any(i < k and at(m, 1) and (m.group(4).startswith('destroyed') or 0 <= float(m.group(5)) <= 1000.0) for i, m in o['gone'])
        return census or gone
    dh, dg = down(h, hk), down(g, gk)
    r['K0'] = bool(dh and dg)
    print(f"K0: fort {fort}; destroyed before K host {dh} guest {dg}")
    cand = [int(m.group(10)) for i, m in h['act'] if hk <= i <= hf and m.group(8) == '0' and m.group(9) == '1']
    cand += [int(m.group(8)) for i, m in h['fort'] if hk <= i <= hf and at(m) and m.group(7) == '1']
    T = min(cand) if cand else None
    r['K1'] = T is not None
    print(f"K1: host friendly at {T} (host us)")
    gt = [int(m.group(8)) for i, m in g['fort'] if gk <= i <= gf and at(m) and m.group(7) == '1']
    gt += [int(m.group(9)) for i, m in g['out'] if gk <= i <= gf and m.group(7) == '1']
    G = min(gt) if gt else None
    r['K2'] = T is not None and G is not None and G <= T + 30000000
    print(f"K2: guest friendly at {G} ({'%.1f s after the host' % ((G - T) / 1e6) if G and T else '-'})")
    outs = [m for i, m in g['out'] if gk <= i <= gf]
    r['K3'] = bool(outs)
    for m in outs:
        print(f"K3: guest: {m.group(5)} friendly {m.group(6)} -> {m.group(7)} after {m.group(8)} ms")
    ctrl = [m for i, m in g['fort'] if gk <= i <= gf and at(m) and (T is None or int(m.group(8)) < T)]
    r['C0'] = bool(ctrl) and all(m.group(7) == '0' for m in ctrl)
    print(f"C0: guest samples K..T {len(ctrl)}, friendly in them {sum(1 for m in ctrl if m.group(7) != '0')}")
    for name, o in (('host', h), ('guest', g)):
        for i, m in o['act']:
            print(f"  {name} line {i}: action {m.group(1)} applyAll {m.group(5)} target type {m.group(6)} factions {m.group(7)} friendly {m.group(8)} -> {m.group(9)}")
        for i, m in o['sent']:
            print(f"  {name} line {i}: capture sent type {m.group(4)} factions {m.group(5)} ok {m.group(6)}")
    if owner:
        def zero_forts(path, k):
            n = z = 0
            with open(path, encoding='utf-8', errors='replace') as fh:
                for i, ln in enumerate(fh, 1):
                    if i >= k:
                        break
                    m = re.search(r'\[Stats\] forts .* forts=(\d+) ', ln)
                    if m:
                        n += 1
                        z += m.group(1) == '0'
            return n, z
        nh, zh = zero_forts(sys.argv[1], hk)
        ng, zg = zero_forts(sys.argv[2], gk)
        r['K0'] = nh >= 1 and ng >= 1 and zh == nh and zg == ng
        print(f"K0 (owner): stats lines before K with forts=0: host {zh}/{nh} guest {zg}/{ng}")
        sent = [int(m.group(7)) for i, m in h['sent'] if hk <= i <= hf and m.group(6) == '1']
        r['KS'] = T is not None and any(abs(t - T) <= 10000000 for t in sent)   # amendment 2: the send is logged in the same census pass, before the census line (run 2: 2 us before)
        print(f"KS: capture sent ok at {sent} (K1 at {T})")
        r['K2'] = 'n/a'
        r['C0'] = 'n/a'
    print(' '.join(f'{k}={v}' for k, v in r.items()))


if __name__ == '__main__':
    main()
