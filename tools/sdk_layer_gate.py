"""SDK layer gate: the sync layer (v2/sync) reaches the engine only through the co-op SDK (v2/sdk).

    py -3.14 tools/sdk_layer_gate.py              exit 0 = PASS
    py -3.14 tools/sdk_layer_gate.py --selftest   proves each rule can fail (exit 0 = every planted violation caught)

Rules, per file in v2/sync (*.cpp, *.h), comments stripped first:
  L1  no #include of an engine header ("../engine/...")
  L2  no engine:: name (v2::engine is the SDK's implementation; sync code names sdk::...)
An exception is one line in tools/sdk_layer_allow.txt: `<file> <L1|L2> <text it allows>  # why`. The allowlist only
shrinks; a stale entry (the text is no longer in the file) fails too, so the list never lies about what is left.
"""
from __future__ import annotations

import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ALLOW = os.path.join(ROOT, "tools", "sdk_layer_allow.txt")
RULES = {
    "L1": re.compile(r'#\s*include\s*"\.\./engine/[^"]+"'),
    "L2": re.compile(r"(?<![\w:])(?:v2::)?engine::\w+"),
}


def strip_comments(src: str) -> str:
    # strings are kept (a log line naming engine::x is text, but no sync log does; keep it simple and strict)
    src = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), src, flags=re.S)
    return re.sub(r"//[^\n]*", "", src)


def load_allow() -> list[tuple[str, str, str]]:
    out = []
    if os.path.exists(ALLOW):
        for line in open(ALLOW, encoding="utf-8"):
            line = line.split("#", 1)[0].strip()
            if line:
                f, rule, text = line.split(None, 2)
                out.append((f, rule, text.strip()))
    return out


def scan(files: dict[str, str], allow: list[tuple[str, str, str]]) -> list[str]:
    errors, used = [], set()
    for name, src in sorted(files.items()):
        for n, line in enumerate(strip_comments(src).split("\n"), 1):
            for rule, rx in RULES.items():
                for m in rx.finditer(line):
                    hit = next((a for a in allow if a[0] == name and a[1] == rule and a[2] in line), None)
                    if hit:
                        used.add(hit)
                    else:
                        errors.append(f"{name}:{n}: {rule} {m.group(0)}")
    for a in allow:
        if a not in used:
            errors.append(f"stale allowlist entry (nothing left to allow): {' '.join(a)}")
    return errors


def sync_files() -> dict[str, str]:
    out = {}
    for p in glob.glob(os.path.join(ROOT, "v2", "sync", "*")):
        if p.endswith((".cpp", ".h")):
            out[os.path.basename(p)] = open(p, encoding="utf-8", errors="replace").read()
    return out


def selftest() -> int:
    cases = [
        ({"a.cpp": '#include "../engine/ship.h"\n'}, [], 1),
        ({"a.cpp": "void f() { engine::ship::Tick(); }\n"}, [], 1),
        ({"a.cpp": "void f() { v2::engine::npc::Take(0); }\n"}, [], 1),
        ({"a.cpp": "// engine::ship::Tick in a comment\n/* #include \"../engine/x.h\" */\n"}, [], 0),
        ({"a.cpp": "void f() { sdk::naval::ship::Tick(); }\n"}, [], 0),
        ({"a.cpp": "void f() { engine::ship::Tick(); }\n"}, [("a.cpp", "L2", "engine::ship::Tick")], 0),
        ({"a.cpp": "void f() {}\n"}, [("a.cpp", "L2", "engine::ship::Tick")], 1),   # stale entry
    ]
    bad = 0
    for i, (files, allow, want) in enumerate(cases):
        got = len(scan(files, allow))
        ok = (got > 0) == (want > 0)
        print(f"selftest {i}: {'ok' if ok else 'WRONG'} ({got} error(s), want {'some' if want else 'none'})")
        bad += not ok
    print("SELFTEST:", "PASS" if not bad else "FAIL")
    return 1 if bad else 0


def main() -> int:
    if "--selftest" in sys.argv:
        return selftest()
    files, allow = sync_files(), load_allow()
    errors = scan(files, allow)
    for e in errors:
        print(e)
    print(f"sdk layer: {len(files)} sync file(s), {len(allow)} allowlist entr{'y' if len(allow) == 1 else 'ies'}, "
          f"{len(errors)} problem(s): {'PASS' if not errors else 'FAIL'}")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
