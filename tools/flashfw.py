#!/usr/bin/env python3
"""Write firmware sectors through the RAM monitor. Leaves settings (0x7F000) and all other sectors alone.
 flashfw.py test                 erase/program/verify the unused sector 0x60000 (must be blank first, left blank)
 flashfw.py fw main.bin          objcopy output + OEPL FS; adds the MRVL header, keeps header word 1 (holds the RC32M calibration)
 flashfw.py stage main.bin       only stores a firmware in the update area (0x30000); clears the supply test's log (0x71000-0x72FFF)
 flashfw.py restore dump.bin     write back a full 512 KB dump, sectors that differ only
Sector 0 is erased first and written last: an interrupted run leaves a blank header."""
import sys, os, struct, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mzmon import Mon
from mzrom import Rom
H = os.path.dirname(os.path.abspath(__file__)); BUF = 0x20110000; S = 4096
m = Mon(div=4); blob = open(H + '/mon/flash.bin', 'rb').read(); m.load(0x20108000, blob)
f = struct.unpack_from('<4I', blob); assert m.call(f[0])[0] == 0xF1A5
def same(a, d): m.load(BUF, d); return m.call(f[3], a, BUF, S)[0] == 0
def erase(a): assert m.call(f[1], a // S)[0] == 1, 'erase %#x' % a
def write(a, d):
    m.load(BUF, d)
    if m.call(f[3], a, BUF, S)[0] == 0: return 0
    for _ in range(3):
        erase(a); ok = m.call(f[2], a, BUF, S)[0]; bad = m.call(f[3], a, BUF, S)[0]
        if ok and not bad: return 1
        print('retry %#x ok %d bad %d' % (a, ok, bad))
    sys.exit('sector %#x failed; sector 0 is still blank, the boot ROM stays reachable' % a)
t = time.time(); cmd = sys.argv[1]
if cmd == 'test':
    T = 0x60000; assert same(T, b'\xff' * S), 'test sector not blank'
    p = bytes((i * 197 + (i >> 8)) & 255 for i in range(S)); write(T, p); print('pattern verified', same(T, p)); erase(T); print('blank again', same(T, b'\xff' * S)); sys.exit()
if cmd == 'stage':
    d = b'\xff' * 32 + open(sys.argv[2], 'rb').read(); d += b'\xff' * (-len(d) % S); assert len(d) <= 0x20000 and b'---OEPL_FS!' in d
    n = sum(write(0x30000 + a, d[a:a + S]) for a in range(0, len(d), S))
    for a in (0x71000, 0x72000):
        if not same(a, b'\xff' * S): erase(a)
    print('%d of %d sectors staged in %.0fs, verified %s, log blank %s' % (n, len(d) // S, time.time() - t, all(same(0x30000 + a, d[a:a + S]) for a in range(0, len(d), S)), same(0x71000, b'\xff' * S) and same(0x72000, b'\xff' * S))); sys.exit()
if cmd == 'fw':
    d = open(sys.argv[2], 'rb').read(); n = d.find(b'---OEPL_FS!'); assert n > 0 and d[0x148:0x150] == struct.pack('<Q', 0x14AFEEBCDC14AE5A), 'not an OEPL image'
    hdr = struct.pack('<8I', 0, int(sys.argv[3], 16) if len(sys.argv) > 3 else 0xFFFFFFFF, n, 0xFFEEFFFF, 0xFFFFFFFF, 0x100000, struct.unpack_from('<I', d, 4)[0], 0x4D52564C)
    img = hdr + d; end = 0x7F000; assert len(img) < 0x60000
else:
    img = open(sys.argv[2], 'rb').read(); assert len(img) == 0x80000; end = 0x80000
img += b'\xff' * (-len(img) % S)
if not same(0, img[:S]): erase(0)
n = sum(write(a, img[a:a + S]) for a in range(S, len(img), S)); n += write(0, img[:S])
print('%d of %d sectors written in %.0fs' % (n, len(img) // S, time.time() - t)); m.s.close()
r = Rom(); bad = [hex(a) for a in range(0, len(img), S) if r.flash(a, 128) != img[a:a + 128] or r.flash(a + S - 128, 128) != img[a + S - 128:a + S]]
print('boot ROM read-back of sector edges, bad:', bad)
