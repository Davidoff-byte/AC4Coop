"""crewkeep_judge.py <host log> <guest log> - S-crewkeep checks T and O (tools/scenarios/S-crewkeep.ps1).

T: '[Own] transfer <id>' lines (either copy) for NetIds that some copy logged as '[Deck] <id> owner on 2 ...'
   (an owner body standing on a player's Jackdaw, sync/deck kJackdaw = 2). PASS iff 0.
O: max owner= of '[Stats] owned self=' on each copy, counted from that copy's first '[Deck]' line (the sea phase).
   PASS iff <= 32 on both copies.
INVALID when no '[Deck] ... owner on 2' line exists (no Jackdaw crew was streamed).
Last line: VERDICT=PASS|FAIL|INVALID.
"""
import re
import sys

DECK = re.compile(r"\[Deck\] ([0-9A-F]{8}) owner on 2 ")
XFER = re.compile(r"\[Own\] transfer ([0-9A-F]{8}) -> peer (\d+) \(([^)]*)\)")
OWNED = re.compile(r"\[Stats\] owned self=\d+ .*? owner=(\d+) ")
O_MAX = 32


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read().splitlines()


def main():
    logs = [read(p) for p in sys.argv[1:3]]
    crew = set()
    for lines in logs:
        for ln in lines:
            m = DECK.search(ln)
            if m:
                crew.add(m.group(1))
    if not crew:
        print("no Jackdaw crew streamed ([Deck] ... owner on 2)")
        print("VERDICT=INVALID")
        return
    t = 0
    for name, lines in zip(("host", "guest"), logs):
        for ln in lines:
            m = XFER.search(ln)
            if m and m.group(1) in crew:
                t += 1
                if t <= 10:
                    print(f"T {name}: {ln.strip()[:160]}")
    omax = []
    for lines in logs:
        sea = False
        best = 0
        for ln in lines:
            if not sea and "[Deck]" in ln and "[Config]" not in ln:
                sea = True
            if sea:
                m = OWNED.search(ln)
                if m:
                    best = max(best, int(m.group(1)))
        omax.append(best)
    tp = t == 0
    op = all(o <= O_MAX for o in omax)
    print(f"Jackdaw crew NetIds {len(crew)}; T transfers {t} ({'PASS' if tp else 'FAIL'}); "
          f"O owner max host {omax[0]} guest {omax[1]} (<= {O_MAX}: {'PASS' if op else 'FAIL'})")
    print("VERDICT=" + ("PASS" if tp and op else "FAIL"))


if __name__ == "__main__":
    main()
