"""udp_probe.py - stands in for the game on the bridge's local UDP side (docs/design/eos-transport.md, bridge slice 1).

Binds 127.0.0.1:<game-port> (the mod's LocalPort, default 47801), sends sequenced datagrams to the local bridge
(127.0.0.1:<bridge-port>, default 47900) and counts what comes back. With the remote bridge started with --echo, every
datagram travels: probe -> bridge -> EOS P2P -> remote bridge -> EOS P2P -> bridge -> probe.

    py -3.14 tools/eos_bridge/udp_probe.py [--bridge-port 47900] [--game-port 47801]

Phases mirror the spike: 576 B @60 Hz x600, 1170 B @30 Hz x300, plus an oversize 1400 B check (expected: dropped by the
bridge, counted as tooBig). PASS = loss < 2 % on the first two phases and 0 oversize datagrams back.
"""
import argparse, socket, statistics, struct, time

MAGIC = 0x50425541  # 'AUBP'


def phase(sock, dst, name, count, size, hz, pid):
    step = 1.0 / hz
    sent, rtts, seen = 0, [], set()
    t_next = time.perf_counter()
    deadline = t_next + count * step + 8.0
    while time.perf_counter() < deadline and (sent < count or len(seen) < sent):
        now = time.perf_counter()
        if sent < count and now >= t_next:
            body = struct.pack("<IIId", MAGIC, pid, sent, now)
            sock.sendto(body + b"\xA5" * (size - len(body)), dst)
            sent += 1
            t_next += step
        try:
            data, _ = sock.recvfrom(4096)
        except (BlockingIOError, socket.timeout):
            time.sleep(0.0005)
            continue
        except ConnectionResetError:   # Windows ICMP port-unreachable when the bridge is not up yet
            continue
        if len(data) >= 20:
            magic, p, seq, t0 = struct.unpack_from("<IIId", data)
            if magic == MAGIC and p == pid and seq not in seen:
                seen.add(seq)
                rtts.append((time.perf_counter() - t0) * 1000.0)
    s = sorted(rtts)
    med = statistics.median(s) if s else 0.0
    p95 = s[min(len(s) - 1, len(s) * 95 // 100)] if s else 0.0
    loss = 100.0 * (sent - len(seen)) / sent if sent else 0.0
    # Loss shape (K2): runs of consecutive lost sequence numbers. Spread-out singles = random per-packet loss; a few long
    # runs = outages of the path (a run of n packets at hz lasts ~n/hz s).
    runs, cur = [], 0
    for q in range(sent):
        if q in seen:
            if cur: runs.append(cur); cur = 0
        else:
            cur += 1
    if cur: runs.append(cur)
    longest = max(runs) if runs else 0
    print(f"  {name:<26} sent={sent:5d} back={len(seen):5d} loss={loss:5.2f}% runs={len(runs)} longest={longest} ({longest * 1000.0 / hz:.0f} ms) "
          f"rtt median={med:7.1f} ms p95={p95:7.1f} ms  {size * hz / 1024:.0f} KB/s {hz:.0f} pkt/s")
    return sent, len(seen), loss, len(runs), longest


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bridge-port", type=int, default=47900)
    ap.add_argument("--game-port", type=int, default=47801)
    ap.add_argument("--e1", action="store_true", help="docs/v2/design/eos-core.md E1: 1200 x 1170 B @60 Hz, loss < 1 %%, 1171 B never delivered")
    ap.add_argument("--sweep", action="store_true", help="K2 (eos-core.md): five size/rate mixes, two interleaved rounds, ~30 s each")
    ap.add_argument("--mix", default="", help="K4: one mix SIZExHZ (e.g. 240x300) for --seconds")
    ap.add_argument("--seconds", type=float, default=60.0)
    a = ap.parse_args()
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("127.0.0.1", a.game_port))
    sock.setblocking(False)
    dst = ("127.0.0.1", a.bridge_port)
    print(f"udp_probe: game side 127.0.0.1:{a.game_port} -> bridge 127.0.0.1:{a.bridge_port}")
    if a.mix:
        size, hz = a.mix.lower().split("x")
        phase(sock, dst, f"K4 {a.mix}", int(float(hz) * a.seconds), int(size), float(hz), 20)
        return
    if a.sweep:
        # (name, size B, Hz): A the game's average (S-release run 9: ~20 KB/s at 84 datagrams/s), B the game's largest
        # datagram at a low rate, C the E1 load, D A's size at 3x the packet rate, E A's packet rate at 2.5x the bytes.
        mixes = [("A 240B@84", 240, 84.0), ("B 1045B@20", 1045, 20.0), ("C 1170B@60", 1170, 60.0),
                 ("D 240B@250", 240, 250.0), ("E 600B@84", 600, 84.0)]
        pid, rows = 10, []
        for rnd in (1, 2):
            for name, size, hz in mixes:
                pid += 1
                r = phase(sock, dst, f"r{rnd} {name}", int(hz * 30), size, hz, pid)
                rows.append((name, r))
        print("\nK2 summary (both rounds):")
        for name, size, hz in mixes:
            rs = [r for n, r in rows if n == name]
            sent = sum(r[0] for r in rs); back = sum(r[1] for r in rs)
            print(f"  {name:<12} loss={100.0 * (sent - back) / sent:5.2f}%  runs={sum(r[3] for r in rs)}  longest={max(r[4] for r in rs)}")
        return
    if a.e1:
        r1 = phase(sock, dst, "1170 B @60 Hz", 1200, 1170, 60.0, 4)
        r3 = phase(sock, dst, "1171 B oversize @10 Hz", 5, 1171, 10.0, 5)
        ok = r1[0] == 1200 and r1[2] < 1.0 and r3[1] == 0
        print(f"\nE1 VERDICT: {'PASS' if ok else 'FAIL'} (1200 x 1170 B loss < 1 %, 1171 B never delivered)")
        return
    r1 = phase(sock, dst, "576 B @60 Hz", 600, 576, 60.0, 1)
    r2 = phase(sock, dst, "1170 B @30 Hz", 300, 1170, 30.0, 2)
    r3 = phase(sock, dst, "1400 B oversize @10 Hz", 20, 1400, 10.0, 3)
    ok = r1[0] and r1[2] < 2.0 and r2[2] < 2.0 and r3[1] == 0
    print(f"\nVERDICT: {'PASS' if ok else 'FAIL'} (loss < 2 % on 576/1170 B, oversize never delivered)")


if __name__ == "__main__":
    main()
