#!/usr/bin/env python3
"""Reset the tag via DTR and passively log UART output with timestamps. Sends nothing."""
import serial, sys, time
secs = float(sys.argv[1]) if len(sys.argv) > 1 else 20
baud = int(sys.argv[2]) if len(sys.argv) > 2 else 115200
s = serial.Serial(); s.port = '/dev/ttyUSB0'; s.baudrate = baud; s.timeout = 0.02
s.dtr = True; s.rts = False
s.open(); time.sleep(0.2); s.reset_input_buffer()
s.dtr = False; t0 = time.time(); last = 0; buf = b''
while time.time() - t0 < secs:
    d = s.read(256)
    if d:
        t = time.time() - t0
        print(f'[{t:7.3f}] {d!r}')
