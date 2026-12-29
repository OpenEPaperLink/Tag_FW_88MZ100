// RAM test: the radio off and on again, on all four channels. Counts answers to DISCOVER-like traffic it can hear and times the start.
#include <string.h>
#include <stdint.h>
extern "C" {
#include "../mz100/mz100_wdt.h"
#include "../mz100/gpio.h"
#include "../mz100/printf.h"
#include "../mz100/timer.h"
#include "crypto.h"
#include "net.h"
#include "store.h"
}
#include "board.h"
uint8_t mSelfMac[8] __attribute__((aligned(4))) = {0x3F, 0x74, 0x8C, 0xCA, 0x1E, 0x02, 0, 0};
int main(void) {
    static const uint8_t ch[4] = {15, 20, 25, 26};
    struct Frame f;
    boardInit(); setupRTC(0); setupGPIO(); timerInit(); setupWDT(); aesInit(); kvInit(); netCtr = 0x10000;
    printf("\nTESTRADIO\n");
    for (int r = 0; r < 12; r++) for (int c = 0; c < 4; c++) {
        uint64_t t = timerGet(); netRadioOn(ch[c]); uint32_t on = (timerGet() - t) / 32;
        t = timerGet(); netSendJoinReq(5, 0x100, 640, 384, 3, 0); uint32_t tx = (timerGet() - t) / 32;
        int n = 0; t = timerGet();
        while (timerGet() - t < 30 * TIMER_TICKS_PER_MSEC) if (netNext(&f)) { n++; printf("  type %02x rssi %d after %lu us\n", f.type, f.rssi, (uint32_t)((timerGet() - t) / 32)); }
        if (r < 2 || n) printf("round %d ch %d: start %lu us, send %lu us, %d answers\n", r, ch[c], on, tx, n);
        if (r & 1) netRadioOff();  // odd rounds: off between channels; even rounds: straight on
        WDT_RestartCounter();
    }
    printf("TESTRADIO done\n");
    while (1) WDT_RestartCounter();
}
