// Image transfer into flash (PROTOCOL.md "Image transfer")
#include <stdlib.h>
#include <string.h>
extern "C" {
#include "../mz100/mz100_wdt.h"
#include "../mz100/printf.h"
#include "../mz100/timer.h"
#include "crypto.h"
#include "kdf.h"
#include "net.h"
extern uint32_t aesStalls;
}
#include "../tagprofile_struct.h"
#include "../../common/eeprom_struct.h"
#include "app.h"
#include "flashmap.h"

extern struct tagHardwareProfile tagProfile;

struct ImageRec imageRec;
struct XferStats xfer;
uint8_t xferShift, xferGapQ, xferBurst, xferPart, xferAck = 1;

#define HDR sizeof(struct EepromImageHeader)

static uint32_t slotAddr(uint8_t slot) { return slot ? FLASH_IMG_ALT : FLASH_IMG; }
uint32_t imageAddr(void) { return slotAddr(imageRec.slot); }

void imageInit(void) {
    if (!kvGet(KV_IMAGE, &imageRec, sizeof(imageRec))) memset(&imageRec, 0, sizeof(imageRec));
}


void imageKeepForOta(void) {
    uint8_t *b;
    if (!imageRec.id || !imageRec.slot) return;
    b = (uint8_t *)malloc(1024);
    if (!b) return;
    flashErase(FLASH_IMG, FLASH_IMG_SIZE);
    for (uint32_t o = 0; o < HDR + imageRec.size; o += 1024) {
        flashRead(FLASH_IMG_ALT + o, b, 1024);
        flashWrite(FLASH_IMG + o, b, 1024);
    }
    free(b);
    imageRec.slot = 0;
    kvPut(KV_IMAGE, &imageRec, sizeof(imageRec));
}

// CBC-MAC over B0 | data; `mac` gets the first 8 bytes
static void blockMac(const uint8_t *kmac, uint32_t id, uint16_t block, const uint8_t *d, uint32_t len, uint8_t *mac) {
    uint8_t x[16];
    wr32(x, id);
    wr16(x + 4, block);
    wr16(x + 6, len);
    memcpy(x + 8, "OP2BLKMC", 8);
    aesBlock(kmac, x);
    for (uint32_t o = 0; o < len; o += 16) {
        for (uint32_t i = 0; i < 16 && o + i < len; i++) x[i] ^= d[o + i];
        aesBlock(kmac, x);
    }
    memcpy(mac, x, 8);
}

struct Xfer {
    const struct ImageReq *r;
    bool auth;
    uint8_t shift, part, burst;
    uint16_t block;
    uint32_t len, firstCtr;
    uint64_t want, all;
    uint16_t waitMs;
    bool haveMac;
    uint8_t mac[8], kmac[16];
    uint8_t *buf;
};

static void request(struct Xfer *x) {
    uint8_t b[19];
    wr32(b, x->r->id);
    wr16(b + 4, x->block);
    b[6] = x->shift;
    b[7] = x->part;
    b[8] = x->burst;
    b[9] = xferGapQ;
    b[10] = xferAck;
    wr32(b + 11, x->want);
    wr32(b + 15, x->want >> 32);
    x->waitMs = 0;
    xfer.requests++;
    WDT_RestartCounter();
    netSeal(MSG_BLOCK_REQ, S.ap, S.ka, KEYID_TAG, b, sizeof(b), 0);
    netSendSealed();
}

// one received frame: 2 when it brought a part we wanted, 1 for a part of this block we have already (the AP is still sending), 0 else
static int take(struct Xfer *x, struct Frame *f) {
    const uint8_t *data;
    uint32_t n, len, part;
    if (memcmp(f->src, S.ap, 8)) return false;
    if (f->type == MSG_BLOCK_WAIT && f->len >= 8 && rd32(f->body) == x->r->id && rd16(f->body + 4) == x->block) {
        x->waitMs = rd16(f->body + 6);  // plain: a forged one only makes us listen a little longer
        if (x->waitMs < 20) x->waitMs = 20;
        if (x->waitMs > 500) x->waitMs = 500;
        return false;
    }
    if (f->type == MSG_PART && !x->auth) {
        if (!netOpen(f, S.ka, KEYID_TAG) || f->len < 8 || rd32(f->body) < x->firstCtr || rd16(f->body + 4) != x->block) return false;
        part = f->body[6];
        data = f->body + 7;
        n = f->len - 7;
    } else if (f->type == MSG_PART_AUTH && x->auth) {
        if (f->len < 16 || rd32(f->body) != x->r->id || rd16(f->body + 4) != x->block) return false;
        if (!x->haveMac) memcpy(x->mac, f->body + 7, 8);  // trusted only once the whole block checks out
        x->haveMac = true;
        part = f->body[6];
        data = f->body + 15;
        n = f->len - 15;
    } else
        return false;
    xfer.parts++;
    if (part >= 64 || !(x->want >> part & 1)) {
        xfer.dups++;
        return 1;
    }
    len = x->len - part * x->part;
    if (len > x->part) len = x->part;
    if (n != len) return false;
    memcpy(x->buf + part * x->part, data, len);
    x->want &= ~(1ull << part);
    return 2;
}

static void collect(struct Xfer *x) {
    struct Frame f;
    uint64_t last = timerGet(), start = last;
    uint32_t win = 40, waits = 0;
    while (x->want && timerGet() - last < (uint64_t)win * TIMER_TICKS_PER_MSEC && timerGet() - start < 4000ull * TIMER_TICKS_PER_MSEC) {
        if (!netNext(&f)) continue;
        int got = take(x, &f);
        if (got) {
            // Parts are coming: this much silence means the burst is over. Repeats count too: an AP that retries parts whose ACK it
            // missed is still busy with this burst and would not hear a new request (MG21, 30 Dec 2026: 12 requests in 0.65 s, all lost)
            last = timerGet();
            win = 25;
            WDT_RestartCounter();  // a burst with many repeats can outlast the 2.1 s watchdog
        } else if (x->waitMs && waits < 8) {
            last = timerGet();  // the AP is fetching the block
            win = x->waitMs;
            WDT_RestartCounter();
            x->waitMs = 0;
            waits++;
            xfer.waits++;
        }
    }
}

static void startBlock(struct Xfer *x, uint32_t block) {
    uint32_t rest = x->r->size - (block << x->shift), n;
    x->block = block;
    x->len = rest > (1u << x->shift) ? 1u << x->shift : rest;
    n = (x->len + x->part - 1) / x->part;
    x->all = n >= 64 ? ~0ull : (1ull << n) - 1;
    x->want = x->all;
    x->haveMac = false;
}

bool imageFetch(const struct ImageReq *r) {
    static struct Xfer x;
    uint32_t dest, max, nblocks, planes = tagProfile.xRes * tagProfile.yRes / 8;
    uint8_t *bufs, *other, *pend = 0;
    uint32_t pendAt = 0, pendLen = 0, block;
    bool fw = r->type == DT_FW, ok = true, asked = false;
    uint64_t t0 = timerGet();
    bool nfc = r->type == DT_NFC;
    if (nfc) max = 2048;
    else if (fw) max = FLASH_STAGE_SIZE - FLASH_FW_HDR;
    else if (r->type == DT_RAW1 || r->type == DT_RAW2 || r->type == DT_ZLIB) max = planes * 2 < FLASH_IMG_SIZE - HDR ? planes * 2 : FLASH_IMG_SIZE - HDR;
    else return false;
    if (!r->size || r->size > max) return false;
    if (fw) imageKeepForOta();
    dest = nfc ? FLASH_AUX : fw ? FLASH_STAGE + FLASH_FW_HDR : slotAddr(!imageRec.slot) + HDR;
    // Parts without MAC-level ACKs. Measured with 61440 bytes: 3.9 s without, 4.3 s with; a lost part only costs a new request.
    // With them, an MG21 AP missed most of our ACKs and sent every part three times, and the radio answering them stalled the AES
    // engine (30 Dec 2026, see crypto.c). Before 0114 they were asked for below -75 dBm, which with the RSSI then 15 dB low was often
    xferAck = 0;
#ifdef XFER_BENCH  // a list of {block shift, part, burst, gap, ack}, one per transfer
    static const uint8_t bench[][5] = {XFER_BENCH};
    static unsigned bn;
    const uint8_t *bb = bench[bn++ % (sizeof(bench) / 5)];
    xferShift = bb[0], xferPart = bb[1], xferBurst = bb[2], xferGapQ = bb[3], xferAck = bb[4];
    printf("bench: shift %d part %d burst %d gap %d ack %d\n", bb[0], bb[1], bb[2], bb[3], bb[4]);
#endif
    memset(&xfer, 0, sizeof(xfer));
    memset(&x, 0, sizeof(x));
    x.r = r;
    x.auth = r->flags & IMG_AUTH_ONLY;
    x.shift = xferShift ? xferShift : 12;
    x.part = xferPart ? xferPart : x.auth ? 88 : 84;
    if (x.shift == 12 && x.part < 64) x.part = 64;  // the mask has 64 bits
    x.burst = xferBurst ? xferBurst : 60;
    x.firstCtr = netCtr;
    if (x.auth) deriveKmac(S.ka, x.kmac);
    bufs = (uint8_t *)malloc(2u << x.shift);
    if (!bufs) return false;
    x.buf = bufs;
    other = bufs + (1u << x.shift);
    flashErase(dest & ~0xFFFu, r->size + (dest & 0xFFF));
    netFlush();
    nblocks = (r->size + (1u << x.shift) - 1) >> x.shift;
    t0 = timerGet();
    for (block = 0; block < nblocks && ok; block++) {
        uint8_t mac[8];
        int attempt;
        WDT_RestartCounter();
        if (!asked) {
            startBlock(&x, block);
            request(&x);
        }
        asked = false;
        if (pend) {  // the previous block goes to flash while this one is arriving
            ok = flashWrite(pendAt, pend, pendLen);
            pend = 0;
        }
        for (attempt = 0; attempt < 12; attempt++) {
            if (attempt) request(&x);
            collect(&x);
            if (x.want) continue;
            if (!x.auth) break;
            blockMac(x.kmac, r->id, block, x.buf, x.len, mac);
            if (x.haveMac && !memcmp(mac, x.mac, 8)) break;
            xfer.badBlocks++;
            x.want = x.all;
            x.haveMac = false;
        }
        if (attempt == 12) {
            printf("img: block %lu failed, missing %08lx%08lx\n", block, (uint32_t)(x.want >> 32), (uint32_t)x.want);
            ok = false;
            break;
        }
        pend = x.buf;
        pendAt = dest + (block << x.shift);
        pendLen = x.len;
        x.buf = other;
        other = pend;
        if (block + 1 < nblocks) {
            startBlock(&x, block + 1);
            request(&x);
            asked = true;
        }
    }
    if (ok && pend) ok = flashWrite(pendAt, pend, pendLen);
    free(bufs);
    xfer.ms = (timerGet() - t0) / TIMER_TICKS_PER_MSEC;
    xfer.bytes = r->size;
    printf("img: %s, %lu bytes (%s, type %02x) in %lu ms = %lu B/s; %lu requests, %lu waits, %lu parts, %lu dups, %lu bad blocks, %lu dropped, %lu checksum errors, %lu AES stalls\n",
           ok ? "ok" : "FAILED", r->size, x.auth ? "authenticated" : "encrypted", r->type, xfer.ms, r->size * 1000 / (xfer.ms ? xfer.ms : 1),
           xfer.requests, xfer.waits, xfer.parts, xfer.dups, xfer.badBlocks, netRxDropped, netRxFcs, aesStalls);
    if (!ok || fw || nfc) return ok;
    struct EepromImageHeader h;
    memset(&h, 0, sizeof(h));
    h.size = r->size;
    h.dataType = r->type;
    h.id = r->id;
    if (!flashWrite(dest - HDR, &h, HDR)) return false;
    imageRec.slot = !imageRec.slot;
    imageRec.id = r->id;
    imageRec.size = r->size;
    imageRec.type = r->type;
    imageRec.covered = !(r->flags & IMG_NO_DRAW);  // until it is drawn: a reset before that must not lose it
    return kvPut(KV_IMAGE, &imageRec, sizeof(imageRec));
}
