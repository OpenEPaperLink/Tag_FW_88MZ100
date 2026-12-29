#pragma once
#include <stdint.h>
void boardInit(void);  // vectors, 64 MHz crystal clock, UART
int32_t setupRTC(uint32_t calibrate);
void setupUART();
void setupGPIO();
int32_t setupCLKCalib();
