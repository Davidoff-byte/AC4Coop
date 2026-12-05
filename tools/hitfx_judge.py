"""3E FX check (pre-registered in docs/v2/evidence/combat3e-2026-12-01.md before its first run): melee hit FX and hit sounds
of a fight on the watcher's copy. Reads the "[FX] ..." lines ([Log] HitFx=1) of S-combat-own's phase S (the provoker's
guards fight its player natively on the provoker's copy; the other copy is the watcher).

Usage: py -3.14 tools/hitfx_judge.py <watcher log> <provoker log> <watcher S> <watcher E> <provoker S> <provoker E> <relay 0|1>
  E   native synced hits on the provoker: "[FX] blood attacker X (native) target Y" lines with a target (else INVALID, < 3)
  HN  the provoker's hit-getter StartFX calls in the window (counts-line hitTotal, last - first)
  HW  the watcher's, same measure
  relay 0 (the control): GAP = HW < 0.25 * HN (the watcher shows under a quarter of the provoker's hit FX) - a measure
  relay 1:
    F1  sent >= 0.9 E (the provoker's blood lines with "sent 1")
    F2  >= 0.9 of the sent are replayed on the watcher with fx 1, each within 0.3 s (host time) of its blood line
        (paired in order by attacker and target)
    F3  HW >= the watcher's fx-1 replays (the engine's own StartFX ran for each)
    S   sound: replays with sound 1 and set 1 (reported; not in the verdict)
    PASS = F1 and F2 and F3
Last line: "FXCHECK E=.. HN=.. HW=.. [GAP=..] [F1=.. F2=.. F3=.. S=x/y PASS=..]"
"""
import re
import sys

# a3 / a4 / a5 are the engine's bool bytes as pushed: nonzero = true, and a4 reads 66..254 in the control (fixed
# 2026-12-01 after the control, before any relay run: the first regex took one digit and matched no line; oracle unchanged)
BLOOD = re.compile(r"\[FX\] blood attacker (\S+?)( \(native\))? target (\S+) wt (\d+) a3 (\d+) a4 (\d+) a5 (\d+) weapon \S+ \(scope\) \S+ \(HumanGround\+(?:0xC|8)\) sent (\d) host (\d+) us")
REPLAY = re.compile(r"\[FX\] replay from peer \d+: attacker (\S+) target (\S+) wt (\d+) a3 (\d+) a5 (\d+) weapon \S+(?: pack \S+)?: fx (\d) sound (\d) set (\d) host (\d+) us")
COUNTS = re.compile(r"\[FX\] counts .* \| hitTotal (\d+) .* host (\d+) us")


def window(path, a, b):
    return open(path, encoding="utf-8", errors="replace").read().splitlines()[a:b]


def total(lines):
    c = [(int(m.group(2)), int(m.group(1))) for m in (COUNTS.search(l) for l in lines) if m]
    return (c[-1][1] - c[0][1]) if len(c) >= 2 else 0


def main():
    wl, pl = sys.argv[1], sys.argv[2]
    wS, wE, pS, pE = (int(x) for x in sys.argv[3:7])
    relay = sys.argv[7] == "1"
    ww, pw = window(wl, wS, wE), window(pl, pS, pE)
    blood = [m for m in (BLOOD.search(l) for l in pw) if m and m.group(2) and m.group(3) != "-"]
    e = len(blood)
    hn, hw = total(pw), total(ww)
    print(f"native synced hits on the provoker: {e}; hit-FX StartFX calls: provoker {hn}, watcher {hw}")
    for m in blood[:12]:
        print(f"  blood {m.group(1)} -> {m.group(3)} wt {m.group(4)} a3 {m.group(5)} a5 {m.group(7)} sent {m.group(8)} at {int(m.group(9)) / 1e6:.2f}")
    if e < 3:
        print(f"FXCHECK E={e} HN={hn} HW={hw} INVALID")
        return
    if not relay:
        print(f"FXCHECK E={e} HN={hn} HW={hw} GAP={hw < 0.25 * hn}")
        return
    sent = [m for m in blood if m.group(8) == "1"]
    reps = [m for m in (REPLAY.search(l) for l in ww) if m]
    used = set()
    ok = 0
    for b in sent:
        tb = int(b.group(9))
        best = None
        for i, r in enumerate(reps):
            if i in used or r.group(1) != b.group(1) or r.group(2) != b.group(3):
                continue
            dt = int(r.group(9)) - tb
            if -50000 <= dt <= 300000 and r.group(6) == "1":
                best = i
                break
        if best is not None:
            used.add(best)
            ok += 1
    fx = sum(1 for r in reps if r.group(6) == "1")
    snd = sum(1 for r in reps if r.group(7) == "1" and r.group(8) == "1")
    f1 = len(sent) >= 0.9 * e
    f2 = bool(sent) and ok >= 0.9 * len(sent)
    f3 = hw >= fx
    print(f"  sent {len(sent)}, replays {len(reps)} (fx {fx}), paired within 0.3 s {ok}")
    print(f"FXCHECK E={e} HN={hn} HW={hw} F1={f1} F2={f2} F3={f3} S={snd}/{len(reps)} PASS={f1 and f2 and f3}")


if __name__ == "__main__":
    main()
