"""S-removeonce judge (pre-registered 2026-12-10, before its first run; see tools/scenarios/S-removeonce.ps1).

Reads one copy's phase1 log (DevTools build: the world-remove probe logs "[PeerShip] ghost world-removed (0x005A8AC0)
from <frames>" for the ghost it armed) and prints, per log:
  X   engine removals of a ghost: a probe line none of whose frames is 0070E88D (World::RemoveEntity, the wrapper our own
      ship::Remove calls), i.e. the engine queued it (R6 attempt 3: 00562182, a travel's World sweep sub_562110)
  D   double removals: an engine removal followed by our own "[Ship] remove partner ghost hull" before the next
      "[PeerShip] ghost of peer N built" (R6 attempt 3, host: the probe at 2226.4 s, ours at 2231.6 s, no destructor)
  K   skipped second removals ("removal is already queued (RemoveOnce)") and forgets ("the engine queued its removal")
  R   the last ghost event of the log is a build (each copy has the other's ghost again at the end)
Usage: removeonce_judge.py <arm 0|1> <log> [<log> ...]
Last line: "RO X=<n> D=<n> R=<bool> arm=<a> VERDICT=<PASS|FAIL|CONTROL OK|CONTROL BAD>".
  arm 1 PASS iff X >= 1, D == 0, R on every log.   arm 0 CONTROL OK iff X >= 1 and D >= 1 (the bug reproduces).
C (crash contexts) and F (travels) are judged by the scenario from the rig's output.
"""
import re
import sys

PROBE = re.compile(r"\[PeerShip\] ghost world-removed \(0x005A8AC0\) from ((?:[0-9A-F]{8} ?)+)")
OURS = re.compile(r"\[Ship\] remove partner ghost hull ([0-9A-F]+) via")
BUILT = re.compile(r"\[PeerShip\] ghost of peer \d+ built: ent ([0-9A-F]+)")
FORGOT = re.compile(r"\[PeerShip\] ghost of peer \d+: the engine queued its removal")
SKIP = re.compile(r"removal is already queued \(RemoveOnce\)")
GONE = re.compile(r"\[PeerShip\] ghost of peer \d+ removed:")


def judge(path):
    x = d = k = 0
    pending = False          # an engine removal of the current ghost, not yet followed by a build
    last = None              # 'built' | 'gone'
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = PROBE.search(line)
            if m:
                frames = m.group(1).split()
                if "0070E88D" not in frames:
                    x += 1; pending = True
                continue
            if BUILT.search(line):
                pending = False; last = "built"; continue
            if OURS.search(line):
                if pending: d += 1
                last = "gone"; continue
            if FORGOT.search(line) or SKIP.search(line):
                k += 1
                if FORGOT.search(line): last = "gone"
                continue
            if GONE.search(line):
                last = "gone"
    return x, d, k, last == "built"


def main():
    arm = int(sys.argv[1])
    X = D = 0; R = True
    for p in sys.argv[2:]:
        x, d, k, r = judge(p)
        print(f"{p}: X={x} D={d} K={k} R={r}")
        X += x; D += d; R = R and r
    # amendment 2026-12-10 (after arm 1 run 1, journal lesson 144): the fix must have run. Arm 1 counts K, the fix's own
    # forget / skip lines; K == 0 means every engine removal was caught by another guard first (a world reload): INVALID.
    Ktot = sum(judge(p)[2] for p in sys.argv[2:])
    if arm == 1:
        v = "INVALID" if Ktot == 0 else ("PASS" if (X >= 1 and D == 0 and R) else "FAIL")
    else:
        v = "CONTROL OK" if (X >= 1 and D >= 1) else "CONTROL BAD"
    print(f"RO X={X} D={D} K={Ktot} R={R} arm={arm} VERDICT={v}")


if __name__ == "__main__":
    main()
