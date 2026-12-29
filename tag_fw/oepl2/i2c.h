#pragma once
// Bit-banged I2C to the NFC chip (SCL GPIO28, SDA GPIO29, supply GPIO1, field detect GPIO7)
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void i2cOn(void);    // supply and pins
void i2cOff(void);
bool i2cProbe(uint8_t addr7);
bool i2cWrite(uint8_t addr7, const uint8_t *d, uint32_t n);
bool i2cRead(uint8_t addr7, uint8_t *d, uint32_t n);
bool i2cFieldPin(void);  // level of the field detect pin
#ifdef __cplusplus
}
#endif
