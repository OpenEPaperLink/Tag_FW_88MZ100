
#include "uc8159-var-m2.h"

extern "C" {

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "main.h"
#include "mz100/gpio.h"
#include "mz100/mz100_gpio.h"
#include "mz100/mz100_pinmux.h"
#include "mz100/mz100_wdt.h"
#include "mz100/printf.h"
#include "mz100/util.h"
#include "mz100/timer.h"
}

#include "drawing.h"
#include "epd_interface.h"

#include "settings.h"

#define EPD_PANEL_SETTING 0x00
#define EPD_POWER_SETTING 0x01
#define EPD_POWER_OFF 0x02
#define EPD_POWER_OFF_SEQUENCE 0x03
#define EPD_POWER_ON 0x04
#define EPD_BOOSTER_SOFT_START 0x06
#define EPD_DEEP_SLEEP 0x07
#define EPD_START_DATA 0x10
#define EPD_DATA_STOP 0x11
#define EPD_REFRESH 0x12
#define EPD_IMAGE_PROCESS 0x13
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

struct __attribute__((packed)) epd_colorlutpart {
    uint8_t repeat;
    uint8_t lvl0 : 4;
    uint8_t lvl1 : 4;
    uint8_t lvl2 : 4;
    uint8_t lvl3 : 4;
    uint8_t lvl4 : 4;
    uint8_t lvl5 : 4;
    uint8_t lvl6 : 4;
    uint8_t lvl7 : 4;
    uint8_t length[8];
};

struct __attribute__((packed)) epd_colorlut {
    struct epd_colorlutpart part[20];
};

struct __attribute__((packed)) epd_vcomlutpart {
    uint8_t repeat;
    uint8_t lvl0 : 2;
    uint8_t lvl1 : 2;
    uint8_t lvl2 : 2;
    uint8_t lvl3 : 2;
    uint8_t lvl4 : 2;
    uint8_t lvl5 : 2;
    uint8_t lvl6 : 2;
    uint8_t lvl7 : 2;
    uint8_t length[8];
};

struct __attribute__((packed)) epd_vcomlut {
    struct epd_vcomlutpart part[20];
};

struct __attribute__((packed)) epd_xonlutpart {
    uint8_t repeat;
    uint8_t lvl0 : 1;
    uint8_t lvl1 : 1;
    uint8_t lvl2 : 1;
    uint8_t lvl3 : 1;
    uint8_t lvl4 : 1;
    uint8_t lvl5 : 1;
    uint8_t lvl6 : 1;
    uint8_t lvl7 : 1;
    uint8_t length[8];
};

struct __attribute__((packed)) epd_xonlut {
    struct epd_xonlutpart part[20];
};

void uc8159::epdSetup() {
#ifdef DEBUG_EPD
    printf("EPD: Init begin\n");
    timerMs();
#endif
    // printf("Start=%lu\n", timerMs());
    initEPDGPIO();
    this->epdReset();
    this->epdReset();  // twice: some panels do not wake from a longer deep sleep with one, and then never finish a refresh
    eepromWake();
    epdWrite(EPD_POWER_ON, 0);
    busyWaitUntil(EPD_IS_NOT_BUSY, 200);
    epdWrite(EPD_POWER_SETTING, 4, 0x37, 0x00, 0x05, 0x05);  // 0x37 - 00- 05 05 this one worked
    busyWaitUntil(EPD_IS_BUSY, 50);
    busyWaitUntil(EPD_IS_NOT_BUSY, 200);
    epdWrite(EPD_PANEL_SETTING, 2, 0xC3, 0x08);  // 0xC3-0x88 // lut from EEPROM
    epdWrite(EPD_UNKNOWN_1, 1, 0x03);            // load lut, probably
    epdWrite(0xE3, 1, 0xFF);                     // max power save
    epdWrite(EPD_POWER_OFF_SEQUENCE, 1, 0x00);
    // epdWrite(EPD_BOOSTER_SOFT_START, 3, 0xC7, 0xCC, 0x2D); // stock  - 11 000 111 / 11 001 100 / 00 101 101
    // epdWrite(EPD_BOOSTER_SOFT_START, 3, 0x17, 0x17, 0x17); //- default   -  00 010 111
    // epdWrite(EPD_BOOSTER_SOFT_START, 3, 0x07, 0x0C, 0x2D); - no noticable difference
    // epdWrite(EPD_BOOSTER_SOFT_START, 3, 0x0F, 0x0F, 0x0F);  // 00 001 111
    // epdWrite(EPD_BOOSTER_SOFT_START, 3, 0xC7, 0xCC, 0x25);  // end: 00 100 101 - works, good greys/no shadow
    // epdWrite(EPD_BOOSTER_SOFT_START, 3, 0xC7, 0xCC, 0x1C);  // end: 00 011 101 - works!
    // epdWrite(EPD_BOOSTER_SOFT_START, 3, 0xC7, 0xCC, 0x15);  // end: 00 010 101 - works too! Used this one!!!!!
    // epdWrite(EPD_BOOSTER_SOFT_START, 3, 0xC7, 0xCC, 0x0D); // end: 00 001 101 - still works!
    // epdWrite(EPD_BOOSTER_SOFT_START, 3, 0xC7, 0xCC, 0x05); // end: 00 000 101 - not enough
    // epdWrite(EPD_BOOSTER_SOFT_START, 3, 0x17, 0x17, 0x1C);  // ?
    // epdWrite(EPD_BOOSTER_SOFT_START, 3, 0xC7, 0xCC, 0x2D); // stock  - 11 000 111 / 11 001 100 / 00 101 101

    // epdWrite(EPD_BOOSTER_SOFT_START, 3, 0xD7, 0xDC, 0x15); // 11 000 111 / 11 001 100 // okay shadowing

    epdWrite(EPD_BOOSTER_SOFT_START, 3, 0xC7, 0xCC, 0x26);  // end: 00 100 110 - max 38mA?
    // epdWrite(EPD_BOOSTER_SOFT_START, 3, 0xC7, 0xCC, 0x25);  // end: 00 100 101 - works, good greys/no shadows, 60mA
    // epdWrite(EPD_BOOSTER_SOFT_START, 3, 0xC7, 0xCC, 0x28); // end 00 101 000 - max 170mA

    epdWrite(EPD_PLL_CONTROL, 1, 0x3C);
    epdWrite(EPD_TEMP_SELECT, 1, 0x00);
    epdWrite(EPD_VCOM_DATA_INTERVAL, 1, 0x77);
    // epdWrite(EPD_VCOM_DATA_INTERVAL, 1, 0x70);

    epdWrite(EPD_TCON_SET, 1, 0x22);

    busyWaitUntil(EPD_IS_NOT_BUSY, 200);

    epdWrite(EPD_TRES, 4, 2, 128, 1, 128);
    busyWaitUntil(EPD_IS_NOT_BUSY, 200);

    EPDtempBracket = this->getTempBracket();
    this->loadTempVCOMDC();
    this->loadRedVoltages();  // (taken over at the power-on below)
    epdWrite(EPD_POWER_OFF, 0);
    busyWaitUntil(EPD_IS_NOT_BUSY, 200);

    epdWrite(EPD_POWER_ON, 0);
    busyWaitUntil(EPD_IS_NOT_BUSY, 200);

    this->loadFrameRatePLL();

#ifdef DEBUG_EPD
    printf("EPD: Init complete (%lu ms)\n", timerMs());
#endif
}

void uc8159::selectLUT(uint8_t lut) {
    this->drawLut = lut;
}

uc8159::~uc8159() {
}

uint8_t uc8159::getTempBracket() {
    uint8_t v0;
    uint8_t v1;
    uint8_t temptable[40];

    eepromReadBlock(0, 25002, temptable, 10);

    epdWrite(EPD_TEMP_CALIB, 0);
    busyWaitUntil(EPD_IS_NOT_BUSY, 200);
    v0 = softSPIReadByte();
    v1 = (uint8_t)(2 * v0) + ((uint8_t)softSPIReadByte() >> 7);

    uint8_t bracket = 0;
    for (int i = 0; i < 9; i++) {
        if ((((char)v1 - (uint8_t)temptable[i]) & 0x80) != 0) {
            bracket = i;
            break;
        }
    }
#ifdef DEBUG_EPD
    printf("EPD: Temp bracket = %d\n", bracket);
#endif
    return bracket;
}
void uc8159::loadFrameRatePLL() {
    uint8_t pllvalue;
    uint8_t plltable[12];
    eepromReadBlock(0, 25039, plltable, 10);
    pllvalue = plltable[EPDtempBracket];
#ifdef DEBUG_EPD
    printf("EPD: loading pll value 0x%02X\n", pllvalue);
#endif
    epdWrite(EPD_PLL_CONTROL, 1, pllvalue);
}
void uc8159::loadTempVCOMDC() {
    uint8_t vcomvalue;
    uint8_t vcomtable[12];
    eepromReadBlock(0, 25049, vcomtable, 10);
    vcomvalue = vcomtable[EPDtempBracket];
#ifdef DEBUG_EPD
    printf("EPD: loading vcomvalue value 0x%02X\n", vcomvalue);
#endif
    epdWrite(EPD_VCOM_DC_SET, 1, vcomvalue);
}

// The voltages of levels 3 and 4, 3 V + 0.2 V x value. With the panel's own waveform the controller fetches them itself; with one from
// the registers it uses these, and 4 V instead of 8 V makes red come out nearly black.
void uc8159::loadRedVoltages() {
    uint8_t v[20];
    eepromReadBlock(0, 25011, v, 20);
    uint8_t vshc = v[2 * EPDtempBracket], vslc = v[2 * EPDtempBracket + 1];
#ifdef DEBUG_EPD
    printf("EPD: red voltages 0x%02X 0x%02X\n", vshc, vslc);
#endif
    redOk = vshc >= 0x05 && vshc <= 0x32 && vslc <= 0x3C;  // 4 to 13 V, at most -15 V
    if (redOk) epdWrite(EPD_POWER_SETTING, 4, 0x37, 0x00, vshc, vslc);
}

uint8_t *uc8159::loadLUT(uint8_t index, uint16_t most) {
    uint16_t adr = 0;
    uint16_t len = 0;
    uint8_t *lutBuffer;
    switch (index) {
        case EPD_LUT_VCOM:
            // VCOM LUT
            adr = 20800 + (220 * EPDtempBracket);
            len = 220;
            break;
        case EPD_LUT_B:
        case EPD_LUT_W:
        case EPD_LUT_G1:
        case EPD_LUT_G2:
        case EPD_LUT_R0:
        case EPD_LUT_R1:
        case EPD_LUT_R2:
        case EPD_LUT_R3:
            adr = (EPDtempBracket * 2080);
            adr += (index - 0x21) * 260;
            len = 260;
            break;
        case EPD_LUT_XON:
            // XON LUT
            adr = 23000 + (200 * EPDtempBracket);
            len = 200;
            break;
    }

    if (len > most) len = most;
    lutBuffer = (uint8_t *)malloc(len);
    if (lutBuffer) eepromReadBlock(0, adr, lutBuffer, len);
    return lutBuffer;
}

void colorLutSkip(struct epd_colorlut *colorlut, uint8_t skip) {
    for (uint8_t shift = skip; shift < 19; shift++) {
        colorlut->part[shift] = colorlut->part[shift + 1];
    }
}

void vcomLutSkip(struct epd_vcomlut *colorlut, uint8_t skip) {
    for (uint8_t shift = skip; shift < 19; shift++) {
        colorlut->part[shift] = colorlut->part[shift + 1];
    }
}

void xonLutSkip(struct epd_xonlut *colorlut, uint8_t skip) {
    for (uint8_t shift = skip; shift < 19; shift++) {
        colorlut->part[shift] = colorlut->part[shift + 1];
    }
}

void uc8159::loadLUTSfromEEPROM(bool doRed) {
    doRed = false;
    for (uint8_t c = EPD_LUT_B; c <= EPD_LUT_R3; c++) {
        struct epd_colorlut *colorlut = (struct epd_colorlut *)loadLUT(c);

        colorLutSkip(colorlut, 0);
        colorLutSkip(colorlut, 0);
        colorlut->part[0].repeat = 1;
        colorLutSkip(colorlut, 2);
        if (!doRed) {
            colorLutSkip(colorlut, 2);
            colorLutSkip(colorlut, 2);
            colorLutSkip(colorlut, 2);
            colorLutSkip(colorlut, 2);
            colorLutSkip(colorlut, 2);
        }

        // colorLutSkip(colorlut, 3);
        //  0 0 2 3 was okay // 00034 okay reds?
        epdBlockWrite(c, (uint8_t *)colorlut, 260);
        if (colorlut) free(colorlut);
    }

    struct epd_vcomlut *vcomlut = (struct epd_vcomlut *)loadLUT(EPD_LUT_VCOM);
    vcomLutSkip(vcomlut, 0);
    vcomLutSkip(vcomlut, 0);
    vcomlut->part[0].repeat = 1;

    vcomLutSkip(vcomlut, 2);
    if (!doRed) {
        vcomLutSkip(vcomlut, 2);
        vcomLutSkip(vcomlut, 2);
        vcomLutSkip(vcomlut, 2);
        vcomLutSkip(vcomlut, 2);
        vcomLutSkip(vcomlut, 2);
    }
    epdBlockWrite(EPD_LUT_VCOM, (uint8_t *)vcomlut, 220);
    if (vcomlut) free(vcomlut);

    struct epd_xonlut *xonlut = (struct epd_xonlut *)loadLUT(EPD_LUT_XON);

    xonLutSkip(xonlut, 0);
    xonLutSkip(xonlut, 0);
    xonlut->part[0].repeat = 1;
    xonLutSkip(xonlut, 2);
    if (!doRed) {
        xonLutSkip(xonlut, 2);
        xonLutSkip(xonlut, 2);
        xonLutSkip(xonlut, 2);
        xonLutSkip(xonlut, 2);
        xonLutSkip(xonlut, 2);
    }
    epdBlockWrite(EPD_LUT_XON, (uint8_t *)xonlut, 200);
    if (xonlut) free(xonlut);
}

// ---- refresh modes -----------------------------------------------------------------------------------------------------------
// Made from the panel's own waveform for the present temperature: some of its phases, fewer repeats, steps left out. Phases:
// 0 the opposite of what follows, so that a pixel's net charge ends near zero; 1 fast and 2 slow shake; 3 black and white;
// 4, 5, 6 red, with a little black and white in 4 and 5.
const struct refreshMode *uc8159RefreshModes(uint8_t *count) {
    static const struct refreshMode modes[] = {
        {0, RM_CLEARS | RM_FLASHES, 7, 300, 0, 0, 50},
        {1, RM_CLEARS | RM_FLASHES, 7, 235, 0, 0, 50},               // the same for black, white and red; without the gray part
        {2, RM_CLEARS | RM_FLASHES, 3, 76, 0, 0, 50},                // black and white with all shakes
        {3, RM_FLASHES, 3, 39, 20, 0, 50},                           // black and white, short: no shadows, even over red
        {4, RM_FLASHES | RM_SHADOWS, 3, 23, 5, 0, 50},               // black and white, shortest that still balances
    };
    // The black and white panel's own waveform (docs/refresh75bw.md): 0 the opposite of what follows, 1 a shake (twice below 25 C),
    // 2 a short shake that already drives a little, 3 black and white (below 15 C there is no phase 3 and phase 2 drives).
    // Each of them is balanced by itself or with phase 0. Times at 20 to 25 C
    static const struct refreshMode bw[] = {
        {0, RM_CLEARS | RM_FLASHES, 3, 45, 0, 0, 50},
        {2, RM_CLEARS | RM_FLASHES, 3, 32, 0, 0, 50},                // the shake once, 50 Hz: by every measure the same as mode 0
        {3, RM_FLASHES, 3, 24, 20, 0, 50},                           // as 2 at 67 Hz: no shadows after 10 in a row
        {4, RM_FLASHES | RM_SHADOWS, 3, 10, 5, 0, 50},               // without the shake, 100 Hz: shadows, paler thin lines
    };
    if (tagProfile.bpp == 1) {
        *count = sizeof(bw) / sizeof(bw[0]);
        return bw;
    }
    *count = sizeof(modes) / sizeof(modes[0]);
    return modes;
}

struct lutStep {
    uint8_t phase, repeat, skip;  // repeat 0: as the panel has it; skip: bit i = without step i
};
#define LUT_PHASES 20
#define LUT_USED 7
#define NET_MAX 60  // frames of drive a balanced mode may leave on a pixel; the panel's own waveform leaves up to 25

// Net drive of a colour in frames, against the common electrode. Levels: 1 positive, 2 negative, for the pixel and the electrode
static int lutNet(const uint8_t *c, const uint8_t *v) {
    static const int8_t sign[16] = {0, 1, -1};
    int net = 0;
    for (int p = 0; p < LUT_USED; p++, c += 13, v += 11) {
        int sum = 0;
        for (int i = 0; i < 8; i++) {
            uint8_t cl = c[1 + i / 2] >> (i & 1 ? 0 : 4) & 15, vl = v[1 + i / 4] >> (6 - 2 * (i & 3)) & 3;
            if (c[5 + i] != v[3 + i]) return 9999;  // not the layout this code knows
            sum += (sign[cl] - sign[vl]) * c[5 + i];
        }
        net += sum * c[0];
    }
    return net;
}

// Loads a mode's waveform into the controller. False, and nothing usable loaded: use the panel's own
bool uc8159::loadMode(uint8_t mode) {
    static const struct lutStep full[] = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {3, 0, 0}, {4, 0, 0}, {5, 0, 0}, {6, 0, 0}},
                                bwClean[] = {{0, 0, 1}, {1, 0, 0}, {2, 0, 0}, {3, 0, 0}, {4, 0, 8}, {5, 0, 8}},
                                bwQuick[] = {{0, 1, 1}, {1, 20, 0}, {2, 1, 0}, {3, 3, 0}},
                                bwFast[] = {{0, 1, 1}, {2, 1, 0}, {3, 3, 0}},
                                kwFast[] = {{0, 0, 0}, {2, 0, 0}, {3, 0, 0}},
                                kwClean[] = {{0, 0, 0}, {1, 1, 0}, {2, 0, 0}, {3, 0, 0}};
    struct recipe {
        const struct lutStep *steps;
        uint8_t n, pll;  // pll 0: the panel's own frame rate
    };
    static const struct recipe bwr[] = {{full, 7, 0}, {full, 7, 0}, {bwClean, 6, 0x3A}, {bwQuick, 4, 0x3A}, {bwFast, 3, 0x3A}},
                               kw[] = {{0, 0, 0}, {0, 0, 0}, {kwClean, 4, 0x3C}, {kwClean, 4, 0x3B}, {kwFast, 3, 0x3A}};
    const struct recipe *recipes = bpp == 1 ? kw : bwr;
    uint8_t count = bpp == 1 ? sizeof(kw) / sizeof(kw[0]) : sizeof(bwr) / sizeof(bwr[0]);
    if (!mode || mode >= count || !recipes[mode].n || !redOk) return false;
    modePll = recipes[mode].pll;
    uint8_t rows[LUT_USED], common[LUT_USED * 11], out[260];
    bool ok = true;
    for (int t = -1; t < 9 && ok; t++) {  // the common electrode first, then the colours, then XON
        uint8_t reg = t < 0 ? EPD_LUT_VCOM : EPD_LUT_B + t, size = t < 0 ? 11 : t < 8 ? 13 : 10;
        memset(out, 0, sizeof(out));
        // only the phases a mode can use; the black and white panel's gray and red tables drive nothing
        uint8_t *lut = bpp == 1 && t >= 2 && t < 8 ? 0 : loadLUT(reg, LUT_USED * size);
        if (!lut && (bpp != 1 || t < 2 || t > 7)) return false;
        WDT_RestartCounter();
        for (int i = 0; lut && i < recipes[mode].n; i++) {
            const struct lutStep *st = &recipes[mode].steps[i];
            uint8_t *d = out + i * size;
            memcpy(d, lut + st->phase * size, size);
            if (t < 0) rows[i] = d[0];
            if (d[0] > rows[i]) d[0] = rows[i];  // gray repeats phase 5 more often than anything else, and everything waits for it
            if (st->repeat && d[0] > st->repeat) d[0] = st->repeat;
            for (int k = 0; k < 8; k++)
                if (st->skip >> k & 1) d[size - 8 + k] = 0;
        }
        if (lut) free(lut);
        if (t < 0) memcpy(common, out, sizeof(common));
        if (t == 0 || t == 1) {
            int net = lutNet(out, common);
            uint8_t n;
            printf("EPD: mode %d leaves %d on %s\n", mode, net, t ? "white" : "black");
            if (net == 9999 || (!(uc8159RefreshModes(&n)[mode].caps & RM_UNBALANCED) && (net > NET_MAX || net < -NET_MAX))) ok = false;
        }
        if (ok) epdBlockWrite(reg, out, size * LUT_PHASES);
    }
    return ok;
}

void uc8159::epdReset() {
#ifdef DEBUG_EPD
    printf("EPD: Reset\n");
#endif
    uint8_t attempt = 0;
    while (attempt < 5) {
        GPIO_WritePinOutput(EPD_RESET, GPIO_IO_HIGH);
        delay(100);
        GPIO_WritePinOutput(EPD_RESET, GPIO_IO_LOW);
        delay(30 + (750 * attempt));
        GPIO_WritePinOutput(EPD_RESET, GPIO_IO_HIGH);
        busyWaitUntil(EPD_IS_NOT_BUSY, 500);
        delay(600);
        if (GPIO_ReadPinLevel(EPD_BUSY))
            break;
        printf("EPD: Reset attempt %d\n", attempt + 1);
    }
}

void uc8159::eepromReadBlock(char a1, uint16_t readaddress, uint8_t *target, uint16_t length) {
    eepromSelect(true);
    GPIO_WritePinOutput(EPD_HLT_CTRL, GPIO_IO_LOW);
    softSPIWriteByte(3);
    softSPIWriteByte(a1);
    softSPIWriteByte(readaddress >> 8);
    softSPIWriteByte(readaddress);
    delay_us(5);
    for (uint16_t i = 0; i < length; i++) {
        uint8_t readbyte = 0;
        uint8_t loopCount = 0;
        do {
            readbyte *= 2;
            GPIO_WritePinOutput(EPD_CLK, GPIO_IO_LOW);
            delay_us(1);
            if (GPIO_ReadPinLevel(EPD_MISO))
                readbyte |= 1u;
            GPIO_WritePinOutput(EPD_CLK, GPIO_IO_HIGH);
            delay_us(1);
            loopCount++;
        } while (loopCount < 8);
        delay_us(1);
        *target++ = readbyte;
    }

    GPIO_WritePinOutput(EPD_CLK, GPIO_IO_LOW);
    eepromSelect(false);
}
void uc8159::eepromSelect(bool select) {
    if (select) {
        epdWrite(EPD_SPI_FLASH_CONTROL, 1, 1);
        GPIO_WritePinOutput(EPD_HLT_CTRL, GPIO_IO_LOW);
    } else {
        GPIO_WritePinOutput(EPD_HLT_CTRL, GPIO_IO_HIGH);
        epdWrite(EPD_SPI_FLASH_CONTROL, 1, 0);
    }
    delay(100);
}

void uc8159::eepromWake() {
    eepromSelect(true);
    softSPIWriteByte(EPD_WAKE_EEPROM);
    eepromSelect(false);
}

void uc8159::eepromSleep() {
    eepromSelect(true);
    softSPIWriteByte(EPD_EEPROM_SLEEP);
    eepromSelect(false);
}

void uc8159::interleaveColorToBuffer(uint8_t *dst, uint8_t b, uint8_t r) {
    b ^= 0xFF;
    uint8_t b_out = 0;
    for (int8_t shift = 3; shift >= 0; shift--) {
        b_out = 0;
        if (((b >> 2 * shift) & 0x01) && ((r >> 2 * shift) & 0x01)) {
            b_out |= 0x04;  // 0x30
        } else if ((b >> 2 * shift) & 0x01) {
            b_out |= 0x03;                     // 0x30
        } else if ((r >> 2 * shift) & 0x01) {  // 4 or 5
            b_out |= 0x04;                     // 0x30
        } else {
        }

        if (((b >> 2 * shift) & 0x02) && ((r >> 2 * shift) & 0x02)) {
            b_out |= 0x40;  // 0x30
        } else if ((b >> 2 * shift) & 0x02) {
            b_out |= 0x30;  // 0x30
        } else if ((r >> 2 * shift) & 0x02) {
            b_out |= 0x40;  // 0x30
        } else {
        }
        *dst++ = b_out;
    }
}

#ifdef DEBUG_PIXEL_CRC  // checksum of the pixels sent, to compare with the intended image on a PC (zlib.crc32 over black row, red row, ...)
static uint32_t pixelCrc(uint32_t c, const uint8_t *p, uint32_t n) {
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = c & 1 ? c >> 1 ^ 0xEDB88320 : c >> 1;
    }
    return c;
}
#endif

void uc8159::epdWriteDisplayData() {
#ifdef DEBUG_PIXEL_CRC
    uint32_t crc = 0xFFFFFFFF;
#endif
    uint16_t byteWidth = this->effectiveXRes / 8;
    uint8_t screenrow_bw[byteWidth];
    uint8_t screenrow_r[byteWidth];
    uint8_t screenrowInterleaved[byteWidth * 4];
    epdWrite(EPD_START_DATA, 0);
    enableHardSPI(true);
    GPIO_WritePinOutput(EPD_CS, GPIO_IO_LOW);
    // All colors of a row are rendered together: a compressed image has one decompression stream per bitplane, and going
    // back to an earlier row restarts the stream from the beginning.
    for (uint16_t curY = 0; curY < this->effectiveYRes; curY++) {
        if (!(curY % 64)) wdt10s();
        memset(screenrow_bw, 0, byteWidth);
        memset(screenrow_r, 0, byteWidth);
        drawItem::renderDrawLine(screenrow_bw, curY, 0);
        drawItem::renderDrawLine(screenrow_r, curY, 1);
        // both color bits set: the third color on BWRY tags, red on these BWR panels
        drawItem::renderDrawLine(screenrow_r, curY, 2);

        // the BW tags need to map Red onto the black buffer
        if (this->bpp == 1) {
            for (uint16_t i = 0; i < byteWidth; i++) screenrow_bw[i] |= screenrow_r[i];
            memset(screenrow_r, 0, byteWidth);
        }

#ifdef DEBUG_PIXEL_CRC
        for (uint16_t i = 0; i < byteWidth; i++) screenrow_bw[i] &= ~screenrow_r[i];  // red wins, as on the panel
        crc = pixelCrc(pixelCrc(crc, screenrow_bw, byteWidth), screenrow_r, byteWidth);
#ifdef DEBUG_PIXEL_DUMP  // the rows themselves, run-length coded: tools/uidump.py makes a picture of them
        for (int k = 0; k < 2; k++) {
            const uint8_t *row = k ? screenrow_r : screenrow_bw;
            printf("%c%03x", k ? 'r' : 'k', curY);
            for (uint16_t i = 0, n; i < byteWidth; i += n) {
                for (n = 1; i + n < byteWidth && row[i + n] == row[i] && n < 255; n++);
                printf("%02x%02x", n, row[i]);
            }
            printf("\n");
        }
#endif
#endif
        if (this->bpp == 1) {  // two pixels per byte, black 0 and white 3
            static const uint8_t pair[4] = {0x33, 0x30, 0x03, 0x00};
            uint8_t *o = screenrowInterleaved;
            for (uint16_t curX = 0; curX < byteWidth; curX++) {
                uint8_t b = screenrow_bw[curX];
                *o++ = pair[b >> 6], *o++ = pair[b >> 4 & 3], *o++ = pair[b >> 2 & 3], *o++ = pair[b & 3];
            }
        } else
            for (uint16_t curX = 0; curX < byteWidth; curX++) {
                interleaveColorToBuffer(screenrowInterleaved + (curX * 4), screenrow_bw[curX], screenrow_r[curX]);
            }
        epdBlockWrite(screenrowInterleaved, byteWidth * 4);
    }
    GPIO_WritePinOutput(EPD_CS, GPIO_IO_HIGH);
    enableHardSPI(false);
#ifdef DEBUG_PIXEL_CRC
    printf("EPD: pixel crc %08lx\n", ~crc);
#endif
    // get rid of the drawItem list
    drawItem::flushDrawItems();
}

void uc8159::draw() {
    this->drawNoWait();
    this->epdWaitRdy();
}

void uc8159::drawNoWait() {
#ifdef DEBUG_EPD
    timerMs();
#endif
    epdWriteDisplayData();
    if (this->bpp == 1 && !(drawLut & EPD_LUT_MODE)) drawLut = 0;
    if (drawLut & EPD_LUT_MODE) {
        epdWrite(EPD_PANEL_SETTING, 2, 0xC3, 0x88);  // lut from register
        if (!loadMode(drawLut & 0x0F)) drawLut = 0;
    }
    refreshedWith = drawLut;

#ifdef DEBUG_EPD
    printf("EPD: Rendering took %lu ms\n", timerMs());
#endif

    if (drawLut & EPD_LUT_MODE) {
        if (modePll) epdWrite(EPD_PLL_CONTROL, 1, modePll);  // black and white at 100 Hz; red needs the panel's own rate
    } else if (drawLut) {
        epdWrite(EPD_PANEL_SETTING, 2, 0xC3, 0x88);  // 0xC3-0x88 // lut from register
        bool doReds = true;
        if (drawLut == 2) doReds = false;
        loadLUTSfromEEPROM(doReds);
        epdWrite(EPD_PLL_CONTROL, 1, 0x3A);  // 0x29 turbo turbo
    } else {
        epdWrite(EPD_PANEL_SETTING, 2, 0xC3, 0x08);  // 0xC3-0x88 // lut from EEPROM
        epdWrite(EPD_UNKNOWN_1, 1, 0x03);            // load lut, probably
    }
#ifdef DEBUG_EPD
    printf("EPD: Draw start\n");
#endif
    wdt10s();
    epdWrite(EPD_REFRESH, 0);
    busyWaitUntil(EPD_IS_BUSY, 500);
}

void uc8159::epdWaitRdy() {
    do_sleeped_epd_refresh();
    // busyWaitUntil(!EPD_IS_BUSY, 40000);
#ifdef DEBUG_EPD
    printf("EPD: Draw done!\n");
#endif
}

void uc8159::epdEnterSleep() {
    initEPDGPIO();
    this->epdReset();
    eepromSleep();
    epdWrite(EPD_POWER_SETTING, 4, 0x02, 0x00, 0x00, 0x00);
    delay_us(10000);
    epdWrite(EPD_POWER_OFF, 0);
    delay_us(10000);
    busyWaitUntil(EPD_IS_NOT_BUSY, 1000);

    epdWrite(EPD_DEEP_SLEEP, 1, 0xA5);
}
