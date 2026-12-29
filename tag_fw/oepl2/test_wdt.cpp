// RAM test: how long the watchdog takes, started before the clocks are set up. Hangs on purpose; time the ROM's ':' on the serial port.
#include <stdint.h>
extern "C" {
#include "../mz100/mz100_wdt.h"
#include "../mz100/gpio.h"
#include "../mz100/printf.h"
#include "../mz100/timer.h"
uint8_t mSelfMac[8];
}
#include "board.h"
int main(void) {
    setupWDT();
    boardInit(); setupRTC(0); setupGPIO(); timerInit();
    printf("\nTESTWDT\n");
    WDT_RestartCounter();
    uint32_t a = WDT_GetCounterVal(); timerDelay(TIMER_TICKS_PER_MSEC * 100); uint32_t b = WDT_GetCounterVal();
    printf("counter %lu, %lu after 100 ms: %lu per second, runs out in %lu ms\n", a, b, (a - b) * 10, a / ((a - b) / 100));
    WDT_RestartCounter(); printf("hanging now\n");
    while (1);
}
