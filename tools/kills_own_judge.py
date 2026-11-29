"""S-kills-own judge: kills of either player reach both copies (coop-model.md 3C), on the kill phase of both logs.

Usage: py -3.14 tools/kills_own_judge.py <host log> <guest log> <host K line> <guest K line>
Each lethal pilot lifehit ("[Pilot] lifehit ent=P ... requested <= 0") in the kill phase is mapped to a NetId on the
killer's copy: the first "[Own] hit on replica K ... body P" (a request: the target is a replica there) or
"[Own] body K dead here: role owner ... body P" (its own body) within 1.5 s. Case = killer + target role there:
HH, HG (host kills a replica, owned by the guest), GG, GH. A kill qualifies when the other copy has a body for K
("[Own] death of K known here: ... body yes", or a "body K dead here" line).
Prints the measures and a last line "JUDGE V=.. K1=.. K2=..":
  V   every case has >= 1 qualifying kill
  K1  every qualifying kill reads dead on both copies ("[Own] body K dead here") within 2 s of its lifehit, host time
  K2  no "[Own] body K alive again here" line for a killed K on either copy after its kill
"""
import re
import statistics
import sys

LOCAL = re.compile(r"^\s*([0-9]+\.[0-9]+)\s")
HOSTUS = re.compile(r"host (\d{9,}) us")
LIFEHIT = re.compile(r"\[Pilot\] lifehit ent=([0-9A-Fa-f]+) svc=\w+ life (-?\d+) -> requested (-?\d+) -> now (-?\d+)")
REQ = re.compile(r"\[Own\] hit on replica ([0-9A-F]{8}): amount (-?\d+) to owner peer (\d+), body ([0-9A-Fa-f]+) host (\d+) us")
BODY = re.compile(r"\[Own\] body ([0-9A-F]{8}) (dead|alive again) here: role (\w+), life state (-?\d+), body ([0-9A-Fa-f]+), hp (\d+) host (\d+) us")
KNOWN = re.compile(r"\[Own\] death of ([0-9A-F]{8}) known here: role (\w+), body (yes|no), life state (-?\d+) host (\d+) us")
APPLIED = re.compile(r"\[Own\] damage applied to ([0-9A-F]{8}): amount (-?\d+), life (-?\d+) -> (-?\d+)( \(kill\))?, body ([0-9A-Fa-f]+) host (\d+) us")
MAP_US, DEAD_US = 1500000, 2000000


def read(path, start):
    lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
    offs = []
    for ln in lines:
        m, h = LOCAL.match(ln), HOSTUS.search(ln)
        if m and h and "[Own]" in ln:
            offs.append(int(h.group(1)) - int(float(m.group(1)) * 1e6))
    off = statistics.median(offs) if offs else 0
    ev = {"hit": [], "req": [], "body": [], "known": [], "applied": []}
    for ln in lines[start:]:
        m = LOCAL.match(ln)
        if not m:
            continue
        local_us = int(float(m.group(1)) * 1e6)
        if (x := LIFEHIT.search(ln)) and int(x.group(3)) <= 0:
            ev["hit"].append((local_us + off, x.group(1).upper().rjust(8, "0"), int(x.group(2))))
        elif x := REQ.search(ln):
            ev["req"].append((int(x.group(5)), x.group(1), x.group(4).upper().rjust(8, "0"), int(x.group(3))))
        elif x := BODY.search(ln):
            ev["body"].append((int(x.group(7)), x.group(1), x.group(2), x.group(3), x.group(5).upper().rjust(8, "0")))
        elif x := KNOWN.search(ln):
            ev["known"].append((int(x.group(5)), x.group(1), x.group(2), x.group(3)))
        elif x := APPLIED.search(ln):
            ev["applied"].append((int(x.group(7)), x.group(1), int(x.group(3)), int(x.group(4)), bool(x.group(5))))
    return ev


def main():
    hlog, glog, hk, gk = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
    cp = {"host": read(hlog, hk), "guest": read(glog, gk)}
    other = {"host": "guest", "guest": "host"}
    kills = []
    for who in ("host", "guest"):
        ev = cp[who]
        for t, ent, life in ev["hit"]:
            k = role = None
            cands = [(rt, key, "replica") for rt, key, body, _ in ev["req"] if body == ent and 0 <= rt - t <= MAP_US]
            cands += [(bt, key, r) for bt, key, st, r, body in ev["body"] if st == "dead" and body == ent and 0 <= bt - t <= MAP_US]
            if cands:
                _, k, role = min(cands)
            kills.append((who, t, ent, life, k, role))
    cases = {"HH": [], "HG": [], "GG": [], "GH": []}
    k1 = k2 = True
    for who, t, ent, life, k, role in kills:
        if not k:
            print(f"  {who} lifehit {ent} at {t / 1e6:.3f} s (life {life}): no NetId (no request or own death line within 1.5 s)")
            continue
        case = ("H" if who == "host" else "G") + ("H" if (role == "owner") == (who == "host") else "G")
        if role not in ("owner", "replica"):
            print(f"  {who} lifehit {ent} = {k} at {t / 1e6:.3f} s: role {role} there, no case")
            continue
        o = other[who]
        dead_k = [bt for bt, key, st, _, _ in cp[who]["body"] if key == k and st == "dead" and bt >= t - 100000]
        dead_o = [bt for bt, key, st, _, _ in cp[o]["body"] if key == k and st == "dead" and bt >= t - 100000]
        body_o = any(key == k and b == "yes" for _, key, _, b in cp[o]["known"]) or bool(dead_o)
        rev = [(c, bt) for c in ("host", "guest") for bt, key, st, _, _ in cp[c]["body"] if key == k and st == "alive again" and bt > t]
        app = [(at, cur, nxt, kill) for at, key, cur, nxt, kill in cp[o]["applied"] if key == k and at >= t]
        lag_k = (dead_k[0] - t) / 1e6 if dead_k else None
        lag_o = (dead_o[0] - t) / 1e6 if dead_o else None
        ok = lag_k is not None and lag_o is not None and lag_k <= DEAD_US / 1e6 and lag_o <= DEAD_US / 1e6
        print(f"  {case}: {who} kills {k} ({role} there, body {ent}) at {t / 1e6:.3f} s: dead on the {who} "
              f"{'+%.3f s' % lag_k if lag_k is not None else 'never'}, on the {o} {'+%.3f s' % lag_o if lag_o is not None else 'never'}"
              f"{'' if body_o else ' (no body on the ' + o + ': not counted)'}"
              f"{'; owner applied %d -> %d%s +%.3f s' % (app[0][1], app[0][2], ' (kill)' if app[0][3] else '', (app[0][0] - t) / 1e6) if role == 'replica' and app else ''}"
              f"{'; ALIVE AGAIN on ' + ', '.join('%s +%.3f s' % (c, (bt - t) / 1e6) for c, bt in rev) if rev else ''}")
        if rev:
            k2 = False
        if not body_o:
            continue
        cases[case].append(ok)
        k1 = k1 and ok
    v = all(cases.values())
    print("  cases: " + ", ".join(f"{c} {sum(x)}/{len(x)}" for c, x in cases.items()))
    print(f"JUDGE V={v} K1={k1 and v} K2={k2}")


if __name__ == "__main__":
    main()
