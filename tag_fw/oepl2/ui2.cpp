// The tag's own screens and drawing of received images. Uses the shared drawing library and the file system behind the firmware.
#include <stdlib.h>
#include <string.h>

#include "../epd_interface.h"
#include "../drawing.h"
#include "../compression.h"
#include "../oepl_fs.h"
#include "../settings.h"
extern "C" {
#include "../mz100/mz100_flash.h"
#include "../mz100/mz100_wdt.h"
#include "../mz100/printf.h"
#include "../mz100/timer.h"
#include "../../common/eeprom_struct.h"
#include "net.h"
extern volatile uint32_t gSleepRtcCounter;  // how long the display was busy, ms (gpio.c)
extern uint32_t __etext, __data_start__, __data_end__;
}
#include "app.h"
#include "flashmap.h"

#define FONT_L (char *)"font/FreeSansBold24pt7b"
#define FONT_M (char *)"font/FreeSansBold18pt7b"
#define FONT_S (char *)"font/FreeSans9pt7b"
#define ICON_W 48
#define NORF_H 42
#define BATT_H 26

static int W, H;
static bool big;

void uiInit(void) {
    W = tagProfile.xRes;
    H = tagProfile.yRes;
    big = W >= 600;
    // The file system sits right behind the code in flash: no need to search for it
    if (!fsEntry) {
        char m[11];
        uint32_t at = FLASH_FW + FLASH_FW_HDR + ((uint32_t)&__etext & 0xFFFFFF) - 0x100000 + ((uint32_t)&__data_end__ - (uint32_t)&__data_start__);
        flashRead(at, m, sizeof(m));
        if (m[0] == '-' && !memcmp(m + 1, "--OEPL_FS!", 10)) fsEntry = at;  // (never the whole marker as text: it would be found in the code)
    }
    fs->init();
}

static void icon(int x, int y, int h, const char *name) {
    drawMask(x, y, ICON_W, h, COLOR_BLACK);
    drawMask(x, y, ICON_W, h, COLOR_RED);
    addCompressedFSImage(x, y, rotation::ROTATE_0, (char *)name);
}

void addOverlay() {
    if (S.noSignal) icon(W - ICON_W - 5, 8, NORF_H, "norf.bin.z");
    if (S.lowBatt) icon(W - ICON_W - 5, H - BATT_H - 7, BATT_H, "lowbat.bin.z");
}

// Refresh with everything on the draw list. A display that keeps failing is left alone until a new image arrives.
static bool show(uint8_t lut) {
    uint64_t t = timerGet();
    bool ok;
    selectLUT(lut);
    drawNoWait();
    uint32_t render = (timerGet() - t) / TIMER_TICKS_PER_MSEC;
    epdWaitRdy();
    uint32_t busy = gSleepRtcCounter;
    epdEnterSleep();
    ok = busy > 700 && busy < 44000;  // a refresh takes 1.6 to 31 s; 45 s is the driver's limit
    printf("ui: data %lu ms, refresh %lu ms%s\n", render, busy, ok ? "" : " FAILED");
    S.epdFault = ok ? 0 : busy <= 700 ? 0x01 : 0x02;
    S.epdFails = ok ? 0 : S.epdFails + 1;
    if (S.epdFails >= 3) S.epdOff = true;
    return ok;
}

static bool begin(void) {
#ifdef NO_DRAW  // tests of everything but the display
    printf("ui: (not drawn)\n");
    return false;
#endif
    if (S.epdOff) return false;
    WDT_RestartCounter();
    epdSetup();
    return true;
}

static void macText(char *out, const uint8_t *mac, bool colons) {
    static const char hex[] = "0123456789ABCDEF";
    for (int i = 7; i >= 0; i--) {
        *out++ = hex[mac[i] >> 4];
        *out++ = hex[mac[i] & 15];
        if (colons && i) *out++ = ':';
    }
    *out = 0;
}

static void footer(void) {
    char m[24];
    macText(m, mSelfMac, true);
    fontrender fr(FONT_S);
    fr.epdPrintf(10, H - 22, 0, rotation::ROTATE_0, "MAC %s", m);
    fr.epdPrintf(W - 18, big ? 280 : 180, 0, rotation::ROTATE_270, "v%04X", FW_VERSION2);
}

static const char *model(void) {
    static char s[24];
    sprintf(s, "M2 %s\" %s", big ? "7.5" : "4.2", tagProfile.bpp == 2 ? "BWR" : "BW");
    return s;
}

// The QR code holds the MAC and the pairing code: "OEPL2:0000021ECA8C743F:ABCD-EFGH-IJKM-NPQR (upper case: a smaller code)"
bool uiShowPairing(void) {
    char c[20], up[20], m[24];
    int n = 0;
    if (!begin()) return false;
    for (int i = 0; i < CODE_LEN; i++) {
        if (i && !(i & 3)) c[n++] = '-';
        c[n++] = S.code[i];
    }
    c[n] = 0;
    for (int i = 0; i <= n; i++) up[i] = c[i] >= 'a' && c[i] <= 'z' ? c[i] - 32 : c[i];
    macText(m, mSelfMac, false);
    fontrender fr(FONT_L);
    fr.epdPrintf(5, 5, 0, rotation::ROTATE_0, "OpenEPaperLink");
    if (big) {
        addCompressedFSImage(W - 365 - 20, 62, rotation::ROTATE_0, (char *)"tbird2.bin.z");
        addQR(40, 124, 2, 6, "OEPL2:%s:%s", m, up);
        fr.epdPrintf(20, 304, 1, rotation::ROTATE_0, "%s", c);
        fr.setFont(FONT_M);
        fr.epdPrintf(15, 62, 0, rotation::ROTATE_0, "%s", model());
        fr.setFont(FONT_S);
        fr.epdPrintf(20, 282, 0, rotation::ROTATE_0, "Pairing code: scan it, or type it in the web page");
    } else {
        fr.setFont(FONT_M);
        fr.epdPrintf(5, 56, 0, rotation::ROTATE_0, "%s", model());
        addQR(130, 90, 2, 5, "OEPL2:%s:%s", m, up);
        fr.epdPrintf(8, 232, 1, rotation::ROTATE_0, "%s", c);
    }
    footer();
    addOverlay();
    return show(0);
}

bool uiShowPaired(void) {
    char m[24];
    if (!begin()) return false;
    macText(m, S.ap, true);
    fontrender fr(FONT_L);
    fr.epdPrintf(5, 5, 0, rotation::ROTATE_0, "Paired!");
    fr.setFont(big ? FONT_M : FONT_S);
    int y = big ? 75 : 64, d = big ? 40 : 26;
    fr.epdPrintf(20, y, 1, rotation::ROTATE_0, "Waiting for an image");
    if (S.haveAp) {
        fr.epdPrintf(20, y + d, 0, rotation::ROTATE_0, "Access point %s", m);
        fr.epdPrintf(20, y + 2 * d, 0, rotation::ROTATE_0, "Channel %d, signal %d dBm", S.channel, S.apScore);
    }
    fr.epdPrintf(20, y + 3 * d, 0, rotation::ROTATE_0, "Battery %d.%02d V, %d C", S.battery / 1000, S.battery % 1000 / 10, S.temp);
    footer();
    addOverlay();
    return show(0);
}

bool uiShowUpdating(void) {
    if (!begin()) return false;
    fontrender fr(FONT_L);
    fr.epdPrintf(5, 5, 0, rotation::ROTATE_0, "Updating...");
    if (big) {
        fr.setFont(FONT_M);
        fr.epdPrintf(20, 75, 1, rotation::ROTATE_0, "This shouldn't take too long!");
        addCompressedFSImage((640 - 551) / 2, 384 - 198, rotation::ROTATE_0, (char *)"jet.bin.z");
    }
    return show(2);  // black and white only: 1.6 s
}

// Long-term sleep: white, with the text and the icons at another place every week, so nothing burns in
bool uiShowSleeping(void) {
    static const uint8_t px[8] = {0, 70, 100, 30, 85, 15, 55, 45}, py[8] = {0, 60, 15, 100, 85, 45, 30, 75};
    int i = S.week & 7, bw = big ? 430 : 330, bh = big ? 150 : 120, x, y;
    char m[24];
    if (!begin()) return false;
    macText(m, mSelfMac, true);
    x = 8 + (W - bw - 16) * px[i] / 100;
    y = 8 + (H - bh - 16) * py[i] / 100;
    S.noSignal = true;
    icon(x, y, NORF_H, "norf.bin.z");
    if (S.lowBatt) icon(x + ICON_W + 16, y + (NORF_H - BATT_H) / 2, BATT_H, "lowbat.bin.z");
    fontrender fr(FONT_L);
    fr.epdPrintf(x, y + 52, 0, rotation::ROTATE_0, "Sleeping");
    fr.setFont(big ? FONT_M : FONT_S);
    fr.epdPrintf(x, y + 98, 0, rotation::ROTATE_0, "Reboot the tag to continue");
    fr.setFont(FONT_S);
    fr.epdPrintf(x, y + (big ? 134 : 122), 0, rotation::ROTATE_0, "MAC %s", m);
    return show(0);
}

bool uiShowDiag(void) {
    char m[24], a[24];
    if (!begin()) return false;
    macText(m, mSelfMac, true);
    macText(a, S.ap, true);
    fontrender fr(FONT_L);
    fr.epdPrintf(5, 5, 0, rotation::ROTATE_0, "Diagnostics");
    fr.setFont(big ? FONT_M : FONT_S);
    int y = big ? 64 : 58, d = big ? 34 : 24;
    fr.epdPrintf(10, y, 0, rotation::ROTATE_0, "%s, firmware %04X", model(), FW_VERSION2);
    fr.epdPrintf(10, y + d, 0, rotation::ROTATE_0, "%s", m);
    fr.epdPrintf(10, y + 2 * d, 0, rotation::ROTATE_0, "Battery %d.%02d V, %d C", S.battery / 1000, S.battery % 1000 / 10, S.temp);
    if (S.haveAp) {
        fr.epdPrintf(10, y + 3 * d, 0, rotation::ROTATE_0, "AP %s", a);
        fr.epdPrintf(10, y + 4 * d, 0, rotation::ROTATE_0, "Channel %d, we hear %d, it hears %d dBm", S.channel, S.rssi, S.apRssi);
    } else
        fr.epdPrintf(10, y + 3 * d, 1, rotation::ROTATE_0, "%s", S.paired ? "No access point in range" : "Not paired");
    fr.epdPrintf(10, y + 5 * d, 0, rotation::ROTATE_0, "Check-in every %d s, image %lu", S.interval, imageRec.id);
    return show(2);
}

static bool addZlibImage(uint32_t addr) {
    drawItem *di = new drawItem;
    decompress **dec = (decompress **)calloc(sizeof(decompress *), 2);
    di->type = drawItem::drawType::DRAW_COMPRESSED;
    di->cleanUp = true;
    di->addItem((uint8_t *)dec, W, H);
    // one stream per colour plane, so neither has to go back
    for (int i = 0; i < tagProfile.bpp; i++) {
        dec[i] = new decompress;
        if (!dec[i]->openFromFlash(addr, imageRec.size)) {
            delete di;
            return false;
        }
    }
    di->imageHeaderOffset = 0;
    di->xpos = di->ypos = 0;
    di->direction = false;
    di->color = tagProfile.bpp == 2 ? 2 : 0;
    di->checkBounds();
    di->addToList();
    return true;
}

bool uiDrawImage(void) {
    uint32_t at = imageAddr();
    if (!imageRec.id || !begin()) return false;
    if (imageRec.type == DT_ZLIB) {
        if (!addZlibImage(at + sizeof(struct EepromImageHeader))) {
            printf("ui: image %lu does not unpack\n", imageRec.id);
            epdEnterSleep();
            S.epdFault = 0x80;
            return false;
        }
    } else
        drawAddImage(at);
    addOverlay();
    return show(0);
}
