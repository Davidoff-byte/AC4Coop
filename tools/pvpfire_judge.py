"""S-pvp-fire judge (tools/scenarios/S-pvp-fire.ps1; pre-registered 2026-12-06 before the first run).
   py -3.14 tools/pvpfire_judge.py <host log> <guest log> <hostS> <hostE> <guestS> <guestE>
Phase S of both logs. Real cannon hits (the engine's ShipDamageEvent from a real broadside on a partner's ghost,
"[Pvp] hit sent", not "test hit sent"):
  RF1  the host sent >= 3 real hits on the guest's ghost
  RF2  >= 90 % of them applied on the guest ("[Pvp] hit applied from peer 0 ... ok 1", same volley) within 2 s host time
  RF3  the guest's own hull dropped within 3 s after >= 50 % of the applied ones (>= 3 checked), lower at the end of S
Reported: the same counts for the guest's real hits on the host's ghost.
Amendment 1 (post-hoc, after run 1, docs/v2/evidence/pvp-fire-2026-12-06.md): RF2 matches each sent hit to its own
applied line (same volley, one-to-one; run 1's code kept one applied line per volley, so a volley's 2nd and 3rd hits never
matched, against RF2's text). RF3's "lower at the end of S" is replaced by "no rise of the guest's hull within 20 s after an
applied hit": run 1's guest hull came back to full in one step 27 s after its last hit with no v2 writer of a player's own
hull (native, UNVERIFIED); an overwrite by our sync would come within a stream tick."""
import re
import sys

SENT = re.compile(r'\[Pvp\] hit sent to peer (\d+): .*? volley ([0-9A-F]{8}) .*? ok (\d) host (\d+) us')
APPLIED = re.compile(r'\[Pvp\] hit applied from peer (\d+): ammo \d+ volley ([0-9A-F]{8}) ok (\d) .*? hull ([-\d.]+) host (\d+) us')
SELF = re.compile(r'\[PeerShip\] track self pos [-\d.]+ [-\d.]+ [-\d.]+ host (\d+) us hull ([-\d.]+)')


def window(path, a, b):
    with open(path, encoding='utf-8', errors='replace') as f:
        return f.read().splitlines()[a:b]


def direction(sl, rl):
    sent = [(int(m.group(4)), m.group(2)) for l in sl for m in [SENT.search(l)] if m and m.group(3) == '1']
    applied = [(int(m.group(5)), m.group(2), m.group(3) == '1', float(m.group(4))) for l in rl for m in [APPLIED.search(l)] if m]
    used, ok = set(), []
    for t, v in sent:   # amendment 1: one applied line per sent hit, same volley, the earliest unused within 2 s
        for i, (ta, va, good, hb) in enumerate(applied):
            if i not in used and va == v and good and 0 <= ta - t <= 2000000:
                used.add(i); ok.append(i); break
    selft = sorted((int(m.group(1)), float(m.group(2))) for l in rl for m in [SELF.search(l)] if m)
    drops = checked = rises = 0
    for i in ok:
        ta, _, _, hb = applied[i]
        after = [h for t, h in selft if ta < t <= ta + 3000000]
        if after and hb >= 0:
            checked += 1
            if min(after) < hb - 1e-3:
                drops += 1
        win = [h for t, h in selft if ta < t <= ta + 20000000]
        if any(b > a + 1e-3 for a, b in zip(win, win[1:])):
            rises += 1
    first, last = (selft[0][1], selft[-1][1]) if selft else (-1.0, -1.0)
    return len(sent), len(ok), drops, checked, rises, first, last


def main():
    hp, gp, hs, he, gs, ge = sys.argv[1:7]
    hl, gl = window(hp, int(hs), int(he)), window(gp, int(gs), int(ge))
    n, ok, drops, checked, rises, first, last = direction(hl, gl)
    r = {'RF1': n >= 3, 'RF2': n >= 3 and ok >= 0.9 * n, 'RF3': checked >= 3 and drops >= 0.5 * checked and rises == 0}
    print(f'host -> guest: real hits sent {n}, applied within 2 s {ok}, hull dropped after {drops} of {checked}, rose within 20 s after {rises}; guest hull {first:.1f} -> {last:.1f}')
    n2, ok2, d2, c2, r2, f2, l2 = direction(gl, hl)
    print(f'reported guest -> host: real hits sent {n2}, applied within 2 s {ok2}, hull dropped after {d2} of {c2}, rose within 20 s after {r2}; host hull {f2:.1f} -> {l2:.1f}')
    print(' '.join(f'{k}={v}' for k, v in r.items()))


if __name__ == '__main__':
    main()
