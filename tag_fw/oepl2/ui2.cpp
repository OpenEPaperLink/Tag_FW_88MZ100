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
#ifdef UI_W  // tests: the layout of a smaller screen, in the corner of this one
    W = UI_W, H = UI_H;
#else
    W = tagProfile.xRes;
    H = tagProfile.yRes;
#endif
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

// Text that has to fit: picks the largest of the three fonts that does
class Text : public fontrender {
   public:
    Text(char *font) : fontrender(font) {}
    int width(const char *s) {
        int w = 0;
        while (*s) w += getCharWidth(*s++);
        return w;
    }
};

// returns the x where the text ends
static int put(int x, int y, uint8_t color, int maxW, char *font, const char *s) {
    char *fonts[3] = {FONT_L, FONT_M, FONT_S};
    static const uint8_t drop[3] = {0, 6, 16};  // smaller letters keep about the same middle
    int i = font == FONT_L ? 0 : font == FONT_M ? 1 : 2, first = i;
    WDT_RestartCounter();  // each line loads its font: a screen of many lines (Diagnostics on the 7.5") took > 2.1 s
    for (;; i++) {
        Text t(fonts[i]);
        int w = t.width(s);
        if (w > maxW && i < 2) continue;
        t.epdPrintf(x, y + drop[i] - drop[first], color, rotation::ROTATE_0, "%s", s);
        return x + w;
    }
}

// The icons are unpacked into memory first: a compressed picture on the draw list costs two unpack streams, and an image
// with two icons on it does not fit in RAM that way.
struct Icon {
    uint8_t *plane[2];  // black, red: width, height, pixels
};
static Icon mNoRf, mBatt;

static void loadIcon(Icon *ic, const char *name) {
    struct __attribute__((packed)) {
        uint8_t len;
        uint16_t w, h;
        uint8_t bpp;
    } hd;
    decompress d;
    ic->plane[0] = ic->plane[1] = 0;
    if (!d.openFromFile((char *)name)) return;
    d.getBlock(0, (uint8_t *)&hd, sizeof(hd));
    uint32_t n = (hd.w + 7) / 8 * hd.h;
    for (int p = 0; p < (hd.bpp & 15) && p < 2; p++) {
        ic->plane[p] = (uint8_t *)malloc(4 + n);
        if (!ic->plane[p]) return;
        ((uint16_t *)ic->plane[p])[0] = hd.w;
        ((uint16_t *)ic->plane[p])[1] = hd.h;
        d.getBlock(hd.len + p * n, ic->plane[p] + 4, n);
    }
}

// to be called before an image goes on the draw list
static void loadIcons(void) {
    if (S.noSignal) loadIcon(&mNoRf, "norf.bin.z");
    if (S.lowBatt) loadIcon(&mBatt, "lowbat.bin.z");
}

static void icon(int x, int y, int h, Icon *ic) {
    drawMask(x, y, ICON_W, h, COLOR_BLACK);
    drawMask(x, y, ICON_W, h, COLOR_RED);
    for (int p = 0; p < 2; p++) {
        if (!ic->plane[p]) continue;
        addBufferedImage(x, y, p ? COLOR_RED : COLOR_BLACK, rotation::ROTATE_0, ic->plane[p], DRAW_NORMAL);
        free(ic->plane[p]);
        ic->plane[p] = 0;
    }
}

void addOverlay() {
    if (S.noSignal) icon(W - ICON_W - 5, 8, NORF_H, &mNoRf);
    if (S.lowBatt) icon(W - ICON_W - 5, H - BATT_H - 7, BATT_H, &mBatt);
}

#ifdef VOLT_TEST
uint32_t voltWaitEpd(void);
#endif
// Refresh with everything on the draw list. A display that keeps failing is left alone until a new image arrives.
enum { FULL = 0, BW_QUICK = 3, BW_FAST = 4 };  // refresh modes; a display that does not have one uses FULL

static const struct refreshMode *findMode(uint8_t id) {
    uint8_t n;
    const struct refreshMode *m = epdRefreshModes(&n);
    for (uint8_t i = 0; i < n; i++)
        if (m[i].id == id) return m + i;
    return 0;
}

// A mode that does not remove ghosting only runs so many times in a row, and not at a temperature it is not made for.
// Right after power-on the count is unknown: then the first refresh is a full one
bool uiMayRefresh(uint8_t mode, uint8_t limit) {
    const struct refreshMode *m = findMode(mode);
    if (!m || S.temp < m->tMin || S.temp > m->tMax) return mode == FULL;
    if (m->caps & RM_CLEARS) return true;
    if (!limit || (m->maxRow && limit > m->maxRow)) limit = m->maxRow;
    return S.clearKnown && (!limit || S.sinceClear < limit);
}

// For a picture the tag draws again by itself (after the diagnostics screen): on a black and white panel every mode draws
// every ink, so the quickest one that leaves no shadows and may run now; with red the full one, as the tag does not know its inks
uint8_t uiRedrawMode(void) {
    uint8_t n, best = FULL;
    uint16_t t = 0xFFFF;
    const struct refreshMode *m = epdRefreshModes(&n);
    if (tagProfile.bpp != 1) return FULL;
    for (uint8_t i = 0; i < n; i++)
        if (!(m[i].caps & (RM_SHADOWS | RM_EXPERIMENTAL | RM_UNBALANCED | RM_WEAK | RM_KEEPS | RM_DIFFERENTIAL | RM_WINDOW)) && m[i].time < t &&
            uiMayRefresh(m[i].id, 0))
            t = m[i].time, best = m[i].id;
    return best;
}

static bool show(uint8_t mode) {
    uint64_t t = timerGet();
    bool ok;
#ifdef FAST_DRAW  // tests: every refresh with the quick black and white waveform
    mode = BW_QUICK;
    S.clearKnown = true, S.sinceClear = 0;
#endif
    if (!uiMayRefresh(mode, 0)) mode = FULL;
    uint8_t lut = mode ? EPD_LUT_MODE | mode : EPD_LUT_DEFAULT;
    selectLUT(lut);
    drawNoWait();
    mode = epd->refreshedWith & 0x0F;  // the driver may have had to use the full one
    uint32_t render = (timerGet() - t) / TIMER_TICKS_PER_MSEC;
#ifdef VOLT_TEST
    uint32_t busy = voltWaitEpd();
#else
    epdWaitRdy();
    uint32_t busy = gSleepRtcCounter;
#endif
    epdEnterSleep();
    ok = busy > 700 && busy < 74000;  // a refresh takes 1.6 to 31 s, and 53 s in the cold; 75 s is the driver's limit
    printf("ui: data %lu ms, refresh mode %d, %lu ms%s\n", render, mode, busy, ok ? "" : " FAILED");
    S.refMode = mode;
    S.refTime = busy / 100;
    S.pend |= P_REFRESH;
    const struct refreshMode *m = findMode(mode);
    if (m && m->caps & RM_CLEARS) {
        if (ok) S.sinceClear = 0, S.clearKnown = true;
    } else if (S.sinceClear < 255)
        S.sinceClear++;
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

void macText(char *out, const uint8_t *mac, bool colons) {
    static const char hex[] = "0123456789ABCDEF";
    for (int i = 7; i >= 0; i--) {
        *out++ = hex[mac[i] >> 4];
        *out++ = hex[mac[i] & 15];
        if (colons && i) *out++ = ':';
    }
    *out = 0;
}

static void footer(void) {
    char m[24], t[48];
    macText(m, mSelfMac, true);
    sprintf(t, "MAC %s", m);
    put(10, H - 22, 0, W, FONT_S, t);
    sprintf(t, "v%04X", FW_VERSION2);
    put(W - (S.lowBatt ? 120 : 60), H - 22, 0, W, FONT_S, t);
}

static const char *model(void) {
    static char s[24];
    sprintf(s, "M2 %s\" %s", big ? "7.5" : "4.2", tagProfile.bpp == 2 ? "BWR" : "BW");
    return s;
}

// The QR code holds the MAC and the pairing code: "OEPL2:0000021234567890:ABCD-EFGH-IJKM-NPQR (upper case: a smaller code)"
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
    loadIcons();
    put(5, 5, 0, W, FONT_L, "OpenEPaperLink");
    if (big) {
        addCompressedFSImage(W - 365 - 20, 62, rotation::ROTATE_0, (char *)"tbird2.bin.z");
        put(15, 62, 0, 230, FONT_M, model());
        addQR(40, 116, 2, 6, "OEPL2:%s:%s", m, up);
        put(40, 280, 0, 200, FONT_S, "Scan or type to pair:");
        put(20, 304, 1, W - 30, FONT_L, c);
    } else {
        put(5, 55, 0, W, FONT_M, model());
        addQR(130, 90, 2, 5, "OEPL2:%s:%s", m, up);
        put(8, 226, 1, W - 16, FONT_L, c);
    }
    footer();
    addOverlay();
    return show(0);
}

bool uiShowPaired(void) {
    char m[24], t[64];
    if (!begin()) return false;
    loadIcons();
    macText(m, S.ap, false);
    put(5, 5, 0, W, FONT_L, "Paired!");
    char *f = big ? FONT_M : FONT_S;
    int y = big ? 75 : 64, d = big ? 40 : 26;
    put(20, y, 1, W - 30, f, "Waiting for an image");
    if (S.haveAp) {
        sprintf(t, "Access point %s", m);
        put(20, y + d, 0, W - 30, f, t);
        sprintf(t, "Channel %d, signal %d dBm", S.channel, S.apScore);
        put(20, y + 2 * d, 0, W - 30, f, t);
    }
    sprintf(t, "Battery %d.%02d V, %d C", S.battery / 1000, S.battery % 1000 / 10, S.temp);
    put(20, y + 3 * d, 0, W - 30, f, t);
    if (S.name[0]) put(20, y + 4 * d, 1, W - 30, f, S.name);  // the tag's own name (spec/06)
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
        fr.epdPrintf(20, 75, 0, rotation::ROTATE_0, "This shouldn't take too long!");
        addCompressedFSImage((640 - 551) / 2, 384 - 198, rotation::ROTATE_0, (char *)"jet.bin.z");
    }
    return show(BW_FAST);  // the shortest: the new firmware draws the picture again over it anyway
}

// Long-term sleep: white, with the text and the icons at another place every day, so nothing burns in
bool uiShowSleeping(void) {
    static const uint8_t px[8] = {0, 70, 100, 30, 85, 15, 55, 45}, py[8] = {0, 60, 15, 100, 85, 45, 30, 75};
    int i = S.week & 7, bw = big ? 450 : 330, bh = big ? 150 : 120, x, y;
    char m[24];
    if (!begin()) return false;
    macText(m, mSelfMac, true);
    S.noSignal = true;
    loadIcons();
    x = 8 + (W - bw - 16) * px[i] / 100;
    y = 8 + (H - bh - 16) * py[i] / 100;
    icon(x, y, NORF_H, &mNoRf);
    if (S.lowBatt) icon(x + ICON_W + 16, y + (NORF_H - BATT_H) / 2, BATT_H, &mBatt);
    fontrender fr(FONT_L);
    fr.epdPrintf(x, y + 52, 0, rotation::ROTATE_0, "Sleeping");
    fr.setFont(big ? FONT_M : FONT_S);
    fr.epdPrintf(x, y + 98, 0, rotation::ROTATE_0, "Reboot the tag to continue");
    fr.setFont(FONT_S);
    fr.epdPrintf(x, y + (big ? 134 : 122), 0, rotation::ROTATE_0, "MAC %s", m);
    return show(0);
}

// Nothing drawn: paper colour on every plane. The full-refresh mode with the most time
bool uiShowBlank(void) {
    uint8_t n, mode = FULL;
    uint16_t t = 0;
    const struct refreshMode *m = epdRefreshModes(&n);
    for (uint8_t i = 0; i < n; i++)
        if (m[i].caps & RM_CLEARS && m[i].time > t) t = m[i].time, mode = m[i].id;
    if (!begin()) return false;
    S.noSignal = S.lowBatt = false;  // no icons
    return show(mode);
}

#ifdef VOLT_TEST
bool uiShowVolt(const char *s, uint8_t lut) {  // black and red areas, to judge the colours by
    if (!begin()) return false;
    put(20, 20, 0, W, FONT_L, "Supply test");
    put(20, 80, 1, W, FONT_L, s);
    put(20, 140, 0, W, FONT_M, lut ? "short refresh" : "full refresh");
    uint8_t *box = (uint8_t *)malloc(4 + 35 * 140);
    if (box) {
        memset(box, 0xFF, 4 + 35 * 140);
        ((uint16_t *)box)[0] = 280;
        ((uint16_t *)box)[1] = 140;
        addBufferedImage(20, 200, COLOR_BLACK, rotation::ROTATE_0, box, DRAW_NORMAL);
        addBufferedImage(340, 200, COLOR_RED, rotation::ROTATE_0, box, DRAW_NORMAL);
        free(box);
    }
    footer();
    return show(lut ? 4 : FULL);
}
#endif

bool uiShowDiag(void) {
    char m[24], t[64];
    if (!begin()) return false;
    char *f = big ? FONT_M : FONT_S;
    int y = big ? 70 : 58, d = big ? 38 : 26;
    loadIcons();
    put(5, 5, 0, W, FONT_L, "Diagnostics");
    sprintf(t, "%s, firmware %04X", model(), FW_VERSION2);
    put(10, y, 0, W - 20, f, t);
    sprintf(t, "Battery %d.%02d V, %d.%02d with radio, %d C", S.battery / 1000, S.battery % 1000 / 10, S.loaded / 1000, S.loaded % 1000 / 10, S.temp);
    put(10, y + d, 0, W - 20, f, t);
    if (S.haveAp) {
        macText(m, S.ap, false);
        sprintf(t, "Access point %s", m);
        put(10, y + 2 * d, 0, W - 20, f, t);
        sprintf(t, "Channel %d, check-in every %d s", S.channel, S.interval);
        put(10, y + 3 * d, 0, W - 20, f, t);
        sprintf(t, "Tag hears %d, AP hears %d dBm", S.rssi, S.apRssi);
        put(10, y + 4 * d, 0, W - 20, f, t);
    } else
        put(10, y + 2 * d, 1, W - 20, f, S.paired ? "No access point in range" : "Not paired");
    sprintf(t, "Image %lu, %lu bytes", imageRec.id, imageRec.size);
    put(10, y + 5 * d, 0, W - 20, f, t);
    if (S.name[0]) {
        sprintf(t, "Name: %s", S.name);
        put(10, y + 6 * d, 0, W - 20, f, t);
    }
    footer();
    addOverlay();
    return show(BW_QUICK);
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

bool uiDrawImage(uint8_t mode) {
    uint32_t at = imageAddr();
    if (!imageRec.id || !begin()) return false;
    loadIcons();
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
    return show(mode);
}
