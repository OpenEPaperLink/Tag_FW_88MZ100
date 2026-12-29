// The record store on a PC, with simulated flash: power losses at every write, damage, write errors, a used-up epoch.
// Run it with tools/test_store_host.sh
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
// in place of the chip's headers
static uint8_t F[0x80000];
static long budget = -1;  // bytes until the power fails, -1: never
static bool stuck;        // writes do nothing
static jmp_buf off;
#define FLASH_FAST_READ_QUAD_OUT 0
#define FLASH_PROGRAM_NORMAL 0
static void WDT_RestartCounter(void) {}
static void FLASH_Read(int m, uint32_t a, uint8_t *b, uint32_t n) { (void)m; memcpy(b, F + a, n); }
static void cut(void) { if (budget == 0) { budget = -1; longjmp(off, 1); } if (budget > 0) budget--; }
static void FLASH_Write(int m, uint32_t a, uint8_t *b, uint32_t n) { (void)m; for (uint32_t i = 0; i < n; i++) { cut(); if (!stuck) F[a + i] &= b[i]; } }
static void FLASH_SectorErase(uint32_t s) { for (int i = 0; i < 4096; i++) { if (!(i & 255)) cut(); F[s * 4096 + i] = 0xFF; } }
#include "store_host.inc"

static int bad;
#define CHECK(c) do { if (!(c)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static uint8_t key[28], r[64];
static bool hasKey(void) { return kvGet(KV_KEY, r, 28) == 28 && !memcmp(r, key, 28); }
static void fresh(uint16_t e) { memset(F, 0xFF, sizeof(F)); budget = -1; stuck = false; kvInit(); kvPut(KV_KEY, key, 28); if (e) kvPut(KV_EPOCH, &e, 2); kvInit(); }
// what coldStart() does; returns the epoch it may send with
static uint16_t start(void) { kvInit(); if (storeEpochGone()) storeForgetKeys(); return storeNextEpoch(); }

int main(void) {
    for (int i = 0; i < 28; i++) key[i] = i * 7 + 1;
    // 1. plain counting over many moves
    fresh(1); uint16_t last = 1;
    for (int i = 0; i < 3000; i++) { uint16_t e = start(); CHECK(e == last + 1); last = e; } CHECK(hasKey());
    // 2. a power loss at every byte of 1100 starts (two moves): never the same epoch twice, the key stays
    long cuts = 0;
    for (int at = 0; at < 1100; at++) {
        static uint8_t snap[0x80000]; memcpy(snap, F, sizeof(F)); uint16_t was = last;
        for (long b = 0;; b++) {
            memcpy(F, snap, sizeof(F)); budget = b;
            volatile uint16_t used = 0;
            if (!setjmp(off)) { used = start(); if (budget >= 0) { budget = -1; CHECK(used > was); break; } budget = -1; }
            uint16_t e = start(); cuts++; CHECK(e > was && e > used && hasKey());
            uint16_t e2 = start(); CHECK(e2 == e + 1);  // no skip at every start
        }
        memcpy(F, snap, sizeof(F)); last = start(); CHECK(last == was + 1);
    }
    // 3. any single damaged byte in both sectors: never an epoch at or below the last one, unless the key is gone too
    static uint8_t snap[0x80000]; memcpy(snap, F, sizeof(F)); int kept = 0, gone = 0;
    for (uint32_t a = FLASH_KV_A; a < FLASH_KV_A + 0x2000; a++) for (int v = 0; v < 3; v++) {
        memcpy(F, snap, sizeof(F)); F[a] = v == 0 ? 0 : v == 1 ? 0xFF : F[a] ^ 0x10; uint16_t e = start();
        if (kvGet(KV_KEY, r, 28)) { CHECK(e > last); CHECK(hasKey()); kept++; } else { CHECK(e > 0); gone++; }
    }
    // 4. flash that takes nothing: no epoch, so no sending; the key is still there afterwards
    memcpy(F, snap, sizeof(F)); stuck = true; CHECK(start() == 0); stuck = false; CHECK(start() > last); CHECK(hasKey());
    // 5. used up: 65535 is the last one, then the key goes and counting starts again
    fresh(65533); CHECK(start() == 65534); CHECK(start() == 65535); CHECK(hasKey()); CHECK(storeNextEpoch() == 0); CHECK(hasKey());
    uint16_t e = start(); CHECK(e == 1); CHECK(!kvGet(KV_KEY, r, 28)); CHECK(start() == 2);
    // ... also with the power going at every byte of that
    fresh(65535); memcpy(snap, F, sizeof(F));
    for (long b = 0;; b++) {
        memcpy(F, snap, sizeof(F)); budget = b;
        if (!setjmp(off)) { start(); if (budget >= 0) { budget = -1; break; } budget = -1; }
        e = start(); cuts++; CHECK(e > 0); CHECK(!kvGet(KV_KEY, r, 28));
    }
    // 6. a key without an epoch record: dropped
    fresh(0); CHECK(storeNextEpoch() == 0); e = start(); CHECK(e == 1); CHECK(!kvGet(KV_KEY, r, 28));
    // 7. a new tag
    memset(F, 0xFF, sizeof(F)); CHECK(start() == 1); CHECK(start() == 2);
    printf("%s: %d errors; %ld power losses, damage: key kept %d, gone %d\n", bad ? "FAIL" : "PASS", bad, cuts, kept, gone);
    return bad != 0;
}
