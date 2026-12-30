#include "main.h"

#include "uc8176-var-m2.h"

extern "C" {

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "mz100/gpio.h"
#include "mz100/mz100_gpio.h"
#include "mz100/mz100_pinmux.h"
#include "mz100/printf.h"
#include "mz100/util.h"
}

#include "settings.h"
#include "drawing.h"
#include "epd_interface.h"

#define EPD_PANEL_SETTING 0x00
#define EPD_POWER_SETTING 0x01
#define EPD_POWER_OFF 0x02
#define EPD_POWER_OFF_SEQUENCE 0x03
#define EPD_POWER_ON 0x04
#define EPD_BOOSTER_SOFT_START 0x06
#define EPD_DEEP_SLEEP 0x07
#define EPD_START_DTM1 0x10
#define EPD_DATA_STOP 0x11
#define EPD_REFRESH 0x12
#define EPD_START_DTM2 0x13
#define EPD_LUT_VCOM 0x20
#define EPD_LUT_B 0x21
#define EPD_LUT_W 0x22
#define EPD_LUT_G1 0x23
#define EPD_LUT_G2 0x24
#define EPD_LUT_R0 0x25
#define EPD_LUT_R1 0x26
#define EPD_LUT_R2 0x27
#define EPD_LUT_R3 0x28
#define EPD_LUT_XON 0x29
#define EPD_PLL_CONTROL 0x30
#define EPD_TEMP_CALIB 0x40
#define EPD_TEMP_SELECT 0x41
#define EPD_TEMP_WRITE 0x42
#define EPD_TEMP_READ 0x43
#define EPD_VCOM_DATA_INTERVAL 0x50
#define EPD_LPD 0x51
#define EPD_TCON_SET 0x60
#define EPD_TRES 0x61
#define EPD_SPI_FLASH_CONTROL 0x65
#define EPD_REVISION 0x70
#define EPD_GET_STATUS 0x71
#define EPD_AUTOMEASURE_VCOM 0x80
#define EPD_READ_VCOM 0x81
#define EPD_READ_OTP 0xA2  // ROTP. Never send A0/A1: they program the OTP
#define EPD_VCOM_DC_SET 0x82
#define EPD_SET_WINDOW 0x90

#define EPD_WAKE_EEPROM 0xAB
#define EPD_EEPROM_SLEEP 0xB9
#define EPD_UNKNOWN_1 0xE5

#define EPD_IS_BUSY false
#define EPD_IS_NOT_BUSY true

extern "C" {
extern void dump(const uint8_t *a, const uint16_t l);
}

// The 4.2" panel's own waveform sits in the controller's OTP: nine temperature ranges, from 15 C up at 150 Hz. At that rate the panel is
// underdriven: black comes out grey, red dull, and thin lines and text lose about half their ink (photos, docs/refresh42.md). The same waveform
// through the registers at 100 Hz draws them fully. So the driver reads the block for the present temperature from the OTP (ROTP, read only),
// checks it, and loads it with the frame rate capped at 100 Hz. A block it does not understand: the OTP waveform as before.
#define OTP_BLOCK 218            // PLL, -, VDH, VDL, VDHR, VCOM DC, VCOM LUT (44), LUTs 21..24 (4 x 42)
#define PLL_100HZ 0x3A
#define NET_MAX 30               // the panel's own blocks balance to within 1 frame

static uint8_t readByte() { return softSPIReadByte(); }

static int8_t readTempEpd() {
    epdWrite(EPD_TEMP_SELECT, 1, 0x00);  // internal sensor, no offset
    epdWrite(EPD_TEMP_CALIB, 0);
    busyWaitUntil(EPD_IS_NOT_BUSY, 100);
    uint8_t hi = readByte(), lo = readByte();
    int16_t v = (int16_t)((hi << 3) | (lo >> 5));
    if (v & 0x400) v -= 0x800;
    return v / 8;
}

// net (pixel - common) x frames of one LUT, in frames at VDH; VDHR counts as its voltage / VDH. 0x7FFF: not the layout this code knows
static int lutNet(const uint8_t *l, const uint8_t *vcom, uint8_t vdh, uint8_t vdhr) {
    int red = 256 * (24 + 2 * vdhr) / (24 + 2 * vdh), net = 0;  // volts x 10: 24 + 2 x code
    for (int g = 0; g < 7; g++, l += 6, vcom += 6) {
        if (l[5] != vcom[5]) return 0x7FFF;
        for (int s = 0; s < 4; s++) {
            if (l[1 + s] != vcom[1 + s]) return 0x7FFF;
            uint8_t pl = l[0] >> (6 - 2 * s) & 3, cl = vcom[0] >> (6 - 2 * s) & 3;
            int p = pl == 1 ? 256 : pl == 2 ? -256 : pl == 3 ? red : 0, c = cl == 1 ? 256 : cl == 2 ? -256 : 0;
            net += (p - c) * l[1 + s] * l[5];
        }
    }
    return net / 256;
}

// Reads the waveform for the temperature from the OTP into b. False: OTP layout not known or not balanced
bool uc8176::loadOtpBlock(uint8_t *b, int8_t temp) {
    uint8_t head[0x30];
    epdWrite(EPD_READ_OTP, 0);
    readByte();  // dummy
    for (int i = 0; i < 0x30; i++) head[i] = readByte();
    if (head[0] != 0xA5 || head[0x20] != 0xA5) return false;
    uint8_t range = 8;
    for (int i = 0; i < 9; i++) {
        if (i && head[2 + i] <= head[1 + i]) return false;
        if (range == 8 && temp <= (int8_t)head[2 + i]) range = i;  // as the controller itself picks (seen at 20 C: the 15-20 block)
    }
    for (int i = 0x30; i < 0x100 * (range + 1); i++) readByte();
    for (int i = 0; i < OTP_BLOCK; i++) b[i] = readByte();
    otpRange = range;
    if (b[2] > 0x2B || b[3] > 0x2B || b[4] > 0x2B || b[5] > 0x3A) return false;  // 11 V at most
    for (int t = 0; t < 4; t++) {
        int net = lutNet(b + 50 + 42 * t, b + 6, b[2], b[4]);
        printf("EPD: range %d, LUT %02X leaves %d\n", range, 0x21 + t, net);
        if (net > NET_MAX || net < -NET_MAX) return false;
    }
    return true;
}

void uc8176::epdSetup() {
#ifdef DEBUG_EPD
    printf("EPD: Init begin\n");
#endif
    initEPDGPIO();
    this->epdReset();
    epdTemp = readTempEpd();
    uint8_t b[OTP_BLOCK];
    regLut = loadOtpBlock(b, epdTemp);
    if (regLut) {
        uint8_t pll = b[0] == 0x3C || b[0] == 0x3B || b[0] == PLL_100HZ ? b[0] : PLL_100HZ;  // 50, 67, 100 Hz kept; faster ones -> 100 Hz
        epdWrite(EPD_POWER_SETTING, 5, 0x03, 0x00, b[2], b[3], b[4]);
        epdWrite(EPD_PLL_CONTROL, 1, pll);
        epdWrite(EPD_VCOM_DC_SET, 1, b[5]);
        epdBlockWrite(EPD_LUT_VCOM, b + 6, 44);
        for (int t = 0; t < 4; t++) epdBlockWrite(EPD_LUT_B + t, b + 50 + 42 * t, 42);  // 21 WW, 22 R, 23 W, 24 K
        printf("EPD: %d C, OTP range %d, PLL %02X -> %02X\n", epdTemp, otpRange, b[0], pll);
    } else {
        epdWrite(EPD_POWER_SETTING, 2, 0x03, 0x00);
        printf("EPD: %d C, the OTP waveform\n", epdTemp);
    }
    epdWrite(EPD_BOOSTER_SOFT_START, 3, 0x17, 0x17, 0x17);
    epdWrite(EPD_TCON_SET, 1, regLut ? 0x22 : 0x11);
    epdWrite(EPD_TRES, 4, 0x01, 0x90, 0x01, 0x2C);
    epdWrite(EPD_VCOM_DATA_INTERVAL, 1, 0x87);  // polarity and border; as in the OTP header
    epdWrite(EPD_PANEL_SETTING, 1, regLut ? 0x2F : 0x0F);  // 400x300, KWR, LUT from registers / from OTP
    epdWrite(EPD_POWER_ON, 0);
    busyWaitUntil(EPD_IS_NOT_BUSY, 100);
#ifdef DEBUG_EPD
    printf("EPD: Init complete\n");
#endif
}

// Only the temperature: reset, measure, deep sleep again (the controller needs no power-on for it). About 0.2 s
bool uc8176ReadTemp(int8_t *t) {
    initEPDGPIO();
    uc8176 d;
    d.reset();
    *t = readTempEpd();
    epdWrite(EPD_DEEP_SLEEP, 1, 0xA5);
    printf("EPD temperature %d C\n", *t);
    return true;
}

const struct refreshMode *uc8176RefreshModes(uint8_t *count) {
    static const struct refreshMode modes[] = {
        {0, RM_CLEARS | RM_FLASHES, 7, 172, 0, -10, 60},  // the panel's own waveform, at 100 Hz from 15 C up; 45 s below 5 C
    };
    *count = 1;
    return modes;
}

void uc8176::selectLUT(uint8_t lut) {
    this->drawLut = lut;
}

uc8176::~uc8176() {
}

void uc8176::epdReset() {
    uint8_t v0 = 5;
#ifdef DEBUG_EPD
    printf("EPD: Reset... ");
#endif
    while (1) {
        GPIO_WritePinOutput(EPD_RESET, GPIO_IO_HIGH);
        delay(100);
        GPIO_WritePinOutput(EPD_RESET, GPIO_IO_LOW);
        delay(3000);
        GPIO_WritePinOutput(EPD_RESET, GPIO_IO_HIGH);
        delay(3000);
        if (GPIO_ReadPinLevel(EPD_BUSY))
            break;
        v0--;
        if (!v0) {
            printf(" - EPD reset failure!\r\n");
            break;
        }
    }
    delay(5000);
#ifdef DEBUG_EPD
    printf("complete.\n");
#endif
}

void uc8176::epdWriteDisplayData() {
    uint16_t byteWidth = this->effectiveXRes / 8;
    uint8_t screenrow[byteWidth];

    epdWrite(EPD_START_DTM1, 0);
    enableHardSPI(true);
    GPIO_WritePinOutput(EPD_CS, GPIO_IO_LOW);
    for (uint16_t curY = 0; curY < this->effectiveYRes; curY += 1) {  //
        memset(screenrow, 0, byteWidth);
        drawItem::renderDrawLine(screenrow, curY, 0);
        epdBlockWrite(screenrow, byteWidth);
    }
    GPIO_WritePinOutput(EPD_CS, GPIO_IO_HIGH);
    enableHardSPI(false);

    epdWrite(EPD_START_DTM2, 0);
    enableHardSPI(true);
    GPIO_WritePinOutput(EPD_CS, GPIO_IO_LOW);
    for (uint16_t curY = 0; curY < this->effectiveYRes; curY += 1) {  //
        memset(screenrow, 0, byteWidth);
        drawItem::renderDrawLine(screenrow, curY, 1);
        drawItem::renderDrawLine(screenrow, curY, 2);  // both color bits set: red as well on BWR
        epdBlockWrite(screenrow, byteWidth);
    }
    GPIO_WritePinOutput(EPD_CS, GPIO_IO_HIGH);
    enableHardSPI(false);

    drawItem::flushDrawItems();
}

void uc8176::draw() {
    this->drawNoWait();
    this->epdWaitRdy();
}

void uc8176::drawNoWait() {
#ifdef DEBUG_EPD
    printf("EPD: Draw start\n");
#endif
    epdWriteDisplayData();

    wdt10s();
#ifdef DEBUG_EPD
    printf("EPD: Refresh start\n");
#endif
    refreshedWith = drawLut & EPD_LUT_MODE ? EPD_LUT_MODE : 0;  // one mode: 0
    epdWrite(EPD_REFRESH, 0);
    busyWaitUntil(EPD_IS_BUSY, 10);
}

void uc8176::epdWaitRdy() {
    do_sleeped_epd_refresh();
    //   delay(150000);
    // busyWaitUntil(!EPD_IS_BUSY, 300000);
#ifdef DEBUG_EPD
    printf("EPD: Draw done!\n");
#endif
    delay(1000);
}

void uc8176::epdEnterSleep() {
    initEPDGPIO();
    this->epdReset();
    epdWrite(EPD_POWER_OFF, 0);
    delay_us(100000);
    busyWaitUntil(EPD_IS_NOT_BUSY, 100000);
    epdWrite(EPD_DEEP_SLEEP, 1, 0xA5);
}
