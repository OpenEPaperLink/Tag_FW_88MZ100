#pragma once
#include <stdlib.h>

extern uint8_t channelList[6];

void ZIGBEE_set_filter(uint16_t dest_pan, uint16_t source_addr, uint32_t own_mac[], uint8_t rx_filter);
void radioSetTxPower(char result);
void RF_init(uint8_t channel);
uint8_t Zigbee_tx_buffer(uint8_t *tx_buffer, int len);

void radioInit();
void radioSetChannel(uint8_t channel);
void radioRxEnable(uint8_t channel);
void radioRxFlush();
extern uint16_t radioPan;
void radioRxHook(const uint8_t *frame, int len, uint8_t rssi);

struct zigbeeCalibDataStruct {
    uint32_t len;  // the always-on RAM only takes 32-bit writes
    uint32_t isValid;
    uint32_t data[30];
};
extern __attribute__((section(".aon"))) volatile struct zigbeeCalibDataStruct zigbeeCalibData;
