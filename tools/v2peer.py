"""v2peer: a Python peer that speaks AC4Coop protocol v2 (docs/v2/ARCHITECTURE.md s5; v2/net/codec.h, session.cpp).

It stands in for the second copy in solo tests: it joins a game copy (or hosts for one), answers and sends CLOCK pings,
streams presence STATE records (kind 1) at 20 Hz and a reliable beat event (type 1) every second, and acks the game's
events (go-back-N, cumulative ack). It replaces tools/peer9.py for v2 (peer9 speaks v1 proto 9).

  py -3.14 tools/v2peer.py --selftest
  py -3.14 tools/v2peer.py --join 127.0.0.1:47801 --duration 120 [--loss 0.02]
  py -3.14 tools/v2peer.py --host --port 47801 --duration 120

Exit 0 = PASS: joined, 0 recovered link downs (500 ms rule; the peer leaving at the end is not one), the peer's beats arrived complete and in order, and
presence records arrived in every 5 s window after the first beat.
"""
import argparse
import random
import socket
import struct
import sys
import time

MAGIC = 0x32344341            # bytes 'A' 'C' '4' '2'
PROTO = 1
HELLO, WELCOME, BYE, CLOCK, STATE, EVENTS = 1, 2, 3, 4, 5, 6
NO_PEER = 0xFF
KIND_PRESENCE = 1
TYPE_BEAT = 1
HDR = struct.Struct('<IHBBII')      # magic proto sender type seq evAck = 16 bytes
LINK_DOWN_S = 0.5


def header(sender, typ, seq, ev_ack):
    return HDR.pack(MAGIC, PROTO, sender, typ, seq, ev_ack)


def parse_header(b):
    if len(b) < HDR.size:
        return None
    magic, proto, sender, typ, seq, ev_ack = HDR.unpack_from(b)
    if magic != MAGIC or proto != PROTO:
        return None
    return sender, typ, seq, ev_ack


def hello(nonce, build=0, name=b''):
    return struct.pack('<II16s', nonce, build, name[:16])


def welcome_parse(b):
    return struct.unpack_from('<IBBI', b)          # nonce peerId players session


def welcome(nonce, peer_id, players, session):
    return struct.pack('<IBBI', nonce, peer_id, players, session)


def clock(pong, ident, t0, t1=0, t2=0):
    return struct.pack('<BIQQQ', pong, ident, t0, t1, t2)


def state(stamp_us, records):
    out = struct.pack('<QB', stamp_us, len(records))
    for net_id, kind, mask, data in records:
        out += struct.pack('<IBHB', net_id, kind, mask, len(data)) + data
    return out


def events(first_seq, evs):
    out = struct.pack('<IB', first_seq, len(evs))
    for typ, net_id, data in evs:
        out += struct.pack('<HIB', typ, net_id, len(data)) + data
    return out


def parse_state(b):
    stamp, count = struct.unpack_from('<QB', b)
    off, recs = 9, []
    for _ in range(count):
        net_id, kind, mask, ln = struct.unpack_from('<IBHB', b, off)
        off += 8
        if ln > 240 or off + ln > len(b):
            break
        recs.append((net_id, kind, mask, b[off:off + ln]))
        off += ln
    return stamp, recs


def parse_events(b):
    first, count = struct.unpack_from('<IB', b)
    off, evs = 5, []
    for _ in range(count):
        typ, net_id, ln = struct.unpack_from('<HIB', b, off)
        off += 7
        if ln > 64 or off + ln > len(b):
            break
        evs.append((typ, net_id, b[off:off + ln]))
        off += ln
    return first, evs


# Golden bytes, pinned by v2/tests/test_codec.cpp codec_golden_vectors: both sides must produce exactly these.
GOLDEN_STATE = '414334320100010504030201' '0d0c0b0a' '8877665544332211' '01' '02000001' '01' '0300' '02' 'aabb'
GOLDEN_EVENTS = '414334320100000611000000' '07000000' '07000000' '01' '0100' '00000000' '04' '01000000'


def selftest():
    s = header(1, STATE, 0x01020304, 0x0A0B0C0D) + state(0x1122334455667788, [(0x01000002, 1, 3, b'\xaa\xbb')])
    e = header(0, EVENTS, 0x11, 7) + events(7, [(1, 0, struct.pack('<I', 1))])
    ok = s.hex() == GOLDEN_STATE and e.hex() == GOLDEN_EVENTS
    assert parse_header(s) == (1, STATE, 0x01020304, 0x0A0B0C0D)
    assert parse_state(s[16:]) == (0x1122334455667788, [(0x01000002, 1, 3, b'\xaa\xbb')])
    assert parse_events(e[16:]) == (7, [(1, 0, b'\x01\x00\x00\x00')])
    assert parse_header(b'XC42' + s[4:]) is None and parse_header(s[:15]) is None
    print('selftest', 'PASS' if ok else 'FAIL', s.hex(), e.hex())
    return ok


def now_us():
    return time.perf_counter_ns() // 1000


class Peer:
    """One remote peer: datagram seq, the reliable channel both ways, the link state."""

    def __init__(self, pid, addr, nonce=0):
        self.id, self.addr, self.nonce = pid, addr, nonce
        self.tx_seq = 0
        self.last_rx = time.monotonic()
        self.live = True
        self.downs = 0
        self.recovered = 0         # downs that came back up: a false drop (a peer that left never comes back)
        self.out = []              # [seq, (type, netId, data), sent_us]
        self.next_seq = 1
        self.acked = 0
        self.cursor = 1
        self.sent_end = 1         # one past the highest event seq ever sent
        self.expected = 1          # next event seq we deliver
        self.ack_owed = 0.0
        self.rtt_us = 0
        self.offset_us = 0
        self.ping_id = 0
        self.last_ping = 0.0


class V2Peer:
    def __init__(self, args):
        self.a = args
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(('0.0.0.0', args.port if args.host else 0))
        self.sock.setblocking(False)
        self.host = args.host
        self.self_id = 0 if args.host else NO_PEER
        self.nonce = random.getrandbits(32) | 1
        self.session = (self.nonce * 2654435761) & 0xFFFFFFFF | 1 if args.host else 0
        self.peers = {}            # id -> Peer
        self.loss = args.loss
        self.beat_out = 0
        self.beats_in = []
        self.recs_window = 0
        self.windows = []          # presence records per 5 s window, from the first beat in on
        self.joined_at = None
        self.log = []

    # ---- io ----
    def raw(self, addr, data):
        if random.random() >= self.loss:
            self.sock.sendto(data, addr)

    def send(self, p, typ, body):
        p.tx_seq += 1
        p.ack_owed = 0.0
        self.raw(p.addr, header(self.self_id, typ, p.tx_seq, p.expected - 1) + body)

    def by_addr(self, addr):
        for p in self.peers.values():
            if p.addr == addr:
                return p
        return None

    # ---- receive ----
    def on_datagram(self, b, addr):
        if random.random() < self.loss:
            return
        h = parse_header(b)
        if not h:
            return
        sender, typ, seq, ev_ack = h
        body = b[16:]
        if typ == HELLO and self.host:
            nonce = struct.unpack_from('<I', body)[0]
            p = self.by_addr(addr)
            if p is None or p.nonce != nonce:
                pid = next(i for i in range(1, 8) if i not in self.peers)
                p = self.peers[pid] = Peer(pid, addr, nonce)
                self.event(f'peer {pid} joined from {addr}')
                self.joined_at = self.joined_at or time.monotonic()
            self.send(p, WELCOME, welcome(nonce, p.id, 2, self.session))
            return
        if typ == WELCOME and not self.host:
            nonce, pid, _players, sess = welcome_parse(body)
            if nonce != self.nonce or (self.self_id == pid and sess == self.session):
                return
            self.self_id, self.session = pid, sess
            self.peers = {0: Peer(0, addr)}
            self.joined_at = time.monotonic()
            self.event(f'joined as peer {pid}, session {sess:08X}')
            return
        p = self.by_addr(addr)
        if p is None or sender != p.id:
            return
        if not p.live:
            p.live = True
            p.recovered += 1
            self.event(f'link up peer {p.id}')
        p.last_rx = time.monotonic()
        if p.acked < ev_ack < p.sent_end:          # session.cpp ReliableTx::OnAck
            p.acked = ev_ack
            p.out = [e for e in p.out if e[0] > ev_ack]
            p.cursor = max(p.cursor, ev_ack + 1)
        if typ == CLOCK:
            pong, ident, t0, t1, t2 = struct.unpack_from('<BIQQQ', body)
            t = now_us()
            if not pong:
                self.send(p, CLOCK, clock(1, ident, t0, t, t))
            else:
                p.rtt_us = (t - t0) - (t2 - t1)
                p.offset_us = ((t1 - t0) + (t2 - t)) // 2
        elif typ == STATE:
            _stamp, recs = parse_state(body)
            self.recs_window += sum(1 for r in recs if r[1] == KIND_PRESENCE)
        elif typ == EVENTS:
            first, evs = parse_events(body)
            for i, (etyp, _nid, data) in enumerate(evs):
                if first + i == p.expected:
                    p.expected += 1
                    if etyp == TYPE_BEAT and len(data) >= 4:
                        self.beats_in.append(struct.unpack_from('<I', data)[0])
            if evs and not p.ack_owed:
                p.ack_owed = time.monotonic()
        elif typ == BYE:
            self.event(f'peer {p.id} said BYE')
            del self.peers[p.id]

    # ---- periodic ----
    def poll(self, t_last):
        t = time.monotonic()
        if not self.host and self.self_id == NO_PEER:
            if t - t_last.get('hello', 0) >= 0.25:
                t_last['hello'] = t
                self.raw(self.a.to, header(NO_PEER, HELLO, 0, 0) + hello(self.nonce))
            return
        for p in list(self.peers.values()):
            if p.live and t - p.last_rx >= LINK_DOWN_S:
                p.live = False
                p.downs += 1
                self.event(f'link down peer {p.id} (silent {int((t - p.last_rx) * 1000)} ms)')
            if t - p.last_ping >= 0.1:
                p.last_ping = t
                p.ping_id += 1
                self.send(p, CLOCK, clock(0, p.ping_id, now_us()))
            # reliable: go-back-N, rewind after max(2 rtt, 50 ms)
            rto = max(2 * p.rtt_us, 50000) if p.rtt_us else 200000
            if p.out and p.out[0][2] and now_us() - p.out[0][2] >= rto and p.cursor > p.out[0][0]:
                p.cursor = p.out[0][0]
            run = [e for e in p.out if e[0] >= p.cursor][:16]
            if run:
                ts = now_us()
                for e in run:
                    e[2] = ts
                self.send(p, EVENTS, events(run[0][0], [e[1] for e in run]))
                p.cursor = run[-1][0] + 1
                p.sent_end = max(p.sent_end, p.cursor)
            if p.ack_owed and t - p.ack_owed >= 0.005:
                self.send(p, EVENTS, events(p.next_seq, []))
        if self.peers and t - t_last.get('state', 0) >= 0.05:
            t_last['state'] = t
            for p in self.peers.values():
                stamp = now_us() + (p.offset_us if not self.host else 0)
                self.send(p, STATE, state(stamp, [(0, KIND_PRESENCE, 0, struct.pack('<Q', int(t * 60)))]))
        if self.peers and t - t_last.get('beat', 0) >= 1.0:
            t_last['beat'] = t
            self.beat_out += 1
            for p in self.peers.values():
                p.out.append([p.next_seq, (TYPE_BEAT, 0, struct.pack('<I', self.beat_out)), 0])
                p.next_seq += 1
        if t - t_last.get('win', t) >= 5.0 or 'win' not in t_last:
            if 'win' in t_last and self.beats_in:
                self.windows.append(self.recs_window)
            t_last['win'] = t
            self.recs_window = 0

    def event(self, msg):
        line = f'{time.strftime("%H:%M:%S")} {msg}'
        self.log.append(line)
        print(line, flush=True)

    def run(self):
        t_last = {}
        end = time.monotonic() + self.a.duration
        while time.monotonic() < end:
            while True:
                try:
                    b, addr = self.sock.recvfrom(2048)
                except BlockingIOError:
                    break
                except ConnectionResetError:
                    continue
                self.on_datagram(b, addr)
            self.poll(t_last)
            time.sleep(0.002)
        for p in self.peers.values():
            self.send(p, BYE, struct.pack('<B', 1))
        return self.verdict()

    def verdict(self):
        downs = sum(p.recovered for p in self.peers.values())
        gaps = sum(1 for a, b in zip(self.beats_in, self.beats_in[1:]) if b != a + 1)
        stalls = sum(1 for w in self.windows if w == 0)
        rtt = max((p.rtt_us for p in self.peers.values()), default=0)
        off = max((p.offset_us for p in self.peers.values()), default=0)
        ok = self.joined_at is not None and downs == 0 and gaps == 0 and len(self.beats_in) >= 3 and stalls == 0
        print(f'v2peer: joined={self.joined_at is not None} downs={downs} beatsIn={len(self.beats_in)} gaps={gaps} '
              f'beatsOut={self.beat_out} presenceWindows={len(self.windows)} stalls={stalls} rtt={rtt}us offset={off}us')
        print('v2peer', 'PASS' if ok else 'FAIL')
        return ok


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--selftest', action='store_true')
    ap.add_argument('--host', action='store_true', help='host (listen on --port) instead of joining')
    ap.add_argument('--join', default='127.0.0.1:47801', help='host address to join (default 127.0.0.1:47801)')
    ap.add_argument('--port', type=int, default=47801)
    ap.add_argument('--duration', type=float, default=60)
    ap.add_argument('--loss', type=float, default=0.0, help='drop this fraction of datagrams each way')
    a = ap.parse_args()
    if a.selftest:
        return 0 if selftest() else 1
    ip, port = a.join.rsplit(':', 1)
    a.to = (ip, int(port))
    return 0 if V2Peer(a).run() else 1


if __name__ == '__main__':
    sys.exit(main())
