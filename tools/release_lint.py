"""Release package lint (docs/v2/design/release-gate.md R7).

  py -3.14 tools/release_lint.py <package.zip> [--asi <sha256 prefix>] [--bridge <prefix>] [--launcher <prefix>]

Checks: the zip holds exactly the expected files; the ASI / bridge / launcher hashes start with the given prefixes (the
tested builds); no game files, dumps, logs, IDA data or saves; eos.ini only at files/eos/eos.ini; the packaged ini sets
every key of files/overrides.ini to its value. Exit 0 = PASS, 1 = FAIL. --selftest builds a good and three bad zips.
"""
import argparse
import configparser
import hashlib
import io
import re
import sys
import tempfile
import zipfile
from pathlib import Path

EXPECTED = {
    'AC4CoopLauncher.exe', 'README.txt',
    'files/AC4Coop.asi', 'files/AC4Coop.ini', 'files/dinput8.dll', 'files/known_builds.txt', 'files/collect.ps1',
    'files/overrides.ini',
    'files/eos/eos_bridge.exe', 'files/eos/EOSSDK-Win64-Shipping.dll', 'files/eos/XAudio2_9Redist.dll', 'files/eos/eos.ini',
    'files/coop_ui/LatoLatin-Regular.ttf', 'files/coop_ui/LatoLatin-Bold.ttf', 'files/coop_ui/OFL-Lato.txt',
}
OPTIONAL = {'GUIDE.md'}
BANNED = re.compile(r'(?i)(AC4BF(SP|MP)\.exe|\.forge$|\.i64$|\.idb$|\.dmp$|\.mdmp$|\.save$|phase1_log|bridge_\d+\.log|crashctx|\.pdb$|\.elf$)')

def ini_values(text):
    cp = configparser.ConfigParser(strict=False, interpolation=None, comment_prefixes=(';', '#'), inline_comment_prefixes=None)
    cp.optionxform = str
    cp.read_string(text)
    return cp

def lint(zpath, want):
    bad = []
    with zipfile.ZipFile(zpath) as z:
        names = {n.replace('\\', '/') for n in z.namelist() if not n.endswith('/')}
        missing = EXPECTED - names
        extra = names - EXPECTED - OPTIONAL
        if missing: bad.append(f'missing {sorted(missing)}')
        if extra: bad.append(f'unexpected {sorted(extra)}')
        for n in names:
            if BANNED.search(n): bad.append(f'banned file {n}')
        if [n for n in names if n.lower().endswith('eos.ini') and n != 'files/eos/eos.ini']: bad.append('eos.ini outside files/eos/')
        for key, path in (('asi', 'files/AC4Coop.asi'), ('bridge', 'files/eos/eos_bridge.exe'), ('launcher', 'AC4CoopLauncher.exe')):
            if path not in names: continue
            h = hashlib.sha256(z.read(path)).hexdigest()
            print(f'{key:8} {path} sha256 {h[:16]}')
            if want.get(key) and not h.startswith(want[key].lower()): bad.append(f'{key} sha256 {h[:8]} != tested {want[key]}')
        if 'files/AC4Coop.ini' in names and 'files/overrides.ini' in names:
            ini = ini_values(z.read('files/AC4Coop.ini').decode('utf-8', 'replace'))
            ov = ini_values(z.read('files/overrides.ini').decode('utf-8', 'replace'))
            n = 0
            for sec in ov.sections():
                for k, v in ov.items(sec):
                    n += 1
                    got = ini.get(sec, k, fallback=None)
                    if got is None or got.strip() != v.strip(): bad.append(f'ini [{sec}] {k}={got} != override {v}')
            print(f'overrides {n} key(s) checked against files/AC4Coop.ini')
    for b in bad: print('FAIL', b)
    print('release lint', 'PASS' if not bad else 'FAIL')
    return 0 if not bad else 1

def selftest():
    def make(drop=None, add=None, ini='[Coop]\nCoordGate=1\n', asi=b'asi'):
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, 'w') as z:
            for n in EXPECTED:
                if n == drop: continue
                data = asi if n == 'files/AC4Coop.asi' else ini.encode() if n == 'files/AC4Coop.ini' else \
                    b'[Coop]\nCoordGate=1\n' if n == 'files/overrides.ini' else b'x'
                z.writestr(n, data)
            if add: z.writestr(add, b'x')
        p = Path(tempfile.mkdtemp()) / 'p.zip'; p.write_bytes(buf.getvalue()); return p
    asi_h = hashlib.sha256(b'asi').hexdigest()[:8]
    cases = [('good', make(), {'asi': asi_h}, 0), ('game exe inside', make(add='files/AC4BFSP.exe'), {}, 1),
             ('override not applied', make(ini='[Coop]\nCoordGate=0\n'), {}, 1), ('wrong asi', make(), {'asi': 'deadbeef'}, 1),
             ('missing bridge', make(drop='files/eos/eos_bridge.exe'), {}, 1)]
    fails = 0
    for name, p, want, rc in cases:
        got = lint(p, want)
        ok = got == rc; fails += not ok
        print(f'--> {"ok " if ok else "BAD"} {name}\n')
    print(f'selftest {len(cases) - fails}/{len(cases)}')
    return 1 if fails else 0

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('zip', nargs='?')
    ap.add_argument('--asi'); ap.add_argument('--bridge'); ap.add_argument('--launcher')
    ap.add_argument('--selftest', action='store_true')
    a = ap.parse_args()
    if a.selftest: return selftest()
    return lint(a.zip, {'asi': a.asi, 'bridge': a.bridge, 'launcher': a.launcher})

if __name__ == '__main__':
    sys.exit(main())
