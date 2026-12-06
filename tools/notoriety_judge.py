"""S-notoriety judge (pre-registered 2026-12-01, before the first run; tools/scenarios/S-notoriety.ps1).

  py -3.14 tools/notoriety_judge.py <rig log> <host log> <guest log> <arm 0|1>

The follow times and samples come from the rig's pilot reads (the engine's land level, read by the DevTools pilot), not
from the sync module's own lines; the game logs are read only for the context (V) and the storm guard (E).

Arm 1 (Coop.SharedNotoriety=1):
  F1..F4  each leader change is read on the follower within 2.0 s (rig lines "F<n> <who> follow <want> after <s> s")
  H       every H1 sample reads host 3 guest 3, and the H2 sample host 0 guest 0 ("cleared on both -> both clear")
  E       neither log has "sends held" (the storm guard), and each copy's last "[Stats] notoriety" has land local <= 6 and
          land apply <= 6 (expected 2 each, + 1 for a start-up clear)
  V       both logs have "[Notoriety] on" and a "[Notoriety] resume land" line (the engine's validator accepted land),
          and every rig leader command returned status 0
Arm 0 (control, the key off):
  N1      F1 and F3 read no follow in 6 s (the follower stays at 0 while the leader is at 3)
  V0      neither log has "[Notoriety] on"; every rig leader command returned status 0
Kind naval (5th argument; 2026-12-06, before the first naval run): the same checks on the naval level, with 4 for 3 in H,
the naval counts in E (local and apply <= 6) and "[Notoriety] resume naval" in V.
The last line is the machine-readable verdict: "F1=True F2=... ".
"""
import re
import sys


def lines(path):
    try:
        with open(path, encoding='utf-8', errors='replace') as f:
            return f.read().splitlines()
    except OSError:
        return []


def main():
    if len(sys.argv) not in (5, 6):
        print(__doc__)
        return 2
    rig, hl, gl, arm = lines(sys.argv[1]), lines(sys.argv[2]), lines(sys.argv[3]), int(sys.argv[4])
    kind = sys.argv[5] if len(sys.argv) == 6 else 'land'
    if kind not in ('land', 'naval'):
        print(__doc__)
        return 2
    top = 4 if kind == 'naval' else 3
    r = {}
    follow = {}
    for ln in rig:
        m = re.match(r'^(F\d) (\w+) follow (\d+) after ([\d.]+) s', ln)
        if m:
            follow[m.group(1)] = float(m.group(4))
            print(f'{m.group(1)}: {m.group(2)} followed to {m.group(3)} in {m.group(4)} s')
        m = re.match(r'^(F\d) (\w+) follow none', ln)
        if m:
            follow[m.group(1)] = None
            print(f'{m.group(1)}: {m.group(2)} did not follow ({ln})')
    cmds = [ln for ln in rig if re.match(r'^CF\d ', ln)]
    cmd_ok = len(cmds) == 4 and all(re.search(r': notoriety \w+: status 0 ', ln) for ln in cmds)
    print(f'leader commands: {len(cmds)} of 4, all status 0: {cmd_ok}')
    on_h = any('[Notoriety] on' in ln for ln in hl)
    on_g = any('[Notoriety] on' in ln for ln in gl)
    if arm == 1:
        for n in ('F1', 'F2', 'F3', 'F4'):
            r[n] = follow.get(n) is not None and follow[n] <= 2.0
        h1 = [ln for ln in rig if ln.startswith('H1 sample')]
        h2 = [ln for ln in rig if ln.startswith('H2 sample')]
        r['H'] = (len(h1) == 4 and all(re.search(rf'host {top} guest {top}$', ln) for ln in h1)
                  and len(h2) == 1 and re.search(r'host 0 guest 0$', h2[0]) is not None)
        print(f'hold: {h1 + h2}')
        e = True
        for name, lg in (('host', hl), ('guest', gl)):
            if any('sends held' in ln for ln in lg):
                e = False
                print(f'E: {name} hit the storm guard')
            st = [ln for ln in lg if '[Stats] notoriety' in ln]
            m = re.search(r'local=(\d+)/(\d+) apply=(\d+)/(\d+)', st[-1]) if st else None
            if not m:
                e = False
                print(f'E: {name} has no [Stats] notoriety line')
            else:
                print(f'E: {name} land local {m.group(1)} apply {m.group(3)} (naval {m.group(2)} / {m.group(4)})')
                li, ai = (2, 4) if kind == 'naval' else (1, 3)
                if int(m.group(li)) > 6 or int(m.group(ai)) > 6:
                    e = False
        r['E'] = e
        res_h = any(f'[Notoriety] resume {kind}' in ln for ln in hl)
        res_g = any(f'[Notoriety] resume {kind}' in ln for ln in gl)
        r['V'] = on_h and on_g and res_h and res_g and cmd_ok
        print(f'V: on {on_h}/{on_g} resume {kind} {res_h}/{res_g} commands {cmd_ok}')
    else:
        r['N1'] = 'F1' in follow and 'F3' in follow and follow['F1'] is None and follow['F3'] is None
        r['V0'] = not on_h and not on_g and cmd_ok
        print(f'V0: on {on_h}/{on_g} commands {cmd_ok}')
    print(' '.join(f'{k}={v}' for k, v in r.items()))
    return 0 if all(r.values()) else 1


if __name__ == '__main__':
    sys.exit(main())
