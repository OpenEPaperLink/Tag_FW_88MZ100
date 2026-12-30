#pragma once
// #include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdbool.h>

#include "epd_interface.h"

const struct refreshMode *uc8176RefreshModes(uint8_t *count);
bool uc8176ReadTemp(int8_t *t);

class uc8176 : public epdInterface {
   public:
    ~uc8176();
    void epdSetup();
    void epdEnterSleep();
    void draw();
    void drawNoWait();
    void epdWaitRdy();
    void selectLUT(uint8_t lut);
    void reset() { epdReset(); }

   protected:
    uint8_t drawLut;
    void epdWriteDisplayData();
    void epdReset();
    bool loadOtpBlock(uint8_t *b, int8_t temp);
    bool regLut = false;
    uint8_t otpRange = 0;
    int8_t epdTemp = 0;
};
