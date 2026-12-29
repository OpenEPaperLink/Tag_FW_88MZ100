#!/usr/bin/env python3
"""88MZ100 boot ROM client (UART, 115200). Protocol from atc1441's flasher and notes.

 mzrom.py info                      header, vector tables, chip registers (read only)
 mzrom.py dumpflash FILE [start len]  read SPI flash via ROM command 4
 mzrom.py dumpmem FILE start len      read memory via ROM command 2
Request: len cmd toggle nwords password(4) address(4) [data]; reply: len, 3 header bytes in all, then data.
ROM command 5 to address 0x666 ERASES the flash: run() refuses it.
"""
import serial, struct, sys, time

class Rom:
    def __init__(s, port='/dev/ttyUSB0', pw=0xffffff01):
        s.pw, s.tog = pw, 0
        s.s = serial.Serial(); s.s.port = port; s.s.baudrate = 115200; s.s.timeout = 0.5
        s.s.dtr = True; s.s.rts = False
        s.s.open(); s.connect()
    def connect(s):
        s.tog = 0; s.s.dtr = True; time.sleep(0.1); s.s.reset_input_buffer(); s.s.dtr = False
        t = time.time(); got = b''
        while b':' not in got:
            got += s.s.read(1)
            if got.endswith(b'#OK0'):   # no valid firmware in flash: the ROM takes commands at once
                time.sleep(0.02); s.s.reset_input_buffer(); return
            if time.time() - t > 2: raise IOError('no ROM prompt (hung USB adapter? replug it)')
        s.s.write(b':'); r = b''
        while not r.endswith(b'OK0'):
            c = s.s.read(1)
            if not c: raise IOError('no OK0, got %r' % r)
            r += c
        time.sleep(0.02); s.s.reset_input_buffer()
    def cmd(s, c, n=0, addr=0, data=b'', reply=4):
        s.tog ^= 0x40
        s.s.write(bytes([11 + len(data), c, s.tog, n]) + struct.pack('<II', s.pw, addr) + data)
        r = s.s.read(reply)
        if len(r) != reply or r[0] != reply - 1: raise IOError('cmd %d addr %#x: bad reply %s' % (c, addr, r.hex()))
        return r
    def block(s, c, addr, n):
        for i in range(4):
            try: return s.cmd(c, n // 4, addr, reply=4 + n)[4:]
            except IOError as e:
                print('retry', e, file=sys.stderr); s.connect()
        raise IOError('giving up at %#x' % addr)
    def flash(s, a, n): return s.block(4, a, n)
    def mem(s, a, n): return s.block(2, a, n)
    def write(s, a, data): return s.cmd(3, len(data) // 4, a, data)
    def run(s, a):
        assert a != 0x666, 'this erases the flash'
        return s.cmd(5, 0, a, reply=0) if False else s.s.write(bytes([11, 5, s._t(), 0]) + struct.pack('<II', s.pw, a))
    def _t(s): s.tog ^= 0x40; return s.tog

def dump(rd, a, n, fn):
    t = time.time(); out = b''
    with open(fn, 'wb') as f:
        for o in range(0, n, 128):
            f.write(rd(a + o, min(128, n - o)))
            if o % 0x10000 == 0: print('%#x %.0fs' % (a + o, time.time() - t), flush=True)
    print('done %d bytes in %.0fs' % (n, time.time() - t))

if __name__ == '__main__':
    r = Rom(); a = sys.argv
    if a[1] == 'info':
        t = time.time(); raw = r.cmd(4, 8, 0, reply=36); print('raw reply', raw.hex()); h = raw[4:]
        print('flash header', ['%08x' % x for x in struct.unpack('<8I', h)])
        print('flash 0x20  ', r.flash(0x20, 32).hex(), '\nfw ver/magic', r.flash(0x160, 16).hex())
        for i in range(20): r.flash(0x1000 + i * 128, 128)
        print('per 128B block: %.1f ms' % ((time.time() - t) / 23 * 1000))
        for name, ad, n in (('ROM', 0, 64), ('RAM', 0x100000, 32), ('RAM alias', 0x20100000, 32), ('AON', 0x20130000, 32), ('CPUID', 0xE000ED00, 4), ('PMU', 0x4A080000, 32), ('SYSCTRL', 0x4A070000, 16)):
            try: print('%-10s %08x %s' % (name, ad, r.cmd(2, n // 4, ad, reply=4 + n)[4:].hex(' ', 4)))
            except IOError as e: print(name, e); r.connect()
    elif a[1] == 'dumpflash': dump(r.flash, int(a[3], 0) if len(a) > 3 else 0, int(a[4], 0) if len(a) > 4 else 0x80000, a[2])
    elif a[1] == 'dumpmem': dump(r.mem, int(a[3], 0), int(a[4], 0), a[2])
