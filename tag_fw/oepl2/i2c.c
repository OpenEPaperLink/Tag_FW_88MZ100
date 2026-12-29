#include "i2c.h"

#include "../main.h"
#include "../mz100/mz100_gpio.h"
#include "../mz100/mz100_pinmux.h"
#include "../mz100/timer.h"

#define HALF 160  // timer ticks (32 MHz): 5 us, 100 kHz

static void wait(void) { timerDelay(HALF); }
// open drain: drive low, or let go and leave it to the pull-up
static void line(GPIO_NO_Type pin, bool high) {
    if (high) {
        GPIO_SetPinDir(pin, GPIO_INPUT);
    } else {
        GPIO_WritePinOutput(pin, GPIO_IO_LOW);
        GPIO_SetPinDir(pin, GPIO_OUTPUT);
    }
}
static void scl(bool h) {
    line(NFC_SCL, h);
    wait();
    if (h)  // the chip may hold the clock
        for (int i = 0; i < 1000 && !GPIO_ReadPinLevel(NFC_SCL); i++) wait();
}
static void sda(bool h) { line(NFC_SDA, h); }

static void pin(GPIO_NO_Type p) {
    GPIO_PinOutputModeConfig(p, PIN_OUTPUT_MODE_NORMAL_FUNCTION);
    GPIO_PinMuxFun(p, PINMUX_FUNCTION_0);
    GPIO_PinModeConfig(p, PINMODE_PULLUP);
    GPIO_SetPinDir(p, GPIO_INPUT);
}

void i2cOn(void) {
    GPIO_PinOutputModeConfig(NFC_POWER, PIN_OUTPUT_MODE_NORMAL_FUNCTION);
    GPIO_PinModeConfig(NFC_POWER, PINMODE_DEFAULT);
    GPIO_PinMuxFun(NFC_POWER, PINMUX_FUNCTION_0);
    GPIO_SetPinDir(NFC_POWER, GPIO_OUTPUT);
    GPIO_WritePinOutput(NFC_POWER, GPIO_IO_HIGH);
    pin(NFC_SCL);
    pin(NFC_SDA);
    pin(NFC_IRQ);
    timerDelay(TIMER_TICKS_PER_MSEC * 5);
}

// The lines go low too: their pull-ups would keep feeding the chip
void i2cOff(void) {
    GPIO_WritePinOutput(NFC_POWER, GPIO_IO_LOW);
    GPIO_PinModeConfig(NFC_SCL, PINMODE_DEFAULT);
    GPIO_PinModeConfig(NFC_SDA, PINMODE_DEFAULT);
    line(NFC_SCL, false);
    line(NFC_SDA, false);
}

bool i2cFieldPin(void) { return GPIO_ReadPinLevel(NFC_IRQ); }

static void start(void) {
    sda(true);
    scl(true);
    sda(false);
    wait();
    scl(false);
}
static void stop(void) {
    sda(false);
    wait();
    scl(true);
    sda(true);
    wait();
}
static bool put(uint8_t b) {
    bool ack;
    for (int i = 7; i >= 0; i--) {
        sda(b >> i & 1);
        scl(true);
        scl(false);
    }
    sda(true);
    scl(true);
    ack = !GPIO_ReadPinLevel(NFC_SDA);
    scl(false);
    return ack;
}
static uint8_t get(bool more) {
    uint8_t b = 0;
    sda(true);
    for (int i = 0; i < 8; i++) {
        scl(true);
        b = b << 1 | (GPIO_ReadPinLevel(NFC_SDA) ? 1 : 0);
        scl(false);
    }
    sda(!more);
    scl(true);
    scl(false);
    sda(true);
    return b;
}

bool i2cProbe(uint8_t a) {
    start();
    bool ok = put(a << 1);
    stop();
    return ok;
}
bool i2cWrite(uint8_t a, const uint8_t *d, uint32_t n) {
    start();
    bool ok = put(a << 1);
    while (ok && n--) ok = put(*d++);
    stop();
    return ok;
}
bool i2cRead(uint8_t a, uint8_t *d, uint32_t n) {
    start();
    bool ok = put(a << 1 | 1);
    while (ok && n--) *d++ = get(n > 0);
    stop();
    return ok;
}
