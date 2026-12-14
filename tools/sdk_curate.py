"""Generate the explicit SDK headers for engine modules that the SDK re-exports whole (naval, combat, player, crowd, env),
and check that every SDK header still lists every public name of its modules.

    py -3.14 tools/sdk_curate.py           write v2/sdk/{naval,combat,player,crowd,env}.h
    py -3.14 tools/sdk_curate.py --check   exit 1 when a generated header is out of date with its engine headers

Each public name declared at namespace scope in engine/<module>.h (functions, types, aliases, constants, the enumerators
of plain enums) becomes `using engine::<module>::<name>;` in its SDK sub-namespace, in declaration order. A using-declaration is the engine's own entity, so the SDK adds no machine code
(tools/text_identity.py proves it).
"""
from __future__ import annotations

import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ENGINE = os.path.join(ROOT, "v2", "engine")
SDK = os.path.join(ROOT, "v2", "sdk")

DOMAINS = {
    "naval": ("ships and the sea", [("ship", "ship", "AI and player ships: binding, hulls, crews, removal"),
                                    ("rules", "naval", "naval rules that assume one player"),
                                    ("state", "shipstate", "per-element damage stages"),
                                    ("fire", "shipfire", "broadsides"),
                                    ("look", "shiplook", "the player Jackdaw's look"),
                                    ("pvp", "pvp", "ship-vs-ship hits between the players"),
                                    ("fort", "fort", "fort towers, capture, map icons")]),
    "combat": ("fights and the AI around them", [("fight", "fight", "fight-hit counts"),
                                                 ("stim", "stim", "AI stimuli and guard sight"),
                                                 ("sense", "sense", "the perception sight-check owner guard"),
                                                 ("hitfx", "hitfx", "melee hit FX and sounds"),
                                                 ("assassin", "assassin", "assassinations"),
                                                 ("darts", "darts", "blowpipe dart effects"),
                                                 ("smoke", "smoke", "smoke bombs"),
                                                 ("coord", "coord", "gameplay coordinators (read-only)"),
                                                 ("coordgate", "coordgate", "the AI-coordinator gate"),
                                                 ("scguard", "scguard", "the statechart guard")]),
    "player": ("the player's game state beyond the body", [("gear", "gear", "the partner's equipment on its puppet"),
                                                           ("items", "itemtable", "the item -> entity table"),
                                                           ("buildlock", "buildlock", "our builds kept out of the engine's builder"),
                                                           ("save", "savegame", "the save layer"),
                                                           ("rewards", "rewards", "the engine's naval rewards"),
                                                           ("notoriety", "notoriety", "wanted level, land and naval"),
                                                           ("collect", "collect", "chests and collectibles"),
                                                           ("mission", "mission", "the story mission (read-only)"),
                                                           ("travel", "travel", "fast travel"),
                                                           ("mapicon", "mapicon", "a map icon that follows an entity"),
                                                           ("faction", "faction", "factions and hostility")]),
    "crowd": ("civilians and the crowd", [("keep", "crowdkeep", "the herder's keep of paired members"),
                                         ("load", "crowdload", "the crowd load radius")]),
    "env": ("weather and time of day", [("weather", "weather", "weather presets, wind, time of day")]),
}

KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof", "operator", "alignas", "decltype", "static_assert"}


def conditions(src: str) -> dict[int, str]:
    """The preprocessor condition each line is under ('' = always), for #if / #ifdef / #ifndef / #else / #endif."""
    stack, out = [], {}
    for i, line in enumerate(src.split("\n")):
        t = line.strip()
        m = re.match(r"#\s*(ifdef|ifndef|if|else|elif|endif)\b\s*(.*)", t)
        if m:
            k, e = m.group(1), m.group(2).split("//")[0].strip()
            if k == "ifdef": stack.append(f"defined({e})")
            elif k == "ifndef": stack.append(f"!defined({e})")
            elif k == "if": stack.append(f"({e})")
            elif k == "else" and stack: stack[-1] = f"!{stack[-1]}"
            elif k == "elif" and stack: stack[-1] = f"(!{stack[-1]} && ({e}))"
            elif k == "endif" and stack: stack.pop()
        out[i] = " && ".join(stack)
    return out


def strip(src: str) -> tuple[str, dict[int, str]]:
    """Code without comments (newlines kept), and the trailing // comment of each line."""
    notes = {}
    out = []
    for i, line in enumerate(src.split("\n")):
        m = re.search(r"//(.*)$", line)
        if m and '"' not in line[:m.start()]:
            notes[i] = m.group(1).strip()
            line = line[:m.start()]
        out.append(line)
    code = "\n".join(out)
    code = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), code, flags=re.S)
    code = re.sub(r"^[ \t]*#.*$", "", code, flags=re.M)
    return code, notes


def public_names(path: str, module: str) -> list[tuple[str, str]]:
    src = open(path, encoding="utf-8", errors="replace").read()
    code, notes = strip(src)
    conds = conditions(src)
    ns = f"namespace v2::engine::{module}"
    start = code.find(ns)
    if start < 0:
        raise SystemExit(f"{path}: no `{ns}`")
    i = code.index("{", start) + 1
    depth, stmt, stmt_line, names = 0, "", None, []
    line = code.count("\n", 0, i)
    inner = ""   # body of the current depth-1 brace (for plain enums)

    def take(s: str, body: str, ln: int):
        s = " ".join(s.split())
        if not s or s.startswith(("namespace", "template", "friend", "static_assert")):
            return
        note = conds.get(ln, "")   # the preprocessor condition the declaration is under
        m = re.match(r"(?:typedef\s+)?(struct|class|union)\s+(?:alignas\(\d+\)\s+)?(\w+)", s)
        if m:
            names.append((m.group(2), note)); return
        m = re.match(r"enum\s*(class\s+|struct\s+)?(\w+)?\s*(?::\s*[\w:]+)?\s*$", s)
        if m and s.startswith("enum"):
            if m.group(2):
                names.append((m.group(2), note))
            if not m.group(1):
                for e in body.split(","):
                    e = e.strip().split("=")[0].strip()
                    if re.fullmatch(r"\w+", e):
                        names.append((e, note))
            return
        m = re.match(r"using\s+(\w+)\s*=", s)
        if m:
            names.append((m.group(1), note)); return
        m = re.match(r"(?:inline\s+|static\s+)*constexpr\s+[\w:<>\s\*&]+?\s(\w+\s*(?:\[[^\]]*\])?\s*=.*)$", s)
        if m:   # constexpr T a = 1, b = 2;  (top-level commas only)
            depth_, part, parts = 0, "", []
            for ch in m.group(1):
                if ch in "({[": depth_ += 1
                if ch in ")}]": depth_ -= 1
                if ch == "," and depth_ == 0:
                    parts.append(part); part = ""
                else:
                    part += ch
            parts.append(part)
            for p_ in parts:
                n_ = re.match(r"\s*(\w+)", p_)
                if n_:
                    names.append((n_.group(1), note))
            return
        if "(" in s and not re.match(r"(?:inline\s+)?(?:static\s+)?constexpr\s+[\w:<>\s\*&]+\s+\w+\s*=", s):
            head = s[:s.index("(")]
            m = re.search(r"(\w+)\s*$", head)
            if m and m.group(1) not in KEYWORDS:
                names.append((m.group(1), note))
            return
        m = re.match(r"(?:extern\s+|inline\s+|static\s+|constexpr\s+|const\s+)*[\w:<>\s\*&]+?\b(\w+)\s*(?:\[[^\]]*\])?\s*(?:=|;|\{|$)", s)
        if m:
            names.append((m.group(1), note))

    while i < len(code):
        c = code[i]
        if c == "\n":
            line += 1
        if depth == 0:
            if c == "}":
                break
            if c == "{":
                depth = 1; inner = ""; head = stmt; head_line = stmt_line
            elif c == ";":
                take(stmt, "", stmt_line); stmt = ""; stmt_line = None
            else:
                if stmt_line is None and not c.isspace():
                    stmt_line = line
                stmt += c
        else:
            if c == "{":
                depth += 1
            elif c == "}":
                depth -= 1
                if depth == 0:
                    take(head, inner, head_line); stmt = ""; stmt_line = None
                    # `struct X {...} x;` / `};` : skip to the end of the declaration
                    j = i + 1
                    while j < len(code) and code[j] in " \t\r":
                        j += 1
                    if j < len(code) and code[j] == ";":
                        i = j
                    i += 1
                    continue
            if depth == 1:
                inner += c
        i += 1
    seen, out = set(), []
    for n, note in names:
        if n not in seen:
            seen.add(n); out.append((n, note))
    return out


def render(domain: str) -> str:
    what, mods = DOMAINS[domain]
    lines = ["#pragma once",
             f"// sdk::{domain} - {what}. GENERATED by tools/sdk_curate.py from the engine headers below: every public name, in",
             "// declaration order. Do not edit by hand; regenerate after an engine",
             "// module's API changes (`py -3.14 tools/sdk_curate.py`; `--check` runs in the pre-commit hook). Thread contracts,",
             "// receipts and measured runs are on each declaration in engine/<module>.h.",
             "// Binary: AC4BFSP.exe 1.08 only."]
    for _, mod, _ in mods:
        lines.append(f'#include "../engine/{mod}.h"')
    lines += ["", f"namespace v2::sdk::{domain} {{", ""]
    for sub, mod, desc in mods:
        names = public_names(os.path.join(ENGINE, mod + ".h"), mod)
        lines.append(f"// {sub}: {desc} (engine/{mod}.h, {len(names)} names)")
        lines.append(f"namespace {sub} {{")
        cur = ""
        for n, cond in names:
            if cond != cur:
                if cur:
                    lines.append("#endif")
                if cond:
                    lines.append(f"#if {cond}")
                cur = cond
            lines.append(f"using engine::{mod}::{n};")
        if cur:
            lines.append("#endif")
        lines.append(f"}}  // namespace {sub}")
        lines.append("")
    lines.append(f"}}  // namespace v2::sdk::{domain}")
    return "\n".join(lines) + "\n"


def main() -> int:
    check = "--check" in sys.argv
    stale = 0
    for d in DOMAINS:
        path = os.path.join(SDK, d + ".h")
        text = render(d)
        old = open(path, encoding="utf-8").read().replace("\r\n", "\n") if os.path.exists(path) else ""
        if old != text:
            stale += 1
            print(f"{'STALE' if check else 'wrote'} v2/sdk/{d}.h")
            if not check:
                open(path, "w", encoding="utf-8", newline="\n").write(text)
    if check:
        print(f"sdk curate: {len(DOMAINS)} generated header(s), {stale} stale: {'PASS' if not stale else 'FAIL'}")
    return 1 if (check and stale) else 0


if __name__ == "__main__":
    sys.exit(main())
