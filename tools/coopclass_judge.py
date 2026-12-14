"""Judge the co-op classes live check (docs/v2/re/coop-classes.md, C1-C3) from two S-anim runs: a control with
[Coop] CoopClasses=0 and a run with 1, same rig, same game copy.

    py -3.14 tools/coopclass_judge.py --off HOST0.txt JOIN0.txt --on HOST1.txt JOIN1.txt
    py -3.14 tools/coopclass_judge.py --selftest

Per copy of the ON run:
  C1  "[CoopClass] gate ok" logged                                      (else the classes were off: FAIL)
  C2  the last "[Stats] coopclass" line: adopts >= 1 and human updates > 0
  C3  the partner's puppet keeps its update rate: median "applies" per 5 s stats window (from "[Stats] avatar") within
      10 % of the same copy role in the control run, and "own update is silent" warnings no more than control + 1
And the control must show the classes off (no "[Stats] coopclass" line), so the comparison means something.
Exit 0 = PASS, 1 = FAIL, 2 = INVALID (a log missing, or too few stats windows to judge C3).
"""
from __future__ import annotations

import re
import statistics
import sys

GATE = re.compile(r"\[CoopClass\] gate ok")
CC = re.compile(r"\[Stats\] coopclass adopts=(\d+) already=(\d+) refused=(\d+) releases=(\d+) updates human=(\d+) animal=(\d+)")
AV = re.compile(r"\[Stats\] avatar peer=\d+ .*? puppet=(\S+) .*?applies=(\d+) .*? gen=(\d+)")
SILENT = re.compile(r"its own update is silent for 2 s")


def read(path: str) -> list[str]:
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read().splitlines()


def apply_rate(lines: list[str]) -> list[int]:
    """applies per stats window, consecutive windows of the same puppet only."""
    out, prev = [], None
    for l in lines:
        m = AV.search(l)
        if not m:
            continue
        key = (m.group(1), m.group(3))
        n = int(m.group(2))
        if prev and prev[0] == key and n >= prev[1] and key[0] not in ("00000000", "(nil)", "0"):
            out.append(n - prev[1])
        prev = (key, n)
    return out


def judge_copy(name: str, on: list[str], off: list[str]) -> tuple[str, list[str]]:
    notes, verdict = [], "PASS"
    def fail(msg):
        nonlocal verdict
        verdict = "FAIL"; notes.append("FAIL " + msg)
    if not any(GATE.search(l) for l in on):
        fail("C1 no '[CoopClass] gate ok' in the ON run")
    cc = [CC.search(l) for l in on]
    cc = [m for m in cc if m]
    if not cc:
        fail("C2 no '[Stats] coopclass' line in the ON run")
    else:
        a, al, rf, rl, hu, an = map(int, cc[-1].groups())
        notes.append(f"C2 adopts={a} already={al} refused={rf} releases={rl} updates human={hu} animal={an}")
        if a < 1 or hu == 0:
            fail("C2 nothing adopted or no class update ran")
    if any(CC.search(l) for l in off):
        notes.append("INVALID control: '[Stats] coopclass' in the OFF run (classes were on)")
        verdict = "INVALID" if verdict == "PASS" else verdict
    r_on, r_off = apply_rate(on), apply_rate(off)
    s_on, s_off = sum(bool(SILENT.search(l)) for l in on), sum(bool(SILENT.search(l)) for l in off)
    if len(r_on) < 6 or len(r_off) < 6:
        notes.append(f"C3 INVALID: {len(r_on)} / {len(r_off)} avatar stats windows (need 6 each)")
        if verdict == "PASS":
            verdict = "INVALID"
    else:
        m_on, m_off = statistics.median(r_on), statistics.median(r_off)
        notes.append(f"C3 applies per 5 s: on {m_on} off {m_off}; silent warnings on {s_on} off {s_off}")
        if m_off <= 0 or abs(m_on - m_off) > 0.10 * m_off:
            fail("C3 puppet update rate changed by more than 10 %")
        if s_on > s_off + 1:
            fail("C3 more 'own update is silent' warnings than control")
    return verdict, [f"[{name}] {n}" for n in notes]


def main(argv: list[str]) -> int:
    if "--selftest" in argv:
        return selftest()
    try:
        off = argv[argv.index("--off") + 1: argv.index("--off") + 3]
        on = argv[argv.index("--on") + 1: argv.index("--on") + 3]
        logs_off, logs_on = [read(p) for p in off], [read(p) for p in on]
    except (ValueError, OSError, IndexError) as e:
        print(f"coopclass INVALID ({e})")
        return 2
    verdicts = []
    for name, a, b in (("host", logs_on[0], logs_off[0]), ("join", logs_on[1], logs_off[1])):
        v, notes = judge_copy(name, a, b)
        verdicts.append(v)
        print("\n".join(notes))
    final = "FAIL" if "FAIL" in verdicts else "INVALID" if "INVALID" in verdicts else "PASS"
    print(f"coopclass {final} (host {verdicts[0]}, join {verdicts[1]})")
    return {"PASS": 0, "FAIL": 1, "INVALID": 2}[final]


def selftest() -> int:
    def av(applies, puppet="1A2B3C4D", gen=1):
        return f"[Stats] avatar peer=1 poses=1 anims=1 aliasChanges=0 alias=0 world=1 puppet={puppet} spawns=1 spawnFails=0 despawns=0 applies={applies} aliasSet=0 x gen={gen} farDrops=0"
    off = [av(300 * i) for i in range(10)]
    on_ok = ["[CoopClass] gate ok (2 entries, 2 slots, 2 tables, 0 failed): CoopHuman, CoopAnimal built"] + \
            [av(298 * i) for i in range(10)] + ["[Stats] coopclass adopts=3 already=0 refused=1 releases=0 updates human=900 animal=0"]
    on_slow = on_ok[:1] + [av(200 * i) for i in range(10)] + on_ok[-1:]
    on_nogate = on_ok[1:]
    on_noadopt = on_ok[:-1] + ["[Stats] coopclass adopts=0 already=0 refused=0 releases=0 updates human=0 animal=0"]
    ok = True
    ok &= judge_copy("t", on_ok, off)[0] == "PASS"
    ok &= judge_copy("t", on_slow, off)[0] == "FAIL"
    ok &= judge_copy("t", on_nogate, off)[0] == "FAIL"
    ok &= judge_copy("t", on_noadopt, off)[0] == "FAIL"
    ok &= judge_copy("t", on_ok, off + on_ok[-1:])[0] == "INVALID"       # control had the classes on
    ok &= judge_copy("t", on_ok[:3] + on_ok[-1:], off)[0] == "INVALID"   # too few windows
    ok &= apply_rate([av(10), av(20, puppet="FFFF0000"), av(35, puppet="FFFF0000")]) == [15]   # a respawn restarts the count
    print("SELFTEST:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
