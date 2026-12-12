"""ghostgap_judge.py: how long is the partner's ship missing on a copy after each fast travel? ([Coop] PeerShipHold)

Pre-registered 2026-12-12 (S-ghostgap). Per log: every '[Tick] in world (... world gen N)' after the first ghost build is a
world entry. Its gap = time from that line to the first '[PeerShip] ghost of peer P built' after it whose ghost is not
'ghost destroyed' / 'ghost world-removed' within 10 s. An entry with no such build before the log ends (or the next
entry) counts as open (its gap = the time it covered). G: every gap <= 30 s on both logs.
Usage: py -3.14 tools/ghostgap_judge.py <log> <log>   -> lines per entry, then VERDICT=PASS|FAIL|INVALID
"""
import re, sys

T = re.compile(r'^\s*(\d+\.\d+)\s')
def events(path):
    ev = []
    for line in open(path, encoding='utf-8', errors='replace'):
        m = T.match(line)
        if not m: continue
        t = float(m.group(1))
        if '[Tick] in world' in line: ev.append((t, 'in'))
        elif re.search(r'\[PeerShip\] ghost of peer \d+ built', line): ev.append((t, 'built'))
        elif '[PeerShip] ghost destroyed' in line or '[PeerShip] ghost world-removed' in line \
                or 'the engine queued its removal' in line: ev.append((t, 'gone'))
    return ev

def gaps(path):
    ev = events(path)
    builds = [i for i, e in enumerate(ev) if e[1] == 'built']
    if not builds: return None
    end = ev[-1][0] if ev else 0.0
    out = []
    entries = [i for i, e in enumerate(ev) if e[1] == 'in' and i > builds[0]]
    for k, i in enumerate(entries):
        t0 = ev[i][0]
        stop = ev[entries[k + 1]][0] if k + 1 < len(entries) else end
        got = None
        for j in range(i + 1, len(ev)):
            t, kind = ev[j]
            if t > stop: break
            if kind != 'built': continue
            nxt = [e for e in ev[j + 1:] if e[1] == 'gone' and e[0] <= t + 10.0]
            if not nxt:
                got = t; break
        out.append((t0, (got - t0) if got is not None else (stop - t0), got is None))
    return out

def main(paths):
    ok, seen = True, 0
    for p in paths:
        g = gaps(p)
        if g is None: print(f'{p}: no ghost build: INVALID'); continue
        seen += 1
        for t0, d, open_ in g:
            bad = d > 30.0
            ok &= not bad
            print(f'{p}: world entry {t0:.1f} s gap {d:.1f} s{" (open)" if open_ else ""}{" FAIL" if bad else ""}')
        if not g: print(f'{p}: no world entry after the first build')
    print('VERDICT=' + ('INVALID' if seen < 2 else ('PASS' if ok else 'FAIL')))

if __name__ == '__main__':
    main(sys.argv[1:])
