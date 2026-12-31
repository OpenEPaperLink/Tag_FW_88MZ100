#pragma once
// #include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdbool.h>

#include "epd_interface.h"

const struct refreshMode *uc8159RefreshModes(uint8_t *count);

class uc8159 : public epdInterface {
   public:
    ~uc8159();
    void epdSetup();
    void epdEnterSleep();
    void draw();
    void drawNoWait();
    void epdWaitRdy();
    void selectLUT(uint8_t lut);

   protected:
    void initPartTwo();
    uint8_t drawLut;
    void epdWriteDisplayData();
    void interleaveColorToBuffer(uint8_t *dst, uint8_t b, uint8_t r);
    void eepromReadBlock(char a1, uint16_t readaddress, uint8_t *target, uint16_t length);
    void eepromSelect(bool select);
    void eepromWake();
    void eepromSleep();
    void epdReset();
    void loadLUTSfromEEPROM(bool doRed);
    bool loadMode(uint8_t mode);
    uint8_t *loadLUT(uint8_t index, uint16_t most = 0xFFFF);
    void loadTempVCOMDC();
    void loadRedVoltages();
    void loadFrameRatePLL();
    uint8_t getTempBracket();
    uint8_t EPDtempBracket = 0;
    bool redOk = false;
    uint8_t modePll = 0;
};
