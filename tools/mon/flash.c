// Flash helper blob for the RAM monitor: SDK QSPI driver + 3 entry points, called through the table at the start.
#include "mz100.h"
#include "mz100_driver.h"
#include "mz100_flash.h"
#include <stdint.h>
extern uint32_t _bss, _ebss;
static uint32_t init(void) { for (uint32_t *p = &_bss; p < &_ebss; p++) *p = 0; return 0xF1A5; }
static uint32_t erase(uint32_t sector) { return FLASH_SectorErase(sector) == SUCCESS; }
static uint32_t prog(uint32_t addr, uint8_t *src, uint32_t n) { return FLASH_Write(FLASH_PROGRAM_NORMAL, addr, src, n) == SUCCESS; }
static uint32_t diff(uint32_t addr, uint8_t *src, uint32_t n) {   // number of differing bytes
    static uint8_t b[256]; uint32_t bad = 0;
    for (uint32_t o = 0; o < n; o += 256) { FLASH_Read(FLASH_NORMAL_READ, addr + o, b, 256); for (int i = 0; i < 256; i++) bad += b[i] != src[o + i]; }
    return bad;
}
__attribute__((section(".vec"), used)) void *const table[4] = {init, erase, prog, diff};
