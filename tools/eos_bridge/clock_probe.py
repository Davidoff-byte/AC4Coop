"""clock_probe.py - measures the one-way delays of the EOS bridge path on one PC (docs/v2/design/eos-core.md, K1).

Two roles stand in for the two games:
    echo  binds 127.0.0.1:<game-port> (the host bridge's --game-port) and answers every PING at once with its receive and
          send stamps, like the host game's PONG (v2/net/session.cpp, Type::Clock).
    ping  binds 127.0.0.1:<local-port>, sends PINGs to the guest bridge (127.0.0.1:<bridge-port>) at --hz, --count of
          them, and records t0 (sent), t1 (echo received), t2 (echo sent), t3 (pong received).

Both read time.perf_counter_ns (QueryPerformanceCounter, one clock for every process on the PC), so the one-way delays
guest->host = t1 - t0 and host->guest = t3 - t2 are measured, not inferred. The NTP offset ((t1 - t0) + (t2 - t3)) / 2 is
the clock error PeerClock would see (the truth is 0). "pick" is PeerClock's estimate before its slew: the min-rtt sample
of the current and the previous 2 s window (v2/net/peerclock.cpp).

    py -3.14 tools/eos_bridge/clock_probe.py echo --game-port 47811 [--seconds 180]
    py -3.14 tools/eos_bridge/clock_probe.py ping --bridge-port 47990 --local-port 47991 [--count 600] [--hz 10] [--csv f]
"""
import argparse, socket, statistics, struct, sys, time

MAGIC = 0x4B4C4331  # 'KLC1'
PING = struct.Struct("<IIq")      # magic, seq, t0
PONG = struct.Struct("<IIqqq")    # magic, seq, t0, t1, t2


def now_us():
    return time.perf_counter_ns() // 1000


def echo(a):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", a.game_port))
    s.settimeout(1.0)
    end, n = time.time() + a.seconds, 0
    while time.time() < end:
        try:
            data, src = s.recvfrom(2048)
        except socket.timeout:
            continue
        except ConnectionResetError:
            continue
        t1 = now_us()
        if len(data) < PING.size:
            continue
        magic, seq, t0 = PING.unpack_from(data)
        if magic != MAGIC:
            continue
        s.sendto(PONG.pack(MAGIC, seq, t0, t1, now_us()), src)
        n += 1
    print(f"echo: answered {n}")


def pct(v, q):
    v = sorted(v)
    return v[int(q * (len(v) - 1))] if v else 0


def picks(samples):
    """PeerClock's min-rtt pick (no slew) after each sample, in arrival order."""
    win, cur, prev, out = 2_000_000, None, None, []
    start = None
    for t0, t1, t2, t3 in samples:
        rtt = (t3 - t0) - (t2 - t1)
        off = ((t1 - t0) + (t2 - t3)) / 2
        if start is None:
            start = t3
        if t3 - start >= win:
            prev = cur if t3 - start < 2 * win else None
            cur, start = None, t3
        if cur is None or rtt < cur[0]:
            cur = (rtt, off)
        b = prev if prev is not None and prev[0] < cur[0] else cur
        out.append(b[1])
    return out


def dmed(samples, level_us=10_000_000, slope_us=60_000_000):
    """PeerClock after amendment 3: the median of the last 10 s of offsets, detrended by a least-squares slope over 60 s."""
    hist, out = [], []
    for t0, t1, t2, t3 in samples:
        hist.append((t3, ((t1 - t0) + (t2 - t3)) / 2))
        hist = [h for h in hist if t3 - h[0] < slope_us]
        b = 0.0
        if len(hist) >= 20 and t3 - hist[0][0] >= 10_000_000:
            mt = sum(h[0] - t3 for h in hist) / len(hist)
            mo = sum(h[1] for h in hist) / len(hist)
            sxx = sum((h[0] - t3 - mt) ** 2 for h in hist)
            b = sum((h[0] - t3 - mt) * (h[1] - mo) for h in hist) / sxx if sxx else 0.0
            b = max(-2e-4, min(2e-4, b))
        out.append(statistics.median(h[1] + b * (t3 - h[0]) for h in hist if t3 - h[0] < level_us))
    return out


def ping(a):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", a.local_port))
    dst = ("127.0.0.1", a.bridge_port)
    step = 1_000_000 // a.hz
    got, sent = {}, 0
    t_next = now_us()
    end = t_next + a.count * step + 5_000_000
    while True:
        t = now_us()
        if t >= end or (sent >= a.count and len(got) >= sent):
            break
        if sent < a.count and t >= t_next:
            try:
                s.sendto(PING.pack(MAGIC, sent, now_us()), dst)
            except ConnectionResetError:
                pass
            sent += 1
            t_next += step
            continue
        wait = (t_next - t) if sent < a.count else (end - t)
        s.settimeout(max(wait, 100) / 1e6)
        try:
            data, _ = s.recvfrom(2048)
        except (socket.timeout, ConnectionResetError):
            continue
        t3 = now_us()
        if len(data) < PONG.size:
            continue
        magic, seq, t0, t1, t2 = PONG.unpack_from(data)
        if magic == MAGIC and seq not in got:
            got[seq] = (t0, t1, t2, t3)
    rows = [got[k] for k in sorted(got, key=lambda k: got[k][3])]
    if not rows:
        print("K1 n=0 (no pong came back)")
        return 1
    fwd = [t1 - t0 for t0, t1, t2, t3 in rows]          # guest -> host
    back = [t3 - t2 for t0, t1, t2, t3 in rows]         # host -> guest
    rtt = [(t3 - t0) - (t2 - t1) for t0, t1, t2, t3 in rows]
    off = [((t1 - t0) + (t2 - t3)) / 2 for t0, t1, t2, t3 in rows]
    pk = picks(rows)
    pk = pk[len(pk) // 10:]                             # the first 10 %: the windows are still filling
    dm = dmed(rows)
    dm = dm[len(dm) // 10:]
    if a.csv:
        with open(a.csv, "w") as f:
            f.write("seq,t0,t1,t2,t3\n")
            for k in sorted(got):
                f.write("%d,%d,%d,%d,%d\n" % ((k,) + got[k]))
    med = statistics.median
    print(f"K1 n={len(rows)} lost={sent - len(rows)} "
          f"fwd_med={med(fwd):.0f} back_med={med(back):.0f} asym={med(back) - med(fwd):.0f} "
          f"rtt_med={med(rtt):.0f} rtt_p95={pct(rtt, .95):.0f} "
          f"raw_mean={statistics.mean(off):.0f} raw_p95abs={pct([abs(x) for x in off], .95):.0f} "
          f"pick_mean={statistics.mean(pk):.0f} pick_p95abs={pct([abs(x) for x in pk], .95):.0f} "
          f"dmed_mean={statistics.mean(dm):.0f} dmed_p95abs={pct([abs(x) for x in dm], .95):.0f} (us)")
    return 0


def main():
    p = argparse.ArgumentParser()
    p.add_argument("role", choices=["echo", "ping"])
    p.add_argument("--game-port", type=int, default=47811)
    p.add_argument("--bridge-port", type=int, default=47990)
    p.add_argument("--local-port", type=int, default=47991)
    p.add_argument("--count", type=int, default=600)
    p.add_argument("--hz", type=int, default=10)
    p.add_argument("--seconds", type=int, default=180)
    p.add_argument("--csv", default="")
    a = p.parse_args()
    sys.exit(echo(a) if a.role == "echo" else ping(a))


if __name__ == "__main__":
    main()
