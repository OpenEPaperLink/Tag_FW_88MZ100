// The NFC chip, an NXP NTAG I2C 1k at 0x55. It works without supply; the tag only switches it on to read or write it.
// Its field detect pin pulls GPIO7 low when a phone selects it, which wakes the tag (mz100_sleep.c).
#include <string.h>
extern "C" {
#include "../mz100/mz100_wdt.h"
#include "../mz100/printf.h"
#include "../mz100/timer.h"
#include "i2c.h"
#include "net.h"
}
#include "app.h"
#include "flashmap.h"

#define ADDR 0x55
#define USER_BLOCKS 55  // blocks 1..0x37 of 16 bytes; 0x38 is half lock bytes
#define CC_1K 0x6D      // capability container: NDEF area / 8

static uint8_t nfcBlock0[16];

static bool readBlock(uint8_t b, uint8_t *d) { return i2cWrite(ADDR, &b, 1) && i2cRead(ADDR, d, 16); }

// The chip acknowledges its address while it is still writing its EEPROM, so an answer does not mean it is done.
// Losing the supply halfway wipes the block: in block 0 that is the I2C address. So always wait it out, also after an error.
static bool writeBlock(uint8_t b, const uint8_t *d) {
    uint8_t t[17];
    t[0] = b;
    memcpy(t + 1, d, 16);
    bool ok = i2cWrite(ADDR, t, 17);
    timerDelay(TIMER_TICKS_PER_MSEC * 10);
    return ok;
}

void nfcDetect(void) {
    i2cOn();
    S.nfcAddr = readBlock(0, nfcBlock0) && nfcBlock0[0] == 0x04 ? ADDR : 0;  // 04: NXP
    i2cOff();
    if (!S.nfcAddr) printf("nfc: no chip\n");
}

void nfcReadId(uint8_t *b) {
    i2cOn();
    readBlock(0, b);
    i2cOff();
    if (b[12] == 0xE1) b[14] = CC_1K;  // some firmware declared more than the chip has
}

// `len` bytes from buf, or from flash when buf is 0
uint8_t nfcWrite(const uint8_t *buf, uint32_t flash, uint32_t len) {
    uint8_t d[16], c[16], st = NFC_OK;
    uint32_t n = (len + 15) / 16;
    if (!S.nfcAddr) return NFC_NO_CHIP;
    if (!len || n > USER_BLOCKS) return NFC_TOO_BIG;
    i2cOn();
    if (!readBlock(0, d)) st = NFC_IO;
    if (!st && d[12] != 0xE1) {  // no capability container. An existing one stays, even with a wrong size: block 0 is risky to write
        d[0] = ADDR << 1;                              // writing this byte sets the I2C address: keep it
        d[12] = 0xE1;
        d[13] = 0x10;
        d[14] = CC_1K;
        d[15] = 0;
        if (!writeBlock(0, d) || !readBlock(0, nfcBlock0) || nfcBlock0[12] != 0xE1) st = NFC_IO;
    }
    for (uint32_t i = 0; i < n && !st; i++) {
        uint32_t k = len - i * 16 < 16 ? len - i * 16 : 16;
        memset(d, 0, 16);
        if (buf) memcpy(d, buf + i * 16, k);
        else flashRead(flash + i * 16, d, k);
        WDT_RestartCounter();
        if (readBlock(1 + i, c) && !memcmp(c, d, 16)) continue;  // saves the EEPROM
        if (!writeBlock(1 + i, d) || !readBlock(1 + i, c)) st = NFC_IO;
        else if (memcmp(c, d, 16)) st = NFC_VERIFY;
    }
    i2cOff();
    printf("nfc: %lu bytes, status %d\n", len, st);
    return st;
}

// one text record; a phone shows it when held against the tag
uint8_t nfcWriteText(const char *s) {
    uint8_t b[96];
    uint32_t n = strlen(s);
    if (n > 80) return NFC_TOO_BIG;
    b[0] = 0x03;  // NDEF message
    b[1] = 7 + n;
    b[2] = 0xD1;  // one short record, well-known type
    b[3] = 1;
    b[4] = 3 + n;
    b[5] = 'T';
    b[6] = 2;
    b[7] = 'e';
    b[8] = 'n';
    memcpy(b + 9, s, n);
    b[9 + n] = 0xFE;
    return nfcWrite(b, 0, 10 + n);
}
