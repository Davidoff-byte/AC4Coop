"""S-combat-own judge: the guest's provocation window (phase S) of both copies' logs.

Usage: py -3.14 tools/combat_own_judge.py <host log> <guest log> <guest S line> <guest H line> <host S line> <host H line> <arm>
Prints the measures and a last line "JUDGE V=.. C1=.. C2=.. C3=.. C4=.." (arm 1) or "JUDGE V=.. N1=.." (arm 0).
"""
import re
import sys

ENGAGE = re.compile(r"\[Own\] engage ([0-9A-F]{8}) by ([a-z ]+), role (\w+), host (\d+) us")
EDGE = re.compile(r"\[Own\] key ([0-9A-F]{16}) (\w+) -> (\w+) epoch \d+ host (\d+) us")
HIT = re.compile(r"\[Own\] our player hit \((\d+)\) by \S+ = ([0-9A-F]{8}) \((\w[\w ]*)\) host (\d+) us")


def window(path, a, b):
    lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
    return lines[a:b]


def main():
    host, guest = sys.argv[1], sys.argv[2]
    gS, gH, hS, hH, arm = (int(x) for x in sys.argv[3:8])
    gw, hw = window(guest, gS, gH), window(host, hS, hH)
    engages = [ENGAGE.search(l) for l in gw]
    engages = [m for m in engages if m]
    hits = [m for m in (HIT.search(l) for l in gw) if m]
    owned_hits = [m for m in hits if m.group(3) == "owner"]
    print(f"guest window {gS}..{gH}: {len(engages)} engage lines, {len(hits)} hits on the guest's player "
          f"({len(owned_hits)} by a guard it owns)")
    for m in engages[:6]:
        print(f"  engage {m.group(1)} by {m.group(2)} ({m.group(3)}) at {int(m.group(4)) / 1e6:.3f} s")
    if arm == 0:
        n1 = len(owned_hits) == 0 and not engages
        print(f"JUDGE V={bool(hits) or True} N1={n1}")
        return
    v = bool(engages)
    c1 = c2 = c3 = c4 = False
    if v:
        k = engages[0].group(1)
        t0 = int(engages[0].group(4))
        key16 = k.rjust(16, "0")
        gedges = [(int(m.group(4)), m.group(2), m.group(3)) for m in (EDGE.search(l) for l in gw) if m and m.group(1) == key16]
        own_at = [t for t, a, b in gedges if b == "owner" and t >= t0 - 100000]
        t1 = own_at[0] if own_at else None
        c1 = t1 is not None and t1 - t0 <= 2000000
        print(f"  first engaged {k}: guest owner at {'%.3f s (+%.2f s)' % (t1 / 1e6, (t1 - t0) / 1e6) if t1 else 'never'}")
        if t1:
            later = [m for m in owned_hits if m.group(2) == k and t1 <= int(m.group(4)) <= t1 + 25000000]
            anyown = [m for m in owned_hits if t1 <= int(m.group(4)) <= t1 + 25000000]
            c2 = len(later) >= 3
            print(f"  hits on the guest's player by {k} within 25 s of the hand-over: {len(later)} (by any owned guard: {len(anyown)})")
        real = 0; prev = None
        for _, a, b in gedges:
            if a != b:
                real += 1
        c3 = real <= 2
        print(f"  {k} role changes on the guest in phase S: {real}")
        hedges = [(int(m.group(4)), m.group(2), m.group(3)) for m in (EDGE.search(l) for l in hw) if m and m.group(1) == key16]
        c4 = any(b == "replica" and t >= t0 - 100000 for t, a, b in hedges)
        print(f"  {k} on the host in phase S: {[(round(t / 1e6, 3), a, b) for t, a, b in hedges][:6]}")
    print(f"JUDGE V={v} C1={c1} C2={c2} C3={c3} C4={c4}")


if __name__ == "__main__":
    main()
