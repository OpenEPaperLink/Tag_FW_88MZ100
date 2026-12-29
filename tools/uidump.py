#!/usr/bin/env python3
"""Pictures from a DEBUG_PIXEL_DUMP log: uidump.py log.txt outprefix"""
import sys, re
from PIL import Image
im, n = None, 0
def done():
    global im, n
    if im: im.save('%s%d.png' % (sys.argv[2], n)); n += 1
    im = None
for l in open(sys.argv[1], errors='replace'):
    m = re.search(r'\] ([kr])([0-9a-f]{3})((?:[0-9a-f]{4})+)$', l.strip())
    if not m: continue
    y = int(m[2], 16); b = bytes.fromhex(m[3]); row = b''.join(bytes([b[i + 1]]) * b[i] for i in range(0, len(b), 2))
    if y == 0 and m[1] == 'k': done(); im = Image.new('RGB', (len(row) * 8, 384), 'white')
    for x in range(len(row) * 8):
        if row[x >> 3] >> (7 - (x & 7)) & 1: im.putpixel((x, y), (0, 0, 0) if m[1] == 'k' else (200, 20, 20))
done(); print(n, 'pictures')
