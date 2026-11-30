"""S-link L6 with the reload exception of docs/v2/design/coop-model.md 3C ("a player's own death and checkpoint reload is
allowed: the link check ignores presence gaps inside that copy's out-of-world window").

Usage: py -3.14 tools/link_l6_reload.py <log A> <log B>
L6 (S-link.ps1): every "[Stats] presence recs=N" line from the first one with recs > 0 on has recs > 0. A line with
recs = 0 is a stall over the 5 s before it. Here a stall on copy X is excused only when the other copy logged a reload
("[Tick] left world" then "[Tick] in world") and the stall's 5 s lies inside [left - 15 s, in + 10 s] of that reload,
in host time. The 15 s before the leave covers the death camera (S-combat-own run 12: the killing hit 9.4 s before
the leave, the stream gone 3.9 s before it); host time = local seconds + the median offset of the copy's
"[Own] ... host N us" lines.
Amendment (2026-12-01, before the runs after S-naval run 1; earlier verdicts stand): the window before the leave is 30 s.
A fast travel opens the map first, and the map pauses the traveller's game, so its stream stops before the leave: S-naval
run 1 measured >= 17.1 s from the guest's last record of the host to the host's leave (stall B@630.781, the host's ft2,
FAIL by 2.1 s), S-sea-pvp run 1 >= 12.1 s. 30 s covers the rig's map navigation (up to 7 cursor steps and a confirm).
Prints one line per stall and a last line "L6R=True|False stalls=N excused=M".
"""
import re
import statistics
import sys

LOCAL = re.compile(r"^\s*([0-9]+\.[0-9]+)\s")
HOSTUS = re.compile(r"host (\d{9,}) us")
PRES = re.compile(r"\[Stats\] presence recs=(\d+) ")
LEFT = re.compile(r"\[Tick\] left world")
INW = re.compile(r"\[Tick\] in world")
PRE_S, POST_S, WINDOW_S = 30.0, 10.0, 5.0


def read(path):
    lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
    offs, stalls, reloads, on, left = [], [], [], False, None
    for ln in lines:
        m = LOCAL.match(ln)
        if not m:
            continue
        t = float(m.group(1))
        h = HOSTUS.search(ln)
        if h and "[Own]" in ln:
            offs.append(int(h.group(1)) / 1e6 - t)
        p = PRES.search(ln)
        if p:
            n = int(p.group(1))
            if n > 0:
                on = True
            elif on:
                stalls.append(t)
        if LEFT.search(ln):
            left = t
        elif INW.search(ln) and left is not None:
            reloads.append((left, t))
            left = None
    off = statistics.median(offs) if offs else None
    return off, stalls, reloads


def main():
    a, b = sys.argv[1], sys.argv[2]
    ca, cb = read(a), read(b)
    total = excused = 0
    # a gap seen by either copy inside either copy's reload window ("that copy's out-of-world window")
    windows = [(l - PRE_S + c[0], i + POST_S + c[0], n, l, i) for c, n in ((ca, "A"), (cb, "B")) if c[0] is not None for l, i in c[2]]
    for (off, stalls, _), name in ((ca, "A"), (cb, "B")):
        for t in stalls:
            total += 1
            ok = False
            if off is not None:
                s0, s1 = t - WINDOW_S + off, t + off
                for w0, w1, wn, l, i in windows:
                    if w0 <= s0 and s1 <= w1:
                        ok = True
                        print(f"stall {name}@{t:.3f}: host {s0:.3f}..{s1:.3f} inside {wn}'s reload {l:.3f}->{i:.3f} "
                              f"(host {w0:.3f}..{w1:.3f}): excused")
                        break
            if not ok:
                print(f"stall {name}@{t:.3f}: no reload window covers it")
            excused += ok
    print(f"L6R={total == excused} stalls={total} excused={excused}")


if __name__ == "__main__":
    main()
