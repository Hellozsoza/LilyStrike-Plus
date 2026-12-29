// ============================================================================
// phys_ui.cpp - Multi-page 160x80 ST7735 Physical UI (Gruvbox Theme)
// ============================================================================
#include "phys_ui.h"
#include "ble_app.h"
#include "ble_remote.h"
#include "ble_scanner.h"
#include "cloud_ota.h"
#include "config.h"
#include "desk_timer.h"
#include "ducky.h"
#include "hw.h"
#include "media.h"
#include "notify.h"
#include "theme.h"
#include "totp.h"
#include "version.h"
#include "webserver.h"
#include <ArduinoJson.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <time.h>

namespace physui {

namespace {

static uint8_t  s_page         = PAGE_OFF;
static size_t   s_totpIdx      = 0;
static time_t   s_lastClockSec = 0;
static bool     s_dirty        = false;

// Dynamic screen theme palette (loaded from theme::screenColors())
#define C_BG     (theme::screenColors().bg)
#define C_HDR    (theme::screenColors().panel)
#define C_FG     (theme::screenColors().text)
#define C_MUTED  (theme::screenColors().muted)
#define C_ORANGE (theme::screenColors().accent)
#define C_TEAL   (theme::screenColors().accent2)
#define C_YELLOW (theme::screenColors().warn)
#define C_RED    (theme::screenColors().err)
#define C_BLUE   (theme::screenColors().ok)

static const char* pageName(uint8_t p) {
    switch (p) {
        case PAGE_STATUS: return "IP / STATUS";
        case PAGE_TOTP:   return "TOTP 2FA";
        case PAGE_BLE:    return "BLE SCANNER";
        case PAGE_MEM:    return "DRAM / PSRAM";
        case PAGE_CLOCK:  return "CLOCK";
        case PAGE_TIMER:  return "TIMER";
        case PAGE_OTA:    return "CLOUD OTA";
        default:          return "OFF";
    }
}

static String truncStr(const String& s, size_t maxCh) {
    if (s.length() <= maxCh) return s;
    return s.substring(0, maxCh - 1) + "~";
}

static void drawHeader(Adafruit_ST7735* t, int w, const char* title, uint8_t pageNum) {
    t->fillScreen(C_BG);
    t->fillRect(0, 0, w, 14, C_HDR);
    t->setTextWrap(false);
    t->setTextSize(1);
    t->setTextColor(C_ORANGE, C_HDR);
    t->setCursor(4, 3);
    t->print(title);

    char pg[8];
    snprintf(pg, sizeof(pg), "%u/%u", pageNum, (unsigned)(PAGE_COUNT - 1));
    int pw = strlen(pg) * 6;
    t->setTextColor(C_MUTED, C_HDR);
    t->setCursor(w - pw - 4, 3);
    t->print(pg);
}

static void drawBar(Adafruit_ST7735* t, int x, int y, int w, int h, int pct, uint16_t col) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    t->drawRect(x, y, w, h, C_MUTED);
    int inner = ((w - 2) * pct) / 100;
    if (inner > 0) t->fillRect(x + 1, y + 1, inner, h - 2, col);
}

static void drawPageStatus(Adafruit_ST7735* t, int w, int h) {
    drawHeader(t, w, "IP / STATUS", PAGE_STATUS);
    t->setTextSize(1);

    String staIp = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : String("offline");
    bool   apOn  = web::isHotspotActive();
    String apIp  = apOn ? WiFi.softAPIP().toString() : String("OFF");

    t->setTextColor(C_TEAL, C_BG);
    t->setCursor(4, 19);
    t->print("STA: ");
    t->setTextColor(C_FG, C_BG);
    t->print(truncStr(staIp, 19));

    t->setTextColor(C_BLUE, C_BG);
    t->setCursor(4, 31);
    t->print("AP:  ");
    t->setTextColor(apOn ? C_FG : C_MUTED, C_BG);
    t->print(truncStr(apIp, 19));

    t->setTextColor(C_YELLOW, C_BG);
    t->setCursor(4, 43);
    t->print("BLE: ");
    if (bleapp::isConnected()) {
        t->setTextColor(C_TEAL, C_BG);
        t->print("Phone");
    } else if (bleremote::isConnected()) {
        t->setTextColor(C_TEAL, C_BG);
        t->print("HID Host");
    } else if (bleapp::isPairingMode()) {
        t->setTextColor(C_ORANGE, C_BG);
        t->print("PAIRING");
    } else if (bleapp::isAwake()) {
        t->setTextColor(C_FG, C_BG);
        t->print("Awake");
    } else {
        t->setTextColor(C_MUTED, C_BG);
        t->print("Sleep");
    }

    t->setTextColor(C_MUTED, C_BG);
    t->setCursor(4, h - 10);
    t->print("2x:AP On/Off  Hold:Off");
}

static void drawPageTotp(Adafruit_ST7735* t, int w, int h) {
    drawHeader(t, w, "TOTP 2FA", PAGE_TOTP);
    size_t cnt = totp::accountCount();
    if (cnt == 0) {
        t->setTextSize(1);
        t->setTextColor(C_MUTED, C_BG);
        t->setCursor(6, 30);
        t->print("No TOTP accounts.");
        t->setCursor(6, 44);
        t->print("Add in Web UI.");
        return;
    }
    if (s_totpIdx >= cnt) s_totpIdx = 0;

    String label, code;
    uint16_t rem = 0, period = 30;
    totp::getLiveCode(s_totpIdx, label, code, rem, period);

    t->setTextSize(1);
    t->setTextColor(C_YELLOW, C_BG);
    t->setCursor(4, 18);
    t->print(truncStr(label, 25));

    String dispCode = (code.length() == 6) ? (code.substring(0, 3) + " " + code.substring(3)) : code;
    t->setTextSize(2);
    t->setTextColor((rem <= 5 && rem > 0) ? C_RED : C_TEAL, C_BG);
    t->setCursor(4, 32);
    t->print(dispCode);

    t->setTextSize(1);
    t->setTextColor(C_MUTED, C_BG);
    char secBuf[12];
    snprintf(secBuf, sizeof(secBuf), "%us", (unsigned)rem);
    t->setCursor(w - (int)strlen(secBuf) * 6 - 4, 38);
    t->print(secBuf);

    int pct = period ? (int)((rem * 100UL) / period) : 0;
    drawBar(t, 4, h - 18, w - 8, 8, pct, (rem <= 5 && rem > 0) ? C_RED : C_ORANGE);

    t->setTextColor(C_MUTED, C_BG);
    t->setCursor(4, h - 9);
    t->print("2x:Next  Hold:USB Type");
}

static void drawPageBle(Adafruit_ST7735* t, int w, int h) {
    drawHeader(t, w, "BLE / PAIRING", PAGE_BLE);
    size_t devs = 0;
    uint32_t trackers = 0, pkts = 0;
    String topName;
    int topRssi = -120;
    blescan::summary(devs, trackers, pkts, topName, topRssi);

    t->setTextSize(1);
    t->setTextColor(C_YELLOW, C_BG);
    t->setCursor(4, 19);
    t->print("Mode: ");
    if (bleapp::isConnected()) {
        t->setTextColor(C_TEAL, C_BG);
        t->print("CONNECTED");
    } else if (bleapp::isPairingMode()) {
        t->setTextColor(C_ORANGE, C_BG);
        t->print("PAIRING ON");
    } else if (bleapp::isAwake()) {
        t->setTextColor(C_FG, C_BG);
        t->print("AWAKE");
    } else {
        t->setTextColor(C_MUTED, C_BG);
        t->print("SLEEP");
    }

    t->setTextColor(C_FG, C_BG);
    t->setCursor(4, 32);
    t->printf("Scan:%s  Dev:%u", blescan::isRunning() ? "ON " : "OFF", (unsigned)devs);

    t->setTextColor(trackers > 0 ? C_RED : C_TEAL, C_BG);
    t->setCursor(4, 45);
    if (topName.length()) {
        t->print(truncStr(topName, 16));
        t->printf(" %ddB", topRssi);
    } else {
        t->printf("Trackers: %lu  Pkts: %lu", (unsigned long)trackers, (unsigned long)pkts);
    }

    t->setTextColor(C_MUTED, C_BG);
    t->setCursor(4, h - 10);
    t->print("2x:Pair On/Off Hold:Sc");
}

static void drawPageMem(Adafruit_ST7735* t, int w, int h) {
    drawHeader(t, w, "DRAM / PSRAM", PAGE_MEM);
    size_t dFree  = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    size_t dTotal = heap_caps_get_total_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    size_t pFree  = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    size_t pTotal = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);

    int dUsedPct = dTotal ? (int)(((dTotal - dFree) * 100ULL) / dTotal) : 0;
    int pUsedPct = pTotal ? (int)(((pTotal - pFree) * 100ULL) / pTotal) : 0;

    t->setTextSize(1);
    t->setTextColor(C_FG, C_BG);
    t->setCursor(4, 18);
    t->printf("DRAM: %u/%u KB free", (unsigned)(dFree / 1024), (unsigned)(dTotal / 1024));
    drawBar(t, 4, 28, w - 8, 8, dUsedPct, dUsedPct > 80 ? C_RED : C_ORANGE);

    t->setTextColor(C_FG, C_BG);
    t->setCursor(4, 42);
    if (pTotal > 0) {
        t->printf("PSRAM: %.1f/%.1f MB", pFree / 1048576.0f, pTotal / 1048576.0f);
    } else {
        t->print("PSRAM: N/A");
    }
    drawBar(t, 4, 52, w - 8, 8, pUsedPct, C_TEAL);

    uint32_t up = millis() / 1000UL;
    t->setTextColor(C_MUTED, C_BG);
    t->setCursor(4, h - 10);
    t->printf("Up %luh %02lum %02lus", (unsigned long)(up / 3600), (unsigned long)((up % 3600) / 60), (unsigned long)(up % 60));
}

static void drawPageClock(Adafruit_ST7735* t, int w, int h) {
    drawHeader(t, w, "CLOCK", PAGE_CLOCK);
    time_t now = time(nullptr);
    if (now < 1700000000) {
        t->setTextSize(2);
        t->setTextColor(C_YELLOW, C_BG);
        t->setCursor(10, 26);
        t->print("--:--:--");
        t->setTextSize(1);
        t->setTextColor(C_MUTED, C_BG);
        t->setCursor(6, 54);
        t->print("Sync via WiFi or WebUI");
        return;
    }
    struct tm tmNow;
    localtime_r(&now, &tmNow);
    char tbuf[16], dbuf[20];
    snprintf(tbuf, sizeof(tbuf), "%02d:%02d:%02d", tmNow.tm_hour, tmNow.tm_min, tmNow.tm_sec);
    snprintf(dbuf, sizeof(dbuf), "%04d-%02d-%02d", tmNow.tm_year + 1900, tmNow.tm_mon + 1, tmNow.tm_mday);

    t->setTextSize(2);
    t->setTextColor(C_TEAL, C_BG);
    int tx = (w - (int)strlen(tbuf) * 12) / 2;
    if (tx < 2) tx = 2;
    t->setCursor(tx, 26);
    t->print(tbuf);

    t->setTextSize(1);
    t->setTextColor(C_FG, C_BG);
    int dx = (w - (int)strlen(dbuf) * 6) / 2;
    t->setCursor(dx < 2 ? 2 : dx, 52);
    t->print(dbuf);

    t->setTextColor(C_MUTED, C_BG);
    t->setCursor(4, h - 10);
    t->print("Hold BOOT: Screen Off");
}

static void drawPageTimer(Adafruit_ST7735* t, int w, int h, bool showPageNum = true) {
    bool isCd = (desktimer::mode() == desktimer::MODE_COUNTDOWN);
    t->fillScreen(C_BG);
    t->fillRect(0, 0, w, 14, C_HDR);
    t->setTextWrap(false);
    t->setTextSize(1);
    t->setTextColor(C_ORANGE, C_HDR);
    t->setCursor(4, 3);
    t->print(isCd ? "COUNTDOWN" : "STOPWATCH");
    if (showPageNum) {
        char pg[8];
        snprintf(pg, sizeof(pg), "%u/%u", (unsigned)PAGE_TIMER, (unsigned)(PAGE_COUNT - 1));
        int pw = strlen(pg) * 6;
        t->setTextColor(C_MUTED, C_HDR);
        t->setCursor(w - pw - 4, 3);
        t->print(pg);
    }

    if (desktimer::isAlarmActive()) {
        t->setTextSize(2);
        t->setTextColor(C_RED, C_BG);
        int ax = (w - 10 * 12) / 2;
        t->setCursor(ax < 2 ? 2 : ax, 26);
        t->print("TIME'S UP!");
        t->setTextSize(1);
        t->setTextColor(C_YELLOW, C_BG);
        int bx = (w - 18 * 6) / 2;
        t->setCursor(bx < 2 ? 2 : bx, 54);
        t->print("Press BOOT to stop");
        return;
    }

    String ts = desktimer::formattedTime();
    t->setTextSize(2);
    t->setTextColor(desktimer::isRunning() ? C_TEAL : C_YELLOW, C_BG);
    int tx = (w - (int)ts.length() * 12) / 2;
    t->setCursor(tx < 2 ? 2 : tx, isCd ? 24 : 28);
    t->print(ts);

    if (isCd) {
        int pct = (desktimer::targetMs() > 0)
            ? (int)((desktimer::remainingMs() * 100ULL) / desktimer::targetMs())
            : 0;
        uint16_t barCol = (desktimer::remainingMs() <= 10000) ? C_RED : C_ORANGE;
        drawBar(t, 4, h - 22, w - 8, 8, pct, barCol);
    } else {
        // Pure stopwatch: no percentage or progress bar — just clean RUNNING / PAUSED state
        const char* st = desktimer::isRunning() ? "RUNNING" : "PAUSED";
        t->setTextSize(1);
        t->setTextColor(desktimer::isRunning() ? C_BLUE : C_YELLOW, C_BG);
        int sx = (w - (int)strlen(st) * 6) / 2;
        t->setCursor(sx < 2 ? 2 : sx, 50);
        t->print(st);
    }

    t->setTextSize(1);
    t->setTextColor(C_MUTED, C_BG);
    t->setCursor(4, h - 10);
    t->print("2x:Start/Stop Hold:Rst");
}

static void drawPageOta(Adafruit_ST7735* t, int w, int h) {
    drawHeader(t, w, "CLOUD OTA", PAGE_OTA);
    t->setTextSize(1);

    if (WiFi.status() != WL_CONNECTED) {
        t->setTextColor(C_RED, C_BG);
        t->setCursor(4, 22);
        t->print("WiFi: Offline");
        t->setTextColor(C_MUTED, C_BG);
        t->setCursor(4, 36);
        t->print("Connect LAN WiFi first");
        t->setCursor(4, h - 10);
        t->print("Hold BOOT: Screen Off");
        return;
    }

    cloudota::CheckSummary chk = cloudota::lastCheck();
    if (chk.checking) {
        t->setTextColor(C_YELLOW, C_BG);
        t->setCursor(4, 24);
        t->print("Checking GitHub...");
        t->setTextColor(C_MUTED, C_BG);
        t->setCursor(4, 38);
        t->print("Please wait...");
        return;
    }

    if (!chk.checked) {
        t->setTextColor(C_FG, C_BG);
        t->setCursor(4, 20);
        t->print("Installed: " FW_VERSION);
        t->setTextColor(C_TEAL, C_BG);
        t->setCursor(4, 34);
        t->print("Ready to check cloud");
        t->setTextColor(C_MUTED, C_BG);
        t->setCursor(4, h - 10);
        t->print("2x:Check   Hold:Off");
        return;
    }

    if (!chk.ok) {
        t->setTextColor(C_RED, C_BG);
        t->setCursor(4, 20);
        t->print("Check Failed:");
        t->setTextColor(C_FG, C_BG);
        t->setCursor(4, 34);
        t->print(truncStr(chk.error.length() ? chk.error : String("Unknown error"), 25));
        t->setTextColor(C_MUTED, C_BG);
        t->setCursor(4, h - 10);
        t->print("2x:Retry   Hold:Off");
        return;
    }

    if (chk.updateAvailable) {
        t->setTextColor(C_ORANGE, C_BG);
        t->setCursor(4, 19);
        t->print("UPDATE AVAILABLE!");
        t->setTextColor(C_YELLOW, C_BG);
        t->setCursor(4, 33);
        if (chk.fwChanged && chk.fsChanged) t->print("New: FW + WebUI");
        else if (chk.fwChanged)             t->print("New: Firmware");
        else                                t->print("New: WebUI");
        t->setTextColor(C_FG, C_BG);
        t->setCursor(4, 46);
        t->print("Cloud: " + truncStr(chk.version.length() ? chk.version : String("latest"), 18));
        t->setTextColor(C_MUTED, C_BG);
        t->setCursor(4, h - 10);
        t->print("2x:Install  Hold:Chk");
    } else {
        t->setTextColor(C_TEAL, C_BG);
        t->setCursor(4, 20);
        t->print("Up to date!");
        t->setTextColor(C_FG, C_BG);
        t->setCursor(4, 34);
        t->print("Version: " + truncStr(chk.version.length() ? chk.version : String(FW_VERSION), 16));
        t->setTextColor(C_MUTED, C_BG);
        t->setCursor(4, 47);
        t->print("FW & WebUI match cloud");
        t->setCursor(4, h - 10);
        t->print("2x:Recheck  Hold:Off");
    }
}

static void renderNow() {
    if (s_page == PAGE_OFF || !hw::tft) return;
    media::stop();
    totp::displayOnScreen(-1);
    desktimer::setShowOnScreen(false);
    hw::screenOn();

    hw::tftLock();
    int w = hw::screenWidth();
    int h = hw::screenHeight();
    switch (s_page) {
        case PAGE_STATUS: drawPageStatus(hw::tft, w, h); break;
        case PAGE_TOTP:   drawPageTotp(hw::tft, w, h);   break;
        case PAGE_BLE:    drawPageBle(hw::tft, w, h);    break;
        case PAGE_MEM:    drawPageMem(hw::tft, w, h);    break;
        case PAGE_CLOCK:  drawPageClock(hw::tft, w, h);  break;
        case PAGE_TIMER:  drawPageTimer(hw::tft, w, h);  break;
        case PAGE_OTA:    drawPageOta(hw::tft, w, h);    break;
        default: break;
    }
    hw::tftUnlock();
    if (s_page == PAGE_CLOCK) s_lastClockSec = time(nullptr);
    s_dirty = false;
}

} // anonymous namespace

void setPage(uint8_t page) {
    if (page >= PAGE_COUNT) page = PAGE_OFF;
    s_page = page;
    if (s_page == PAGE_OFF) {
        desktimer::setShowOnScreen(false);
        totp::displayOnScreen(-1);
        hw::screenOff();
    } else {
        s_dirty = true;
        renderNow();
    }
}

void releaseScreen() {
    s_page  = PAGE_OFF;
    s_dirty = false;
}

void requestRedraw(uint8_t page) {
    if (s_page == PAGE_OFF) return;
    if (page == PAGE_COUNT || page == s_page) {
        s_dirty = true;
    }
}

uint8_t currentPage() { return s_page; }
bool    isActive()    { return s_page != PAGE_OFF; }

void renderStandaloneTimer() {
    if (!hw::tft) return;
    media::stop();
    totp::displayOnScreen(-1);
    hw::screenOn();
    hw::tftLock();
    drawPageTimer(hw::tft, hw::screenWidth(), hw::screenHeight(), false);
    hw::tftUnlock();
}

void handle() {
    if (s_page == PAGE_OFF) return;
    if (notify::isShowing()) return; // don't overwrite active notification overlay
    // Clock ticks only when the real second changes (never when unsynced)
    if (s_page == PAGE_CLOCK) {
        time_t now = time(nullptr);
        if (now >= 1700000000 && now != s_lastClockSec) {
            s_dirty = true;
        }
    }
    // Event-driven: only redraw when a program explicitly called requestRedraw()
    if (s_dirty) {
        renderNow();
    }
}

bool onShortPress() {
    if (cloudota::isRunning()) return true;
    if (notify::dismiss()) return true;
    if (desktimer::isAlarmActive()) {
        desktimer::stopAlarm();
        s_dirty = true;
        return true;
    }
    // Preserve custom bootBtnScript when physical UI is OFF
    if (s_page == PAGE_OFF && cfg.bootBtnScript[0] != '\0') {
        return false;
    }
    uint8_t next = (s_page == PAGE_OFF || s_page >= PAGE_COUNT - 1) ? PAGE_STATUS : (s_page + 1);
    setPage(next);
    return true;
}

void onDoublePress() {
    if (cloudota::isRunning()) return;
    if (notify::dismiss()) return;
    if (desktimer::isAlarmActive()) {
        desktimer::stopAlarm();
        s_dirty = true;
        return;
    }
    if (s_page == PAGE_OFF) {
        setPage(PAGE_STATUS);
        return;
    }
    if (s_page == PAGE_TOTP) {
        size_t n = totp::accountCount();
        if (n > 0) s_totpIdx = (s_totpIdx + 1) % n;
        s_dirty = true;
    } else if (s_page == PAGE_BLE) {
        bleapp::setPairingMode(!bleapp::isPairingMode());
        s_dirty = true;
    } else if (s_page == PAGE_TIMER) {
        desktimer::togglePause();
        s_dirty = true;
    } else if (s_page == PAGE_STATUS) {
        // Toggle Hotspot ON/OFF directly from the dongle
        bool nextAp = !web::isHotspotActive();
        if (!nextAp && WiFi.status() != WL_CONNECTED) {
            // Keep AP on if LAN isn't connected; just refresh
            s_dirty = true;
        } else {
            web::setHotspotEnabled(nextAp);
            s_dirty = true;
        }
    } else if (s_page == PAGE_OTA) {
        cloudota::CheckSummary chk = cloudota::lastCheck();
        if (chk.checking) return;
        if (chk.checked && chk.ok && chk.updateAvailable) {
            String target = (chk.fwChanged && chk.fsChanged) ? "both"
                          : (chk.fwChanged ? "firmware" : "webui");
            String err;
            if (!cloudota::startUpdate(target, err)) {
                hw::screenProgress("Update Failed", err, 0, 0xF800);
            }
        } else {
            cloudota::startCheckAsync();
        }
    } else if (s_page == PAGE_MEM) {
        // On-demand refresh for memory stats
        s_dirty = true;
    } else {
        setPage(PAGE_TIMER);
    }
}

void onLongPress() {
    if (cloudota::isRunning()) return;
    if (notify::dismiss()) return;
    if (desktimer::isAlarmActive()) {
        desktimer::stopAlarm();
        s_dirty = true;
        return;
    }
    if (s_page == PAGE_TOTP) {
        String err;
        if (totp::accountCount() > 0 && totp::typeCode(s_totpIdx, err)) {
            const RGB okTeal = {0x00, 0xD0, 0xB0};
            hw::ledNotify(okTeal, 400);
        }
        return;
    }
    if (s_page == PAGE_BLE) {
        if (blescan::isRunning()) blescan::stop();
        else blescan::start(6, true, true);
        s_dirty = true;
        return;
    }
    if (s_page == PAGE_TIMER) {
        desktimer::reset();
        s_dirty = true;
        return;
    }
    if (s_page == PAGE_OTA) {
        cloudota::CheckSummary chk = cloudota::lastCheck();
        if (chk.checked && chk.ok && chk.updateAvailable && !chk.checking) {
            cloudota::startCheckAsync();
            return;
        }
    }
    setPage(PAGE_OFF);
}

String statusJson() {
    JsonDocument doc;
    doc["page"]     = s_page;
    doc["pageName"] = pageName(s_page);
    doc["totpIdx"]  = s_totpIdx;
    String out;
    serializeJson(doc, out);
    return out;
}

} // namespace physui
