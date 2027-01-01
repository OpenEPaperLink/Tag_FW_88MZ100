// OEPL2 firmware for the 88MZ100 tags: pairing, check-ins, scanning, long-term sleep.
// Deep sleep loses the RAM, so every wake runs main() again; what has to last is in S (always-on RAM).
#include <stdint.h>
#include <string.h>
extern "C" {
#include "../mz100/core_cm3.h"
#include "../mz100/gpio.h"
#include "../mz100/mz100.h"
#include "../mz100/mz100_adc.h"
#include "../mz100/mz100_aon_ram.h"
#include "../mz100/mz100_flash.h"
#include "../mz100/mz100_pmu.h"
#include "../mz100/mz100_rtc.h"
#include "../mz100/mz100_sleep.h"
#include "../mz100/mz100_wdt.h"
#include "../mz100/printf.h"
#include "../mz100/timer.h"
#include "../mz100/util.h"
#include "../zigbee.h"
#include "../main.h"
#include "crypto.h"
#include "kdf.h"
#include "net.h"
#include "i2c.h"
extern uint8_t WAKEUP_RF;
extern volatile struct zigbeeCalibDataStruct zigbeeCalibData;
}
#include "../epd_interface.h"
#include "../settings.h"
#include "app.h"
#include "board.h"
#include "flashmap.h"

// OEPL1's update check looks for these two at fixed places in an image: keeps a move from OEPL1 to OEPL2 by radio possible
extern "C" {
extern const uint64_t mCurVersionExport, fwMagicWord;
const uint64_t __attribute__((section(".ver"), used)) mCurVersionExport = 0x0000020000000000ull;
const uint64_t __attribute__((section(".fwmagic"), used)) fwMagicWord = 0x14AFEEBCDC14AE5Aull;
}

uint8_t mSelfMac[8] __attribute__((aligned(4)));
__attribute__((section(".aonshadow"))) struct State S;
struct KeyRec keyRec;
struct SetRec setRec;
#ifndef CHANNELS  // (tests can keep the tag on one AP)
#define CHANNELS 15, 20, 25, 26
#endif
static const uint8_t kChannels[4] = {CHANNELS};

// The battery types (BATTERY, spec/06), in identify TLV 19. Only the icon's threshold differs: two NiMH cells give
// about 2.4 V for most of their charge. The limits under load stay (they are about the chip, and 1.0 V a cell is where
// NiMH cells should stop anyway)
const uint16_t kBattLowMv[BATT_TYPES] = {2550, 2350};  // at rest: the icon
#define BATT_LOW_MV kBattLowMv[setRec.batt < BATT_TYPES ? setRec.batt : 0]
#define BATT_LOW_HYST 100      // it goes away this much higher: every change is a full refresh
// Under load (radio on). The chip worked down to 1.75 V and hung for good on a wake-up below that; the display still drew well at 1.83 V
// LOAD_UPDATE_MV (no firmware updates: a cut-off one needs the serial port), LOAD_EMPTY_MV (switch off): app.h
#define LOAD_REVIVE_MV 2200    // and on again
#ifndef EMPTY_SLEEP_MS
#define EMPTY_SLEEP_MS 86400000UL  // rarely: waking up is what hangs the chip
#endif
#define MAX_INTERVAL 1800
#define MISS_RETRY_S 30
#define SCAN_PERIOD (24UL * 3600)
#ifdef FAST_TIMERS  // test build: the long timers in minutes
#define BATT_PERIOD 60UL
#define PS_UNPAIRED_S 120UL
#define PS_NOAP_S 300UL
#define PS_PERIOD_MS 180000UL
#define NOSIG_S 40UL
#define MAX_SLEEP_MS 100000UL
#else
#ifndef BATT_PERIOD
#define BATT_PERIOD (4UL * 3600)
#endif
#define PS_UNPAIRED_S (24UL * 3600)            // not paired for a day
#define PS_NOAP_S (7UL * 24 * 3600)            // paired, but no access point for a week
#define PS_PERIOD_MS (24UL * 3600 * 1000)  // then a refresh every day
#define NOSIG_S 1800UL
#define DIAG_S 60                 // the diagnostics screen stays this long
#define TAP_WINDOW_MS 60000UL     // three phone taps within this show it
#define MAX_SLEEP_MS 86400000UL  // the 32 kHz counter runs for at most 36 hours
#endif
#define NO_EPOCH_SLEEP_MS (3600UL * 1000)
#define COVERED_TRIES 3  // starts that try to draw an image that did not get on the screen
#ifndef TIME_DIV  // tests: sleep this many times shorter
#define TIME_DIV 1
#endif

enum { CI_BOOT = 1, CI_PAIRED = 2, CI_XFER_FAIL = 4, CI_LOW_BATT = 8, CI_OTA_APPLY = 16, CI_OTA_REJECT = 32, CI_EPD_FAULT = 64, CI_EPD_OFF = 128 };
enum { WAKE_TIMER = 0, WAKE_RF = 1, WAKE_GPIO = 2, WAKE_NFC = 3, WAKE_BOOT = 0xFF };

static void reboot(void) {
    printf("rebooting\n");
    timerDelay(TIMER_TICKS_PER_SEC / 20);
    PMU->PWR_MODE.BF.PWR_MODE = 0;  // the ROM clears the always-on RAM: a cold start
    NVIC_SystemReset();
    while (1);
}

// ---- measurements -----------------------------------------------------------------------------------------------
uint16_t readBattery(void) { return measureBattery(); }

// With the receiver on: about 30 mA, as much as anything here draws for longer than a moment
static uint16_t readLoaded(void) {
    netRadioOn(S.channel ? S.channel : kChannels[0]);
    timerDelay(TIMER_TICKS_PER_MSEC * 3);
    uint16_t mv = measureBattery();
    netRadioOff();
    return mv;
}

static uint8_t readSupply(void) {
    S.battery = readBattery();
    S.loaded = readLoaded();
    if (S.loaded < LOAD_EMPTY_MV) {  // twice, or it was only a dip
        WDT_RestartCounter();
        timerDelay(TIMER_TICKS_PER_SEC / 2);
        S.loaded = readLoaded();
    }
    printf("supply: %d mV, %d mV with the radio on\n", S.battery, S.loaded);
    return S.supply = S.loaded < LOAD_EMPTY_MV ? SUPPLY_EMPTY : S.loaded < LOAD_UPDATE_MV ? SUPPLY_NO_UPDATES : SUPPLY_OK;
}
int8_t readTemp(void) {
    int8_t t;
    if (epdReadTemp(&t)) return t;  // 4.2": the SoC's sensor reads far off there
    int32_t v = measureTemp();
    return v < -40 ? -40 : v > 85 ? 85 : v;
}

static void sleepFor(uint32_t ms);

// ---- pairing ----------------------------------------------------------------------------------------------------
// Randomness from the temperature ADC's noise and the drift between the 32 kHz RC oscillator and the crystal, mixed with AES
static void entropy(uint8_t *out) {
    uint8_t key[16], pool[16];
    memcpy(key, "OEPL2 entropy 01", 16);
    memset(pool, 0, sizeof(pool));
    memcpy(pool, mSelfMac, 8);
    ADC_CFG_Type c;
    c.adcResolution = ADC_RESOLUTION_16BIT;
    c.adcVrefSource = ADC_VREF_INTERNAL;
    c.adcGainSel = ADC_GAIN_1;
    c.adcClockDivider = ADC_CLOCK_DIVIDER_4;
    c.adcBiasMode = ADC_BIAS_FULL;
    ADC_Reset();
    ADC_ModeSelect(ADC_MODE_TSENSOR);
    ADC_TSensorConfig(ADC_TEMPP, ADC_SENSOR_INTERNAL);
    ADC_Init(&c);
    ADC_Enable();
    for (int i = 0; i < 2048; i++) {
        ADC_ConversionStart();
        ADC_IntClr(ADC_RDY);
        while (!ADC_GetStatus(ADC_STATUS_RDY));
        ADC_ConversionStop();
        uint16_t v = ADC_GetConversionResult();
        uint32_t t = timerGet();
        int p = (i & 3) * 4;
        pool[p] ^= v;
        pool[p + 1] ^= v >> 8;
        pool[p + 2] ^= t;
        pool[p + 3] ^= t >> 8;
        if ((i & 3) == 3) aesBlock(key, pool);
    }
    memcpy(out, pool, 16);
    aesBlock(key, out);
    for (int i = 0; i < 16; i++) out[i] ^= pool[i];
}

static const char kAlpha[] = "abcdefghijkmnpqrstuvwxyz";  // 24 letters, no l or o

static int alphaIndex(char c) { return strchr(kAlpha, c) - kAlpha; }

static char luhnCheck(const char *s, int n) {  // check letter (Luhn mod 24): the web page catches typing errors with it
    int factor = 2, sum = 0;
    while (n--) {
        int add = factor * alphaIndex(s[n]);
        factor = 3 - factor;
        sum = (sum + add / 24 + add % 24) % 24;
    }
    return kAlpha[(24 - sum) % 24];
}

static void makeCode(char *code) {
    uint8_t seed[16], blk[16];
    int n = 0;
    entropy(seed);
    for (uint8_t ctr = 0; n < CODE_DATA; ctr++) {
        memset(blk, 0, sizeof(blk));
        blk[0] = ctr;
        aesBlock(seed, blk);
        for (int i = 0; i < 16 && n < CODE_DATA; i++)
            if (blk[i] < 240) code[n++] = kAlpha[blk[i] % 24];
    }
    code[CODE_DATA] = luhnCheck(code, CODE_DATA);
}

static void nfcPairText(bool withCode) {  // hold a phone against the tag to get the code
    char t[48] = "OEPL2:";
    macText(t + 6, mSelfMac, false);
    if (withCode) sprintf(t + 22, ":%.4s-%.4s-%.4s-%.4s", S.code, S.code + 4, S.code + 8, S.code + 12);
    nfcWriteText(t);
}

static void setCovered(uint8_t n);

static uint32_t powerSave(void) {
    printf("no network for too long: sleeping, refresh %d\n", S.week);
    S.powerSave = true;
    S.lowBatt = S.battery < BATT_LOW_MV;
    S.epdOff = false;  // one try every day, even after earlier trouble
    uiInit();
    uiShowSleeping();
    setCovered(1);
    S.week++;
    return PS_PERIOD_MS;
}

// one JOIN_REQ and a short listen. 1: a coordinator is waiting for the code, 2: paired
static int joinAttempt(uint8_t ch) {
    struct Frame f;
    uint64_t t;
    netRadioOn(ch);
    netSendJoinReq(tagProfile.OEPLType, FW_VERSION2, tagProfile.xRes, tagProfile.yRes, tagProfile.bpp == 2 ? 3 : 2, S.joinRejects);
    t = timerGet();
    while (timerGet() - t < 30 * TIMER_TICKS_PER_MSEC) {
        if (!netNext(&f)) continue;
        if (f.type == MSG_JOIN_WAIT) {
            printf("join: a coordinator on channel %d is waiting for the code\n", ch);
            return 1;
        }
        if (f.type != MSG_JOIN_ACCEPT) continue;
        if (!netOpen(&f, S.kp, KEYID_PAIR) || f.len < 28) {
            S.joinRejects++;
            printf("join: accept does not verify (wrong code entered?)\n");
            return 1;
        }
        memcpy(keyRec.key, f.body, 16);
        memcpy(keyRec.coord, f.body + 16, 8);
        keyRec.channel = f.body[24];
        keyRec.interval = rd16(f.body + 25);
        if (!kvPut(KV_KEY, &keyRec, sizeof(keyRec))) {
            printf("join: storing the key failed\n");
            return 1;
        }
        kvPut(KV_CODE, 0, 0);  // the pairing code is used up
        return 2;
    }
    return 0;
}

static void startRun(void) {
    S.paired = true;
    S.channel = keyRec.channel;
    S.interval = keyRec.interval ? keyRec.interval : 30;
    S.sinceBatt = BATT_PERIOD;
    S.renderDone = 0xFFFFFFFF;
    S.nfcStatus = 0xFF;
}

static uint32_t pairStep(void) {
    int r = 0;
    if (S.lockedCh) {
        r = joinAttempt(S.lockedCh);
        if (r != 2 && ++S.lockedCycles > 200) S.lockedCh = 0;  // 10 minutes without the code
    } else {
        for (int i = 0; i < 4 && !r; i++) {
            r = joinAttempt(kChannels[i]);
            if (r == 1) {
                S.lockedCh = kChannels[i];
                S.lockedCycles = 0;
            }
        }
    }
    netRadioOff();
    if (r == 2) {
        printf("join: PAIRED, channel %d, interval %d s\n", keyRec.channel, keyRec.interval);
        startRun();
        S.flags |= CI_PAIRED;
        S.due = DUE_PAIRED;
        imageRec.covered = 1;  // also after a reset or an update
        kvPut(KV_IMAGE, &imageRec, sizeof(imageRec));
        S.pend = P_ALL;
        nfcPairText(false);
        memset(S.code, 0, sizeof(S.code));
        memset(S.kp, 0, sizeof(S.kp));
        return 0;
    }
    S.cycles++;
    uint32_t ms = S.lockedCh ? 3000 : S.cycles < 60 ? 10000 : S.cycles < 120 ? 60000 : 600000;
    S.unpaired += ms / 1000;
    if (S.unpaired >= PS_UNPAIRED_S) return powerSave();
    return ms;
}

// ---- access points ----------------------------------------------------------------------------------------------
// DISCOVER on every channel; the AP with the best round trip (the weaker of the two directions) wins
static bool scan(void) {
#ifdef TEST_NO_AP
    return false;
#endif
    struct Frame f;
    uint8_t ka[16], bestKa[16], bestAp[8], bestCh = 0;
    int8_t best = -128;
    for (int i = 0; i < 4; i++) {
        netRadioOn(kChannels[i]);
        uint32_t ctr = netSendDiscover();
        uint64_t t = timerGet();
        while (timerGet() - t < 60 * TIMER_TICKS_PER_MSEC) {
            if (!netNext(&f) || f.type != MSG_AP_HERE) continue;
            deriveKa(keyRec.key, f.src, ka);
            if (!netOpen(&f, ka, KEYID_TAG) || f.len < 7 || rd32(f.body) != ctr) continue;
            int8_t up = f.body[5], score = up < f.rssi ? up : f.rssi;
            printf("scan: channel %d, we hear %d dBm, it hears %d dBm\n", f.body[4], f.rssi, up);
            if (score <= best) continue;
            best = score;
            bestCh = f.body[4];
            memcpy(bestAp, f.src, 8);
            memcpy(bestKa, ka, 16);
        }
    }
    netRadioOff();
    if (!bestCh) return false;
    if (S.haveAp && !memcmp(bestAp, S.ap, 8)) {
        S.apScore = best;
    } else if (!S.haveAp || best >= S.apScore + 3) {  // move only for a clearly better one
        memcpy(S.ap, bestAp, 8);
        memcpy(S.ka, bestKa, 16);
        S.apScore = best;
        S.channel = bestCh;
        S.identPending = true;
        if (keyRec.channel != bestCh) {
            keyRec.channel = bestCh;
            kvPut(KV_KEY, &keyRec, sizeof(keyRec));
        }
    }
    printf("ap: channel %d, round trip %d dBm\n", S.channel, S.apScore);
    return true;
}

// ---- check-in ---------------------------------------------------------------------------------------------------
// Which modes, from the options behind a command's own arguments. One that cannot run: a single full refresh instead of them all
static struct RefreshReq refreshReq(const uint8_t *p, int len) {
    struct RefreshReq q = {0};
    while (len >= 2 && p[1] + 2 <= len) {
        if (p[0] == 1 && p[1] >= 1 && p[1] <= sizeof(q.mode)) memcpy(q.mode, p + 2, q.n = p[1]);
        if (p[0] == 3 && p[1] >= 1) q.limit = p[2];
        len -= p[1] + 2;
        p += p[1] + 2;
    }
    if (!q.n) q.n = 1;  // mode 0
    for (int i = 0; i < q.n; i++)
        if (!uiMayRefresh(q.mode[i], q.limit)) {
            printf("refresh: mode %d is not possible now, using the full one\n", q.mode[i]);
            q.n = 1;
            q.mode[0] = 0;
        }
    return q;
}

static void redraw(const struct RefreshReq *q = 0) {
    uint16_t time = 0;
    if (!imageRec.id) return;
    S.due = 0;
    if (!imageRec.covered) {  // half a drawing is no picture either
        imageRec.covered = 1;
        kvPut(KV_IMAGE, &imageRec, sizeof(imageRec));
    }
    uint8_t own = q ? 0 : uiRedrawMode();
    for (int i = 0; i < (q ? q->n : 1); i++) {
        uiInit();
        if (!uiDrawImage(q ? q->mode[i] : own)) break;
        time += S.refTime;
    }
    S.refTime = time;
    imageRec.covered = S.noSignal || S.lowBatt;  // a restart takes the icons away
    kvPut(KV_IMAGE, &imageRec, sizeof(imageRec));
}

// The image on the screen got another screen or an icon over it: a restart has to draw it again
static void setCovered(uint8_t n) {
    if (imageRec.covered == n) return;
    imageRec.covered = n;
    kvPut(KV_IMAGE, &imageRec, sizeof(imageRec));
}

// "Paired!" takes the place of the pairing code or another screen, once the coordinator knows
static void showPaired(void) {
    if (S.due != DUE_PAIRED) return;
    S.due = 0;
    netRadioOff();
    if (imageRec.id && !imageRec.covered) return;  // an image did already
    uiInit();
    uiShowPaired();
    if (!imageRec.id) setCovered(0);
}

// After an answered check-in: what the screen should show
static void drawDue(void) {
    if (!S.due) return;
    if (S.due == DUE_DIAG) {
        S.due = 0;
        netRadioOff();
        uiInit();
        uiShowDiag();
        S.diagShown = true;
        if (imageRec.id) setCovered(1);  // a restart draws the picture again
        return;
    }
    if (imageRec.covered > COVERED_TRIES) {  // not for ever: drawing may be what resets it
        S.due = 0;
        return;
    }
    if (imageRec.covered) setCovered(imageRec.covered + 1);
    if (S.due == DUE_IMAGE) redraw();
    else showPaired();
}

static void lostAp(void) {
    if (S.noSignal || S.withoutAp <= NOSIG_S) return;
    printf("no access point for %lu s: showing the icon\n", S.withoutAp);
    S.noSignal = true;
    redraw();
}

static void doImage(const struct Frame *f) {
    struct ImageReq r;
    uint16_t seq = rd16(f->body + 6);
    r.id = rd32(f->body + 11);
    r.size = rd32(f->body + 15);
    r.type = f->body[19];
    r.flags = f->body[20];
    printf("cmd: image %lu, type %02x, %lu bytes, flags %02x\n", r.id, r.type, r.size, r.flags);
    if (r.type == DT_FW && (S.supply != SUPPLY_OK || measureBattery() < LOAD_UPDATE_MV)) {  // (the radio is on)
        printf("ota: refused, the battery is too low\n");
        S.sinceBatt = BATT_PERIOD;  // the next check-in tells why
        S.ackSeq = seq;
        S.flags |= CI_OTA_REJECT;
        S.soon = 1;
        return;
    }
    if (r.type != DT_FW && r.id == imageRec.id) {  // on the screen already (the confirming check-in was lost)
        S.ackSeq = seq;
        return;
    }
    bool ok = imageFetch(&r);
    netRadioOff();
    S.interval = 0;  // report at once
    if (r.type == DT_NFC) {
        S.nfcLen = r.size;
        S.nfcStatus = ok ? nfcWrite(0, FLASH_AUX, r.size) : (uint8_t)NFC_XFER;
        if (ok) S.ackSeq = seq;  // done, however the writing went: the status tells
        return;
    }
    if (!ok) {
        S.flags |= CI_XFER_FAIL;
        return;
    }
    S.ackSeq = seq;
    if (r.type == DT_FW) {
        uint8_t c = otaCheck(r.size, r.flags & IMG_FORCE);
        printf("ota: check %d\n", c);
        if (c == OTA_OK) {
            S.flags |= CI_OTA_APPLY;
            S.otaPending = 1;
            S.otaSize = r.size;
        } else if (c != OTA_SAME)
            S.flags |= CI_OTA_REJECT;
        return;
    }
    S.epdOff = false;  // a new image is a new chance for a display that failed
    S.epdFails = 0;
    S.diagShown = false;  // a new image ends the diagnostics screen
    S.diagMs = 0;
    if (!(r.flags & IMG_NO_DRAW)) {
        struct RefreshReq q = refreshReq(f->body + 21, f->len - 21);
        redraw(&q);
    }
    S.renderDone = r.id;
}

static uint8_t *tlv(uint8_t *p, uint8_t type, uint8_t len, const void *v) {
    *p++ = type;
    *p++ = len;
    memcpy(p, v, len);
    return p + len;
}

// flags, then only what the AP has not had yet
static uint8_t buildBody(uint8_t *b, bool *withRssi) {
    uint8_t *p = b, t[4];
    *p++ = S.flags | (S.epdFault ? CI_EPD_FAULT : 0) | (S.epdOff ? CI_EPD_OFF : 0) | (S.lowBatt ? CI_LOW_BATT : 0);
    if (S.epdFault) p = tlv(p, 0x01, 1, &S.epdFault);
    if (!S.sentValid || S.interval != S.intervalSent) p = tlv(p, 0x02, 2, &S.interval);
    if (S.pend & P_CAPS) {
        t[0] = 0x01 | 0x20 | (S.nfcAddr ? 0x10 : 0);
        p = tlv(p, 0x04, 1, t);
    }
    if (S.pend & P_WAKE) {
        t[0] = S.wake;
        t[1] = S.resetReason;
        p = tlv(p, 0x05, 2, t);
    }
    if (S.renderDone != 0xFFFFFFFF) p = tlv(p, 0x06, 4, &S.renderDone);
    if (S.nfcStatus != 0xFF) {
        t[0] = S.nfcStatus;
        wr16(t + 1, S.nfcLen);
        p = tlv(p, 0x07, 3, t);
    }
    if (S.pend & P_BATT) {
        wr16(t, S.battery);
        t[2] = S.temp;
        p = tlv(p, 0x10, 3, t);
        wr16(t, S.loaded);
        t[2] = S.supply;
        p = tlv(p, 0x08, 3, t);
    }
    if (S.pend & P_REFRESH) {
        t[0] = S.refMode;
        wr16(t + 1, S.refTime);
        t[3] = S.sinceClear;
        p = tlv(p, 0x09, 4, t);
    }
    int d = S.rssi - S.rssiSent;
    *withRssi = !S.sentValid || d >= 3 || d <= -3;
    if (*withRssi) {
        t[0] = S.rssi;
        t[1] = S.rssi > -40 ? 255 : S.rssi < -95 ? 0 : (S.rssi + 95) * 255 / 55;  // the radio has no link quality: made from the signal
        p = tlv(p, 0x11, 2, t);
    }
    if (!S.sentValid || imageRec.id != S.imageSent) p = tlv(p, 0x12, 4, &imageRec.id);
    if (S.pend & P_FW) {
        wr16(t, FW_VERSION2);
        p = tlv(p, 0x13, 2, t);
    }
    if (!S.sentValid || S.ackSeq != S.ackSent) p = tlv(p, 0x14, 2, &S.ackSeq);
    return p - b;
}

static void command(const struct Frame *f) {
    uint16_t seq = rd16(f->body + 6);
    uint8_t cmd = f->body[10], n = f->len, all0 = 0, allF = 0xFF;
    const uint8_t *a = f->body + 11;
    if (S.supply == SUPPLY_EMPTY) return;            // that was the last check-in: the command waits for a new battery
    if (cmd != 1 && seq && seq == S.ackSeq) return;  // carried out already
    if (S.storage) return;                           // going into storage: nothing else any more
    if (!cmd) return;
    if (cmd == 1) {
        if (n >= 21) doImage(f);
        return;
    }
    printf("cmd: %d\n", cmd);
    switch (cmd) {
        case 2:  // UNPAIR
            kvPut(KV_KEY, 0, 0);
            kvPut(KV_CODE, 0, 0);
            reboot();
            break;
        case 3:
            showPaired();
            reboot();
            break;
        case 4:  // CHANNEL
            if (n >= 12 && a[0] >= 11 && a[0] <= 26) {
                keyRec.channel = S.channel = a[0];
                kvPut(KV_KEY, &keyRec, sizeof(keyRec));
                S.haveAp = false;
            }
            break;
        case 5:  // USE_AP(mac, channel)
            if (n >= 20) {
                memcpy(S.ap, a, 8);
                deriveKa(keyRec.key, S.ap, S.ka);
                S.channel = a[8];
                S.identPending = true;
            }
            break;
        case 6:  // IDENTIFY
            S.identPending = true;
            break;
        case 7:  // SCAN
            S.sinceScan = SCAN_PERIOD;
            break;
        case 8:  // SET_MAC: the key stays
            if (n < 19) break;
            for (int i = 0; i < 8; i++) all0 |= a[i], allF &= a[i];
            if (all0 && allF != 0xFF) {
                memcpy(setRec.mac, a, 8);
                if (kvPut(KV_SETTINGS, &setRec, sizeof(setRec))) {
                    showPaired();
                    reboot();
                }
            }
            break;
        case 10:  // REDRAW(icons)
            if (n >= 12) {
                bool ns = S.noSignal, lb = S.lowBatt;
                S.noSignal |= a[0] & 1;
                S.lowBatt |= (a[0] & 2) != 0;
                struct RefreshReq q = refreshReq(a + 1, n - 12);
                redraw(&q);
                S.noSignal = ns;
                S.lowBatt = lb;
            }
            break;
        case 11:  // MEASURE: the check-in after this one has the values
            S.sinceBatt = BATT_PERIOD;
            break;
        case 15:  // DIAG([seconds]): the diagnostics screen after this check-in, for that long (0 or none: a minute)
            S.diagMs = (n >= 13 && rd16(a) ? rd16(a) : DIAG_S) * 1000UL;
            S.due = DUE_DIAG;
            break;
        case 13:  // STORAGE: carried out after this check-in (storageMode())
            S.storage = true;
            break;
        case 20:  // BATTERY(type): kept in the settings; the battery check right after this uses it (icon, report)
            if (n - 11 >= 1 && a[0] < BATT_TYPES) {
                setRec.batt = a[0];
                if (kvPut(KV_SETTINGS, &setRec, sizeof(setRec))) printf("battery: type %d\n", a[0]);
                S.sinceBatt = BATT_PERIOD;  // (as MEASURE)
            }
            break;
        case 18:  // NAME(name): 0-20 printable ASCII, empty clears it; anything else is ignored
            if (n - 11 <= 20) {
                uint8_t len = n - 11, i = 0;
                while (i < len && a[i] >= 0x20 && a[i] < 0x7F) i++;
                if (i == len && (len ? kvPut(KV_NAME, a, len) : kvPut(KV_NAME, 0, 0))) {
                    memcpy(S.name, a, len);
                    S.name[len] = 0;
                    printf("name: '%s'\n", S.name);
                    if (S.paired && !imageRec.id && !S.diagShown && !S.due) S.due = DUE_PAIRED;  // "Paired!" again
                }
            }
            break;
    }
    S.ackSeq = seq;
    S.soon = cmd == 11 ? 1 : 5;
}

static bool checkin(void) {
    struct Frame f;
    uint8_t body[64], token[8];
    netRadioOn(S.channel);
    for (int attempt = 0; attempt < 3; attempt++) {
        bool withRssi;
        uint8_t n = buildBody(body, &withRssi), got = 0;
        uint32_t ctr = netSeal(MSG_CHECKIN, S.ap, S.ka, KEYID_TAG, body, n, token);
        netSendSealed();
        uint64_t t = timerGet();
        while (!got && timerGet() - t < 40 * TIMER_TICKS_PER_MSEC) {
            if (!netNext(&f) || memcmp(f.src, S.ap, 8)) continue;
            if (f.type == MSG_ACK && f.len >= 8 && !memcmp(f.body, token, 8)) got = 2;
            if (f.type == MSG_REPLY && netOpen(&f, S.ka, KEYID_TAG) && f.len >= 11 && rd32(f.body) == ctr) got = 1;
        }
        if (!got) {
            printf("ci: no answer (counter %lx)\n", ctr);
            continue;
        }
        uint32_t us = (timerGet() - t) / (TIMER_TICKS_PER_MSEC / 1000);
        if (withRssi) S.rssiSent = S.rssi;  // the AP has everything this check-in carried
        S.rssi = f.rssi;
        S.intervalSent = S.interval;
        S.ackSent = S.ackSeq;
        S.imageSent = imageRec.id;
        S.pend = 0;
        S.sentValid = true;
        S.renderDone = 0xFFFFFFFF;
        S.nfcStatus = 0xFF;
        S.flags = 0;
        printf("ci: %s after %lu us, attempt %d, %d dBm\n", got == 2 ? "ack" : "reply", us, attempt + 1, f.rssi);
        if (got == 2) {
            if (f.len >= 9) S.apRssi = f.body[8];
        } else {
            S.interval = rd16(f.body + 4);
            if (S.interval < 5) S.interval = 5;
            if (S.interval > MAX_INTERVAL) S.interval = MAX_INTERVAL;
            S.apRssi = f.body[8];
            command(&f);
        }
        netRadioOff();
        return true;
    }
    netRadioOff();
    return false;
}

// STORAGE (OEPL2_Protocol spec/06, "Storage mode"): confirm, forget the pairing, two white full refreshes, then sleep until the power goes
static void storageMode(void) {
    printf("storage: confirming command %u\n", S.ackSeq);
    // The check-in carries ackSeq = the command. The AP's ACK is enough: the coordinator answers a plain check-in with no REPLY, and once it
    // has the acknowledgement it drops the key at the APs, so a second check-in gets no answer at all (seen on the 4.2", 2026-12-30)
    for (int i = 0; i < 3; i++) {
        WDT_RestartCounter();
        if (checkin()) break;
        printf("storage: no answer (%d)\n", i + 1);
        for (int k = 0; k < 10; k++) {  // 1 s; the watchdog is 2.1 s
            WDT_RestartCounter();
            timerDelay(TIMER_TICKS_PER_MSEC * 100);
        }
    }
    netRadioOff();
    kvPut(KV_KEY, 0, 0);    // the message counters' epoch store stays: a new key starts a new epoch anyway
    kvPut(KV_CODE, 0, 0);   // a new pairing code at the next power-on
    kvPut(KV_IMAGE, 0, 0);
    kvPut(KV_NAME, 0, 0);   // storage mode clears the tag's name too (spec/06)
    S.name[0] = 0;
    if (setRec.batt) {      // and the battery type (spec/06)
        setRec.batt = 0;
        kvPut(KV_SETTINGS, &setRec, sizeof(setRec));
    }
    memset(&imageRec, 0, sizeof(imageRec));
    S.paired = false;
    S.noSignal = S.lowBatt = false;
    printf("storage: pairing forgotten, blanking the screen\n");
    for (int i = 0; i < 2; i++) {
        WDT_RestartCounter();
        uiInit();
        uiShowBlank();
    }
    printf("storage: sleeping until the power is removed\n");
    timerDelay(TIMER_TICKS_PER_MSEC * 5);  // let the UART finish
    sleep_forever();
}

static uint32_t runStep(void) {
    if (!S.haveAp || S.sinceScan >= SCAN_PERIOD) {
        S.haveAp = scan() || S.haveAp;
        S.sinceScan = 0;
        if (!S.haveAp) {
            if (S.noAp < 255) S.noAp++;
            uint32_t ms = S.noAp <= 5 ? 60000 : S.noAp <= 10 ? 300000 : 600000;
            printf("scan: no access point, next try in %lu s\n", ms / 1000);
            S.withoutAp += ms / 1000;
            if (S.withoutAp >= PS_NOAP_S) return powerSave();
            lostAp();
            return ms;
        }
        S.noAp = 0;
    }
    if (S.identPending && identSend()) S.identPending = false;
    if (checkin()) {
        S.misses = 0;
        S.withoutAp = 0;
        if (S.noSignal) {
            S.noSignal = false;
            redraw();
        }
        if (S.storage) storageMode();                // does not return
        if (S.otaPending == 2) otaApply(S.otaSize);  // does not return
        if (S.otaPending) S.otaPending = 2;          // the next check-in reports it first
        else drawDue();  // only now: the coordinator must not wait for a refresh
        if (!S.interval) return 0;
    } else if (++S.misses >= 3) {
        S.haveAp = false;
        S.misses = 0;
        return 0;
    }
    uint32_t s = S.soon ? S.soon : S.interval;
    S.soon = 0;
    if (S.diagShown && S.diagMs / 1000 < s) s = S.diagMs / 1000 ? S.diagMs / 1000 : 1;  // wake when the diagnostics screen is due to go
    if (S.misses && s > MISS_RETRY_S) s = MISS_RETRY_S;  // the interval itself stays
    S.sinceScan += s;
    if (S.misses) {
        S.withoutAp += s;
        lostAp();
    }
    return s * 1000;
}

// ---- start and sleep --------------------------------------------------------------------------------------------
static void sleepFor(uint32_t ms) {
#ifdef NO_SLEEP  // RAM tests: deep sleep would start the firmware in flash
    printf("(waiting %lu ms)\n", ms);
    for (uint64_t t = timerGet(); timerGet() - t < (uint64_t)ms * TIMER_TICKS_PER_MSEC;) WDT_RestartCounter();
#else
    uint32_t now = ms > MAX_SLEEP_MS ? MAX_SLEEP_MS : ms;
    S.sleepLeft = ms - now;
    S.ctr = netCtr;
    S.sleepAsked = now;
    printf("sleep %lu ms\n", ms);
    timerDelay(TIMER_TICKS_PER_MSEC * 5);  // let the UART finish
    sleep_with_with_wakeup(now / TIME_DIV);
    while (1) __WFI();  // an interrupt came in between: the next one, or the watchdog
#endif
}

static uint32_t mRtcRaw, mRtcCount;

// Woken by something else than the timer. `slept`: ms
static void otherWake(uint32_t slept) {
    printf("woken after %lu ms, field pin %d\n", slept, i2cFieldPin());
    S.wake = WAKE_NFC;  // the only other wake source in use
    S.pend |= P_WAKE;
    if (S.powerSave) {  // a phone gets the tag out of the long-term sleep
        S.powerSave = false;
        S.sleepLeft = 0;
        S.withoutAp = S.unpaired = 0;
        S.noAp = S.cycles = 0;
        if (!S.paired) {
            S.noSignal = false;
            uiInit();
            uiShowPairing();
        } else S.due = imageRec.id ? DUE_IMAGE : DUE_PAIRED;
    } else if (S.taps && S.tapMs + slept <= TAP_WINDOW_MS) {
        S.tapMs += slept;
        if (++S.taps >= 3 && S.paired) {  // three phone taps within a minute: the diagnostics screen, after the check-in
            S.taps = 0;
            S.diagMs = DIAG_S * 1000UL;
            S.due = DUE_DIAG;
        }
        return;
    }
    S.taps = 1;
    S.tapMs = 0;
}

static bool blankMac(const uint8_t *m) {
    uint8_t all0 = 0, allF = 0xFF;
    for (int i = 0; i < 8; i++) all0 |= m[i], allF &= m[i];
    return !all0 || allF == 0xFF;
}

static void loadIdentity(void) {
    loadSettings();  // OEPL1's settings sector: factory profile and MAC, only read here
    for (int i = 0; i < 8; i++) mSelfMac[i] = tagProfile.macAddress[7 - i];
    if (!tagProfile.xRes || tagProfile.xRes == 0xFFFF) {  // no profile: what this build is made for
        tagProfile.xRes = SCREEN_W;
        tagProfile.yRes = SCREEN_H;
        tagProfile.bpp = SCREEN_BPP;
        tagProfile.controllerType = SCREEN_CTRL;
        tagProfile.OEPLType = SCREEN_TYPE;
    }
    if (!kvGet(KV_SETTINGS, &setRec, sizeof(setRec))) memset(&setRec, 0, sizeof(setRec));
    if (setRec.batt >= BATT_TYPES) setRec.batt = 0;
    {
        int len = kvGet(KV_NAME, S.name, 20);  // the tag's own name (spec/06)
        S.name[len > 0 && len <= 20 ? len : 0] = 0;
    }
    if (!blankMac(setRec.mac)) {
        memcpy(mSelfMac, setRec.mac, 8);
    } else if (blankMac(mSelfMac)) {
        // No MAC at all: a temporary one from the flash chip's serial number, the same at every boot. 02: locally assigned.
        // The real one can be set from the web page once the tag is paired (SET_MAC).
        uint8_t key[16];
        memcpy(key, "OEPL2 temp. MAC1", 16);
        uint8_t b[16] = {0};
        uint64_t id = FLASH_GetUniqueID();
        memcpy(b, &id, 8);
        aesBlock(key, b);
        memcpy(mSelfMac, b, 8);
        mSelfMac[7] = 0x02;
        printf("no MAC set: using a temporary one\n");
    }
}

// Every 4 hours, paired or not
static void checkSupply(void) {
    S.sinceBatt = 0;
    readSupply();
    S.temp = readTemp();
    S.pend |= P_BATT;
    if (S.supply == SUPPLY_EMPTY) {
        printf("supply: empty, switching off\n");
        if (S.paired && S.haveAp) checkin();  // the last one, tells why it goes quiet
        S.sleepLeft = 0;
        sleepFor(EMPTY_SLEEP_MS);
    }
    if (S.lowBatt ? S.battery >= BATT_LOW_MV + BATT_LOW_HYST : S.battery < BATT_LOW_MV) {
        S.lowBatt = !S.lowBatt;
        if (S.paired && !S.powerSave) redraw();
    }
}

static void coldStart(void) {
    memset(&S, 0, sizeof(S));
    zigbeeCalibData.isValid = false;
    S.rc32k = setupRTC(0);
    setupGPIO();
    timerInit();
    setupWDT();
    aesInit();
    loadIdentity();
    epdSleepOnly();
    if (readSupply() == SUPPLY_EMPTY) sleepFor(EMPTY_SLEEP_MS);  // before anything is written: an empty battery makes the tag start over and over
    kvInit();
    loadIdentity();
    uint32_t cause = PMU_GetLastResetCause();  // reading clears it
    S.resetReason = cause ? 1 : 0;
    S.wake = WAKE_BOOT;
    S.flags = CI_BOOT;
    S.pend = P_ALL;
    if (storeEpochGone()) {
        printf("store: out of message counters, the tag has to be paired again\n");
        storeForgetKeys();
    }
    netCtr = (uint32_t)storeNextEpoch() << 16;
    if (!netCtr) {  // the flash does not take it: rather silent than a counter twice. Try again later
        printf("store: no safe message counter\n");
        S.noEpoch = true;
        sleepFor(NO_EPOCH_SLEEP_MS);
    }
    printf("\nOEPL2 " BUILD_NAME " %04x, reset cause %lu, epoch %lu, MAC %02X%02X%02X%02X%02X%02X%02X%02X\n", FW_VERSION2, cause, netCtr >> 16,
           mSelfMac[7], mSelfMac[6], mSelfMac[5], mSelfMac[4], mSelfMac[3], mSelfMac[2], mSelfMac[1], mSelfMac[0]);
    imageInit();
    nfcDetect();
    if (kvGet(KV_KEY, &keyRec, sizeof(keyRec))) {
        startRun();
        printf("paired, channel %d\n", S.channel);
        if (imageRec.covered) S.due = imageRec.id ? DUE_IMAGE : DUE_PAIRED;  // after the check-in
        return;
    }
    if (imageRec.id) {  // from before it was unpaired: the pairing code takes its place on the screen
        memset(&imageRec, 0, sizeof(imageRec));
        kvPut(KV_IMAGE, &imageRec, sizeof(imageRec));
    }
    if (kvGet(KV_CODE, S.code, CODE_LEN) != CODE_LEN) {
        makeCode(S.code);
        kvPut(KV_CODE, S.code, CODE_LEN);
    }
    printf("pairing code: %.4s-%.4s-%.4s-%.4s\n", S.code, S.code + 4, S.code + 8, S.code + 12);
    deriveKp(S.code, mSelfMac, S.kp);
    S.lowBatt = S.battery < BATT_LOW_MV;
    nfcPairText(true);
    uiInit();
    uiShowPairing();
}

static void warmStart(void) {
    setupRTC(S.rc32k);
    setupWDT();
    setupGPIO();
    timerInit();
    aesInit();
    kvInit();
    loadIdentity();
    imageInit();
    kvGet(KV_KEY, &keyRec, sizeof(keyRec));
    netCtr = S.ctr;
}

#ifdef UI_TEST  // every screen once, with made-up values
#ifdef UI_TEST_PAUSE  // seconds after each screen, for a photo: "UISHOT <name>" when it is drawn
static void shot(const char *name) {
    printf("UISHOT %s\n", name);
    for (int i = 0; i < UI_TEST_PAUSE * 10; i++) WDT_RestartCounter(), timerDelay(TIMER_TICKS_PER_MSEC * 100);
}
#else
#define shot(name)
#endif
static void uiTest(void) {
    loadValidateAonRam();
    memset((void *)(0x128000 - AONSHADOW_SIZE), 0, AONSHADOW_SIZE);
    memset(&S, 0, sizeof(S));
    setupRTC(0);
    setupGPIO();
    timerInit();
    setupWDT();
    aesInit();
    kvInit();
    loadIdentity();
    imageInit();
    memcpy(S.code, "mwmwgwkmwmwmwqmw", 16);  // the widest letters
    S.battery = 2998;
    S.temp = 21;
    uiInit();
    uiShowPairing();
    shot("pairing");
    S.haveAp = S.paired = true;
    S.channel = 25;
    S.interval = 1800;
    S.apScore = S.rssi = S.apRssi = -101;
    memset(S.ap, 0xD8, 8);
    uiShowPaired();
    shot("paired");
    uiShowDiag();
    shot("diag");
    uiShowUpdating();
    shot("updating");
    S.noSignal = S.lowBatt = true;
    uiDrawImage(0);
    shot("image_icons");
    for (S.week = 0; S.week < 8; S.week++) uiShowSleeping(), shot("sleeping");
    printf("UITEST done\n");
    while (1) WDT_RestartCounter();
}
#endif

#ifdef VOLT_TEST  // supply test: known loads one after another and the supply voltage as the chip sees it. After power-on also a short
// and a full refresh. Never uses the network's channels, never writes settings.
extern "C" uint8_t Zigbee_tx_buffer(uint8_t *tx_buffer, int len);
static uint32_t vMin, vMax, vSum, vN;
static void vStart(void) {
    ADC_CFG_Type c;  // as measureBattery()
    c.adcResolution = ADC_RESOLUTION_16BIT;
    c.adcVrefSource = ADC_VREF_VCAU;
    c.adcGainSel = ADC_GAIN_1;
    c.adcClockDivider = ADC_CLOCK_DIVIDER_4;
    c.adcBiasMode = ADC_BIAS_FULL;
    ADC_Reset();
    ADC_ModeSelect(ADC_MODE_ADC);
    ADC_ChannelConfig(ADC_VBATS);
    ADC_Init(&c);
    ADC_Enable();
    vMin = 99999, vMax = vSum = vN = 0;
}
static uint32_t vSample(void) {
    ADC_ConversionStart();
    ADC_IntClr(ADC_RDY);
    for (uint32_t i = 0; !ADC_GetStatus(ADC_STATUS_RDY) && i < 100000; i++);
    ADC_ConversionStop();
    uint32_t v = ADC_GetConversionResult() * 5940 / 32768;
    if (v < vMin) vMin = v;
    if (v > vMax) vMax = v;
    vSum += v;
    vN++;
    return v;
}
static uint32_t vMean(ADC_VrefSource_Type ref, uint32_t full) {
    ADC_CFG_Type c;
    c.adcResolution = ADC_RESOLUTION_16BIT;
    c.adcVrefSource = ref;
    c.adcGainSel = ADC_GAIN_1;
    c.adcClockDivider = ADC_CLOCK_DIVIDER_4;
    c.adcBiasMode = ADC_BIAS_FULL;
    ADC_Reset();
    ADC_ModeSelect(ADC_MODE_ADC);
    ADC_ChannelConfig(ADC_VBATS);
    ADC_Init(&c);
    ADC_Enable();
    int32_t sum = 0;
    for (int i = 0; i < 96; i++) {
        ADC_ConversionStart();
        ADC_IntClr(ADC_RDY);
        for (uint32_t w = 0; !ADC_GetStatus(ADC_STATUS_RDY) && w < 100000; w++);
        ADC_ConversionStop();
        if (i >= 32) sum += ADC_GetConversionResult();
    }
    return sum / 64 * full / 32768;
}
static void vFor(uint32_t ms) {
    for (uint64_t t = timerGet(); timerGet() - t < ms * TIMER_TICKS_PER_MSEC;) vSample(), WDT_RestartCounter();
}
// instead of sleeping until the display is ready; ms, 0: it never got busy
static uint32_t vEpdMs;
uint32_t voltWaitEpd(void) {
    uint64_t t = timerGet();
    uint32_t ms = 0;
    vStart();
    while (GPIO_ReadPinLevel(EPD_BUSY) == GPIO_IO_LOW && ms < 45000) {
        vSample();
        WDT_RestartCounter();
        ms = (timerGet() - t) / TIMER_TICKS_PER_MSEC;
    }
    vEpdMs = ms;
    return ms;
}
// The readings of one cycle. They leave the tag without wires: the radio is switched on and off, and whoever measures the
// supply current reads the bits (3 ms per half, Manchester, 55 55 55 D5 first). A copy goes to flash.
struct __attribute__((packed)) VoltRec {
    uint8_t cycle, cold, cause, ok;  // ok: 1 tx, 2 flash, 4 short refresh, 8 full refresh, 0x80 display done
    uint16_t idleV, bootI, onV, rxMin, txV, txI, offV, offI, flashI;  // V: 1.8 V reference, I: internal one
    uint8_t brn, rsv;
    uint16_t bwMs, bwMin, fullMs, fullMin;
    uint16_t crc;
};
#define VT_LOG (FLASH_AUX + 0x1000)
#define VT_LOG_END (FLASH_AUX + 0x3000)
static uint16_t vCrc(const uint8_t *p, int n) {
    uint16_t c = 0xFFFF;
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (c << 1) ^ 0x1021 : c << 1;
    }
    return c;
}
static void vSend(struct VoltRec *r) {
    static const uint8_t pre[4] = {0x55, 0x55, 0x55, 0xD5};
    volatile uint32_t *rf[3] = {(volatile uint32_t *)0x4C000000, (volatile uint32_t *)0x4C010000, (volatile uint32_t *)0x4C010004};
    uint32_t on[3], off[3] = {0, 0, 0x10000000};
    r->crc = vCrc((uint8_t *)r, sizeof(*r) - 2);
    printf("VT rec ");
    for (uint32_t i = 0; i < sizeof(*r); i++) printf("%02x", ((uint8_t *)r)[i]);
    printf("\n");
    for (uint32_t a = VT_LOG; a + sizeof(*r) <= VT_LOG_END; a += 40) {
        uint32_t w;
        flashRead(a, &w, 4);
        if (w != 0xFFFFFFFF) continue;
        flashWrite(a, r, sizeof(*r));
        break;
    }
    netRadioOn(15);
    for (int i = 0; i < 3; i++) on[i] = *rf[i];
    uint64_t t = timerGet();
    for (uint32_t i = 0; i < 4 + sizeof(*r); i++) {
        uint8_t b = i < 4 ? pre[i] : ((uint8_t *)r)[i - 4];
        for (int h = 0; h < 16; h++) {  // least significant bit first; 1: on, off
            bool lvl = (b >> (h / 2) & 1) ^ (h & 1);
            for (int k = 0; k < 3; k++) *rf[k] = lvl ? on[k] : off[k];
            t += 3 * TIMER_TICKS_PER_MSEC;
            while ((int64_t)(timerGet() - t) < 0);
        }
        WDT_RestartCounter();
    }
    for (int k = 0; k < 3; k++) *rf[k] = on[k];
    netRadioOff();
}
static void voltTest(void) {
    static uint8_t buf[4096], fr[132] __attribute__((aligned(4)));
    char line[40];
    struct VoltRec r;
    memset(&r, 0, sizeof(r));
    uint32_t cause = PMU_GetLastResetCause();
    setupCLKCalib();  // also slows the flash bus down: at the speed the ROM leaves it at, long reads fail
    bool cold = !loadValidateAonRam();
    if (cold) {
        clearAonRam();
        memset(&S, 0, sizeof(S));
        S.rc32k = setupRTC(0);
    } else
        setupRTC(S.rc32k);
    setupGPIO();
    timerInit();
    aesInit();
    printf("\nVT boot %s cycle %d cause %lx\n", cold ? "cold" : "warm", S.week, cause);
    r.cycle = S.week, r.cold = cold, r.cause = cause;
    vStart(), vFor(50);
    r.idleV = vSum / vN;
    r.bootI = vMean(ADC_VREF_INTERNAL, 3600);
    loadIdentity();

    // Back to the normal firmware (waiting in the staging area): the supply going up and down by 0.2 V five times in a row
    int d = r.bootI - S.vtLast;
    if (S.vtLast) S.vtAlt = (S.vtAlt & 1 ? d < -200 : d > 200) ? S.vtAlt + 1 : d > 200 ? 1 : 0;
    S.vtLast = r.bootI;
    printf("VT supply %d, steps %d\n", r.bootI, S.vtAlt);
#ifdef VOLT_RESTORE_AFTER
    if (S.week == VOLT_RESTORE_AFTER) S.vtAlt = 5;
#endif
    if (S.vtAlt >= 5) {
        const uint32_t size = VOLT_RESTORE_SIZE;
        uint8_t c = otaCheck(size, true);
        printf("VT restoring the normal firmware, check %d\n", c);
        S.vtAlt = 0;
        if (c == OTA_OK || c == OTA_SAME) otaApply(size);
    }
    if (S.week >= 90) {  // forgotten on the bench: spare the flash and the air until the next power-on
        sleep_with_with_wakeup(20000);
        while (1) __WFI();
    }

    uint32_t brn = PMU->PMIP_BRN.WORDVAL;  // the brown-out detector: which of its 8 levels lie above the supply?
    for (int l = 0; l < 8; l++) {
        PMU->PMIP_BRN.BF.BRNDET_EN = 0;
        PMU->PMIP_BRN.BF.BRNTRIG_CTRL = l;
        PMU->PMIP_BRN.BF.BRNDET_EN = 1;
        timerDelay(TIMER_TICKS_PER_MSEC * 5);
        r.brn |= PMU->PMIP_BRN.BF.BRNDET_OUT << l;
    }
    PMU->PMIP_BRN.WORDVAL = brn;

    netRadioOn(15);
    r.onV = vMean(ADC_VREF_VCAU, 5940);
    vStart(), vFor(200);
    r.rxMin = vMin;
    memset(fr, 0x55, sizeof(fr));
    fr[0] = 0x41, fr[1] = 0xC8, fr[3] = fr[4] = 0x77;  // a broadcast for a network nobody uses
    int bad = 0;
    vStart();
    for (int i = 0; i < 25; i++) bad += Zigbee_tx_buffer(fr, 125) != 0, vSample(), WDT_RestartCounter();
    if (!bad) r.ok |= 1;
    r.txV = vMean(ADC_VREF_VCAU, 5940);
    r.txI = vMean(ADC_VREF_INTERNAL, 3600);
    netRadioOff();
    r.offV = vMean(ADC_VREF_VCAU, 5940);
    r.offI = vMean(ADC_VREF_INTERNAL, 3600);

    for (uint32_t i = 0; i < sizeof(buf); i++) buf[i] = i * 197 + (i >> 8) + S.week;
    if (flashErase(FLASH_AUX, 0x1000) && flashWrite(FLASH_AUX, buf, 0x1000)) r.ok |= 2;
    r.flashI = vMean(ADC_VREF_INTERNAL, 3600);
    vSend(&r);

    if (cold) {
        S.battery = r.offI;
        uiInit();
        sprintf(line, "%d.%03d V", r.offI / 1000, r.offI % 1000);
        if (uiShowVolt(line, 2)) r.ok |= 4;
        r.bwMs = vN ? vEpdMs : 0, r.bwMin = vMin;
        if (uiShowVolt(line, 0)) r.ok |= 8;
        r.fullMs = vEpdMs, r.fullMin = vMin;
        r.ok |= 0x80;
        vSend(&r);
    }
    S.week++;
    printf("VT sleep\n");
    timerDelay(TIMER_TICKS_PER_MSEC * 5);
    sleep_with_with_wakeup(5000);
    while (1) __WFI();
}
#endif

int main(void) {
    mRtcRaw = RTC->INT_RAW_REG.WORDVAL;  // did the timer run out, or did a pin wake us?
    mRtcCount = RTC->CNT_VAL_REG.WORDVAL;
    setupWDT();  // first of all: from here on a hang ends in a reset
    boardInit();
#ifdef UI_TEST
    uiTest();
#endif
#ifdef VOLT_TEST
    voltTest();
#endif
    setupCLKCalib();
    if (!loadValidateAonRam()) {
        clearAonRam();
        coldStart();
    } else {
        warmStart();
        if (S.noEpoch) reboot();
        if (S.supply == SUPPLY_EMPTY) {
            if (readLoaded() < LOAD_REVIVE_MV) sleepFor(EMPTY_SLEEP_MS);
            reboot();
        }
#ifdef WAKE_DEBUG
        printf("wake: rtc raw %08lx count %lu\n", mRtcRaw, mRtcCount);
#endif
#ifdef NFC_SIM  // tests without a phone: some timer wakes count as NFC wakes (wake n of every 10, n < NFC_SIM)
        static __attribute__((section(".aonshadow"))) uint32_t simWakes;
        bool simNfc = S.paired && (simWakes++ % 10) < NFC_SIM;
        if (simNfc) printf("nfc-sim: wake %lu counts as a phone\n", simWakes - 1);
        if (simNfc || (!(mRtcRaw & 1 << 16) && S.sleepAsked)) {
            otherWake(simNfc ? S.sleepAsked : mRtcCount / 32 * 1000 / 1024);
#else
        if (!(mRtcRaw & 1 << 16) && S.sleepAsked) {
            otherWake(mRtcCount / 32 * 1000 / 1024);
#endif
        } else {
            S.wake = WAKE_TIMER;
            if (S.taps && (S.tapMs += S.sleepAsked) > TAP_WINDOW_MS) S.taps = 0;
            if (S.sleepLeft) sleepFor(S.sleepLeft);
            if (S.diagShown) {  // its time over: the picture again (or "Paired!" without one), after the check-in
                if (S.diagMs > S.sleepAsked) S.diagMs -= S.sleepAsked;
                else {
                    S.diagMs = 0;
                    S.diagShown = false;
                    S.due = imageRec.id ? DUE_IMAGE : DUE_PAIRED;
                }
            }
        }
    }
    while (1) {
        WDT_RestartCounter();
        if (S.sinceBatt >= BATT_PERIOD || S.powerSave) checkSupply();
        uint32_t ms = S.powerSave ? powerSave() : S.paired ? runStep() : pairStep();
        S.sinceBatt += ms / 1000;
        if (ms) sleepFor(ms);
    }
}
