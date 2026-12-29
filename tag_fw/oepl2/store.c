#include "store.h"

#include <string.h>

#include "../mz100/mz100_flash.h"
#include "../mz100/mz100_wdt.h"
#include "../mz100/printf.h"
#include "flashmap.h"

#define SEC 0x1000
#define MAGIC 0x5632504F  // "OP2V"
#define FIRST 16          // sector header: magic, sequence, ~sequence
#define EPOCH_SKIP 1024   // more than two sectors can hold, so more than damage can hide

struct Rec {
    uint8_t type, len;
    uint16_t crc;
};

static uint32_t mBase, mSeq, mEnd;  // active sector, its sequence number, first free offset
static bool mDirty;                 // a record was cut off by a power loss: move to the other sector before appending
static bool mDamaged;               // newer records may have been lost: the epoch found can be too old
static uint16_t mAt[KV_TYPES];      // offset of the latest record of each type

void flashRead(uint32_t addr, void *buf, uint32_t len) { FLASH_Read(FLASH_FAST_READ_QUAD_OUT, addr, (uint8_t *)buf, len); }

bool flashErase(uint32_t addr, uint32_t len) {
    uint8_t b[64];
    for (; len; addr += SEC, len = len > SEC ? len - SEC : 0) {
        bool clean = true;
        for (uint32_t o = 0; o < SEC && clean; o += sizeof(b)) {
            flashRead(addr + o, b, sizeof(b));
            for (uint32_t i = 0; i < sizeof(b); i++) clean &= b[i] == 0xFF;
        }
        WDT_RestartCounter();
        if (!clean) FLASH_SectorErase(addr / SEC);
    }
    return true;
}

bool flashWrite(uint32_t addr, const void *buf, uint32_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    uint8_t chk[64];
    FLASH_Write(FLASH_PROGRAM_NORMAL, addr, (uint8_t *)p, len);
    while (len) {
        uint32_t n = len < sizeof(chk) ? len : sizeof(chk);
        flashRead(addr, chk, n);
        if (memcmp(chk, p, n)) return false;
        addr += n;
        p += n;
        len -= n;
    }
    return true;
}

static uint16_t crc16(uint16_t c, const uint8_t *p, uint32_t n) {
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (c << 1) ^ 0x1021 : c << 1;
    }
    return c;
}

static uint16_t recCrc(const struct Rec *r, const uint8_t *data) {
    uint8_t h[2] = {r->type, r->len};
    return crc16(crc16(0xFFFF, h, 2), data, r->len);
}

static uint32_t recSize(uint32_t len) { return sizeof(struct Rec) + ((len + 3) & ~3u); }

static bool sectorSeq(uint32_t base, uint32_t *seq) {
    uint32_t h[3];
    flashRead(base, h, sizeof(h));
    *seq = h[1];
    return h[0] == MAGIC && h[1] == ~h[2];
}

static void scan(void) {
    struct Rec r;
    uint8_t d[KV_MAX];
    memset(mAt, 0, sizeof(mAt));
    mDirty = false;
    for (mEnd = FIRST; mEnd + sizeof(r) <= SEC; mEnd += recSize(r.len)) {
        flashRead(mBase + mEnd, &r, sizeof(r));
        if (r.type == 0xFF && r.len == 0xFF && r.crc == 0xFFFF) return;
        if (r.len <= KV_MAX && mEnd + recSize(r.len) <= SEC) {
            flashRead(mBase + mEnd, d, sizeof(r));  // (keeps the reads short and aligned)
            if (r.len) flashRead(mBase + mEnd + sizeof(r), d, r.len);
            if (r.type && r.type < KV_TYPES && recCrc(&r, d) == r.crc) {
                mAt[r.type] = r.len ? mEnd : 0;
                continue;
            }
        }
        mDirty = true;
        return;
    }
}

static bool format(uint32_t base, uint32_t seq) {
    uint32_t h[3] = {MAGIC, seq, ~seq};
    return flashWrite(base, h, sizeof(h));
}

void kvInit(void) {
    uint32_t a, b;
    bool okA = sectorSeq(FLASH_KV_A, &a), okB = sectorSeq(FLASH_KV_B, &b);
    if (!okA && !okB) {
        flashErase(FLASH_KV_A, SEC);
        format(FLASH_KV_A, 1);
        a = 1;
        okA = true;
    }
    mBase = okA && (!okB || (int32_t)(a - b) > 0) ? FLASH_KV_A : FLASH_KV_B;
    mSeq = mBase == FLASH_KV_A ? a : b;
    scan();
    mDamaged = mDirty;
    if (!okA || !okB) {  // a sector without a header should be blank: else it was being written, or it was the newer one
        uint32_t w[16], other = mBase == FLASH_KV_A ? FLASH_KV_B : FLASH_KV_A;
        for (uint32_t o = 0; o < SEC; o += sizeof(w)) {
            flashRead(other + o, w, sizeof(w));
            for (uint32_t i = 0; i < 16; i++) mDamaged |= w[i] != 0xFFFFFFFF;
        }
    }
}

int kvGet(uint8_t type, void *buf, uint32_t len) {
    struct Rec r;
    if (!mAt[type]) return 0;
    flashRead(mBase + mAt[type], &r, sizeof(r));
    memset(buf, 0, len);
    flashRead(mBase + mAt[type] + sizeof(r), buf, r.len < len ? r.len : len);
    return r.len;
}

static bool append(uint32_t base, uint32_t off, uint8_t type, const void *buf, uint32_t len) {
    uint8_t b[sizeof(struct Rec) + KV_MAX];
    struct Rec r = {type, (uint8_t)len, 0};
    memset(b, 0, sizeof(b));
    if (len) memcpy(b + sizeof(r), buf, len);
    r.crc = recCrc(&r, b + sizeof(r));
    memcpy(b, &r, sizeof(r));
    return flashWrite(base + off, b, recSize(len));
}

// everything but `skip` to the other sector; its header comes last, so until then the old sector stays the valid one
static bool compact(uint8_t skip, const void *buf, uint32_t len) {
    uint32_t to = mBase == FLASH_KV_A ? FLASH_KV_B : FLASH_KV_A, off = FIRST;
    uint8_t d[KV_MAX];
    flashErase(to, SEC);
    for (uint8_t t = 1; t < KV_TYPES; t++) {
        uint32_t n = t == skip ? len : (uint32_t)kvGet(t, d, sizeof(d));
        if (!n) continue;
        if (!append(to, off, t, t == skip ? buf : d, n)) return false;
        off += recSize(n);
    }
    if (!format(to, mSeq + 1)) return false;
    mBase = to;
    mSeq++;
    scan();
    return true;
}

bool kvPut(uint8_t type, const void *buf, uint32_t len) {
    uint8_t d[KV_MAX];
    if (len > KV_MAX || !type || type >= KV_TYPES) return false;
    if ((uint32_t)kvGet(type, d, sizeof(d)) == len && (!len || !memcmp(d, buf, len))) return true;
    if (!mDirty && mEnd + recSize(len) <= SEC && append(mBase, mEnd, type, buf, len)) {
        mAt[type] = len ? mEnd : 0;
        mEnd += recSize(len);
        return true;
    }
    for (int i = 0; i < 3; i++)
        if (compact(type, buf, len)) return true;
    printf("store: writing record %d failed\n", type);
    return false;
}

// A message counter must never come back under the same key: that would repeat a nonce. So 0 (send nothing) when the new epoch
// is not surely in flash, when the 65535 are used up, and when there is a key or a pairing code but no epoch any more.
uint16_t storeNextEpoch(void) {
    uint16_t e = 0, now = 0;
    if (kvGet(KV_EPOCH, &e, 2) != 2 && (mAt[KV_KEY] || mAt[KV_CODE])) return 0;
    uint32_t next = e + 1u + (mDamaged ? EPOCH_SKIP : 0);
    if (next > 0xFFFF) return 0;
    e = next;
    if (mDamaged) {  // into a fresh sector, or every start would skip again
        if (!compact(KV_EPOCH, &e, 2)) return 0;
        mDamaged = false;
    } else if (!kvPut(KV_EPOCH, &e, 2)) return 0;
    return kvGet(KV_EPOCH, &now, 2) == 2 && now == e ? e : 0;
}

bool storeEpochGone(void) {
    uint16_t e = 0;
    if (kvGet(KV_EPOCH, &e, 2) != 2) return mAt[KV_KEY] || mAt[KV_CODE];
    return e + 1u + (mDamaged ? EPOCH_SKIP : 0) > 0xFFFF;
}

// Key and code first: a power loss halfway must not leave them with a new count
bool storeForgetKeys(void) {
    return kvPut(KV_KEY, 0, 0) && kvPut(KV_CODE, 0, 0) && kvPut(KV_EPOCH, 0, 0) && compact(KV_EPOCH, 0, 0);
}
