"""S-timer judge (docs/v2/evidence/timer-2026-12-10.md, pre-registered before the first run).

  py -3.14 tools/timer_judge.py --arm 0|1 --host-log phase1_log_<h>.txt --join-log phase1_log_<j>.txt
         --host-bridge eos/bridge_<h>.log --join-bridge eos/bridge_<j>.log --cover cover_<h>.txt --cover cover_<j>.txt

The cover window W is [latest cover up + 15 s, earliest cover down]. Wall times: the cover logs and the bridge [stats]
lines carry the local time of day; the game logs carry seconds since load plus one "[Build] wall=" anchor.
Prints one line per check and a last line "T1=.. T2=.. T3=.. T4=.. ratio=.. p95=.." (T5 is S-link's, judged by S-timer).
--selftest runs the judge on built-in cases, including one per arm that must fail.
"""
import argparse
import re
import sys
from datetime import datetime

SETTLE_S = 15.0

def tod(s):
    """'HH:MM:SS.fff' -> seconds since midnight."""
    h, m, rest = s.split(':')
    return int(h) * 3600 + int(m) * 60 + float(rest)

def read(path):
    with open(path, encoding='utf-8', errors='replace') as f:
        return f.read().splitlines()

def cover_times(lines):
    up = down = None; up_ok = down_ok = False
    for ln in lines:
        m = re.match(r'cover up pid \d+ mode minimize iconic=(\w+) (\d\d:\d\d:\d\d\.\d+)', ln)
        if m: up, up_ok = tod(m.group(2)), m.group(1) == 'True'
        m = re.match(r'cover down pid \d+ iconic=(\w+) (\d\d:\d\d:\d\d\.\d+)', ln)
        if m: down, down_ok = tod(m.group(2)), m.group(1) == 'False'
    return up, up_ok, down, down_ok

def bridge_in_window(lines, w0, w1):
    """Returns (opt-out state: None | 'ok' | 'error ...', [(loops, over10)] of [stats] lines inside W)."""
    opt = None; rows = []
    for ln in lines:
        m = re.match(r'timer opt-out: (.*)', ln)
        if m: opt = m.group(1).strip()
        m = re.match(r'\[stats\] .* wall=(\d\d:\d\d:\d\d\.\d+) loops=(\d+) loopOver10=(\d+)', ln)
        if m and w0 <= tod(m.group(1)) <= w1: rows.append((int(m.group(2)), int(m.group(3))))
    return opt, rows

def joiner_offsets(lines, w0, w1):
    anchor = None
    for ln in lines:
        m = re.match(r'\s*([\d.]+)\s+\d+ \w \[Build\] wall=\d{4}-\d\d-\d\d (\d\d:\d\d:\d\d\.\d+)', ln)
        if m: anchor = tod(m.group(2)) - float(m.group(1)); break
    if anchor is None: return None
    out = []
    for ln in lines:
        m = re.match(r'\s*([\d.]+)\s+\d+ \w \[Stats\] net peer=0 .* offset=(-?\d+) sync=1', ln)
        if m and w0 <= anchor + float(m.group(1)) <= w1: out.append(abs(int(m.group(2))))
    return out

def p95(v):
    v = sorted(v)
    return v[min(len(v) - 1, int(len(v) * 0.95))] if v else float('inf')

def judge(arm, covers, hb, jb, jl, say=print):
    ups, downs = [], []; t1 = len(covers) == 2
    for c in covers:
        up, uok, down, dok = cover_times(c)
        if up is None or down is None or not uok or not dok: t1 = False
        if up is not None: ups.append(up)
        if down is not None: downs.append(down)
    say(f'T1 trigger: {len(covers)} cover logs, iconic up/down as expected={t1}')
    if not ups or not downs: return dict(T1=False, T2=False, T3=False, T4=False, ratio=None, p95=None)
    w0, w1 = max(ups) + SETTLE_S, min(downs)
    say(f'W = {w0:.1f} .. {w1:.1f} s of day ({w1 - w0:.1f} s)')
    t2 = w1 > w0; ratios = []
    for name, b in (('host', hb), ('joiner', jb)):
        opt, rows = bridge_in_window(b, w0, w1)
        want = (opt is None) if arm == 0 else (opt == 'ok')
        loops = sum(r[0] for r in rows); over = sum(r[1] for r in rows)
        ratio = over / loops if loops else None
        ratios.append(ratio)
        say(f'  {name} bridge: opt-out={opt} stats in W={len(rows)} loops={loops} over10={over} ratio={ratio}')
        if len(rows) < 15 or not want: t2 = False
    t2 = t2 and t1
    good = [r for r in ratios if r is not None]
    if arm == 0: t3 = len(good) == 2 and max(good) >= 0.5          # the control: the trigger throttled a bridge
    else: t3 = len(good) == 2 and max(good) <= 0.05               # the fix: neither bridge throttled
    offs = joiner_offsets(jl, w0, w1)
    pv = p95(offs) if offs else None
    t4 = offs is not None and len(offs) >= 15 and pv <= 2000
    say(f'T2 instrument={t2}  T3 ({"control >= 0.5" if arm == 0 else "both <= 0.05"})={t3}  '
        f'T4 joiner offsets in W={0 if offs is None else len(offs)} p95={pv} us -> {t4}')
    return dict(T1=t1, T2=t2, T3=t3, T4=t4, ratio=max(good) if good else None, p95=pv)

def selftest():
    def cov(pid, iu='True', idn='False'):
        return [f'cover up pid {pid} mode minimize iconic={iu} 10:00:00.000', f'cover down pid {pid} iconic={idn} 10:02:00.000']
    def br(opt, over):
        L = [f'timer opt-out: {opt}'] if opt else []
        for i in range(30):   # every 3 s from 10:00:20: 30 lines, all inside W = 10:00:15 .. 10:02:00
            s = 20 + i * 3
            L.append(f'[stats] state=connected loopMaxMs=1.0 wall=10:{s // 60:02d}:{s % 60:02d}.000 loops=1000 loopOver10={over}')
        L.append('[stats] state=connected loopMaxMs=16.0 wall=10:05:00.000 loops=300 loopOver10=300')   # outside W
        return L
    def gl(off):
        L = ['      0.000  1 I [Build] wall=2026-12-10 09:59:00.000']
        for i in range(40): L.append(f'     {80.0 + i * 5:.3f}  1 I [Stats] net peer=0 live=1 rtt=100 offset={off} sync=1')
        return L
    q = lambda *a, **k: None
    cases = [
        ('arm1 fixed', 1, judge(1, [cov(1), cov(2)], br('ok', 3), br('ok', 2), gl(150), q), dict(T1=True, T2=True, T3=True, T4=True)),
        ('arm1 still throttled', 1, judge(1, [cov(1), cov(2)], br('ok', 990), br('ok', 2), gl(3900), q), dict(T3=False, T4=False)),
        ('arm1 opt-out failed', 1, judge(1, [cov(1), cov(2)], br('error 87', 3), br('ok', 2), gl(150), q), dict(T2=False)),
        ('arm0 control throttled', 0, judge(0, [cov(1), cov(2)], br(None, 990), br(None, 980), gl(3900), q), dict(T1=True, T2=True, T3=True, T4=False)),
        ('arm0 trigger did nothing', 0, judge(0, [cov(1), cov(2)], br(None, 3), br(None, 2), gl(150), q), dict(T3=False)),
        ('not iconic', 0, judge(0, [cov(1, iu='False'), cov(2)], br(None, 990), br(None, 980), gl(3900), q), dict(T1=False, T2=False)),
    ]
    bad = 0
    for name, arm, got, want in cases:
        ok = all(got[k] == v for k, v in want.items())
        bad += not ok
        print(f'{"ok " if ok else "BAD"} {name}: {got}')
    print(f'selftest {len(cases) - bad}/{len(cases)}')
    return 1 if bad else 0

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--arm', type=int, choices=(0, 1))
    ap.add_argument('--host-log'); ap.add_argument('--join-log')
    ap.add_argument('--host-bridge'); ap.add_argument('--join-bridge')
    ap.add_argument('--cover', action='append', default=[])
    ap.add_argument('--selftest', action='store_true')
    a = ap.parse_args()
    if a.selftest: return selftest()
    r = judge(a.arm, [read(c) for c in a.cover], read(a.host_bridge), read(a.join_bridge), read(a.join_log))
    print(' '.join(f'{k}={v}' for k, v in r.items()))
    return 0

if __name__ == '__main__':
    sys.exit(main())
