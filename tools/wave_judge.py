"""S-wave judge (written 2026-12-09, before the first run): E4 run 1's replica wave (20 replicas announced together took 30 s
to get bodies, one per 1.5 s) staged on one PC with [Dev] ReplicaWave=1 on the joiner. Reads the joiner's phase1 log.
Times are the log's own seconds column.

  V   the joiner logs "[Own] replica wave on" and >= 15 "[Spawn] fire ... ok 1" lines within 60 s of its first one
      (else INVALID: no wave to measure)
  W1  the 15th "[Own] replica built for" line is <= 10 s after the first "[Spawn] fire" (1.5 s a build needs >= 21 s)
  W2  the joiner's last "[Stats] replicas" line has timeouts=0 and submitFail=0
  W3  the first "[Stats] owned" line after the first fire with missing40 <= 1 is <= 15 s after it (E4 run 2's bar: 10 s,
      plus one 5 s stats period)
Reported: fires and builds in the first 60 s, the least and median fire-to-fire gap, built - fired.

usage: wave_judge.py <joiner log> | test
Last line: "JUDGE V=.. W1=.. W2=.. W3=..".
"""
import re
import sys

ON = re.compile(r'\[Own\] replica wave on')
FIRE = re.compile(r'^\s*([\d.]+)\s.*\[Spawn\] fire tag [0-9A-F]{8} .* ok 1\b')
BUILT = re.compile(r'^\s*([\d.]+)\s.*\[Own\] replica built for [0-9A-F]{8}')
REPL = re.compile(r'\[Stats\] replicas .*submitFail=(\d+) .*timeouts=(\d+)')
OWNED = re.compile(r'^\s*([\d.]+)\s.*\[Stats\] owned self=.* missing40=(\d+)')
N, WINDOW, W1_S, W3_S = 15, 60.0, 10.0, 15.0


def judge(lines):
    on = any(ON.search(ln) for ln in lines)
    fires = [float(m.group(1)) for ln in lines if (m := FIRE.search(ln))]
    built = [float(m.group(1)) for ln in lines if (m := BUILT.search(ln))]
    t0 = fires[0] if fires else None
    wf = [t for t in fires if t0 is not None and t - t0 <= WINDOW]
    wb = [t for t in built if t0 is not None and 0 <= t - t0 <= WINDOW]
    v = on and len(wf) >= N
    w1 = v and len(wb) >= N and wb[N - 1] - t0 <= W1_S
    last = [m for ln in lines if (m := REPL.search(ln))]
    w2 = bool(last) and last[-1].group(1) == '0' and last[-1].group(2) == '0'
    ok3 = [float(m.group(1)) for ln in lines if (m := OWNED.search(ln)) and t0 is not None and float(m.group(1)) > t0 and int(m.group(2)) <= 1]
    w3 = v and bool(ok3) and ok3[0] - t0 <= W3_S
    gaps = sorted(b - a for a, b in zip(wf, wf[1:]))
    print(f'  wave on {on}; first fire {t0}; in 60 s: fired {len(wf)} built {len(wb)}; '
          f'15th built at {"+%.2f s" % (wb[N - 1] - t0) if len(wb) >= N else "none"}')
    print(f'  fire-to-fire least {gaps[0]:.3f} s median {gaps[len(gaps) // 2]:.3f} s' if gaps else '  fire-to-fire: none')
    print(f'  last replicas line: submitFail {last[-1].group(1)} timeouts {last[-1].group(2)}' if last else '  no [Stats] replicas line')
    print(f'  missing40 <= 1 at {"+%.1f s" % (ok3[0] - t0) if ok3 else "never"} after the first fire')
    return {'V': v, 'W1': w1, 'W2': w2, 'W3': w3}


def selftest():
    def fire(t): return f'{t:10.3f}  1 I [Spawn] fire tag 0000007C spec FC8EB100 posVt 01E5F428 arch 3594 ftype 8/8 key 0 ok 1 req FC5637C0'
    def built(t): return f'{t:10.3f}  1 I [Own] replica built for 0000007C: body 4AACA080 (class 3594, wanted 3594; type 8, wanted 8) at (1, 2, 3)'
    def owned(t, m): return f'{t:10.3f}  1 I [Stats] owned self=1 entries=77 missing40={m} loose40=0'
    def repl(sf, to): return f'  300.000  1 I [Stats] replicas wants=64 | spawnlib lib=1 fired=20 submitFail={sf} built=20 timeouts={to} badSpec=0'
    on = '  100.000  1 I [Own] replica wave on ([Dev] ReplicaWave=1): no pairing with our bodies, none announced'

    def wave(gap):
        ls = [on]
        for i in range(20):
            ls += [fire(100 + i * gap), built(100 + i * gap + 0.05)]
        ls += [owned(100 + k * 5, 20 - min(20, int(k * 5 / gap))) for k in range(1, 12)]
        return sorted(ls, key=lambda s: float(s.split()[0])) + [repl(0, 0)]
    fast = judge(wave(0.25))
    assert fast == {'V': True, 'W1': True, 'W2': True, 'W3': True}, fast
    slow = judge(wave(1.5))   # the control: 1.5 s a build
    assert slow['V'] and not slow['W1'] and not slow['W3'], slow
    assert judge([ln for ln in wave(0.25) if 'wave on' not in ln])['V'] is False          # no wave key: INVALID
    assert judge(wave(0.25)[:-1] + [repl(0, 1)])['W2'] is False                            # a timeout
    assert judge([ln for i, ln in enumerate(wave(0.25)) if 'fire' not in ln or i < 20])['V'] is False   # < 15 fires
    print('wave_judge self-test: PASS')


def main():
    if len(sys.argv) == 2 and sys.argv[1] == 'test':
        selftest(); return
    r = judge(open(sys.argv[1], encoding='utf-8', errors='replace').read().splitlines())
    print('JUDGE ' + ' '.join(f'{k}={v}' for k, v in r.items()))


if __name__ == '__main__':
    main()
