// RAM test: read the display module's waveform flash (UC8159 panels) and print it as hex. Reads only, no refresh.
// Lines "R aaaaaa <64 bytes>"; then controller revision and status. make MAIN=test_epdrom PANEL=75BW LOG=1
#include <stdint.h>
#include <string.h>
extern "C" {
#include "../mz100/mz100_wdt.h"
#include "../mz100/gpio.h"
#include "../mz100/mz100_gpio.h"
#include "../mz100/printf.h"
#include "../mz100/timer.h"
#include "../mz100/util.h"
#include "../main.h"
uint8_t mSelfMac[8];
}
#include "board.h"
#include "../epd_interface.h"

#ifndef ROM_SIZE
#define ROM_SIZE 0x10000
#endif

static void sel(bool on) {
    if (on) {
        epdWrite(0x65, 1, 1);
        GPIO_WritePinOutput(EPD_HLT_CTRL, GPIO_IO_LOW);
    } else {
        GPIO_WritePinOutput(EPD_HLT_CTRL, GPIO_IO_HIGH);
        epdWrite(0x65, 1, 0);
    }
    delay(2);
}

static uint8_t rd8() {
    uint8_t v = 0;
    for (int b = 0; b < 8; b++) {
        v <<= 1;
        GPIO_WritePinOutput(EPD_CLK, GPIO_IO_LOW);
        delay_us(1);
        if (GPIO_ReadPinLevel(EPD_MISO)) v |= 1;
        GPIO_WritePinOutput(EPD_CLK, GPIO_IO_HIGH);
        delay_us(1);
    }
    return v;
}

static void romRead(uint32_t a, uint8_t *d, uint16_t n) {
    sel(true);
    softSPIWriteByte(3);
    softSPIWriteByte(a >> 16);
    softSPIWriteByte(a >> 8);
    softSPIWriteByte(a);
    delay_us(5);
    for (uint16_t i = 0; i < n; i++) d[i] = rd8();
    GPIO_WritePinOutput(EPD_CLK, GPIO_IO_LOW);
    sel(false);
}

static void reset() {
    GPIO_WritePinOutput(EPD_RESET, GPIO_IO_HIGH);
    delay(100);
    GPIO_WritePinOutput(EPD_RESET, GPIO_IO_LOW);
    delay(30);
    GPIO_WritePinOutput(EPD_RESET, GPIO_IO_HIGH);
    busyWaitUntil(true, 500);
    delay(300);
}

int main(void) {
    setupWDT(); boardInit(); setupRTC(0); setupGPIO(); timerInit();
    printf("\nTESTEPDROM\n");
    initEPDGPIO();
    reset(); reset();
    WDT_RestartCounter();
    sel(true); softSPIWriteByte(0xAB); sel(false);  // wake the flash
    uint8_t id[4];
    sel(true); softSPIWriteByte(0x9F); for (int i = 0; i < 3; i++) id[i] = rd8(); GPIO_WritePinOutput(EPD_CLK, GPIO_IO_LOW); sel(false);
    printf("JEDEC %02x %02x %02x\n", id[0], id[1], id[2]);
    static uint8_t buf[64];
    for (uint32_t a = 0; a < ROM_SIZE; a += 64) {
        WDT_RestartCounter();
        romRead(a, buf, 64);
        printf("R %06lx ", a);
        for (int i = 0; i < 64; i++) printf("%02x", buf[i]);
        printf("\n");
    }
    WDT_RestartCounter();
    epdWrite(0x70, 0); printf("rev"); for (int i = 0; i < 3; i++) printf(" %02X", softSPIReadByte()); printf("\n");
    epdWrite(0x71, 0); printf("status %02X\n", softSPIReadByte());
    sel(true); softSPIWriteByte(0xB9); sel(false);
    epdWrite(0x07, 1, 0xA5);
    printf("TESTEPDROM done\n");
    while (1) WDT_RestartCounter();
}
