// Firmware updates: check what was received, then copy it over the running firmware. The code runs from RAM, so it can
// rewrite its own flash; sector 0 with the boot header is erased first and written last.
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
extern "C" {
#include "../mz100/mz100_wdt.h"
#include "../mz100/core_cm3.h"
#include "../mz100/mz100_pmu.h"
#include "../mz100/mz100_flash.h"
#include "../mz100/printf.h"
#include "../mz100/timer.h"
#include "net.h"
}
#include "app.h"
#include "board.h"
#include "flashmap.h"

#define STR2(x) #x
#define STR(x) STR2(x)
#define MARK "OEPL2-FW/"
extern const char fwMarker[] = MARK BUILD_NAME "/" STR(FW_VERSION2);
#define MARK_LEN (sizeof(MARK) - 1)

static uint32_t mCodeLen;  // bytes before the file system: what the boot ROM loads into RAM

uint8_t otaCheck(uint32_t size, bool force) {
    const uint32_t at = FLASH_STAGE + FLASH_FW_HDR;
    uint32_t v[2];
    uint8_t *b, result = OTA_BAD;
    size_t build = strrchr(fwMarker, '/') - fwMarker;  // length up to the version
    flashRead(at, v, 8);
    mCodeLen = 0;
    if (size < 1024 || size > FLASH_STAGE_SIZE - FLASH_FW_HDR || (v[0] & 3) || v[0] < 0x20100000 || v[0] > 0x20128000 || !(v[1] & 1) || v[1] < 0x100000 ||
        v[1] >= 0x100000 + (size < 0x28000 ? size : 0x28000))
        return OTA_BAD;
    b = (uint8_t *)malloc(1024 + 64);
    if (!b) return OTA_BAD;
    for (uint32_t o = 0; o < size; o += 1024) {
        memset(b, 0, 1024 + 64);
        flashRead(at + o, b, size - o < 1024 + 64 ? size - o : 1024 + 64);  // overlap: a marker is never cut in two
        for (int i = 0; i < 1024; i++) {
            if (!mCodeLen && b[i] == '-' && !memcmp(b + i + 1, "--OEPL_FS!", 10)) mCodeLen = o + i;
            if (result != OTA_BAD || b[i] != 'O' || memcmp(b + i, fwMarker, MARK_LEN)) continue;
            if (!memcmp(b + i, fwMarker, strlen(fwMarker) + 1)) result = force ? OTA_OK : OTA_SAME;  // same version, another build
            else if (!memcmp(b + i, fwMarker, build + 1)) result = OTA_OK;
            else result = force ? OTA_OK : OTA_OTHER_BUILD;
        }
    }
    free(b);
    if (!mCodeLen) mCodeLen = size;
    return mCodeLen <= 90 * 1024 + 4096 ? result : OTA_BAD;
}

void otaApply(uint32_t size) {
    uint8_t *b;
    uint32_t hdr[8], old[8], end = FLASH_FW_HDR + size, bad = 0;
    if (otaCheck(size, true) != OTA_OK) {
        printf("ota: the received firmware is damaged\n");
        S.otaPending = 0;
        return;
    }
    imageRec.covered = 1;  // "Updating..." stays on the screen until the new firmware draws the image again
    kvPut(KV_IMAGE, &imageRec, sizeof(imageRec));
    uiInit();
    uiShowUpdating();
    printf("ota: writing %lu bytes, code %lu\n", size, mCodeLen);
    b = (uint8_t *)malloc(0x1000);
    if (!b) return;
    flashRead(FLASH_FW, old, sizeof(old));
    hdr[0] = 0;
    hdr[1] = old[1];  // holds the 32 MHz oscillator's calibration
    hdr[2] = mCodeLen;
    hdr[3] = 0xFFEEFFFF;
    hdr[4] = 0xFFFFFFFF;  // password: none
    hdr[5] = 0x100000;
    flashRead(FLASH_STAGE + FLASH_FW_HDR + 4, &hdr[6], 4);
    hdr[7] = 0x4D52564C;
    flashWrite(FLASH_STAGE, hdr, sizeof(hdr));
    FLASH_SectorErase(FLASH_FW / 0x1000);
    for (uint32_t o = (end - 1) & ~0xFFFu;; o -= 0x1000) {
        flashRead(FLASH_STAGE + o, b, 0x1000);
        for (int t = 0; t < 4; t++) {
            WDT_RestartCounter();
            flashErase(FLASH_FW + o, 0x1000);
            if (flashWrite(FLASH_FW + o, b, 0x1000)) break;
            if (t == 3) bad++;
        }
        if (!o) break;
    }
    printf("ota: done, %lu bad sectors, rebooting\n", bad);
    timerDelay(TIMER_TICKS_PER_SEC / 20);
    PMU->PWR_MODE.BF.PWR_MODE = 0;
    NVIC_SystemReset();
    while (1);
}
