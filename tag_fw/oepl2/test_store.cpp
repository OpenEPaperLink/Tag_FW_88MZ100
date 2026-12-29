// RAM test: the record store, including power losses. Erases the store's two sectors (FLASH_KV_A, FLASH_KV_B): a paired tag forgets its key.
#include <string.h>
extern "C" {
#include "../mz100/mz100_wdt.h"
#include "../mz100/gpio.h"
#include "../mz100/printf.h"
#include "../mz100/timer.h"
#include "store.h"
uint8_t mSelfMac[8];
}
#include "board.h"
#include "flashmap.h"
int main(void) {
    int bad = 0; uint8_t k[28], r[64]; uint16_t e, last = 0;
    boardInit(); setupRTC(0); setupGPIO(); timerInit(); setupWDT();
    printf("\nTESTSTORE at %x\n", FLASH_KV_A);
    flashErase(FLASH_KV_A, 0x2000); kvInit();
    bad += kvGet(KV_KEY, r, 28) != 0;
    for (int i = 0; i < 28; i++) k[i] = i * 7;
    bad += !kvPut(KV_KEY, k, 28); uint64_t t = timerGet();
    for (int i = 0; i < 1200; i++) {  // three moves to the other sector and more; a reboot every 7 writes
        e = storeNextEpoch(); if (e != last + 1) { bad++; printf("epoch %d after %d\n", e, last); } last = e;
        if (i % 7 == 0) kvInit();
        if (i % 50 == 0) WDT_RestartCounter();
    }
    printf("1200 epochs in %lu ms, bad %d\n", (uint32_t)((timerGet() - t) / 32000), bad);
    kvInit(); bad += kvGet(KV_KEY, r, 28) != 28 || memcmp(k, r, 28);
    // a record cut off half way, then more writes
    uint32_t seqA, seqB; flashRead(FLASH_KV_A + 4, &seqA, 4); flashRead(FLASH_KV_B + 4, &seqB, 4); uint32_t base = seqB != 0xFFFFFFFF && seqB > seqA ? FLASH_KV_B : FLASH_KV_A, o = 16;
    for (uint8_t h[4]; ; o += 4 + ((h[1] + 3) & ~3)) { flashRead(base + o, h, 4); if (h[0] == 0xFF) break; }
    uint8_t torn[4] = {KV_EPOCH, 2, 0x12, 0x34}; flashWrite(base + o, torn, 4); kvInit();
    bad += kvGet(KV_EPOCH, &e, 2) != 2 || e != last; e = storeNextEpoch(); bad += e != last + 1; last = e; kvInit(); bad += kvGet(KV_KEY, r, 28) != 28 || memcmp(k, r, 28);
    printf("torn record: bad %d\n", bad);
    // a move cut off before the new sector got its header
    uint32_t act, other; flashRead(FLASH_KV_A + 4, &seqA, 4); flashRead(FLASH_KV_B + 4, &seqB, 4); act = (seqB != 0xFFFFFFFF && (seqA == 0xFFFFFFFF || seqB > seqA)) ? FLASH_KV_B : FLASH_KV_A; other = act == FLASH_KV_A ? FLASH_KV_B : FLASH_KV_A;
    flashErase(other, 0x1000); flashWrite(other + 16, torn, 4); kvInit(); bad += kvGet(KV_EPOCH, &e, 2) != 2 || e != last || kvGet(KV_KEY, r, 28) != 28;
    kvPut(KV_KEY, 0, 0); kvInit(); bad += kvGet(KV_KEY, r, 28) != 0; bad += kvGet(KV_EPOCH, &e, 2) != 2 || e != last;
    flashErase(FLASH_KV_A, 0x2000);
    printf("TESTSTORE %s (%d)\n", bad ? "FAIL" : "PASS", bad);
    while (1) WDT_RestartCounter();
}
