"""Generate the SDK API reference (docs/v2/sdk/API.md) from v2/sdk/*.h and the engine headers they re-export.

    py -3.14 tools/sdk_doc.py           write docs/v2/sdk/API.md
    py -3.14 tools/sdk_doc.py --check   exit 1 when API.md is not what this script would write (pre-commit)

For every SDK name: the namespace it is in, the engine declaration it is (first declaring line in v2/engine/<module>.h),
and the comment written on it there or on the SDK line. Nothing here is hand-written per name, so the reference cannot
drift from the headers.
"""
from __future__ import annotations

import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SDK = ROOT / "v2" / "sdk"
ENG = ROOT / "v2" / "engine"
OUT = ROOT / "docs" / "v2" / "sdk" / "API.md"
ORDER = ["world", "entity", "spawn", "spawnfeed", "puppet", "coop", "plugin", "ai", "drive", "avatar", "math",
         "naval", "combat", "player", "crowd", "env"]

USING = re.compile(r"^\s*using\s+engine::((?:\w+::)*)(\w+)\s*;\s*(?://\s*(.*))?$")
NS_OPEN = re.compile(r"^\s*namespace\s+([\w:]+)\s*\{")
NS_CLOSE = re.compile(r"^\s*\}\s*//\s*namespace")
INLINE = re.compile(r"^\s*(?:inline\s+|static\s+)*(?:constexpr\s+)?(struct|class|enum class|enum|[\w:<>*&\s]+?)\s+(\w+)\s*[({:;=]")
_cache: dict[pathlib.Path, list[str]] = {}


def lines(p: pathlib.Path) -> list[str]:
    if p not in _cache:
        _cache[p] = p.read_text(encoding="utf-8", errors="replace").splitlines()
    return _cache[p]


def head_comment(ls: list[str]) -> str:
    out = []
    for l in ls:
        if l.startswith("#pragma"):
            continue
        if not l.startswith("//"):
            break
        t = l[2:].strip()
        if t.startswith("#pragma"):
            continue
        out.append(t)
    return " ".join(out)


def engine_decl(module: str, name: str) -> tuple[str, str, str]:
    """(file, declaration line, comment above it) for engine::<module>::<name>."""
    cands = [ENG / (module.split("::")[-1] + ".h")] + sorted(ENG.glob("*.h"))
    pat = re.compile(r"\b" + re.escape(name) + r"\b")
    for p in cands:
        if not p.exists():
            continue
        ls = lines(p)
        if p != cands[0] and not any(re.search(r"namespace\s+[\w:]*\b" + re.escape(module.split("::")[-1]) + r"\b", l) for l in ls):
            continue
        for i, l in enumerate(ls):
            s = l.strip()
            if not s or s.startswith(("//", "#", "*", "using ")) or not pat.search(s.split("//")[0]):
                continue
            code = s.split("//")[0].strip()
            if not re.search(r"(\(|\bstruct\b|\bclass\b|\benum\b|=|;|\{)", code):
                continue
            if re.search(r"\b" + re.escape(name) + r"\s*\(", code) and re.match(r"^(return|if|for|while)\b", code):
                continue
            cm, j = [], i - 1
            while j >= 0 and ls[j].strip().startswith("//"):
                cm.insert(0, ls[j].strip()[2:].strip())
                j -= 1
            trail = s.split("//", 1)[1].strip() if "//" in s else ""
            note = " ".join(cm[-6:] + ([trail] if trail else []))
            return p.relative_to(ROOT).as_posix(), code.rstrip("{").strip(), note
    return "", "", ""


def md(s: str) -> str:
    return s.replace("|", "\\|").replace("<", "&lt;").replace(">", "&gt;")


def header_doc(p: pathlib.Path) -> tuple[list[str], int]:
    ls = lines(p)
    out = [f"## {p.name}", "", head_comment(ls), ""]
    ns: list[str] = []
    cur = None
    n = 0
    seen: set = set()
    for idx, l in enumerate(ls):
        if l.lstrip().startswith("#"):
            continue
        m = NS_OPEN.match(l)
        if m:
            ns.append(m.group(1))
            continue
        if NS_CLOSE.match(l):
            if ns:
                ns.pop()
            continue
        full = "::".join(x for x in ns)
        if not full:
            continue
        m = USING.match(l)
        entry = None
        if m:
            mod, name, note = m.group(1).rstrip(":"), m.group(2), (m.group(3) or "").strip()
            f, decl, enote = engine_decl(mod, name)
            where = f"`engine::{mod}::{name}`" + (f" ({f})" if f else "")
            text = note if note else ""
            if enote and enote not in text:
                text = enote if text in enote else text + " " + enote
            entry = (name, decl, where, text)
        elif (ma := re.match(r"^namespace\s+(\w+)\s*=\s*([\w:]+)\s*;", l)):
            entry = (ma.group(1), l.strip(), "alias of `" + ma.group(2).lstrip(":") + "`", "every name of " + ma.group(2).lstrip(":"))
        elif re.match(r"^[A-Za-z]", l) and not re.match(r"^(using|namespace|return|template)\b", l) and re.search(r"(\(|^struct|^class|^enum)", l):
            mm = INLINE.match(l)
            if mm:
                name = mm.group(2)
                cm, j = [], idx - 1
                while j >= 0 and ls[j].strip().startswith("//") and not ls[j].startswith("// sdk::"):
                    cm.insert(0, ls[j].strip()[2:].strip())
                    j -= 1
                entry = (name, l.strip().split("{")[0].strip(), "SDK (" + p.name + ")", " ".join(cm[-6:]))
        if not entry or (full, entry[0]) in seen:
            continue
        seen.add((full, entry[0]))
        if full != cur:
            out += ["", f"### `{full.replace('v2::', '')}`", "", "| Name | Declaration | Source | Notes |", "|---|---|---|---|"]
            cur = full
        name, decl, where, text = entry
        out.append(f"| `{name}` | {('`' + md(decl)[:160] + '`') if decl else ''} | {where} | {md(text)[:400]} |")
        n += 1
    return out + [""], n


def build() -> str:
    hs = [SDK / (h + ".h") for h in ORDER if (SDK / (h + ".h")).exists()]
    hs += [p for p in sorted(SDK.glob("*.h")) if p not in hs and p.name != "sdk.h"]
    body, total = [], 0
    for p in hs:
        d, n = header_doc(p)
        body += d
        total += n
    top = ["# AC4Coop SDK - API reference", "",
           "GENERATED by `tools/sdk_doc.py` from `v2/sdk/*.h` and the engine headers they re-export; do not edit by hand",
           "(`--check` runs in the pre-commit hook). Overview, rules and examples: [README.md](README.md).", "",
           f"{total} names in {len(hs)} headers. Binary: AC4BFSP.exe 1.08 only (AC4BFMP.exe is not covered).",
           "Notes are the comments written on each declaration; the thread rule a name needs is in them or in its engine header.", ""]
    return "\n".join(top + body).rstrip() + "\n"


def main() -> int:
    text = build()
    if "--check" in sys.argv:
        cur = OUT.read_text(encoding="utf-8").replace("\r\n", "\n") if OUT.exists() else ""
        ok = cur == text
        print("sdk_doc:", "PASS" if ok else "FAIL (run py -3.14 tools/sdk_doc.py)")
        return 0 if ok else 1
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(text, encoding="utf-8", newline="\n")
    print(f"wrote {OUT.relative_to(ROOT)} ({text.count(chr(10))} lines)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
