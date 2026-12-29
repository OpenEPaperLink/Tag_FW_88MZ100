"""Decode the supply test's reports from the supply current (main2.cpp, vSend): 3 ms half bits, Manchester, 55 55 55 D5 first."""
import struct
import numpy as np
F = '<4B9H2B4HH'; N = struct.calcsize(F)
NAMES = 'cycle cold cause ok idleV bootI onV rxMin txV txI offV offI flashI brn rsv bwMs bwMin fullMs fullMin crc'.split()
def crc(b):
    c = 0xFFFF
    for x in b:
        c ^= x << 8
        for _ in range(8): c = ((c << 1) ^ 0x1021 if c & 0x8000 else c << 1) & 0xFFFF
    return c
def halves(bs): return [((b >> (h // 2)) & 1) ^ (h & 1) for b in bs for h in range(16)]
def decode(ua, rate=100000):
    """[(seconds, record)] of all intact reports in a trace"""
    q = rate // 10000; x = ua[:len(ua) // q * q].reshape(-1, q).mean(1); H = 30      # 0.1 ms steps, 30 per half bit
    pre = np.repeat(np.array(halves([0x55, 0x55, 0x55, 0xD5])) * 2. - 1, H); L = len(pre); T = H * 16 * (4 + N)
    if len(x) < T: return []
    n = 1 << int(np.ceil(np.log2(len(x) + L))); c = np.fft.irfft(np.fft.rfft(x - x.mean(), n) * np.conj(np.fft.rfft(pre, n)), n)[:len(x) - T] / L
    cs = np.concatenate(([0], np.cumsum(x))); cs2 = np.concatenate(([0], np.cumsum(x.astype(float) ** 2)))
    m = (cs[L:] - cs[:-L])[:len(c)] / L; sd = np.sqrt(np.maximum((cs2[L:] - cs2[:-L])[:len(c)] / L - m * m, 1)); score = c / sd
    out = []; i = 0
    while i < len(score):
        if score[i] < 0.5 or c[i] < 300: i += 1; continue
        k = i + int(np.argmax(score[i:i + 60])); hit = False
        for o in [60 * j + f for j in (0, -1, 1, -2, 2, -3, 3, -4, 4) for f in (0, 2, -2)]:    # whole bits: the start is distorted, the radio is settling
            a = k + o
            if a < 0 or a + T > len(x): continue
            v = x[a:a + T].reshape(-1, H)[:, 8:28].mean(1).reshape(-1, 2); bits = (v[:, 0] > v[:, 1]).astype(np.uint8)
            b = np.packbits(bits, bitorder='little').tobytes()[4:]
            if crc(b[:-2]) == struct.unpack('<H', b[-2:])[0] and any(b): out.append((k / 10000, dict(zip(NAMES, struct.unpack(F, b))))); hit = True; break
        i = max(k + (T - 300 if hit else 60), i + 60)
    return out
def encode(r):
    b = struct.pack(F[:-1], *[r.get(n, 0) for n in NAMES[:-1]]); b += struct.pack('<H', crc(b)); return halves(b'\x55\x55\x55\xd5' + b)
if __name__ == '__main__':      # self test: made-up reports with noise, slow edges and a clock that is 0.1 % off
    rng = np.random.default_rng(1); parts = []; want = []
    for i in range(20):
        r = {n: int(rng.integers(0, 256 if n in ('cycle', 'cold', 'cause', 'ok', 'brn', 'rsv') else 4000)) for n in NAMES[:-1]}; want.append(r)
        h = np.array(encode(r)); t = np.arange(int(len(h) * 300 * 1.001)); parts += [np.full(int(rng.integers(5000, 90000)), 15000.), 15000 + 17000. * h[np.minimum((t / 300.3).astype(int), len(h) - 1)]]
    x = np.concatenate(parts + [np.full(50000, 2.)]); x = np.convolve(x, np.ones(80) / 80, 'same') + rng.normal(0, 3000, len(x)); got = decode(x)
    print('sent 20, decoded', len(got), 'all equal', len(got) == 20 and all(all(g[n] == w[n] for n in w) for (_, g), w in zip(got, want)))
