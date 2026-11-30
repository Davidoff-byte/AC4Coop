"""S-stealth judge (phase 3D): the provoker's phase S window of both copies' logs (tools/scenarios/S-stealth.ps1 header).

Usage: py -3.14 tools/stealth_judge.py <host log> <guest log> <host S> <host E> <guest S> <guest E> <arm> <guest|host> <rig log>
<guest|host> = the provoker (host = the -Baseline run). Last line:
  arm 1:    "JUDGE V=.. D1=.. D2=.."
  arm 0:    "JUDGE V=.. N1=.."
  baseline: "BASELINE V=.. B1=.. delay=<s>|none"
A native reaction on the provoker's copy = a guard it owns there whose detection starts on its player ("[Own] detect K
start: role owner, target our player") or whose fight focuses its player ("[Own] engage K by its focus on us, role
owner"), or (from arm 1 run 1, after baseline B-1) that hits its player ("[Own] our player hit (n) by X = K (owner)").
t_in = the provoker's first "[Pilot] teleport ... host T us" line in the window (its arrival 6 m from the target).
Context v3 (rooftops, S-stealth header): no notoriety; a reaction also counts "[Own] aware K role owner: 7C a -> 8|12"
(a != b) or "7E x -> 10"; reactions by guards the provoker already owned before t_step are measures only.
"""
import re
import sys

TELE = re.compile(r"\[Pilot\] teleport -> .* host (\d+) us")
DETECT = re.compile(r"\[Own\] detect ([0-9A-F]{8}) start: role (\w+), target (.+?), stim target (.+?), dist ([-\d.]+) m host (\d+) us")
DETECT_NE = re.compile(r"\[Own\] detect \(no entry\) body \S+ start: target (.+?), stim target (.+?) host (\d+) us")
ENGAGE = re.compile(r"\[Own\] engage ([0-9A-F]{8}) by ([a-z ]+), role (\w+), host (\d+) us")
HIT = re.compile(r"\[Own\] our player hit \((\d+)\) by \S+ = ([0-9A-F]{8}) \((\w[\w ]*)\) host (\d+) us")
AWARE = re.compile(r"\[Own\] aware ([0-9A-F]{8}) role (\w+): 7C (\d+) -> (\d+), 7E (\d+) -> (\d+), react (\d+) -> (\d+), dist ([-\d.]+) m host (\d+) us")
EDGE = re.compile(r"\[Own\] key ([0-9A-F]{16}) (\w+) -> (\w+) epoch \d+ host (\d+) us")
TRANSFER = re.compile(r"\[Own\] transfer ([0-9A-F]{8}) -> peer (\d+) \(([^)]+)\) host (\d+) us")
D2_US, N1_US = 5000000, 20000000


def window(path, a, b):
    return open(path, encoding="utf-8", errors="replace").read().splitlines()[a:b]


def main():
    hl, gl = sys.argv[1], sys.argv[2]
    hS, hE, gS, gE, arm = (int(x) for x in sys.argv[3:8])
    prov, rig = sys.argv[8], sys.argv[9]
    hw, gw = window(hl, hS, hE), window(gl, gS, gE)
    pw, ow = (hw, gw) if prov == "host" else (gw, hw)
    rigl = open(rig, encoding="utf-8", errors="replace").read().splitlines()
    # V: the provoker is wanted (level >= 1 after the call), the host stood >= 15 m from the target (not in the baseline),
    # and the provoker arrived (a teleport line in its window)
    nm = next((re.search(r"notoriety max: .*level (-?\d+) -> (-?\d+)", l) for l in rigl if "notoriety max:" in l), None)
    wanted = (bool(nm) and int(nm.group(2)) >= 1) or not nm   # context v3 sets no notoriety
    hd = [float(m.group(1)) for m in (re.search(r"host stands ([-\d.]+) m from the target", l) for l in rigl) if m]
    host_far = prov == "host" or (bool(hd) and min(hd) >= 15.0)
    tele = [int(m.group(1)) for m in (TELE.search(l) for l in pw) if m]
    # choreography v2: the provoker steps to 14 m (t_step), then to 6 m (t_in); v1 runs had one teleport (t_step = t_in)
    t_step = tele[0] if tele else None
    t_in = tele[1] if len(tele) >= 2 else t_step
    v = wanted and host_far and t_in is not None
    print(f"V: notoriety {nm.group(0) if nm else 'no line'}; host distance in S {hd}; t_in {t_in / 1e6 if t_in else None}")
    det = [(int(m.group(6)), m.group(1), m.group(2), m.group(3), m.group(4), float(m.group(5))) for m in (DETECT.search(l) for l in pw) if m]
    dne = [m for m in (DETECT_NE.search(l) for l in pw) if m]
    eng = [(int(m.group(4)), m.group(1), m.group(2), m.group(3)) for m in (ENGAGE.search(l) for l in pw) if m]
    odet = [m for m in (DETECT.search(l) for l in ow) if m]
    hits = [(int(m.group(4)), m.group(2), m.group(3)) for m in (HIT.search(l) for l in pw) if m]
    print(f"provoker ({prov}) window: {len(det)} detect starts by entries, {len(dne)} by bodies with no entry, {len(eng)} engage lines; "
          f"the other copy: {len(odet)} detect starts")
    for t, k, role, tgt, st, d in det[:12]:
        print(f"  detect {k} role {role} target {tgt} (stim target {st}) at {d:.1f} m, {(t - t_in) / 1e6 if t_in else t / 1e6:+.3f} s")
    for t, k, role in hits[:8]:
        print(f"  our player hit by {k} ({role}), {(t - t_in) / 1e6 if t_in else t / 1e6:+.3f} s")
    for t, k, by, role in eng[:8]:
        print(f"  engage {k} by {by} role {role}, {(t - t_in) / 1e6 if t_in else t / 1e6:+.3f} s")
    aw = [(int(m.group(10)), m.group(1), m.group(2), int(m.group(3)), int(m.group(4)), int(m.group(5)), int(m.group(6)), float(m.group(9)))
          for m in (AWARE.search(l) for l in pw) if m]
    for t, k, role, a, b, c, d, dist in aw[:16]:
        print(f"  aware {k} role {role}: 7C {a}->{b} 7E {c}->{d} at {dist:.1f} m, {(t - t_in) / 1e6 if t_in else t / 1e6:+.3f} s")
    rd = sum(1 for _, _, role, tgt, _, _ in det if role == 'replica' and tgt == 'our player')   # -Blind's RB
    print(f"  detection starts by replica bodies on the provoker's copy: {rd}")
    reacts = sorted([(t, k, "detect") for t, k, role, tgt, _, _ in det if role == "owner" and tgt == "our player"] +
                    [(t, k, "fight focus") for t, k, by, role in eng if by == "its focus on us" and role == "owner"] +
                    [(t, k, "hit") for t, k, role in hits if role == "owner"] +
                    [(t, k, "awareness") for t, k, role, a, b, c, d, _ in aw if role == "owner" and ((b in (8, 12) and a != b) or d == 10)])
    if t_step is not None:
        reacts = [r for r in reacts if r[0] >= t_step]
        # guards the provoker already owned before t_step (by distance): measures only (context v3)
        full = open(hl if prov == 'host' else gl, encoding='utf-8', errors='replace').read().splitlines()
        last = {}
        for m in (EDGE.search(l) for l in full):
            if m and int(m.group(4)) < t_step: last[m.group(1)[8:]] = m.group(3)
        pre = {k for k, r in last.items() if r == 'owner'}
        if pre: print(f"  owned by the provoker before t_step: {sorted(pre)[:12]}")
        measured = [r for r in reacts if r[1] in pre] if prov != "host" else []
        if measured: print(f"  reactions by those (measures only): {[(r[1], r[2], round((r[0] - t_in) / 1e6, 3)) for r in measured][:8]}")
        if prov != "host":   # D2 / N1 only (header, context v3); the baseline's B1 counts the host's own guards (B-5 fix)
            reacts = [r for r in reacts if r[1] not in pre]
        print(f"  t_step {t_step / 1e6:.3f} s, t_in {t_in / 1e6:.3f} s ({(t_in - t_step) / 1e6:+.3f} s)")
    first = reacts[0] if reacts else None
    if first:
        print(f"  first native reaction on the provoker's copy: {first[2]} by {first[1]} at {(first[0] - t_in) / 1e6:+.3f} s")
    # near claims: logged by the giving machine (the owner) as "[Own] transfer K -> peer P (near claim)"
    near_o = [(int(m.group(4)), m.group(1)) for m in (TRANSFER.search(l) for l in ow) if m and m.group(3) == "near claim"]
    near_p = [(int(m.group(4)), m.group(1)) for m in (TRANSFER.search(l) for l in pw) if m and m.group(3) == "near claim"]
    print(f"  near claims granted: by the other copy {len(near_o)} {[k for _, k in near_o][:10]}, by the provoker's {len(near_p)}")
    if prov == "host":
        b1 = v and first is not None and first[0] - t_in <= D2_US
        print(f"BASELINE V={v} B1={b1} delay={'%.3f' % ((first[0] - t_in) / 1e6) if first else 'none'}")
        return
    if arm == 0:
        n1 = not [r for r in reacts if t_in is not None and r[0] - t_in <= N1_US] and not near_o and not near_p
        print(f"JUDGE V={v} N1={n1} RD={rd}")
        return
    d2 = first is not None and first[0] - t_in <= D2_US
    d1 = first is not None and any(k == first[1] and t <= first[0] for t, k in near_o)
    print(f"JUDGE V={v} D1={d1} D2={d2} RD={rd}")


if __name__ == "__main__":
    main()
