// The identify packet: what this tag is and can do (PROTOCOL.md "Identify")
#include <string.h>
extern "C" {
#include "../mz100/printf.h"
#include "net.h"
}
#include "../epd_interface.h"
#include "../tagprofile_struct.h"
#include "app.h"

extern struct tagHardwareProfile tagProfile;

#define PART 80
static uint8_t mBlob[255];  // what does not fit is left out: check the size in the log after adding something
static uint8_t mLen;

static void tlv(uint8_t type, uint8_t len, const void *v) {
    if (mLen + 2 + len > (int)sizeof(mBlob)) return;
    mBlob[mLen++] = type;
    mBlob[mLen++] = len;
    memcpy(mBlob + mLen, v, len);
    mLen += len;
}

static void build(void) {
    static const char ota[] = "oepl2-88mz100-" BUILD_NAME, name[] = BUILD_NAME;
    uint8_t b[24];
    mLen = 0;
    tlv(0x01, 1, &tagProfile.OEPLType);
    wr16(b, FW_VERSION2);
    tlv(0x02, 2, b);
    wr16(b, tagProfile.xRes);
    wr16(b + 2, tagProfile.yRes);
    tlv(0x03, 4, b);
    uint8_t layout[4] = {0, 0, tagProfile.bpp, 1};  // not turned, MSB first, planes, 1 = ink
    tlv(0x04, 4, layout);
    static const uint8_t bwr[10] = {3, 255, 255, 255, 0, 0, 0, 255, 0, 0};
    static const uint8_t bw[7] = {2, 255, 255, 255, 0, 0, 0};
    if (tagProfile.bpp == 2) tlv(0x05, 10, bwr);
    else tlv(0x05, 7, bw);
    uint8_t formats[3] = {(uint8_t)(tagProfile.bpp == 2 ? 0x0B : 0x09), 0, 13};  // raw 1 bpp, raw 2 bpp, zlib with a window of at most 8 KB
    tlv(0x06, 3, formats);
    uint8_t transfer[5] = {12, 88, 60, 0, 64};  // max block shift, max part, burst, min gap, receive buffers
    tlv(0x07, 5, transfer);
    tlv(0x08, sizeof(ota) - 1, ota);
    tlv(0x09, sizeof(OTA_URL) - 1, OTA_URL);
    wr16(b, 1 << 4 | 1 << 5 | 1 << 6 | 1 << 8 | 1 << 9 | 1 << 11 | 1 << 13 | (S.nfcAddr ? 1 << 1 | 1 << 7 : 0));  // temperature, battery voltage, REDRAW, MEASURE, STORAGE and DIAG commands, NFC chip and content
    tlv(0x0A, 2, b);
    tlv(0x0B, sizeof(name) - 1, name);
    {  // TLV 16 NAME: the most it keeps, its name (encrypted, as all of identify)
        uint8_t nm[21] = {20};
        memcpy(nm + 1, S.name, strlen(S.name));
        tlv(0x16, 1 + strlen(S.name), nm);
    }
    wr32(b, 0x80000);
    tlv(0x0C, 4, b);
    uint8_t n, modes[2 + 9 * 8];
    const struct refreshMode *m = epdRefreshModes(&n);
    if (n > 1) {
        modes[0] = 3;  // REDRAW takes options too; several modes in one go
        modes[1] = 9;
        for (int i = 0; i < n && i < 8; i++, m++) {
            uint8_t *e = modes + 2 + 9 * i;
            e[0] = m->id;
            wr16(e + 1, m->caps);
            e[3] = m->inks;
            wr16(e + 4, m->time);
            e[6] = m->maxRow;
            e[7] = m->tMin;
            e[8] = m->tMax;
        }
        tlv(0x0F, 2 + 9 * n, modes);
    }
    if (S.nfcAddr) {
        b[0] = S.nfcAddr;
        b[1] = 2;  // bit-banged
        nfcReadId(b + 2);
        tlv(0x0D, 18, b);
    }
}

// Round 1 sends every part; each later round sends the parts the AP's ASSOC_ACK did not list, plus the last part when no ASSOC_ACK came
// (the AP answers after the last part, or when a part completes its set). Any ASSOC_ACK echoing a counter of this identify counts, and
// the masks add up. The AP keeps a set it could not complete: when the first part was lost, the next round's first part completes that
// old set and is acknowledged with its own counter, while the last part, sent with it, starts a new set the AP reports as incomplete.
// Taking only the echo of the last part (fw <= 0111) never saw that acknowledgement: the identify loop (ZBS243 fw 0021, oepl2net f975b18)
bool identSend(void) {
    struct Frame f;
    uint8_t body[2 + PART], have = 0, all, total;
    bool acked = false;
    build();
    total = (mLen + PART - 1) / PART;
    all = (1 << total) - 1;
    netRadioOn(S.channel);
    uint32_t first = netCtr, ctr = netCtr;  // every part of this identify carries a counter from here on
    int round;
    for (round = 0; round < 3 && have != all; round++) {
        for (int i = 0; i < total; i++) {
            uint8_t n = i == total - 1 ? mLen - i * PART : PART;
            if ((have & (1 << i)) && (acked || i != total - 1)) continue;
#ifdef IDENT_DROP0  // test build: the first part of every identify "lost" in its first round
            if (!round && !i) continue;
#endif
            body[0] = i;
            body[1] = total;
            memcpy(body + 2, mBlob + i * PART, n);
            ctr = netSeal(MSG_ASSOC, S.ap, S.ka, KEYID_TAG, body, 2 + n, 0);
            netSendSealed();
        }
        acked = false;
        while (have != all && netReceive(&f, 40)) {
            if (f.type != MSG_ASSOC_ACK || !netOpen(&f, S.ka, KEYID_TAG) || f.len < 5) continue;
            uint32_t echo = rd32(f.body);
            if (echo < first || echo > ctr) continue;  // not about this identify
            have |= f.body[4];
            acked = true;
        }
    }
    netRadioOff();
    printf("ident: %d bytes, %s in %d rounds\n", mLen, have == all ? "acknowledged" : "NOT acknowledged", round);
    return have == all;
}
