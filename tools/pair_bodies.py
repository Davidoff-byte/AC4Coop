"""pair_bodies.py SECONDS PIDA:ENTA:PIDB:ENTB [...] (2026-12-06 HiredSync runs 66-67, committed 2026-12-09 for S-hire):
sample both bodies (m_GlobalMatrix at ent+0x10) every 0.25 s and print per pair the distance median / p95 / max (m), the yaw difference median (deg) and how far body A moved. A pair = one NPC on two copies."""
import ctypes, math, struct, sys, time
k = ctypes.windll.kernel32
secs = float(sys.argv[1])
pairs = [tuple(int(x, 16) if i % 2 else int(x) for i, x in enumerate(a.split(':'))) for a in sys.argv[2:]]
hs = {}
def h(pid):
    if pid not in hs: hs[pid] = k.OpenProcess(0x10 | 0x400, False, pid)
    return hs[pid]
def rd(pid, a):
    b = ctypes.create_string_buffer(64); r = ctypes.c_size_t()
    if not k.ReadProcessMemory(h(pid), ctypes.c_void_p(a + 0x10), b, 64, ctypes.byref(r)): return None
    f = struct.unpack('<16f', b.raw); return f[12], f[13], f[14], math.degrees(math.atan2(f[5], f[4]))
data = {p: [] for p in pairs}
t0 = time.time()
while time.time() - t0 < secs:
    for p in pairs:
        a, b = rd(p[0], p[1]), rd(p[2], p[3])
        if a and b: data[p].append((a, b))
    time.sleep(0.25)
for p, d in data.items():
    if not d: print(f'{p[1]:08X}/{p[3]:08X} no data'); continue
    ds = sorted(math.dist(a[:3], b[:3]) for a, b in d)
    ys = sorted(abs((a[3] - b[3] + 180) % 360 - 180) for a, b in d)
    mv = sum(math.dist(x[0][:2], y[0][:2]) for x, y in zip(d, d[1:]))
    print(f'{p[0]}:{p[1]:08X} vs {p[2]}:{p[3]:08X} n={len(d)} dist med={ds[len(ds)//2]:.2f} p95={ds[int(len(ds)*0.95)]:.2f} max={ds[-1]:.2f} '
          f'yawdiff med={ys[len(ys)//2]:.0f} moved={mv:.1f}m endA=({d[-1][0][0]:.1f},{d[-1][0][1]:.1f}) endB=({d[-1][1][0]:.1f},{d[-1][1][1]:.1f})')
