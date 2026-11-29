"""Native step-back baseline (S-combat-own -Native): how a guard fights a passive player on its own machine, with no
hand-over, in the same 25 s window that S-combat-own's C2 uses.

Usage: py -3.14 tools/native_fight_judge.py <provoker log> <S line> <H line>
From the provoker's log in phase S: the first engaged guard K (first "[Own] engage" line), the hits on our player
("[Own] our player hit") within 25 s of it, by K and by any guard, and K's per-second "[Own] fight" lines: seconds in
path 377 (the step-back seen when C2 failed), and how many of K's hits came before its first 377 second.
Last line: "BASELINE k=K hitsFirst=N hitsAll=M sec377=S hitsBefore377=B first377=+T c2=True|False"
(c2: hitsFirst >= 3, S-combat-own's C2 bar).
"""
import re
import sys

ENGAGE = re.compile(r"\[Own\] engage ([0-9A-F]{8}) by ([a-z ]+), role (\w+), host (\d+) us")
HIT = re.compile(r"\[Own\] our player hit \((\d+)\) by \S+ = ([0-9A-F]{8}) \((\w[\w ]*)\) host (\d+) us")
FIGHT = re.compile(r"\[Own\] fight ([0-9A-F]{8}) path (\d+)/(\d+) .* stage (\d+) .* hp (\d+) dead (\d) host (\d+) us")
WINDOW_US = 25000000


def main():
    lines = open(sys.argv[1], encoding="utf-8", errors="replace").read().splitlines()[int(sys.argv[2]):int(sys.argv[3])]
    eng = [m for m in (ENGAGE.search(l) for l in lines) if m]
    if not eng:
        print("no engage line in phase S")
        print("BASELINE k=none hitsFirst=0 hitsAll=0 sec377=0 hitsBefore377=0 first377=none c2=False")
        return
    k, t0 = eng[0].group(1), int(eng[0].group(4))
    print(f"first engaged {k} by {eng[0].group(2)} (role {eng[0].group(3)}) at {t0 / 1e6:.3f} s; engage lines: {[m.group(1) for m in eng][:8]}")
    hits = [(int(m.group(4)), m.group(2), m.group(3)) for m in (HIT.search(l) for l in lines) if m and t0 <= int(m.group(4)) <= t0 + WINDOW_US]
    first = [t for t, a, _ in hits if a == k]
    fights = [(int(m.group(7)), int(m.group(2)), int(m.group(4)), int(m.group(6))) for m in (FIGHT.search(l) for l in lines)
              if m and m.group(1) == k and t0 <= int(m.group(7)) <= t0 + WINDOW_US]
    s377 = [t for t, p, _, dead in fights if p == 377 and not dead]
    f377 = s377[0] if s377 else None
    before = sum(1 for t in first if f377 is None or t < f377)
    print(f"  hits within 25 s: {len(hits)} ({len(first)} by {k}) at " +
          ", ".join(f"+{(t - t0) / 1e6:.1f} s {a}" for t, a, _ in hits[:12]))
    print(f"  {k} fight lines: {len(fights)}, paths " + " ".join(f"{p}/{st}" for _, p, st, _ in fights[:30]))
    print(f"BASELINE k={k} hitsFirst={len(first)} hitsAll={len(hits)} sec377={len(s377)} hitsBefore377={before} "
          f"first377={'+%.1f' % ((f377 - t0) / 1e6) if f377 else 'none'} c2={len(first) >= 3}")


if __name__ == "__main__":
    main()
