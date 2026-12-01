"""fort_icons.py - list the world map's fort icons (MapIconFort) of a running copy, with their world positions.

    py -3.14 tools/oneoff/fort_icons.py --pid <pid> [--near X Y]

Read-only (ReadProcessMemory over committed read-write pages). Produced the fort positions in
docs/v2/design/forts.md ("Where the forts are").

What it relies on (IDA, AC4BFSP.exe 1.05):
  - MapIconFort vtable 0x026C3A88 (slot 5 sub_14262F0 returns off_296BA70 -> classinfo 0x0296EE88 "MapIconFort");
    its ctor at 0x1454AE0 writes the vtable at +0, clears +0x50 (PlayerAtLocation), and builds a callback object at
    +0x54 (vtable 0x026CB5F8, +0x58 = the icon itself, +0x5C = 0x01443020).
  - Base MapIcon reflection (classinfo 0x028B8048): +0x04 Position (Vec3), +0x10 PositionOffset (Vec2), +0x20
    MapIconSettingsData (handle), +0x24 Entities (SmallArray<Handle>), +0x2C flag bits, +0x3C Key (MapMarkerKey).
An object counts as an icon only when +0x54 holds 0x026CB5F8 and +0x58 points back at it (the ctor's own writes).
"""
from __future__ import annotations

import argparse
import ctypes
import ctypes.wintypes as W
import math
import struct
import sys

VT_FORT = 0x026C3A88
VT_CB = 0x026CB5F8
k = ctypes.windll.kernel32


class MBI(ctypes.Structure):
    _fields_ = [('BaseAddress', ctypes.c_void_p), ('AllocationBase', ctypes.c_void_p), ('AllocationProtect', W.DWORD),
                ('RegionSize', ctypes.c_size_t), ('State', W.DWORD), ('Protect', W.DWORD), ('Type', W.DWORD)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--pid', type=int, required=True)
    ap.add_argument('--near', type=float, nargs=2, metavar=('X', 'Y'))
    a = ap.parse_args()
    k.OpenProcess.restype = W.HANDLE
    h = k.OpenProcess(0x0400 | 0x0010, False, a.pid)
    if not h:
        sys.exit(f'OpenProcess({a.pid}) failed')
    mbi = MBI(); addr = 0x10000; found = []
    buf_t = ctypes.c_char * 0x100000
    while addr < 0xFFFF0000 and k.VirtualQueryEx(h, ctypes.c_void_p(addr), ctypes.byref(mbi), ctypes.sizeof(mbi)):
        base = mbi.BaseAddress or 0; size = mbi.RegionSize
        if mbi.State == 0x1000 and mbi.Protect in (0x04, 0x40) and size:   # committed, RW / RWX
            off = 0
            while off < size:
                n = min(0x100000, size - off); buf = buf_t(); got = ctypes.c_size_t(0)
                if k.ReadProcessMemory(h, ctypes.c_void_p(base + off), buf, n, ctypes.byref(got)) and got.value:
                    raw = bytes(buf[:got.value]); i = raw.find(struct.pack('<I', VT_FORT))
                    while i >= 0:
                        if i % 4 == 0 and i + 0x60 <= len(raw):
                            o = base + off + i
                            vt54, self58 = struct.unpack_from('<II', raw, i + 0x54)
                            if vt54 == VT_CB and self58 == o:
                                found.append((o, raw[i:i + 0x60]))
                        i = raw.find(struct.pack('<I', VT_FORT), i + 4)
                off += n
        addr = base + size
    print(f'pid {a.pid}: {len(found)} MapIconFort object(s)')
    rows = []
    for o, r in found:
        x, y, z = struct.unpack_from('<3f', r, 0x04); ox, oy = struct.unpack_from('<2f', r, 0x10)
        flags = struct.unpack_from('<I', r, 0x2C)[0]; key = struct.unpack_from('<I', r, 0x3C)[0]
        ents, = struct.unpack_from('<I', r, 0x24); ecount = struct.unpack_from('<H', r, 0x2A)[0]
        here = r[0x50]
        d = math.hypot(x - a.near[0], y - a.near[1]) if a.near else 0.0
        rows.append((d, o, x, y, z, ox, oy, flags, key, ents, ecount, here))
    rows.sort()
    for d, o, x, y, z, ox, oy, flags, key, ents, ecount, here in rows:
        print(f'  icon {o:08X} pos ({x:.1f}, {y:.1f}, {z:.1f}) offset ({ox:.1f}, {oy:.1f}) flags {flags:08X} key {key:08X} '
              f'entities {ents:08X}/{ecount} playerAt {here}' + (f'  dist {d:.0f} m' if a.near else ''))


if __name__ == '__main__':
    main()
