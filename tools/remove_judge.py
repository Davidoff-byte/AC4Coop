"""S-ship-remove judge (tools/scenarios/S-ship-remove.ps1): the guest log (whole).
   py -3.14 tools/remove_judge.py <guest log> <arm 0|1>
Prints the removal probe lines' summary and a JUDGE line. Checks as pre-registered in the scenario header."""
import re
import statistics
import sys

AFTER = re.compile(r'\[Ship\] removed hull ([0-9A-F]{8}) \(via (its request|World::RemoveEntity)\): bodies within 30 m (-?\d+) before -> (-?\d+) after 3 s')


def main():
    lines = open(sys.argv[1], encoding='utf-8', errors='replace').read().splitlines()
    arm = int(sys.argv[2])
    rows = [(m.group(2), int(m.group(3)), int(m.group(4))) for l in lines for m in [AFTER.search(l)] if m]
    crewed = [(v, b, a) for v, b, a in rows if b >= 3]
    for v, b, a in rows:
        print(f'  removal via {v}: {b} -> {a}')
    ratios = [a / b for v, b, a in crewed]
    med = statistics.median(ratios) if ratios else None
    via_req = sum(1 for v, b, a in rows if v == 'its request')
    print(f'removals {len(rows)}, with >= 3 bodies before {len(crewed)}, via request {via_req}, median after/before '
          f'{med if med is None else round(med, 2)}')
    if arm == 0:
        res = {'H0': len(crewed) >= 2 and med is not None and med >= 0.5}
        print(f'H0 (arm 0): the bodies stay after World::RemoveEntity (median after/before >= 0.5 over >= 2 crewed removals): {res["H0"]}')
    else:
        res = {'H1': len(crewed) >= 2 and via_req >= 1 and med is not None and med <= 0.2}
        print(f'H1 (arm 1): the bodies go with a request release (median after/before <= 0.2 over >= 2 crewed removals, >= 1 via request): {res["H1"]}')
    print('JUDGE ' + ' '.join(f'{k}={v}' for k, v in res.items()))


if __name__ == '__main__':
    main()
