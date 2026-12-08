"""two_machine_judge.py - S-2pc (docs/v2/evidence/two-machine.md): judge a two-machine session from both sides' logs.

Usage: py -3.14 tools/two_machine_judge.py <host zip|dir|log> <guest zip|dir|log> [--min-minutes 20]
A zip is the bundle 2PC-COLLECT.bat makes; it is extracted into a new temp folder and only read as text. A folder is
searched for phase1_log_*.txt, AC4Coop_crashctx_*.txt and *.dmp. The session log is the newest phase1 log that has
"[Net] host:" (host side) or "[Net] join:" (guest side).
Prints one line per check and a last line "S-2pc PASS (internet|LAN|EOS DIRECT|EOS RELAYED)", "S-2pc INCOMPLETE ..." or "S-2pc FAIL ...".
Exit 0 = PASS, 1 = FAIL or INCOMPLETE, 2 = usage / input error. Standard library only.
"""
import ipaddress
import os
import re
import statistics
import subprocess
import sys
import tempfile
import time
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
LINE = re.compile(r"^\s*([0-9]+\.[0-9]+)\s+\d+\s+[A-Z]\s(.*)$")


def gather(arg, tmp):
    """-> list of file paths from a zip, a folder or a single file."""
    if os.path.isfile(arg) and arg.lower().endswith(".zip"):
        dst = tempfile.mkdtemp(prefix="s2pc_", dir=tmp)
        with zipfile.ZipFile(arg) as z:
            for info in z.infolist():
                base = os.path.basename(info.filename)
                if not base or not re.match(r"^(phase1_log_\d+\.txt|AC4Coop_crashctx_\d+_\d+\.txt|.*\.dmp|AC4Coop\.ini|preflight\.txt)$", base, re.I):
                    continue
                path = os.path.join(dst, base)
                with z.open(info) as src, open(path, "wb") as out:
                    out.write(src.read())
                ts = time.mktime(info.date_time + (0, 0, -1))   # keep the zip's time: "newest log" is by time
                os.utime(path, (ts, ts))
        arg = dst
    if os.path.isdir(arg):
        return [os.path.join(arg, f) for f in os.listdir(arg)]
    if os.path.isfile(arg):
        d = os.path.dirname(os.path.abspath(arg))
        pid = re.search(r"phase1_log_(\d+)\.txt$", arg)
        extra = [os.path.join(d, f) for f in os.listdir(d) if pid and re.match(rf"AC4Coop_crashctx_{pid.group(1)}_\d+\.txt$", f)]
        return [arg] + extra
    raise SystemExit(f"not found: {arg}")


def read(path):
    out = []
    for ln in open(path, encoding="utf-8", errors="replace").read().splitlines():
        m = LINE.match(ln)
        if m:
            out.append((float(m.group(1)), m.group(2)))
    return out


def session(files, role):
    logs = [f for f in files if re.search(r"phase1_log_\d+\.txt$", f)]
    logs.sort(key=os.path.getmtime, reverse=True)
    # prefer a log of the kit's mode (host / join), else any log of that role (a manual same-PC run fails C1)
    for tag in (("[Net] host: mode=host", "[Net] host:") if role == "host" else ("[Net] join: mode=join", "[Net] join:")):
        for f in logs:
            lines = read(f)
            if any(tag in t for _, t in lines):
                return f, lines
    return None, []


def find(lines, pat):
    r = re.compile(pat)
    return [(t, m) for t, s in lines for m in [r.search(s)] if m]


def recovered_downs(lines):
    """times of link drops that came back up later (per peer)."""
    pending, out = {}, []
    for t, m in find(lines, r"\[Net\] link (down|up) peer (\d+)"):
        p = m.group(2)
        if m.group(1) == "down":
            pending[p] = t
        elif p in pending:
            out.append(pending.pop(p))
    return out


def saw_leave(lines):
    if find(lines, r"\[Net\] peer \d+ left"):
        return True
    last = {}
    for t, m in find(lines, r"\[Net\] link (down|up) peer (\d+)"):
        last[m.group(2)] = m.group(1)
    return any(v == "down" for v in last.values())


def p95(xs):
    xs = sorted(xs)
    return xs[min(len(xs) - 1, int(len(xs) * 0.95))] if xs else float("inf")


def classify(ip):
    a = ipaddress.ip_address(ip)
    return "LAN" if (a.is_private or a.is_loopback or a.is_link_local or a in ipaddress.ip_network("100.64.0.0/10")) else "internet"


def main(argv):
    args = [a for a in argv if not a.startswith("--")]
    mins = 20.0
    if "--min-minutes" in argv:
        mins = float(argv[argv.index("--min-minutes") + 1])
        args = [a for a in args if a != argv[argv.index("--min-minutes") + 1]]
    if len(args) != 2:
        print(__doc__)
        return 2
    tmp = tempfile.mkdtemp(prefix="s2pc_")
    fh, fg = gather(args[0], tmp), gather(args[1], tmp)
    hp, H = session(fh, "host")
    gp, G = session(fg, "guest")
    print(f"host log  {hp}\nguest log {gp}")
    if not H or not G:
        print("S-2pc FAIL (no host or no guest session log)")
        return 1
    r = {}

    # B1 build
    bh, bg = find(H, r"\[Build\] asi=(\w+) commit=(\w+) tree=(\w+)"), find(G, r"\[Build\] asi=(\w+) commit=(\w+) tree=(\w+)")
    if bh and bg:
        (_, mh), (_, mg) = bh[0], bg[0]
        r["B1"] = mh.group(1) == mg.group(1) and mh.group(3) == "clean" and mg.group(3) == "clean"
        print(f"B1={r['B1']} host {mh.group(1)[:12]} {mh.group(2)} {mh.group(3)} | guest {mg.group(1)[:12]} {mg.group(2)} {mg.group(3)}")
    else:
        r["B1"] = False
        print("B1=False (no [Build] line)")

    # C1 / C2 roles and join
    r["C1"] = bool(find(H, r"\[Net\] host: mode=host")) and bool(find(G, r"\[Net\] join: mode=join"))
    hj, gj = find(H, r"\[Net\] peer ([1-9]\d*) joined"), find(G, r"\[Net\] peer 0 joined")
    r["C2"] = bool(hj) and bool(gj)
    print(f"C1={r['C1']}  C2={r['C2']} (host saw peer {hj[0][1].group(1) if hj else '-'} join at {hj[0][0] if hj else '-'} s; "
          f"guest joined at {gj[0][0] if gj else '-'} s)")
    tgt = find(G, r"(?:JoinCode|join by code) (\S+) -> host ([\d.]+):(\d+)")
    verdict = find(H, r"\[Lobby\] host verdict=(\w+)")
    kind = classify(tgt[-1][1].group(2)) if tgt else "unknown"
    # EOS transport (docs/v2/design/eos-core.md): the game talks to its bridge on 127.0.0.1, so the address says nothing;
    # the kind is the bridge's link type. EOS does not expose the peer's address: internet vs LAN is the testers' word.
    eos = find(G, r"\[Eos\] state=connected link=(\w+)")
    if eos:
        kind = "EOS " + "/".join(dict.fromkeys(m.group(1) for _, m in eos))
    print(f"C3 joined {tgt[-1][1].group(2) + ':' + tgt[-1][1].group(3) if tgt else '-'} ({kind}); host verdict "
          f"{verdict[-1][1].group(1) if verdict else '-'}")

    # L1 linked time (guest's live stats lines for the host)
    gnet = find(G, r"\[Stats\] net peer=0 live=1 rx=(\d+) tx=(\d+) lost=(\d+) .*?rtt=(\d+) offset=(-?\d+) sync=(\d)")
    linked = (gnet[-1][0] - gnet[0][0]) / 60.0 if len(gnet) > 1 else 0.0
    r["L1"] = linked >= mins
    print(f"L1={r['L1']} linked {linked:.1f} min (bar {mins:g})")

    # L2 recovered drops outside reload windows (same windows as link_l6_reload.py)
    sys.path.insert(0, HERE)
    import link_l6_reload as l6
    oh, _, rh = l6.read(hp)
    og, _, rg = l6.read(gp)
    windows = [(l - l6.PRE_S + c, i + l6.POST_S + c) for c, rel in ((oh, rh), (og, rg)) if c is not None for l, i in rel]
    allowed = max(linked, 0.0) / 10.0
    l2 = True
    for name, lines, off in (("host", H, oh), ("guest", G, og)):
        downs = recovered_downs(lines)
        bad = [t for t in downs if off is None or not any(w0 <= t + off <= w1 for w0, w1 in windows)]
        ok = len(bad) <= allowed
        l2 &= ok
        print(f"L2 {name}: {len(downs)} recovered drops, {len(bad)} outside reloads (allowed {allowed:.1f}) -> {ok}"
              + (f" at {', '.join(f'{t:.1f}' for t in bad[:8])} s" if bad else ""))
    r["L2"] = l2

    # L3 loss on each copy's last stats line for the partner
    l3 = True
    for name, lines, pat in (("host", H, r"\[Stats\] net peer=[1-9]\d* live=\d rx=(\d+) tx=\d+ lost=(\d+)"),
                             ("guest", G, r"\[Stats\] net peer=0 live=\d rx=(\d+) tx=\d+ lost=(\d+)")):
        s = find(lines, pat)
        if not s:
            l3 = False
            print(f"L3 {name}: no [Stats] net line")
            continue
        rx, lost = int(s[-1][1].group(1)), int(s[-1][1].group(2))
        frac = lost / (rx + lost) if rx + lost else 1.0
        l3 &= frac <= 0.02
        print(f"L3 {name}: rx {rx} lost {lost} ({frac * 100:.2f} %)")
    r["L3"] = l3

    # K1 clock residual about a least-squares line; K2 rtt
    pts = [(t, int(m.group(5))) for t, m in gnet if m.group(6) == "1"]
    if len(pts) >= 3:
        ts, ys = [p[0] for p in pts], [p[1] for p in pts]
        mt, my = statistics.fmean(ts), statistics.fmean(ys)
        vt = sum((t - mt) ** 2 for t in ts)
        k = sum((t - mt) * (y - my) for t, y in pts) / vt if vt else 0.0
        res = [abs(y - (my + k * (t - mt))) for t, y in pts]
        k1 = p95(res)
    else:
        k, k1 = 0.0, float("inf")
    r["K1"] = len(pts) >= 100 and k1 <= 2000
    rtts = [int(m.group(4)) for _, m in gnet]
    print(f"K1={r['K1']} n {len(pts)} residual p95 {k1:.0f} us (drift {k:.2f} us/s)  K2 rtt median "
          f"{statistics.median(rtts) / 1000 if rtts else 0:.1f} ms p95 {p95(rtts) / 1000 if rtts else 0:.1f} ms")

    # P1 presence stalls outside reloads. Amendment 1 (2026-12-05, before run 1; dry run try 2): each log is cut at its
    # copy's final link down that never came back (the partner quit at the end), so the windows after it are not stalls.
    def cut(path, lines, tag):
        last = {}
        for t, m in find(lines, r"\[Net\] link (down|up) peer (\d+)"):
            last[m.group(2)] = (m.group(1), t)
        ends = [t for kind, t in last.values() if kind == "down"]
        if not ends:
            return path, None
        at = min(ends)
        dst = os.path.join(tempfile.mkdtemp(prefix="s2pc_cut_", dir=tmp), os.path.basename(path))
        keep = []
        for ln in open(path, encoding="utf-8", errors="replace").read().splitlines():
            m = LINE.match(ln)
            if m and float(m.group(1)) > at:
                break
            keep.append(ln)
        open(dst, "w", encoding="utf-8").write("\n".join(keep) + "\n")
        return dst, at
    hc, hat = cut(hp, H, "host")
    gc, gat = cut(gp, G, "guest")
    out = subprocess.run([sys.executable, os.path.join(HERE, "link_l6_reload.py"), hc, gc], capture_output=True, text=True).stdout
    last = out.strip().splitlines()[-1] if out.strip() else ""
    r["P1"] = last.startswith("L6R=True")
    print(f"P1={r['P1']} {last} (cut at the partner's final leave: host {hat if hat is not None else '-'} s, guest "
          f"{gat if gat is not None else '-'} s)")

    # P2 reliable beats
    pres = {}
    for name, lines in (("host", H), ("guest", G)):
        s = find(lines, r"\[Stats\] presence .*beatsOut=(\d+) beatsIn=(\d+) beatGaps=(\d+)")
        pres[name] = tuple(int(x) for x in s[-1][1].groups()) if s else None
    if pres["host"] and pres["guest"]:
        gaps = pres["host"][2] == 0 and pres["guest"][2] == 0
        hl, gl = saw_leave(H), saw_leave(G)
        dirs = [("host", "guest")] if hl and not gl else [("guest", "host")] if gl and not hl else [("host", "guest"), ("guest", "host")]
        ok = all(pres[a][1] >= pres[b][0] - 6 for a, b in dirs)
        r["P2"] = gaps and ok
        print(f"P2={r['P2']} host out/in/gaps {pres['host']} guest {pres['guest']}; checked "
              f"{', '.join(f'{a} in >= {b} out - 6' for a, b in dirs)}")
    else:
        r["P2"] = False
        print("P2=False (no [Stats] presence line)")

    # A1 the partner's body
    r["A1"] = bool(find(H, r"\[Avatar\] puppet of peer \d+ spawned")) and bool(find(G, r"\[Avatar\] puppet of peer \d+ spawned"))
    print(f"A1={r['A1']}")

    # X1 crash files of the session processes, dumps in the bundles
    pids = [re.search(r"phase1_log_(\d+)", p).group(1) for p in (hp, gp)]
    # by file name: on one PC both bundles hold the same game folder's files (dry run try 3: one file listed twice)
    crash = list({os.path.basename(f): f for f in fh + fg if re.search(rf"AC4Coop_crashctx_({pids[0]}|{pids[1]})_\d+\.txt$", f)}.values())
    dumps = list({os.path.basename(f): f for f in fh + fg if f.lower().endswith(".dmp")}.values())
    r["X1"] = not crash and not dumps
    print(f"X1={r['X1']} crash contexts {len(crash)} dumps {len(dumps)}" + (f": {', '.join(os.path.basename(f) for f in crash + dumps)}" if crash or dumps else ""))

    # coverage (report only)
    def mx(lines, pat):
        v = [float(m.group(1)) for _, m in find(lines, pat)]
        return f"{max(v):g}" if v else "none"

    def lastv(lines, pat):
        v = find(lines, pat)
        return v[-1][1].group(1) if v else "none"
    print(f"coverage: reloads host {len(find(H, r'\[Tick\] left world'))} guest {len(find(G, r'\[Tick\] left world'))}; "
          f"owned entries max host {mx(H, r'\[Stats\] owned self=\d+ entries=(\d+)')} guest {mx(G, r'\[Stats\] owned self=\d+ entries=(\d+)')}; "
          f"AI ships host tracked max {mx(H, r'\[Stats\] ships host tracked=(\d+)')} guest bound max {mx(G, r'\[Stats\] ships guest entries=\d+ bound=(\d+)')}; "
          f"peership builds host {lastv(H, r'\[Stats\] peership tx=\d+ rx=\d+ ghost=\S+ asks=\d+ askFail=\d+ builds=(\d+)')} "
          f"guest {lastv(G, r'\[Stats\] peership tx=\d+ rx=\d+ ghost=\S+ asks=\d+ askFail=\d+ builds=(\d+)')}; "
          f"naval guest toHost {lastv(G, r'\[Stats\] naval .*?toHost=(\d+)')} host applied {lastv(H, r'\[Stats\] naval .*?applied=(\d+)')}; "
          f"worldtime guest applied {lastv(G, r'\[Stats\] worldtime .*?applied=(\d+)')}; weather guest rx {lastv(G, r'\[Stats\] weather .*?rx=(\d+)')}; "
          f"board lines host {len(find(H, r'\[Board'))} guest {len(find(G, r'\[Board'))}")

    gating = ["B1", "C1", "C2", "L1", "L2", "L3", "K1", "P1", "P2", "A1", "X1"]
    failed = [k for k in gating if not r[k]]
    print("S-2pc " + ("PASS" if not failed else "INCOMPLETE" if failed == ["L1"] else "FAIL")
          + f" ({kind})" + (f" - not met: {' '.join(failed)}" if failed else ""))
    return 0 if not failed else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
