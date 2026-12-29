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

#define BATT_LOW_MV 2550
#define BATT_CRITICAL_MV 2300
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
#define BATT_PERIOD (4UL * 3600)
#define PS_UNPAIRED_S (24UL * 3600)            // not paired for a day
#define PS_NOAP_S (7UL * 24 * 3600)            // paired, but no access point for a week
#define PS_PERIOD_MS (7UL * 24 * 3600 * 1000)  // then a refresh every week
#define NOSIG_S 1800UL
#define MAX_SLEEP_MS 86400000UL  // the 32 kHz counter runs for at most 36 hours
#endif
#ifndef TIME_DIV  // tests: sleep this many times shorter
#define TIME_DIV 1
#endif

enum { P_CAPS = 1, P_WAKE = 2, P_BATT = 4, P_FW = 8, P_ALL = 15 };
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
int8_t readTemp(void) { return measureTemp(); }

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

static uint32_t powerSave(void) {
    printf("no network for too long: sleeping, refresh %d\n", S.week);
    S.powerSave = true;
    S.battery = readBattery();
    S.lowBatt = S.battery < BATT_LOW_MV;
    S.epdOff = false;  // one try every week, even after earlier trouble
    uiInit();
    uiShowSleeping();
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
static void redraw(void) {
    if (!imageRec.id) return;
    uiInit();
    uiDrawImage();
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
    if (!(r.flags & IMG_NO_DRAW)) redraw();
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
    if (cmd != 1 && seq && seq == S.ackSeq) return;  // carried out already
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
                if (kvPut(KV_SETTINGS, &setRec, sizeof(setRec))) reboot();
            }
            break;
        case 10:  // REDRAW(icons)
            if (n >= 12) {
                bool ns = S.noSignal, lb = S.lowBatt;
                S.noSignal |= a[0] & 1;
                S.lowBatt |= (a[0] & 2) != 0;
                redraw();
                S.noSignal = ns;
                S.lowBatt = lb;
            }
            break;
    }
    S.ackSeq = seq;
    S.soon = 5;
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
    if (S.sinceBatt >= BATT_PERIOD) {
        S.sinceBatt = 0;
        S.battery = readBattery();
        S.temp = readTemp();
        S.pend |= P_BATT;
        if ((S.battery < BATT_LOW_MV) != S.lowBatt) {
            S.lowBatt = !S.lowBatt;
            redraw();
        }
    }
    if (S.flags & CI_PAIRED && !imageRec.id) {
        uiInit();
        uiShowPaired();
    }
    if (S.identPending && identSend()) S.identPending = false;
    if (checkin()) {
        S.misses = 0;
        S.withoutAp = 0;
        if (S.noSignal) {
            S.noSignal = false;
            redraw();
        }
        if (S.otaPending == 2) otaApply(S.otaSize);  // does not return
        if (S.otaPending) S.otaPending = 2;          // the next check-in reports it first
        if (!S.interval) return 0;
    } else if (++S.misses >= 3) {
        S.haveAp = false;
        S.misses = 0;
        return 0;
    }
    uint32_t s = S.soon ? S.soon : S.interval;
    S.soon = 0;
    if (S.misses && s > MISS_RETRY_S) s = MISS_RETRY_S;  // the interval itself stays
    S.sinceScan += s;
    S.sinceBatt += s;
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
        }
    } else if (S.tapped && S.paired && slept > 3000 && slept < 60000) {
        uiInit();
        uiShowDiag();
        S.diagShown = true;
    }
    S.tapped = true;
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

static void coldStart(void) {
    memset(&S, 0, sizeof(S));
    zigbeeCalibData.isValid = false;
    S.rc32k = setupRTC(0);
    setupGPIO();
    timerInit();
    setupWDT();
    aesInit();
    kvInit();
    loadIdentity();
    uint32_t cause = PMU_GetLastResetCause();  // reading clears it
    S.resetReason = cause ? 1 : 0;
    S.wake = WAKE_BOOT;
    S.flags = CI_BOOT;
    S.pend = P_ALL;
    netCtr = (uint32_t)storeNextEpoch() << 16;
    printf("\nOEPL2 " BUILD_NAME " %04x, reset cause %lu, epoch %lu, MAC %02X%02X%02X%02X%02X%02X%02X%02X\n", FW_VERSION2, cause, netCtr >> 16,
           mSelfMac[7], mSelfMac[6], mSelfMac[5], mSelfMac[4], mSelfMac[3], mSelfMac[2], mSelfMac[1], mSelfMac[0]);
    imageInit();
    nfcDetect();
    if (kvGet(KV_KEY, &keyRec, sizeof(keyRec))) {
        startRun();
        printf("paired, channel %d\n", S.channel);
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
    S.battery = readBattery();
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
    S.haveAp = S.paired = true;
    S.channel = 25;
    S.interval = 1800;
    S.apScore = S.rssi = S.apRssi = -101;
    memset(S.ap, 0xD8, 8);
    uiShowPaired();
    uiShowDiag();
    uiShowUpdating();
    S.noSignal = S.lowBatt = true;
    uiDrawImage();
    for (S.week = 0; S.week < 8; S.week++) uiShowSleeping();
    printf("UITEST done\n");
    while (1) WDT_RestartCounter();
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
    setupCLKCalib();
    if (!loadValidateAonRam()) {
        clearAonRam();
        coldStart();
    } else {
        warmStart();
#ifdef WAKE_DEBUG
        printf("wake: rtc raw %08lx count %lu\n", mRtcRaw, mRtcCount);
#endif
        if (!(mRtcRaw & 1 << 16) && S.sleepAsked) {
            otherWake(mRtcCount / 32 * 1000 / 1024);
        } else {
            S.wake = WAKE_TIMER;
            S.tapped = false;
            if (S.sleepLeft) sleepFor(S.sleepLeft);
            if (S.diagShown) {
                S.diagShown = false;
                redraw();
            }
        }
    }
    while (1) {
        WDT_RestartCounter();
        uint32_t ms = S.powerSave ? powerSave() : S.paired ? runStep() : pairStep();
        if (ms) sleepFor(ms);
    }
}
