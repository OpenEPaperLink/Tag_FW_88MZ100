// RAM test: AES engine and key derivation against reference vectors, with timings.
#include <string.h>
extern "C" {
#include "../mz100/mz100_wdt.h"
#include "../mz100/gpio.h"
#include "../mz100/printf.h"
#include "../mz100/timer.h"
#include "crypto.h"
#include "kdf.h"
uint8_t mSelfMac[8];
}
#include "board.h"
#include "test_vectors.h"
int main(void) {
    int bad = 0, n = sizeof(kCcm) / sizeof(kCcm[0]);
    boardInit(); setupRTC(0); setupGPIO(); timerInit(); setupWDT(); aesInit();
    printf("\nTESTCRYPTO %d vectors\n", n);
    for (int i = 0; i < n; i++) {
        uint8_t o[108], d[108], t[108], s[8]; auto &v = kCcm[i];
        ccmEncrypt(v.key, v.nonce, v.aad, v.alen, v.pt, v.dlen, o); bool enc = !memcmp(o, v.ct, v.dlen + 8);
        bool dec = ccmDecrypt(v.key, v.nonce, v.aad, v.alen, v.ct, v.dlen, d) && !memcmp(d, v.pt, v.dlen);
        int acc = 0; for (int b = 0; b < (v.dlen + 8) * 8; b += 5) { memcpy(t, v.ct, v.dlen + 8); t[b / 8] ^= 1 << (b % 8); acc += ccmDecrypt(v.key, v.nonce, v.aad, v.alen, t, v.dlen, d); }
        for (int b = 0; b < v.alen * 8; b += 5) { uint8_t a[32]; memcpy(a, v.aad, 32); a[b / 8] ^= 1 << (b % 8); acc += ccmDecrypt(v.key, v.nonce, a, v.alen, v.ct, v.dlen, d); }
        ccmS0Tail(v.key, v.nonce, s); bool s0 = !memcmp(s, v.s0, 8);
        if (!enc || !dec || acc || !s0) { bad++; printf("aad %d len %d: enc %d dec %d forged accepted %d s0 %d\n", v.alen, v.dlen, enc, dec, acc, s0); }
        WDT_RestartCounter();
    }
    uint8_t k[16]; uint64_t t0 = timerGet(); deriveKp(kCode, kMac, k); uint32_t us = (timerGet() - t0) / 32; bool a = !memcmp(k, kKp, 16);
    deriveKa(kKt, kAp, k); bool b = !memcmp(k, kKa, 16); uint8_t m[16]; deriveKmac(k, m); bool c = !memcmp(m, kKmac, 16);
    printf("Kp %d (%lu us) Ka %d Kmac %d\n", a, us, b, c);
    uint8_t o[108]; t0 = timerGet(); for (int i = 0; i < 100; i++) ccmEncrypt(kCcm[9].key, kCcm[9].nonce, kCcm[9].aad, 26, kCcm[9].pt, 82, o);
    printf("CCM of 82 bytes: %lu us\nTESTCRYPTO %s\n", (uint32_t)((timerGet() - t0) / 3200), bad || !a || !b || !c ? "FAIL" : "PASS");
    while (1) WDT_RestartCounter();
}
