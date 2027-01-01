#pragma once
// Small records in flash that survive a power loss at any moment: appended to one 4 KB sector, moved to the other when it is full.
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { KV_KEY = 1, KV_CODE = 2, KV_SETTINGS = 3, KV_EPOCH = 4, KV_IMAGE = 5, KV_NAME = 6, KV_TYPES = 8 };
#define KV_MAX 64
void kvInit(void);
int kvGet(uint8_t type, void *buf, uint32_t len);            // length stored, 0 when there is none
bool kvPut(uint8_t type, const void *buf, uint32_t len);     // len 0 deletes
bool flashErase(uint32_t addr, uint32_t len);                // whole sectors
bool flashWrite(uint32_t addr, const void *buf, uint32_t len);  // verified
void flashRead(uint32_t addr, void *buf, uint32_t len);

#define CODE_LEN 16  // 15 random letters and a check letter
struct KeyRec {
    uint8_t key[16];   // Kt
    uint8_t coord[8];
    uint8_t channel;
    uint8_t rsv;
    uint16_t interval;
};
#define SET_NO_NFC_WAKE 0x02
struct SetRec {
    uint8_t mac[8];    // air order; all 00 or FF: not set
    uint8_t flags;
    uint8_t batt;      // the battery type (BATTERY, spec/06): 0 primary cells, 1 NiMH. Was reserved (0) before 0121
    uint8_t rsv[6];
};
uint16_t storeNextEpoch(void);  // counts up in flash, so message counters never repeat. 0: no safe one, send nothing
bool storeEpochGone(void);      // used up, or lost while there is a key: only new keys help
bool storeForgetKeys(void);     // drops key, pairing code and epoch: the tag has to be paired again
#ifdef __cplusplus
}
#endif
