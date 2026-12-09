"""S-join judge (written 2026-12-09, before the first run): [Coop] OwnJoinResync against the join drop (a joiner whose
guard session starts after the host's announces drops them, then claims the same guards under its own NetIds: E4 run 1,
and S-kills-own 2026-12-09 guest 4904). Reads both copies' phase1 logs.

  V   the host's last "[Stats] owned" line has alloc >= 15 (the boot spot's guards got host NetIds; else INVALID)
  J1  every joiner "[Stats] owned" line in the 60 s after its "[Own] session self=" line has alloc <= 2 (the bug: 20)
  J2  the host's last "[Stats] owned" line has annRx <= 5 (the joiner announced no copies of its guards; the bug: 20)
  J3  a joiner "[Stats] owned" line within 30 s of its session start has replica40 >= 15 (it took the host's guards)
Reported: the host's "[Own] hello from peer" lines (NetIds re-sent), the joiner's "[Stats] ownhello" line.

usage: join_judge.py <host log> <joiner log> | test
Last line: "JUDGE V=.. J1=.. J2=.. J3=..".
"""
import re
import sys

SESSION = re.compile(r'^\s*([\d.]+)\s.*\[Own\] session self=(\d+)')
OWNED = re.compile(r'^\s*([\d.]+)\s.*\[Stats\] owned self=.*\breplica40=(\d+).*\balloc=(\d+) .*\bannRx=(\d+)')
HELLO = re.compile(r'\[Own\] hello from peer \d+: join resync sent again \((\d+) NetIds\)')
OHSTATS = re.compile(r'\[Stats\] ownhello .*')


def owned(lines):
    return [(float(m.group(1)), int(m.group(2)), int(m.group(3)), int(m.group(4))) for ln in lines if (m := OWNED.search(ln))]


def judge(host, joiner):
    ho, jo = owned(host), owned(joiner)
    ss = [float(m.group(1)) for ln in joiner if (m := SESSION.search(ln)) and m.group(2) != '0']
    t0 = ss[-1] if ss else None   # the joiner's last session start (a re-join starts another)
    v = bool(ho) and ho[-1][2] >= 15
    w60 = [o for o in jo if t0 is not None and t0 <= o[0] <= t0 + 60]
    j1 = v and bool(w60) and all(o[2] <= 2 for o in w60)
    j2 = v and ho[-1][3] <= 5
    w30 = [o for o in jo if t0 is not None and t0 <= o[0] <= t0 + 30]
    j3 = v and any(o[1] >= 15 for o in w30)
    hello = [int(m.group(1)) for ln in host if (m := HELLO.search(ln))]
    oh = [m.group(0) for ln in joiner if (m := OHSTATS.search(ln))]
    print(f'  host alloc {ho[-1][2] if ho else "-"} annRx {ho[-1][3] if ho else "-"}; joiner session at {t0}; '
          f'joiner alloc max in 60 s {max((o[2] for o in w60), default="-")}; replica40 max in 30 s {max((o[1] for o in w30), default="-")}')
    print(f'  host hello lines: {len(hello)} (NetIds re-sent {hello}); joiner {oh[-1] if oh else "no ownhello line"}')
    return {'V': v, 'J1': j1, 'J2': j2, 'J3': j3}


def selftest():
    def ow(t, r40, alloc, ann): return f'{t:10.3f}  1 I [Stats] owned self=1 entries=21 mine=0 bodies=20 replica40={r40} driven=20 alloc={alloc} pair=20/0/0 pairFail=0 merged=0 roleSync=0 annTx=0 annRx={ann} applies=0'
    sess = '   110.578  1 I [Own] session self=1: the table starts empty'
    host_ok = [ow(100 + 5 * i, 0, 21, 0) for i in range(20)]
    join_ok = [sess] + [ow(115 + 5 * i, 20, 0, 21) for i in range(12)]
    assert judge(host_ok, join_ok) == {'V': True, 'J1': True, 'J2': True, 'J3': True}
    host_bug = [ow(100 + 5 * i, 0, 21, 0 if i < 5 else 20) for i in range(20)]   # the bug: the joiner's 20 copies arrive
    join_bug = [sess] + [ow(115 + 5 * i, 3, 0 if i < 2 else 20, 21) for i in range(12)]
    bug = judge(host_bug, join_bug)
    assert bug == {'V': True, 'J1': False, 'J2': False, 'J3': False}, bug
    assert judge([ow(100, 0, 3, 0)], join_ok)['V'] is False                     # too few host guards: INVALID
    assert judge(host_ok, [sess] + [ow(115 + 5 * i, 20, 0 if i != 9 else 5, 21) for i in range(12)])['J1'] is False   # one late alloc
    print('join_judge self-test: PASS')


def main():
    if len(sys.argv) == 2 and sys.argv[1] == 'test':
        selftest(); return
    rd = lambda p: open(p, encoding='utf-8', errors='replace').read().splitlines()
    r = judge(rd(sys.argv[1]), rd(sys.argv[2]))
    print('JUDGE ' + ' '.join(f'{k}={v}' for k, v in r.items()))


if __name__ == '__main__':
    main()
