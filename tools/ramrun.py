#!/usr/bin/env python3
"""Load a firmware .bin (linked at 0x100000) into RAM through the boot ROM, start it and log its UART.
Flash is not programmed by this tool. After deep sleep the chip boots whatever is in flash.
 ramrun.py main.bin [log seconds]"""
import sys, os, struct, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mzrom import Rom
d = open(sys.argv[1], 'rb').read(); i = d.find(b'---OEPL_FS!'); d = d[:i] if i > 0 else d; d += b'\0' * (-len(d) % 4)
sp, pc = struct.unpack_from('<II', d); assert 0x100000 <= pc < 0x100000 + len(d) and len(d) < 0x24000
r = Rom(); t = time.time()
for o in range(0, len(d), 80): r.write(0x100000 + o, d[o:o + 80])
bad = [o for o in range(0, len(d) - 128, 4096) if r.mem(0x100000 + o, 128) != d[o:o + 128]]
print('loaded %d bytes in %.0fs, spot check bad: %s, entry %#x' % (len(d), time.time() - t, bad, pc)); r.run(pc)
r.s.timeout = 0.05; t = time.time(); line = b''
while time.time() - t < float(sys.argv[2] if len(sys.argv) > 2 else 20):
    line += r.s.read(256)
    while b'\n' in line: l, line = line.split(b'\n', 1); print('[%6.2f] %s' % (time.time() - t, l.decode('latin1').rstrip()), flush=True)
print('rest', line)
