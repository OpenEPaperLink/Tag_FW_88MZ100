#!/usr/bin/env python3
"""Host side of mon/mon.c: load the RAM monitor through the boot ROM and talk to it. Nothing here writes flash.
As a module: m = Mon(); m.r32(a), m.w32(a, v), m.read(a, nwords) -> (values, faults), m.load(a, bytes), m.call(a, ...)"""
import os, struct, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mzrom import Rom
BIN = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'mon', 'mon.bin')

class Mon:
    def __init__(s, div=None):
        s.rom = Rom(); s.s = s.rom.s; img = open(BIN, 'rb').read(); img += b'\0' * (-len(img) % 4)
        for o in range(0, len(img), 80): s.rom.write(0x100000 + o, img[o:o + 80])
        s.rom.run(struct.unpack_from('<I', img, 4)[0]); time.sleep(0.05); s.s.reset_input_buffer()
        s.id = s.x(b'i', 14); assert s.id[:4] == b'MZM1', s.id
        if div: s.baud(div)
    def x(s, req, n):
        s.s.write(req); r = s.s.read(n + 2)
        if len(r) != n + 2 or sum(r[:n]) & 0xffff != struct.unpack('<H', r[n:])[0]: raise IOError('bad reply to %r: %s' % (req[:12], r[:40].hex()))
        return r[:n]
    def baud(s, div, clk=32000000):
        s.x(b'b' + struct.pack('<H', div), 1); time.sleep(0.01); s.s.baudrate = round(clk / 16 / div); time.sleep(0.02)
        s.s.reset_input_buffer(); assert s.x(b'i', 14)[:4] == b'MZM1'
    def read(s, a, n, w=4):
        v, f = [], []
        while n:
            k = min(n, 1024); r = s.x(b'r' + struct.pack('<BIH', w, a, k), k * 4 + (k + 7) // 8)
            v += struct.unpack('<%dI' % k, r[:4 * k]); f += [r[4 * k + (i >> 3)] >> (i & 7) & 1 for i in range(k)]
            a += k * w; n -= k
        return v, f
    def r32(s, a):
        v, f = s.read(a, 1)
        if f[0]: raise IOError('bus fault reading %#x' % a)
        return v[0]
    def w32(s, a, v, w=4): return s.x(b'w' + struct.pack('<BII', w, a, v & 0xffffffff), 1)[0]
    def load(s, a, d):
        for o in range(0, len(d), 1024):
            p = d[o:o + 1024]
            if s.x(b'L' + struct.pack('<IH', a + o, len(p)) + p + struct.pack('<H', sum(p) & 0xffff), 1) != b'\1': raise IOError('load sum')
    def call(s, a, *r, timeout=5):
        s.s.write(b'c' + struct.pack('<5I', a, *(list(r) + [0] * (4 - len(r))))); t = time.time(); b = b''
        while time.time() - t < timeout:
            b += s.s.read(1); i = b.find(b'\xa5\x5a')
            if i >= 0:
                b += s.s.read(6); return struct.unpack('<I', b[i + 2:i + 6])[0], b[:i]
        raise IOError('call timed out, output %r' % b)
