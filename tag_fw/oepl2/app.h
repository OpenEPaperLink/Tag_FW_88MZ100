#pragma once
// Shared state of the OEPL2 firmware.
#include <stdbool.h>
#include <stdint.h>
#include "store.h"

#ifndef FW_VERSION2
#define FW_VERSION2 0x0122   // OEPL2 firmware version
#endif
#ifndef OTA_URL  // where the coordinator looks for updates (https). Your own build: point it to your own releases
#define OTA_URL "https://github.com/OpenEPaperLink/Tag_FW_88MZ100"
#endif
#ifndef BUILD_NAME
#define BUILD_NAME "M2_88MZ_75_BWR"
#endif

// Kept through deep sleep in the always-on RAM (section .aonshadow, at most 2 KB). All zero after a cold boot.
struct State {
    uint32_t ctr;              // next message counter
    uint32_t rc32k;            // calibration of the 32 kHz oscillator
    uint32_t sleepAsked;       // ms, of this sleep
    uint32_t sleepLeft;        // ms left of a sleep longer than the RTC can count
    bool paired, haveAp, identPending, powerSave;
    uint8_t channel;
    uint8_t ap[8], ka[16];     // the AP we talk to, our key with it
    int8_t apScore, rssi, apRssi;
    uint8_t misses, noAp, lockedCh, joinRejects;
    uint16_t cycles, lockedCycles;
    char code[CODE_LEN];
    uint8_t kp[16];
    uint16_t interval, soon;
    uint32_t withoutAp, sinceScan, sinceBatt, unpaired;  // seconds
    uint16_t ackSeq;           // last command carried out
    uint8_t flags;             // CI_* for the next check-in
    uint8_t pend;              // P_* still to report
    bool sentValid;            // what the AP was told last:
    uint16_t intervalSent, ackSent;
    uint32_t imageSent;
    int8_t rssiSent;
    uint32_t renderDone;       // image just drawn, 0xFFFFFFFF: nothing to report
    uint8_t wake, resetReason;
    uint8_t otaPending;
    uint32_t otaSize;
    uint16_t battery, loaded;  // mV: at rest, with the radio on
    uint8_t supply;            // SUPPLY_*
    int8_t temp;
    bool lowBatt, noSignal;    // icons on the screen
    bool noEpoch;              // no safe message counter: only sleep and try again
    uint8_t epdFault, epdFails;
    bool epdOff;
    uint8_t sinceClear;        // refreshes since the last one that removes ghosting
    bool clearKnown;           // false after power-on: the count is lost
    uint8_t refMode;           // the last refresh, for the check-in
    uint16_t refTime;          // 0.1 s
    uint8_t week;              // power-save refresh count: moves text and icons
    uint8_t nfcAddr;
    uint8_t nfcStatus;         // of the last write, 0xFF: nothing to report
    uint16_t nfcLen;
    uint8_t taps;              // phone wakes within TAP_WINDOW_MS of the first: three show the diagnostics screen
    uint32_t tapMs;            // ms since the first of them
    bool diagShown;            // the diagnostics screen is on, for diagMs more
    uint32_t diagMs;
    uint8_t due;               // DUE_*: to be drawn after the next answered check-in
    char name[21];             // the tag's own name (NAME, spec/06): printable ASCII, "" none; kept in KV_NAME
    bool storage;              // STORAGE received: confirm, forget, blank, sleep for good
#ifdef VOLT_TEST
    uint16_t vtLast, vtAlt;    // supply test: idle voltage of the last cycle, up-down steps in a row
#endif
};
extern struct State S;
extern struct KeyRec keyRec;
extern struct SetRec setRec;
// Battery (main2.cpp; identify TLV 19)
#define BATT_TYPES 2               // 0 primary cells, 1 NiMH (BATTERY, spec/06)
extern const uint16_t kBattLowMv[BATT_TYPES];  // at rest: the low-battery icon, per type
#define LOAD_UPDATE_MV 2200        // under load: no firmware updates
#define LOAD_EMPTY_MV 2000         // under load: switch off

enum { DUE_IMAGE = 1, DUE_PAIRED, DUE_DIAG };
struct ImageRec {              // the image on the screen (KV_IMAGE)
    uint32_t id, size;
    uint8_t type, slot;
    uint8_t covered;           // not 0: not on the screen as it is (new, or another screen or an icon over it), draw it after the start. Counts the tries.
                               // Without an image: the "Paired!" screen
    uint8_t rsv;
};
extern struct ImageRec imageRec;

struct ImageReq {
    uint32_t id, size;
    uint8_t type, flags;
};
enum { DT_RAW1 = 0x20, DT_RAW2 = 0x21, DT_ZLIB = 0x30, DT_G5 = 0x31, DT_FW = 0xF1, DT_NFC = 0xE1 };
#define IMG_AUTH_ONLY 0x01
#define IMG_NO_DRAW 0x02
#define IMG_FORCE 0x04

struct XferStats {
    uint32_t ms, bytes, requests, waits, badBlocks, parts, dups;
};
extern struct XferStats xfer;
extern uint8_t xferShift, xferGapQ, xferBurst, xferPart, xferAck;  // transfer settings (0: the default)

struct RefreshReq {            // how to draw an image: options of the IMAGE and REDRAW commands
    uint8_t n, mode[4], limit;
};
void imageInit(void);
bool imageFetch(const struct ImageReq *r);  // radio on; into the free slot (images) or the staging area (firmware)
uint32_t imageAddr(void);
void imageKeepForOta(void);                 // moves the image out of the staging area
bool identSend(void);

enum { OTA_OK, OTA_SAME, OTA_OTHER_BUILD, OTA_BAD };
uint8_t otaCheck(uint32_t size, bool force);
void otaApply(uint32_t size);

void uiInit(void);
bool uiShowPairing(void);
bool uiShowPaired(void);
bool uiShowSleeping(void);
bool uiShowUpdating(void);
bool uiShowDiag(void);
bool uiShowBlank(void);    // white on every plane, with the longest clearing refresh (storage mode)
#ifdef VOLT_TEST
bool uiShowVolt(const char *s, uint8_t lut);
#endif
bool uiDrawImage(uint8_t mode);
uint8_t uiRedrawMode(void);
bool uiMayRefresh(uint8_t mode, uint8_t limit);  // false: the full refresh has to take its place

void macText(char *out, const uint8_t *mac, bool colons);
uint16_t readBattery(void);
int8_t readTemp(void);
enum { P_CAPS = 1, P_WAKE = 2, P_BATT = 4, P_FW = 8, P_ALL = 15, P_REFRESH = 16 };  // S.pend
enum { SUPPLY_OK, SUPPLY_NO_UPDATES, SUPPLY_EMPTY };
enum { NFC_OK, NFC_NO_CHIP, NFC_IO, NFC_VERIFY, NFC_TOO_BIG, NFC_XFER };
void nfcDetect(void);
void nfcReadId(uint8_t *block0);  // serial number, lock bytes, capability container with the real size
uint8_t nfcWrite(const uint8_t *buf, uint32_t flash, uint32_t len);
uint8_t nfcWriteText(const char *s);
