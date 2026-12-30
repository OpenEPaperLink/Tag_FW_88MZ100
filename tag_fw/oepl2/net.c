#include "net.h"

#include <string.h>

#include "../mz100/core_cm3.h"
#include "../mz100/mz100_wdt.h"
#include "../mz100/timer.h"
#include "../mz100/util.h"
#include "../zigbee.h"
#include "crypto.h"
#include "store.h"

#define HDR 21       // MAC header of a frame with two long addresses
#define SEC_HDR 26   // + type + counter: what the MIC covers besides the body
#define QUEUE 64     // a power of two
// The radio's RSSI reads about 15 dB below the true level: every 88MZ tag on every AP (C6, MG21), at the same +10 dBm on both
// ends, while the APs agree within 3 dB with ZBS243 and nRF52811 tags (30 Dec 2026: -58 here vs -42 at the AP, -90 vs -76)
#define RSSI_OFFSET 15

extern uint8_t Zigbee_tx_buffer(uint8_t *tx_buffer, int len);
extern void Zigbee_RX_disable(void);

uint32_t netCtr;
uint32_t netRxCount, netRxDropped, netRxBad;

static struct {
    uint8_t len, rssi, data[126];
} mQ[QUEUE];
static volatile uint32_t mHead, mTail;  // written by the interrupt / by the reader

static uint8_t mTx[132] __attribute__((aligned(4)));
static uint8_t mTxLen, mSeq;

uint32_t netRxFcs;

// The radio also delivers frames with a wrong checksum. CRC-16 (reflected 0x1021), four bits at a time
static bool fcsOk(const uint8_t *f, int len) {
    static const uint16_t t[16] = {0x0000, 0x1081, 0x2102, 0x3183, 0x4204, 0x5285, 0x6306, 0x7387, 0x8408, 0x9489, 0xA50A, 0xB58B, 0xC60C, 0xD68D, 0xE70E, 0xF78F};
    uint16_t c = 0;
    for (int i = 0; i < len; i++) {
        c = c >> 4 ^ t[(c ^ f[i]) & 15];
        c = c >> 4 ^ t[(c ^ f[i] >> 4) & 15];
    }
    return c == rd16(f + len);
}

// Radio interrupt: keep what is addressed to us on our network. A burst arrives faster than flash can be written.
void radioRxHook(const uint8_t *f, int len, uint8_t rssi) {
    len -= 2;  // FCS
    if (len < HDR + 1 || len > 125 || (f[0] & ~0x20) != 0x41 || f[1] != 0xCC || rd16(f + 3) != OEPL2_PAN || memcmp(f + 5, mSelfMac, 8)) return;
    if (!fcsOk(f, len)) {
        netRxFcs++;
        return;
    }
    if (mHead - mTail >= QUEUE) {
        netRxDropped++;
        return;
    }
    mQ[mHead % QUEUE].len = len;
    mQ[mHead % QUEUE].rssi = rssi;
    memcpy(mQ[mHead % QUEUE].data, f, len);
    netRxCount++;
    mHead++;
}

void netFlush(void) { mTail = mHead; }

// radioShutdown() clears three registers; without putting them back, the next RF_init() hangs until the watchdog bites
static uint32_t mSaved[3];
static bool mOff;
#define RF0 (*(volatile uint32_t *)0x4C000000)
#define RF1 (*(volatile uint32_t *)0x4C010000)
#define RF2 (*(volatile uint32_t *)0x4C010004)

void netRadioOn(uint8_t channel) {
    if (mOff) {
        RF0 = mSaved[0];
        RF1 = mSaved[1];
        RF2 = mSaved[2];
        mOff = false;
    }
    radioPan = OEPL2_PAN;
    netFlush();
    radioSetChannel(channel);
}

void netRadioOff(void) {
    if (mOff) return;
    Zigbee_RX_disable();
    mSaved[0] = RF0;
    mSaved[1] = RF1;
    mSaved[2] = RF2;
    radioShutdown();
    mOff = true;
}

static uint8_t header(const uint8_t *dst) {
    uint8_t *p = mTx;
    p[0] = 0x41;
    p[1] = dst ? 0xCC : 0xC8;
    p[2] = ++mSeq;
    wr16(p + 3, OEPL2_PAN);
    if (dst) memcpy(p + 5, dst, 8);
    else wr16(p + 5, 0xFFFF);
    p += dst ? 13 : 7;
    memcpy(p, mSelfMac, 8);
    return p + 8 - mTx;
}

static bool send(void) { return Zigbee_tx_buffer(mTx, mTxLen) == 0; }

static uint32_t nextCtr(void) {
    uint32_t c = netCtr++;
    if (!(uint16_t)netCtr) {
        netCtr = (uint32_t)storeNextEpoch() << 16;
        if (!netCtr) NVIC_SystemReset();  // the cold start sorts it out; nothing goes out before that
    }
    return c;
}

bool netSendJoinReq(uint8_t hwType, uint16_t fw, uint16_t w, uint16_t h, uint8_t colors, uint8_t rejects) {
    uint8_t n = header(0), *p = mTx + n;
    p[0] = MSG_JOIN_REQ;
    p[1] = 2;  // protocol version
    p[2] = hwType;
    wr16(p + 3, fw);
    wr16(p + 5, w);
    wr16(p + 7, h);
    p[9] = colors;
    p[10] = 1;
    p[11] = rejects;
    mTxLen = n + 12;
    return send();
}

uint32_t netSendDiscover(void) {
    uint8_t n = header(0), *p = mTx + n;
    uint32_t c = nextCtr();
    p[0] = MSG_DISCOVER;
    wr32(p + 1, c);
    p[5] = 0;
    mTxLen = n + 6;
    send();
    return c;
}

static void makeNonce(uint8_t *n, const uint8_t *src, uint32_t ctr, uint8_t keyId) {
    memcpy(n, src, 8);
    wr32(n + 8, ctr);
    n[12] = keyId;
}

uint32_t netSeal(uint8_t type, const uint8_t *dst, const uint8_t *key, uint8_t keyId, const uint8_t *body, uint8_t len, uint8_t *ackToken) {
    uint8_t nonce[13], n = header(dst);
    uint32_t c = nextCtr();
    mTx[n] = type;
    wr32(mTx + n + 1, c);
    makeNonce(nonce, mSelfMac, c, keyId);
    ccmEncrypt(key, nonce, mTx, n + 5, body, len, mTx + n + 5);
    mTxLen = n + 5 + len + CCM_MIC_LEN;
    if (ackToken) ccmS0Tail(key, nonce, ackToken);
    return c;
}

bool netSendSealed(void) { return send(); }

bool netNext(struct Frame *f) {
    uint32_t t = mTail % QUEUE;
    if (mTail == mHead) return false;
    f->rawLen = mQ[t].len;
    int r = RSSI_OFFSET - (mQ[t].rssi & 0x7F);
    f->rssi = r > 0 ? 0 : r;
    memcpy(f->raw, mQ[t].data, f->rawLen);
    mTail++;
    memcpy(f->src, f->raw + 13, 8);
    f->type = f->raw[HDR];
    f->len = 0;
    if (f->type < 0x40) {
        f->len = f->rawLen - HDR - 1;
        memcpy(f->body, f->raw + HDR + 1, f->len);
    }
    return true;
}

bool netReceive(struct Frame *f, uint32_t ms) {
    uint64_t t = timerGet();
    do {
        if (netNext(f)) return true;
    } while (timerGet() - t < (uint64_t)ms * TIMER_TICKS_PER_MSEC);
    return false;
}

bool netOpen(struct Frame *f, const uint8_t *key, uint8_t keyId) {
    uint8_t nonce[13];
    if (f->rawLen < SEC_HDR + CCM_MIC_LEN) return false;
    f->len = f->rawLen - SEC_HDR - CCM_MIC_LEN;
    makeNonce(nonce, f->src, rd32(f->raw + HDR + 1), keyId);
    // An ACK-requested frame that the AP repeats has the same bytes, so the header can be used as received
    if (ccmDecrypt(key, nonce, f->raw, SEC_HDR, f->raw + SEC_HDR, f->len, f->body)) return true;
    f->len = 0;
    netRxBad++;
    return false;
}
