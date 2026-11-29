"""S-rebody judge: a guard one machine lost the body of, while the other machine keeps and owns it, gets a body back
there when its player returns (no missing guard, no second identity).

Usage: py -3.14 tools/rebody_judge.py <host log> <guest log> <host B> <host C> <host E> <guest C> <guest E>
(line numbers of the rig's phase lines). Prints the measures and a last line "JUDGE V=.. R1=.. R2=..":
  V   the host lost guards to the guest in phase B: >= 2 "[Own] transfer K -> peer 1 (unloaded here)" lines for NetIds
      the host allocated (top byte 0)
  R1  every one of the last 3 "[Stats] owned" lines of phase C on the host has missing40 <= 1 (the guest's streamed live
      guards within 40 m of the host's player with no body there)
  R2  the guest builds <= 1 replica ("[Own] replica built for") in phase C (each a NetId the host gave to a body the
      guest already shows: the second identity of S-kills-own run 8, two builds 1.8 s after the host's loss)
"""
import re
import sys

TRANSFER = re.compile(r"\[Own\] transfer ([0-9A-F]{8}) -> peer 1 \(unloaded here\)")
OWNED = re.compile(r"\[Stats\] owned self=\d+ .*?noBody40=(\d+) missing40=(\d+) ")
BUILT = re.compile(r"\[Own\] replica built for ([0-9A-F]{8})")
REBODY = re.compile(r"\[Own\] rebody ([0-9A-F]{8}): paired \(tier (\d)")


def lines(path):
    return open(path, encoding="utf-8", errors="replace").read().splitlines()


def main():
    hl, gl = lines(sys.argv[1]), lines(sys.argv[2])
    hB, hC, hE, gC, gE = (int(x) for x in sys.argv[3:8])
    lost = sorted({m.group(1) for m in (TRANSFER.search(l) for l in hl[hB:hC]) if m and m.group(1).startswith("00")})
    v = len(lost) >= 2
    print(f"host lost to the guest in B: {len(lost)} of its own NetIds {lost[:12]}")
    stats = [(int(m.group(1)), int(m.group(2))) for m in (OWNED.search(l) for l in hl[hC:hE]) if m]
    last = stats[-3:]
    r1 = len(last) == 3 and all(miss <= 1 for _, miss in last)
    print(f"host [Stats] owned in C: {len(stats)} lines, (noBody40, missing40) of the last 3: {last}; all: {stats}")
    builds = [m.group(1) for m in (BUILT.search(l) for l in gl[gC:gE]) if m]
    r2 = len(builds) <= 1
    print(f"guest replica builds in C: {len(builds)} {builds[:12]}")
    reb = [(m.group(1), m.group(2)) for m in (REBODY.search(l) for l in hl[hC:hE]) if m]
    print(f"host rebodied by pairing in C: {len(reb)} {reb[:12]} (of the lost: {sum(1 for k, _ in reb if k in lost)})")
    print(f"JUDGE V={v} R1={r1} R2={r2}")


if __name__ == "__main__":
    main()
