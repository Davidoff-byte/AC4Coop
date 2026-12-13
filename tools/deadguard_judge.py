"""S-deadguards judge (pre-registered 2026-12-13, before the first run; docs/v2/evidence/dead-guards-2026-12-13.md addendum).

Reads BOTH copies' logs, each from its start line (amended 2026-12-13 before rig v3's first run: dg2-hold0/1 showed the
rig's 8 kills split between the copies, 4 replica deaths on each, depending on which copy owned each soldier; the v2 judge
read the host only), and per copy pairs "[Own] replica dies as its owner <id> ... path a/b/c/d/e/f" with "[Own] replica corpse <id>: ...".

  V      >= 5 deaths, and >= 3 of them with the s6 idling pre-state (death path [3] == 4 and [4] == 26); else INVALID
  arm    "hold on" / "hold off" read from the corpse lines (all must agree)
  REPRO  (expected with ReplicaDieHold=0) >= 1 corpse "timeout" whose current alias is not its death action, or >= 1
         corpse with >= 50 replays: the s6 idling is reproduced
  FIXED  (ReplicaDieHold=1) every corpse "held", 0 "timeout", 0 "own", and >= 1 corpse with blocked > 0

Exit 0 always; the last line is "DG V=.. arm=.. REPRO=.. FIXED=.. deaths=.. pre42627=.. held=.. timeout=.. own=.. maxReplays=.. blocked=..".
Self-test: python deadguard_judge.py --selftest
"""
import re
import sys

DIES = re.compile(r"\[Own\] replica dies as its owner (\d?[0-9A-F]{8}) body \S+ \(playing ([0-9A-F]{8})\) path \??(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)")
CORPSE = re.compile(r"\[Own\] replica corpse (\d?[0-9A-F]{8}): (held|own|timeout), death action ([0-9A-F]{8})(?: \(recorded clip\))?, current ([0-9A-F]{8}) "
                    r"ratio [-\d.]+ after [\d.]+ s, (\d+) replays(?:, hold (on|off) blocked (\d+) last [0-9A-F]{8})?(?: path \??([\d/]+))?")


def judge(lines):
    deaths, corpses = {}, {}
    for ln in lines:
        m = DIES.search(ln)
        if m:
            deaths[m.group(1)] = [int(m.group(i)) for i in range(3, 9)]
            continue
        m = CORPSE.search(ln)
        if m:
            corpses[m.group(1)] = dict(kind=m.group(2), want=m.group(3), cur=m.group(4), replays=int(m.group(5)),
                                       hold=m.group(6) or "off", blocked=int(m.group(7) or 0), path=m.group(8) or "")
    pre = sum(1 for p in deaths.values() if p[3] == 4 and p[4] == 26)
    cs = [corpses[k] for k in deaths if k in corpses]
    holds = {c["hold"] for c in cs}
    arm = holds.pop() if len(holds) == 1 else ("mixed" if holds else "none")
    held = sum(1 for c in cs if c["kind"] == "held")
    tmo = sum(1 for c in cs if c["kind"] == "timeout")
    own = sum(1 for c in cs if c["kind"] == "own")
    maxr = max([c["replays"] for c in cs] or [0])
    blocked = sum(c["blocked"] for c in cs)
    v = len(deaths) >= 5 and pre >= 3
    repro = any(c["kind"] == "timeout" and c["cur"] != c["want"] for c in cs) or maxr >= 50
    fixed = len(cs) > 0 and len(cs) == len(deaths) and held == len(cs) and tmo == 0 and own == 0 and any(c["blocked"] > 0 for c in cs)
    return (f"DG V={v} arm={arm} REPRO={repro} FIXED={fixed} deaths={len(deaths)} pre42627={pre} corpses={len(cs)} "
            f"held={held} timeout={tmo} own={own} maxReplays={maxr} blocked={blocked}")


def selftest():
    d = "    1.0 1 I [Own] replica dies as its owner {id} body 1 (playing 6C64021C) path 1/2/3/{a}/{b}/{c} host 1 us"
    c = ("    2.0 1 I [Own] replica corpse {id}: {k}, death action 6C64021C, current {cur} ratio 0.78 after 10.00 s, {r} replays, "
         "hold {h} blocked {b} last 5BE5AA3E path 1/2/3/115/0/0 host 1 us")
    ids = ["0100000%d" % i for i in range(1, 7)]
    base = [d.format(id=i, a=4, b=26, c=27) for i in ids[:3]] + [d.format(id=i, a=4, b=5, c=6) for i in ids[3:]]
    ctl = base + [c.format(id=ids[0], k="timeout", cur="5BE5AA3E", r=255, h="off", b=0)] + \
          [c.format(id=i, k="held", cur="6C64021C", r=0, h="off", b=0) for i in ids[1:]]
    fix = base + [c.format(id=i, k="held", cur="6C64021C", r=1, h="on", b=8) for i in ids]
    r1, r2 = judge(ctl), judge(fix)
    assert "V=True" in r1 and "arm=off" in r1 and "REPRO=True" in r1 and "FIXED=False" in r1, r1
    assert "V=True" in r2 and "arm=on" in r2 and "REPRO=False" in r2 and "FIXED=True" in r2, r2
    few = [d.format(id=i, a=4, b=5, c=6) for i in ids] + fix[6:]
    assert "V=False" in judge(few), judge(few)                       # no s6 pre-state: INVALID
    one_tmo = fix[:-1] + [c.format(id=ids[-1], k="timeout", cur="5BE5AA3E", r=280, h="on", b=3)]
    assert "FIXED=False" in judge(one_tmo) and "REPRO=True" in judge(one_tmo)
    no_block = base + [c.format(id=i, k="held", cur="6C64021C", r=0, h="on", b=0) for i in ids]
    assert "FIXED=False" in judge(no_block)                          # held without one refusal is not the fix working
    # two copies, same NetId on each (one replica death per copy): both counted, never cross-paired
    import os, tempfile
    a = [d.format(id=ids[0], a=4, b=26, c=27), c.format(id=ids[0], k="timeout", cur="5BE5AA3E", r=255, h="off", b=0)]
    b = [d.format(id=ids[0], a=4, b=26, c=27)] * 1 + [d.format(id=i, a=4, b=26, c=27) for i in ids[1:4]] + \
        [c.format(id=i, k="held", cur="6C64021C", r=0, h="off", b=0) for i in ids[:4]]
    fa = tempfile.NamedTemporaryFile("w", delete=False, suffix=".txt"); fa.write("\n".join(a)); fa.close()
    fb = tempfile.NamedTemporaryFile("w", delete=False, suffix=".txt"); fb.write("\n".join(b)); fb.close()
    import subprocess
    out = subprocess.run([sys.executable, "-I", os.path.abspath(__file__), fa.name, "0", fb.name, "0"], capture_output=True, text=True).stdout
    os.unlink(fa.name); os.unlink(fb.name)
    assert "deaths=5" in out and "corpses=5" in out and "timeout=1" in out and "REPRO=True" in out and "V=True" in out, out
    print("selftest ok")


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--selftest":
        selftest()
        sys.exit(0)
    # usage: deadguard_judge.py <log> <startLine> [<log2> <startLine2>]
    lines = []
    args = sys.argv[1:]
    for i in range(0, len(args), 2):
        start = int(args[i + 1]) if i + 1 < len(args) else 0
        with open(args[i], encoding="utf-8", errors="replace") as f:
            # a NetId's replica death is on one copy; tag ids per copy so two copies never pair each other's lines
            lines += [ln.replace("replica dies as its owner ", "replica dies as its owner %d" % i).replace("replica corpse ", "replica corpse %d" % i)
                      for ln in f.read().splitlines()[start:]]
    print(judge(lines))
