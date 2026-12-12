"""deck_census.py <pidA> <pidB> [--every 60] [--r 40] - every N s, per copy: characters within r m of its player,
split into kind=1 (Adewale-model: players / puppets) and role Pirate (crew). Prints one line per copy per sample.
Read-only (tools/pilot.py scan). Stops when a pid is gone."""
import re
import subprocess
import sys
import time

def scan(pid, r):
    try:
        out = subprocess.run([sys.executable, "-I", "tools/pilot.py", "--pid", str(pid), "scan", "--r", str(r)],
                             capture_output=True, text=True, timeout=30).stdout
    except Exception:
        return None
    if not out.strip():
        return None
    k1 = len(re.findall(r"kind=1 ", out)) - 1   # minus our own player
    pir = len(re.findall(r"\(Pirate\)", out))
    stacks = {}
    for m in re.finditer(r"kind=2 role=17\(Pirate\).*pos=\(([-\d.]+),([-\d.]+),([-\d.]+)\)", out):
        key = (round(float(m.group(1))), round(float(m.group(2))))
        stacks[key] = stacks.get(key, 0) + 1
    stacked = sum(v for v in stacks.values() if v >= 3)
    return k1, pir, stacked

def main():
    a, b = int(sys.argv[1]), int(sys.argv[2])
    every = int(sys.argv[sys.argv.index("--every") + 1]) if "--every" in sys.argv else 60
    r = sys.argv[sys.argv.index("--r") + 1] if "--r" in sys.argv else "40"
    t0 = time.time()
    while True:
        for pid in (a, b):
            s = scan(pid, r)
            if s is None:
                print(f"{time.time()-t0:6.0f}s pid {pid}: no scan", flush=True)
            else:
                print(f"{time.time()-t0:6.0f}s pid {pid}: others kind=1 {s[0]}  pirates {s[1]}  in stacks>=3 {s[2]}", flush=True)
        time.sleep(every)

if __name__ == "__main__":
    main()
