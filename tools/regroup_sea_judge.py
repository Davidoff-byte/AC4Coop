"""S-regroup-sea judge (tools/scenarios/S-regroup-sea.ps1; pre-registered 2026-12-01 before the first run).

usage: regroup_sea_judge.py <host log> <guest log> <guest presses sent>

Per guest "[Regroup] ship moved beside peer" line at host time T:
  SR2  (amendment 1) the first "[Stats] regroupsea" line within 6 s has the host's ghost within 150 m (arrived beside), and
       the first lines in [T+3 s, T+9 s] and [T+10 s, T+16 s] have the guest's ship at least 80 % of the move's distance from where it was (no snap-back; amendment 2)
  SR3  on those two lines captain=1 (the guest still holds its wheel), and the guest's player ("[Stats] regroup ... self",
       printed with it) within 20 m (planar) of its own ship: the player went with the ship
  SR4  the host's first "[Stats] regroupsea" line in [T+5 s, T+20 s] has its ghost of the guest (haveGhost=1) within 200 m
       of the host's own ship: the host sees the guest arrive beside it
SR1  the guest's ship moved on >= 3 presses (and on every press sent)
Prints one line per move and "SR1=.. SR2=.. SR3=.. SR4=.." last.
"""
import re
import sys

MOVE = re.compile(r'\[Regroup\] ship moved beside peer \d+: from \(([-\d.]+), ([-\d.]+), [-\d.]+\) to \(([-\d.]+), ([-\d.]+), [-\d.]+\) '
                  r'\(read ([-\d.]+), ([-\d.]+), [-\d.]+\).* ([-\d.]+) m away host (\d+) us')
SEA = re.compile(r'\[Stats\] regroupsea shipDone=\d+ captain=(-?\d+) ship=\(([-\d.]+), ([-\d.]+), [-\d.]+\) ghost=\(([-\d.]+), ([-\d.]+), [-\d.]+\) '
                 r'haveGhost=(\d) dist=([-\d.]+) host (\d+) us')
SELF = re.compile(r'\[Stats\] regroup press=\d+ done=\d+ refused=\d+ ctx=-?\d+ self=\(([-\d.]+), ([-\d.]+), [-\d.]+\) have=(\d) host (\d+) us')
REFUSE = re.compile(r'\[Regroup\] refused: (.*) host \d+ us')


def read(path):
    moves, sea, selfs, refusals = [], [], [], []
    with open(path, encoding='utf-8', errors='replace') as f:
        for line in f:
            m = MOVE.search(line)
            if m:
                g = m.groups(); moves.append(dict(frm=(float(g[0]), float(g[1])), to=(float(g[2]), float(g[3])), read=(float(g[4]), float(g[5])), d=float(g[6]), t=int(g[7]))); continue
            m = SEA.search(line)
            if m:
                g = m.groups(); sea.append(dict(capt=int(g[0]), ship=(float(g[1]), float(g[2])), ghost=(float(g[3]), float(g[4])), have=g[5] == '1', dist=float(g[6]), t=int(g[7]))); continue
            m = SELF.search(line)
            if m:
                g = m.groups(); selfs.append(dict(pos=(float(g[0]), float(g[1])), have=g[2] == '1', t=int(g[3]))); continue
            m = REFUSE.search(line)
            if m:
                refusals.append(m.group(1))
    return moves, sea, selfs, refusals


def planar(a, b):
    return ((a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2) ** 0.5


def first_in(rows, a, b):
    for r in rows:
        if a <= r['t'] <= b:
            return r
    return None


def main():
    lh, lg, sent = sys.argv[1], sys.argv[2], int(sys.argv[3])
    hm, hs, hself, hr = read(lh)
    gm, gs, gself, gr = read(lg)
    for r in gr:
        print(f'guest refusal: {r}')
    sr2 = sr3 = sr4 = True
    for mv in gm:
        t = mv['t']
        lines = [first_in(gs, t + 3_000_000, t + 9_000_000), first_in(gs, t + 10_000_000, t + 16_000_000)]
        ok2 = ok3 = True
        notes = []
        # amendment 1 (before run 2): arrived beside = the first line within 6 s has the ghost within 150 m; held = on the
        # +3 s and +10 s lines our ship is within 60 m of its written spot: no snap-back (that would read ~the old distance, 917 m in run 1); its own drift read 19 m / 31 m in run 1 (run 1's SR2 read the partner's own sailing away)
        arr = first_in(gs, t, t + 6_000_000)
        ok2 &= bool(arr and arr['have'] and 0 <= arr['dist'] <= 150)
        notes.append(f'arrived: {"dist %.0f m ghost %d" % (arr["dist"], int(arr["have"])) if arr else "no line"}')
        for ln in lines:
            if ln is None:
                ok2 = ok3 = False; notes.append('no line'); continue
            # amendment 2 (before run 3): no snap-back = still >= 80 % of the move's distance from where the ship was (run 2's
            # move 1 sailed on 69 m from its spot under its own sail while 79 m from the ghost: a spot bar measured its own speed)
            moved = planar(mv['to'], mv['frm'])
            ok2 &= planar(ln['ship'], mv['frm']) >= 0.8 * moved
            notes.append(f'ship {planar(ln["ship"], mv["to"]):.1f} m from its spot, {planar(ln["ship"], mv["frm"]):.0f} of {moved:.0f} m from where it was')
            me = min(gself, key=lambda s: abs(s['t'] - ln['t'])) if gself else None
            pd = planar(me['pos'], ln['ship']) if me and me['have'] and abs(me['t'] - ln['t']) < 1_000_000 else 1e9
            ok3 &= ln['capt'] == 1 and pd <= 20
            notes.append(f'dist {ln["dist"]:.0f} m ghost {int(ln["have"])} captain {ln["capt"]} player-ship {pd:.1f} m')
        h = first_in(hs, t + 5_000_000, t + 20_000_000)
        ok4 = bool(h and h['have'] and 0 <= h['dist'] <= 200)
        sr2 &= ok2; sr3 &= ok3; sr4 &= ok4
        print(f'move at {t}: from {mv["d"]:.0f} m, wrote {planar(mv["read"], mv["to"]):.2f} m off the target; +3 s / +10 s: {"; ".join(notes)}; '
              f'host +5..20 s: {"dist %.0f m ghost %d" % (h["dist"], int(h["have"])) if h else "no line"} | SR2 {ok2} SR3 {ok3} SR4 {ok4}')
    sr1 = len(gm) >= 3 and len(gm) >= sent
    print(f'ship moves {len(gm)} of {sent} presses')
    print(f'SR1={sr1} SR2={sr2 and len(gm) > 0} SR3={sr3 and len(gm) > 0} SR4={sr4 and len(gm) > 0}')


if __name__ == '__main__':
    main()
