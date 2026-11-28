"""v2 config gate (docs/v2/ARCHITECTURE.md R5, s4): the shipped template v2/AC4Coop.ini and the key table in
v2/core/config.cpp must agree. Every template key is in the table, every table key is in the template, and every
template value equals the code default (so a missing key changes nothing).

  py -3.14 tools/v2_ini_check.py [ini]  exit 0 = PASS (ini: another file to check against the table)
"""
import pathlib
import re
import sys

root = pathlib.Path(__file__).resolve().parent.parent
table_src = (root / 'v2' / 'core' / 'config.cpp').read_text(encoding='utf-8')
ini_src = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else root / 'v2' / 'AC4Coop.ini').read_text(encoding='utf-8')

table = {}
for m in re.finditer(r'\bI\("(\w+)",\s*"(\w+)",\s*\w+,\s*(-?\d+),', table_src):
    table[(m[1].lower(), m[2].lower())] = (m[1], m[2], m[3])
for m in re.finditer(r'\bS\("(\w+)",\s*"(\w+)",\s*\w+,\s*"([^"]*)",', table_src):
    table[(m[1].lower(), m[2].lower())] = (m[1], m[2], m[3])

ini, sec = {}, ''
for line in ini_src.splitlines():
    s = line.strip()
    if not s or s[0] in ';#':
        continue
    if s.startswith('[') and s.endswith(']'):
        sec = s[1:-1]
        continue
    if '=' in s:
        k, v = s.split('=', 1)
        ini[(sec.lower(), k.strip().lower())] = (sec, k.strip(), v.strip())

problems = []
for key, (s, k, v) in ini.items():
    if key not in table:
        problems.append(f'template key [{s}] {k} is not in the config table')
    elif table[key][2] != v:
        problems.append(f'[{s}] {k}: template {v!r} != code default {table[key][2]!r}')
for key, (s, k, d) in table.items():
    if key not in ini:
        problems.append(f'table key [{s}] {k} (default {d!r}) is missing from the template')
for p in problems:
    print(p)
print(f'v2 ini check: {len(table)} table keys, {len(ini)} template keys, {len(problems)} problem(s):',
      'PASS' if not problems else 'FAIL')
sys.exit(1 if problems else 0)
