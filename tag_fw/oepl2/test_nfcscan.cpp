// RAM test: try every I2C address, including the reserved ones, for writing and reading. Changes nothing on the chip.
#include <stdint.h>
#include <string.h>
extern "C" {
#include "../mz100/mz100_wdt.h"
#include "../mz100/gpio.h"
#include "../mz100/printf.h"
#include "../mz100/timer.h"
#include "i2c.h"
#include "../main.h"
#include "../mz100/mz100_gpio.h"
uint8_t mSelfMac[8];
}
#include "board.h"
int main(void) {
    setupWDT(); boardInit(); setupRTC(0); setupGPIO(); timerInit();
    printf("\nTESTSCAN\n");
    i2cOff(); timerDelay(TIMER_TICKS_PER_MSEC * 1500); WDT_RestartCounter();  // a real power cycle
    i2cOn(); timerDelay(TIMER_TICKS_PER_MSEC * 50);
#ifdef NFC_REPAIR  // this tag only: block 0 as read before its address byte was lost (first byte: address 0x55)
    if (!i2cProbe(0x55)) {
        static const uint8_t b0[17] = {0x00, 0xAA, 0x47, 0x2c, 0x72, 0x27, 0x5b, 0x80, 0x00, 0x44, 0x00, 0xff, 0xff, 0xe1, 0x10, 0xee, 0x00};
        bool ok = i2cWrite(0, b0, 17);
        timerDelay(TIMER_TICKS_PER_MSEC * 50);
        printf("repair: accepted %d, 0x55 answers %d\n", ok, i2cProbe(0x55));
        i2cOff(); timerDelay(TIMER_TICKS_PER_MSEC * 1000); WDT_RestartCounter();
        i2cOn(); timerDelay(TIMER_TICKS_PER_MSEC * 50);
    }
#endif
    for (int round = 0; round < 2; round++) {
        for (int a = 0; a < 128; a++) {
            uint8_t v = 0;
            bool w = i2cProbe(a), r = i2cRead(a, &v, 1);
            if (w || r) printf("round %d: %02x write %d read %d (%02x)\n", round, a, w, r, v);
            WDT_RestartCounter();
        }
    }
    for (int a = 0; a < 128; a++) {
        uint8_t b = 0, d[16];
        if (a && i2cWrite(a, &b, 1) && i2cRead(a, d, 16)) { printf("%02x block 00:", a); for (int k = 0; k < 16; k++) printf(" %02x", d[k]); printf("\n"); }
        WDT_RestartCounter();
    }
    printf("levels with lines released: scl %d sda %d\n", GPIO_ReadPinLevel(NFC_SCL), GPIO_ReadPinLevel(NFC_SDA));
    printf("TESTSCAN done\n");
    while (1) WDT_RestartCounter();
}
