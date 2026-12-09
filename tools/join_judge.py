"""S-join judge (written 2026-12-09, before the first run; made role-agnostic before the first run): [Coop] OwnJoinResync
against the join drop. The copy whose guard session starts second (the late copy, host or joiner: either can load last)
drops the other copy's announces, then claims the same guards under its own NetIds (E4 run 1, and S-kills-own 2026-12-09
guest 4904). Reads both copies' phase1 logs. The late copy is the one whose first "[Stats] owned" line at or after its
session start already counts annRx >= 15 (the other copy's announces arrived before its session); the early one reads 0.

  V   exactly one copy is late, and the early copy's last "[Stats] owned" line has alloc >= 15; else INVALID
  J1  every late-copy "[Stats] owned" line in the 60 s after its session start has alloc <= 2 (the bug: 20)
  J2  on every early-copy "[Stats] owned" line, entries - mine <= 5 (the NetIds the late copy allocated: duplicates of the
      early copy's guards; the bug: 20)
  J3  a late-copy "[Stats] owned" line within 30 s of its session start has replica40 >= 15 (it took the early copy's)
Reported: roles, the "[Own] hello from peer" lines (NetIds re-sent), the "[Stats] ownhello" lines.

usage: join_judge.py <host log> <joiner log> | test
Last line: "JUDGE V=.. J1=.. J2=.. J3=..".
"""
import re
import sys

SESSION = re.compile(r'^\s*([\d.]+)\s.*\[Own\] session self=(\d+)')
OWNED = re.compile(r'^\s*([\d.]+)\s.*\[Stats\] owned self=\d+ entries=(\d+) mine=(\d+) .*\breplica40=(\d+) .*\balloc=(\d+) .*\bannRx=(\d+)')
HELLO = re.compile(r'\[Own\] hello from peer \d+: join resync sent again \((\d+) NetIds\)')
OHSTATS = re.compile(r'\[Stats\] ownhello .*')


class Copy:
    def __init__(self, name, lines):
        self.name = name
        # (t, entries, mine, replica40, alloc, annRx)
        self.owned = [(float(m.group(1)), *(int(m.group(i)) for i in range(2, 7))) for ln in lines if (m := OWNED.search(ln))]
        ss = [float(m.group(1)) for ln in lines if (m := SESSION.search(ln))]
        self.t0 = ss[-1] if ss else None   # the last session start (a re-join starts another)
        first = [o for o in self.owned if self.t0 is not None and o[0] >= self.t0]
        self.ann0 = first[0][5] if first else None
        self.hello = [int(m.group(1)) for ln in lines if (m := HELLO.search(ln))]
        self.oh = [m.group(0) for ln in lines if (m := OHSTATS.search(ln))]

    def window(self, sec):
        return [o for o in self.owned if self.t0 is not None and self.t0 <= o[0] <= self.t0 + sec]


def judge(host, joiner):
    cs = [Copy('host', host), Copy('joiner', joiner)]
    late = [c for c in cs if c.ann0 is not None and c.ann0 >= 15]
    v = len(late) == 1
    L = late[0] if v else None
    E = next((c for c in cs if c is not L), None) if v else None
    v = v and bool(E.owned) and E.owned[-1][4] >= 15
    w60, w30 = (L.window(60), L.window(30)) if L else ([], [])
    j1 = v and bool(w60) and all(o[4] <= 2 for o in w60)
    j2 = v and all(o[1] - o[2] <= 5 for o in E.owned)
    j3 = v and any(o[3] >= 15 for o in w30)
    for c in cs:
        print(f'  {c.name}: session at {c.t0}, annRx at session {c.ann0}, last alloc {c.owned[-1][4] if c.owned else "-"}, '
              f'max entries-mine {max((o[1] - o[2] for o in c.owned), default="-")}; hello lines {c.hello}; '
              f'{c.oh[-1] if c.oh else "no ownhello line"}')
    if L:
        print(f'  late copy: {L.name}; alloc max in 60 s {max((o[4] for o in w60), default="-")}, '
              f'replica40 max in 30 s {max((o[3] for o in w30), default="-")}')
    else:
        print(f'  late copy: none found ({len(late)} copies with annRx >= 15 at session start)')
    return {'V': v, 'J1': j1, 'J2': j2, 'J3': j3}


def selftest():
    def ow(t, r40, dup, alloc, ann, mine=21):   # dup: entries beyond mine
        return (f'{t:10.3f}  1 I [Stats] owned self=1 entries={mine + dup} mine={mine} bodies=20 owner=0 replica=20 unowned=0 '
                f'owner40=0 replica40={r40} driven=20 untakenReplica=0 replicaNoBody=0 noBody40=0 missing40=0 loose40=0 '
                f'alloc={alloc} pair=20/0/0 pairFail=0 merged=0 roleSync=0 annTx=0 annRx={ann} applies=0')
    def sess(t, s): return f'{t:10.3f}  1 I [Own] session self={s}: the table starts empty'
    early_ok = [sess(98, 0)] + [ow(98 + 5 * i, 0, 0, 21, 0) for i in range(30)]
    late_ok = [sess(110, 1)] + [ow(110 + 5 * i, 20, 21, 0, 21, mine=0) for i in range(30)]
    ok = {'V': True, 'J1': True, 'J2': True, 'J3': True}
    assert judge(early_ok, late_ok) == ok
    assert judge(late_ok, early_ok) == ok                                       # the host can be the late copy
    early_bug = [sess(98, 0)] + [ow(98 + 5 * i, 0, 0 if i < 5 else 20, 21, 0 if i < 5 else 20) for i in range(30)]
    late_bug = [sess(110, 1)] + [ow(110 + 5 * i, 3, 21, 0 if i < 2 else 20, 21, mine=0 if i < 2 else 20) for i in range(30)]
    bug = judge(early_bug, late_bug)
    assert bug == {'V': True, 'J1': False, 'J2': False, 'J3': False}, bug
    assert judge([sess(98, 0)] + [ow(98, 0, 0, 3, 0)], late_ok)['V'] is False                       # too few guards
    assert judge(early_ok, [sess(110, 1)] + [ow(110 + 5 * i, 20, 21, 0, 0, mine=0) for i in range(30)])['V'] is False  # no late copy
    assert judge(early_ok, [sess(110, 1)] + [ow(110 + 5 * i, 20, 21, 0 if i != 9 else 5, 21, mine=0) for i in range(30)])['J1'] is False
    print('join_judge self-test: PASS')


def main():
    if len(sys.argv) == 2 and sys.argv[1] == 'test':
        selftest(); return
    rd = lambda p: open(p, encoding='utf-8', errors='replace').read().splitlines()
    r = judge(rd(sys.argv[1]), rd(sys.argv[2]))
    print('JUDGE ' + ' '.join(f'{k}={v}' for k, v in r.items()))


if __name__ == '__main__':
    main()
