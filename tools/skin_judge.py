"""skin_judge.py - is the partner's drawn body where its entity is? ([Coop] PuppetSkinDiag, krys 2026-12-14 ledge report:
the body stood still while its weapons moved with the player).

Reads the viewer's [Skin] lines (10 Hz, v2/sync/avatar.cpp): entity position, the skeleton's current pose root (pose+0,
read before our own refresh), the pose pointer and the skeleton's frame stamp (+0x2C4).
  K1 pose root within 0.5 m of the entity on >= 99 % of samples (the control: ground ctx 4 must pass on its own; if ground
     fails, the assumption root == entity from sub_43ACE0 / sub_42AC30 is wrong and the run is INVALID for K1)
  K2 the stamp or pose changes between consecutive samples on >= 95 % of samples (the pose keeps being swapped)
Per context the same numbers are printed, so a ledge context that pins the pose shows up by itself. Bars written before
any run. Exit 0 PASS, 1 FAIL, 2 INVALID.

  py tools\\skin_judge.py <viewer phase1 log>
"""
import collections
import re
import sys

SKIN = re.compile(r"\[Skin\] peer \d+ t=(\d+) ent=\S+ root=\S+ d=([\d.]+)(?: sroot=\S+)? flags=([0-9A-F]{2}) pose=([0-9A-F]{8}) stamp=(\d+) "
                  r"swaps=\d+ ctx=(-?\d+)")


def main(path):
    rows = [(int(m[1]), float(m[2]), m[4], int(m[5]), int(m[6])) for m in map(SKIN.search, open(path, encoding="utf-8", errors="replace")) if m]
    if len(rows) < 100:
        print(f"INVALID: {len(rows)} [Skin] samples (need 100; PuppetSkinDiag=1?)")
        return 2
    by = collections.defaultdict(lambda: [0, 0, 0])   # ctx -> n, near, swapped
    for prev, cur in zip(rows, rows[1:]):
        b = by[cur[4]]
        b[0] += 1
        b[1] += cur[1] <= 0.5
        b[2] += cur[2] != prev[2] or cur[3] != prev[3]
    for c, (n, near, sw) in sorted(by.items()):
        print(f"ctx {c}: n={n} root near {near / n * 100:.1f} % swapped {sw / n * 100:.1f} %")
    g = by.get(4)
    if not g or g[0] < 50 or g[1] / g[0] < 0.99:
        print("INVALID: the ground control does not hold (root == entity is not how this pose works)")
        return 2
    n = sum(b[0] for b in by.values()); near = sum(b[1] for b in by.values()); sw = sum(b[2] for b in by.values())
    k1, k2 = near / n >= 0.99, sw / n >= 0.95
    print(f"K1 root near entity {near}/{n} = {near / n * 100:.1f} %  {'PASS' if k1 else 'FAIL'}")
    print(f"K2 pose swapped {sw}/{n} = {sw / n * 100:.1f} %  {'PASS' if k2 else 'FAIL'}")
    print("VERDICT:", "PASS" if k1 and k2 else "FAIL")
    return 0 if k1 and k2 else 1


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print(__doc__)
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
