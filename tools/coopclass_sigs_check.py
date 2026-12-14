"""Offline oracle for the co-op classes gate (v2/engine/coopclass_sigs.h).

Reads the entry and slot tables from the header (the same text the plugin compiles) and checks them against the
reference AC4BFSP.exe (tools/paths.py KNOWN_EXE):
  - every entry's pattern matches at its VA;
  - entries marked unique have exactly one hit in the executable sections;
  - every vtable slot holds its entry's VA.
Exit 0 = all checks pass, 1 = any check fails. The plugin's own gate (coopclass::Gate) does the same at run time on the
loaded image; this script lets a pattern change be checked without starting the game.

    py tools\\coopclass_sigs_check.py
"""
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from pe import PE          # noqa: E402
import paths               # noqa: E402

HEADER = os.path.join(os.path.dirname(HERE), "v2", "engine", "coopclass_sigs.h")


def parse_header(text):
    entries = []
    for m in re.finditer(r'\{\s*"(\w+)",\s*0x([0-9A-Fa-f]+)u,\s*((?:"[^"]*"\s*)+),\s*(true|false)\s*\}', text):
        pat = "".join(re.findall(r'"([^"]*)"', m.group(3))).split()
        entries.append((m.group(1), int(m.group(2), 16), pat, m.group(4) == "true"))
    consts = {k: int(v, 16) for k, v in re.findall(r"constexpr uintptr_t (k\w+Vt)\s*=\s*0x([0-9A-Fa-f]+)u", text)}
    order = re.search(r"enum EntryId \{([^}]*)\}", text).group(1)
    ids = [s.strip() for s in order.split(",") if s.strip() and s.strip() != "kEntryCount"]
    slots = []
    for m in re.finditer(r'\{\s*"([^"]+)",\s*(k\w+Vt),\s*(\d+),\s*(k\w+)\s*\}', text):
        slots.append((m.group(1), consts[m.group(2)], int(m.group(3)), ids.index(m.group(4))))
    return entries, slots


def to_regex(pat):
    return b"".join(b"." if t.startswith("?") else re.escape(bytes([int(t, 16)])) for t in pat)


def main():
    entries, slots = parse_header(open(HEADER, encoding="utf-8").read())
    pe = PE(paths.KNOWN_EXE)
    code = [(s, pe.data[s["rawptr"]:s["rawptr"] + s["rawsize"]]) for s in pe.sections if s["chars"] & 0x20000000]
    fails = 0
    if not entries or not slots:
        print("FAIL no entries parsed"); return 1
    for name, va, pat, unique in entries:
        rx = to_regex(pat)
        at = re.match(rx, pe.bytes_at_va(va, len(pat)), re.S) is not None
        hits = []
        for s, blob in code:
            for m in re.finditer(rx, blob, re.S):
                hits.append(pe.image_base + s["vaddr"] + m.start())
                if len(hits) > 4:
                    break
        ok = at and (not unique or hits == [va])
        fails += not ok
        print(f"{'PASS' if ok else 'FAIL'} {name:20s} {va:#010x} len={len(pat):3d} at_va={at} hits={len(hits)}"
              f"{' (unique required)' if unique else ''}")
    for name, vt, slot, eid in slots:
        got = struct.unpack("<I", pe.bytes_at_va(vt + 4 * slot, 4))[0]
        want = entries[eid][1]
        ok = got == want
        fails += not ok
        print(f"{'PASS' if ok else 'FAIL'} {name:20s} {vt:#010x}[{slot}] = {got:#010x} (want {want:#010x})")
    print(f"VERDICT: {'OK' if fails == 0 else 'FAIL'} ({len(entries)} entries, {len(slots)} slots, {fails} failed)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
