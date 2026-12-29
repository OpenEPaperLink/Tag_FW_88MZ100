// RAM test: look for the NFC chip and read it. Writes nothing.
#include <stdint.h>
#include <string.h>
extern "C" {
#include "../mz100/mz100_wdt.h"
#include "../mz100/gpio.h"
#include "../mz100/printf.h"
#include "../mz100/timer.h"
#include "i2c.h"
uint8_t mSelfMac[8];
}
#include "board.h"
static bool block(uint8_t a, uint8_t b, uint8_t *d) { return i2cWrite(a, &b, 1) && i2cRead(a, d, 16); }
int main(void) {
    setupWDT(); boardInit(); setupRTC(0); setupGPIO(); timerInit();
    printf("\nTESTNFC\n");
    i2cOn();
    uint8_t d[16], found = 0;
    for (int a = 8; a < 0x78; a++) { if (i2cProbe(a)) { printf("answer at %02x\n", a); if (!found) found = a; } if (!(a & 15)) WDT_RestartCounter(); }
    static const uint8_t blocks[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x37, 0x38, 0x39, 0x3A, 0x77, 0x78, 0x79, 0x7A, 0xF8, 0xFE};
    for (unsigned i = 0; found && i < sizeof(blocks); i++) {
        if (blocks[i] == 0xFE) continue;
        bool ok = block(found, blocks[i], d); printf("block %02x:", blocks[i]);
        if (!ok) printf(" no"); else for (int k = 0; k < 16; k++) printf(" %02x", d[k]);
        printf("\n"); WDT_RestartCounter();
    }
    for (int r = 0; found && r < 8; r++) { uint8_t c[2] = {0xFE, (uint8_t)r}, v = 0; bool ok = i2cWrite(found, c, 2) && i2cRead(found, &v, 1); printf("session %d: %s %02x\n", r, ok ? "ok" : "no", v); }
    printf("field pin %d\n", i2cFieldPin());
#ifdef NFC_WRITE_TEST  // block 0x37, the last user block, was all zero: show it, write a pattern, then zeros again
    if (found == 0x55) {
        uint8_t w[17] = {0x37}, r[16];
        bool ok = block(found, 0x37, r);
        printf("before: %d", ok); for (int k = 0; k < 16; k++) printf(" %02x", r[k]); printf("\n");
        for (int pass = 0; pass < 2; pass++) {
            for (int k = 0; k < 16; k++) w[1 + k] = pass ? 0 : 0xA0 + k;
            bool a = i2cWrite(found, w, 17); uint64_t t = timerGet(); int n = 0;
            while (!(ok = block(found, 0x37, r)) && n < 100) n++;
            uint32_t us = (timerGet() - t) / 32;
            timerDelay(TIMER_TICKS_PER_MSEC * 20); ok = block(found, 0x37, r);
            printf("write %d: accepted %d, readable after %lu us (%d failed reads), later: read %d, same %d\n", pass, a, us, n, ok, !memcmp(r, w + 1, 16));
            WDT_RestartCounter();
        }
    }
#endif
    i2cOff(); timerDelay(TIMER_TICKS_PER_MSEC * 50); printf("supply off: field pin %d, answers %d\nTESTNFC done\n", i2cFieldPin(), found && i2cProbe(found));
    while (1) WDT_RestartCounter();
}
