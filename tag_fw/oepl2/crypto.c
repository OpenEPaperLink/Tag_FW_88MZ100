#include "crypto.h"

#include <string.h>

#include "../mz100/mz100_clock.h"

#define AESR(o) (*(volatile uint32_t *)(0x45000000 + (o)))
#define CTRL1 AESR(0x00)
#define CTRL2 AESR(0x04)  // bit 0: reset
#define STATUS AESR(0x08)
#define ASTR_LEN AESR(0x0C)
#define MSTR_LEN AESR(0x10)
#define STR_IN AESR(0x14)
#define IV(i) AESR(0x18 + 4 * (i))
#define KEY(i) AESR(0x28 + 4 * (i))  // a 128-bit key goes in KEY4..7, words reversed
#define STR_OUT AESR(0x48)
#define OV(i) AESR(0x4C + 4 * (i))  // the MIC, words reversed
#define ST_DONE 1u
#define ST_OUT_EMPTY (1u << 7)
#define ST_ERR(s) (((s) >> 11) & 7)
#define C_START 1u
#define C_OUT_MSG (1u << 4)
#define C_MIC8 (2u << 12)
#define C_DECRYPT (1u << 15)
#define C_CCM (5u << 16)
#define MAX_STREAM 272

uint32_t aesStalls;  // runs that timed out and were done again
static uint32_t rd(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

void aesInit(void) { CLK_ModuleClkEnable(CLK_AES_CRC); }

// feeds in[] (n bytes, zero-padded to words) and collects up to outn bytes; returns the status
static uint32_t run(uint32_t ctrl, const uint8_t *key, uint32_t alen, uint32_t mlen, const uint8_t *in, uint32_t n, uint8_t *out, uint32_t outn) {
    uint32_t i, got = 0, w, spin = 0;
    for (i = 0; i < 4; i++) KEY(4 + i) = rd(key + 4 * (3 - i));
    ASTR_LEN = alen;
    MSTR_LEN = mlen;
    CTRL1 = ctrl;
    CTRL1 = ctrl | C_START;
    for (i = 0; i < n || got < outn;) {
        if (i < n) {
            uint8_t last[4] = {0, 0, 0, 0};
            memcpy(last, in + i, n - i < 4 ? n - i : 4);
            STR_IN = rd(last);
            i += 4;
            if ((i & 15) && i < n) continue;
        }
        while (!(STATUS & ST_OUT_EMPTY)) {
            w = STR_OUT;
            for (int b = 0; b < 4; b++, w >>= 8)
                if (got < outn) out[got++] = w;
            spin = 0;
        }
        if (i >= n && ++spin > 10000) return 0;
    }
    for (spin = 0; !(STATUS & ST_DONE); spin++)
        if (spin > 10000) return 0;
    return STATUS;
}

// The engine sometimes stalls: on 30 Dec 2026, with an MG21 AP sending parts that asked for an ACK (the radio answers them by itself),
// 3 to 5 runs per 4 KB block MAC timed out, so the MAC came out different at every try and the block was never accepted, and some of our
// frames went out with a bad MIC. A run that times out is done again from the start
#define RETRIES 4

static void reset(void) {
    CTRL2 = 1;
    CTRL2 = 0;
    CTRL1 = 0;
}

void aesBlock(const uint8_t *key, uint8_t *block) {
    uint8_t in[16];
    memcpy(in, block, 16);
    for (int t = 0; t < RETRIES; t++, aesStalls++) {
        reset();
        if (run(C_OUT_MSG, key, 0, 16, in, 16, block, 16)) break;
    }
}

static void setNonce(const uint8_t *nonce) {
    uint8_t iv[16] = {0};
    memcpy(iv, nonce, CCM_NONCE_LEN);
    iv[13] = 2;  // the length field is 2 bytes
    for (int i = 0; i < 4; i++) IV(i) = rd(iv + 4 * i);
}

static void getMic(uint8_t *mic) {
    uint32_t w = OV(3);
    for (int i = 0; i < 4; i++) mic[i] = w >> (8 * i);
    w = OV(2);
    for (int i = 0; i < 4; i++) mic[4 + i] = w >> (8 * i);
}

void ccmEncrypt(const uint8_t *key, const uint8_t *nonce, const uint8_t *aad, uint32_t alen, const uint8_t *data, uint32_t dlen, uint8_t *out) {
    uint8_t s[MAX_STREAM], r[MAX_STREAM];
    memcpy(s, aad, alen);
    memcpy(s + alen, data, dlen);
    for (int t = 0; t < RETRIES; t++, aesStalls++) {
        reset();
        setNonce(nonce);
        if (run(C_OUT_MSG | C_CCM | C_MIC8, key, alen, dlen, s, alen + dlen, r, alen + dlen)) break;
    }
    memcpy(out, r + alen, dlen);
    getMic(out + dlen);
}

bool ccmDecrypt(const uint8_t *key, const uint8_t *nonce, const uint8_t *aad, uint32_t alen, const uint8_t *in, uint32_t dlen, uint8_t *out) {
    uint8_t s[MAX_STREAM + CCM_MIC_LEN], r[MAX_STREAM];
    uint32_t st;
    memcpy(s, aad, alen);
    memcpy(s + alen, in, dlen + CCM_MIC_LEN);
    for (int t = 0; t < RETRIES; t++, aesStalls++) {
        reset();
        setNonce(nonce);
        if ((st = run(C_OUT_MSG | C_CCM | C_MIC8 | C_DECRYPT, key, alen, dlen, s, alen + dlen + CCM_MIC_LEN, r, alen + dlen))) break;
    }
    if (!(st & ST_DONE) || ST_ERR(st)) {
        memset(out, 0, dlen);
        return false;
    }
    memcpy(out, r + alen, dlen);
    return true;
}

void ccmS0Tail(const uint8_t *key, const uint8_t *nonce, uint8_t *out8) {
    uint8_t b[16] = {1};
    memcpy(b + 1, nonce, CCM_NONCE_LEN);
    aesBlock(key, b);
    memcpy(out8, b + 8, 8);
}
