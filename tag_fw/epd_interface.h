#pragma once
// #include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdbool.h>

class epdInterface {
   public:
    virtual ~epdInterface() = 0;
    virtual void epdSetup() = 0;
    virtual void epdEnterSleep() = 0;
    virtual void draw() = 0;
    virtual void drawNoWait() = 0;
    virtual void epdWaitRdy() = 0;
    virtual void selectLUT(uint8_t lut) = 0;
    uint8_t controllerType = 0;
    uint16_t Xres;
    uint16_t Yres;
    uint16_t effectiveXRes;
    uint16_t effectiveYRes;
    uint16_t XOffset = 0;
    uint16_t YOffset = 0;
    uint8_t bpp = 0;
    uint8_t refreshedWith = 0;  // selectLUT() value the last refresh really used
    bool drawDirectionRight = false;
    bool epdMirrorV = false;
    bool epdMirrorH = false;
};

struct tagSpecs {
    uint8_t buttonCount = 0;
    bool hasNFC = false;
    bool hasLED = false;
    uint16_t macSuffix = 0x0000;
    uint8_t OEPLtype = 0;
    uint8_t solumType = 0;
    uint32_t imageSize = 0;
} __attribute__((packed));

extern __attribute__((section(".aonshadow"))) tagSpecs tag;

//__attribute__((section(".aonshadow")))
extern epdInterface *epd;

void epdSetup();
void epdEnterSleep();
void epdSleepOnly();
bool epdReadTemp(int8_t *t);

void draw();
void drawNoWait();
void drawWithSleep();
void epdWaitRdy();

#define EPD_LUT_DEFAULT 0
#define EPD_LUT_NO_REPEATS 1
#define EPD_LUT_FAST_NO_REDS 2
#define EPD_LUT_FAST 3

// Refresh modes a display offers (OEPL2 identify TLV 0F). Mode 0 is always the panel's own full refresh.
#define EPD_LUT_MODE 0x10  // selectLUT(EPD_LUT_MODE | mode)
#define RM_CLEARS 0x0001      // removes ghosting
#define RM_FLASHES 0x0002
#define RM_DIFFERENTIAL 0x0004
#define RM_WINDOW 0x0008
#define RM_WEAK 0x0010        // colours weaker than with mode 0
#define RM_KEEPS 0x0020       // inks it does not draw stay as they are
#define RM_EXPERIMENTAL 0x0040
#define RM_UNBALANCED 0x0080  // leaves a net charge on the pixels
#define RM_SHADOWS 0x0100     // the picture before stays faintly visible
struct refreshMode {
    uint8_t id;
    uint16_t caps;
    uint8_t inks;      // bit 0 white, 1 black, 2 red
    uint16_t time;     // 0.1 s, at room temperature
    uint8_t maxRow;    // at most this many before one that clears
    int8_t tMin, tMax;
};
const struct refreshMode *epdRefreshModes(uint8_t *count);

void selectLUT(uint8_t lut);

void initEPDGPIO();

void busyWaitUntil(bool high, uint32_t timeout);
void softSPIWriteByte(char byteOut);
uint8_t softSPIReadByte();

void enableHardSPI(bool enable);
void epdWrite(uint8_t reg, uint8_t len, ...);
void epdBlockWrite(uint8_t reg, uint8_t *buffer, uint16_t len);
void epdBlockWrite(uint8_t *buffer, uint16_t len);