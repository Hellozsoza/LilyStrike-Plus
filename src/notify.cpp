// ============================================================================
// notify.cpp - On-device Notification Sync & Timed Popup Overlay (3-10s)
// ============================================================================
#include "notify.h"
#include "config.h"
#include "desk_timer.h"
#include "hw.h"
#include "phys_ui.h"
#include "theme.h"
#include <ArduinoJson.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <vector>

namespace notify {

namespace {

static constexpr size_t   MAX_HISTORY  = 16;
static constexpr size_t   MAX_QUEUE    = 8;
static constexpr uint32_t MIN_DUR_MS   = 3000;
static constexpr uint32_t MAX_DUR_MS   = 10000;

struct Item {
    uint32_t id         = 0;
    String   app;
    String   title;
    String   body;
    uint32_t durationMs = MIN_DUR_MS;
    uint32_t receivedAt = 0; // millis()
    bool     blinkLed   = true;
};

struct PrevScreenState {
    bool    captured        = false;
    uint8_t physPage        = physui::PAGE_OFF;
    bool    standaloneTimer = false;
    bool    screenWasOn     = false;
    bool    hadCustomText   = false;
};

static SemaphoreHandle_t s_mtx = nullptr;
static std::vector<Item> s_history;
static std::vector<Item> s_queue;
static uint32_t          s_nextId      = 1;
static bool              s_showing     = false;
static Item              s_current;
static uint32_t          s_expiresAt   = 0;
static volatile bool     s_dismissReq  = false;
static PrevScreenState   s_prev;

static void lock() {
    if (!s_mtx) s_mtx = xSemaphoreCreateMutex();
    if (s_mtx) xSemaphoreTake(s_mtx, portMAX_DELAY);
}
static void unlock() {
    if (s_mtx) xSemaphoreGive(s_mtx);
}

static uint32_t calcDurationMs(const String& title, const String& body, uint32_t requestedMs) {
    if (requestedMs > 0) {
        if (requestedMs < MIN_DUR_MS) return MIN_DUR_MS;
        if (requestedMs > MAX_DUR_MS) return MAX_DUR_MS;
        return requestedMs;
    }
    size_t len = title.length() + body.length();
    uint32_t ms = MIN_DUR_MS + (uint32_t)(len * 45U);
    if (ms < MIN_DUR_MS) ms = MIN_DUR_MS;
    if (ms > MAX_DUR_MS) ms = MAX_DUR_MS;
    return ms;
}

// Fold common UTF-8 Latin / Hungarian accented chars into clean ASCII for 5x7 TFT font
static String foldAscii(const String& in) {
    String out;
    out.reserve(in.length());
    const uint8_t* s = (const uint8_t*)in.c_str();
    size_t n = in.length();
    for (size_t i = 0; i < n; ) {
        uint8_t c = s[i];
        if (c < 0x80) {
            if (c == '\r' || c == '\t') out += ' ';
            else if (c == '\n' || (c >= 0x20 && c <= 0x7E)) out += (char)c;
            i++;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < n) {
            uint16_t cp = ((uint16_t)(c & 0x1F) << 6) | (s[i + 1] & 0x3F);
            switch (cp) {
                case 0x00C1: case 0x00C0: case 0x00C2: case 0x00C4: out += 'A'; break;
                case 0x00E1: case 0x00E0: case 0x00E2: case 0x00E4: out += 'a'; break;
                case 0x00C9: case 0x00C8: case 0x00CA: case 0x00CB: out += 'E'; break;
                case 0x00E9: case 0x00E8: case 0x00EA: case 0x00EB: out += 'e'; break;
                case 0x00CD: case 0x00CC: case 0x00CE: case 0x00CF: out += 'I'; break;
                case 0x00ED: case 0x00EC: case 0x00EE: case 0x00EF: out += 'i'; break;
                case 0x00D3: case 0x00D2: case 0x00D4: case 0x00D6: case 0x0150: out += 'O'; break;
                case 0x00F3: case 0x00F2: case 0x00F4: case 0x00F6: case 0x0151: out += 'o'; break;
                case 0x00DA: case 0x00D9: case 0x00DB: case 0x00DC: case 0x0170: out += 'U'; break;
                case 0x00FA: case 0x00F9: case 0x00FB: case 0x00FC: case 0x0171: out += 'u'; break;
                default: out += '?'; break;
            }
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < n) {
            uint16_t cp = ((uint16_t)(c & 0x0F) << 12) | ((uint16_t)(s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F);
            if (cp == 0x2013 || cp == 0x2014) out += '-';
            else if (cp == 0x2018 || cp == 0x2019) out += '\'';
            else if (cp == 0x201C || cp == 0x201D) out += '"';
            else if (cp == 0x2026) out += "...";
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < n) {
            // Skip 4-byte emoji cleanly
            i += 4;
        } else {
            i++;
        }
    }
    return out;
}

static String truncLine(const String& s, size_t maxCh) {
    if (s.length() <= maxCh) return s;
    if (maxCh <= 1) return s.substring(0, maxCh);
    return s.substring(0, maxCh - 1) + "~";
}

static void capturePrevScreen() {
    if (s_prev.captured) return;
    s_prev.captured        = true;
    s_prev.physPage        = physui::currentPage();
    s_prev.standaloneTimer = desktimer::isShowingOnScreen();
    s_prev.screenWasOn     = hw::screenIsOn();
    s_prev.hadCustomText   = hw::screenHasLastText();
}

static void restorePrevScreen() {
    if (!s_prev.captured) return;
    PrevScreenState prev = s_prev;
    s_prev = PrevScreenState{};

    if (prev.physPage != physui::PAGE_OFF) {
        physui::setPage(prev.physPage);
    } else if (prev.standaloneTimer) {
        physui::renderStandaloneTimer();
    } else if (!prev.screenWasOn) {
        hw::screenOff();
    } else if (prev.hadCustomText) {
        hw::screenRestoreLastText();
    } else {
        hw::screenClear();
    }
}

static void renderPopup(const Item& item) {
    if (!hw::tft) return;
    const auto& pal = theme::screenColors();
    hw::screenOn();

    String appStr   = foldAscii(item.app.length() ? item.app : String("NOTIFICATION"));
    String titleStr = foldAscii(item.title);
    String bodyStr  = foldAscii(item.body);
    appStr.trim();
    titleStr.trim();
    bodyStr.trim();

    hw::tftLock();
    Adafruit_ST7735* t = hw::tft;
    int w = hw::screenWidth();
    int h = hw::screenHeight();
    int maxChars = (w - 8) / 6;
    if (maxChars < 10) maxChars = 10;

    t->fillScreen(pal.bg);
    t->drawRect(0, 0, w, h, pal.accent);
    t->fillRect(0, 0, w, 14, pal.panel);
    t->setTextWrap(false);
    t->setTextSize(1);

    // Header: app name + duration tag
    char durTag[8];
    snprintf(durTag, sizeof(durTag), "%lus", (unsigned long)((item.durationMs + 500) / 1000));
    int tagW = (int)strlen(durTag) * 6;
    int appMax = maxChars - (int)strlen(durTag) - 2;
    if (appMax < 6) appMax = 6;

    t->setTextColor(pal.accent, pal.panel);
    t->setCursor(4, 3);
    t->print(truncLine(appStr, (size_t)appMax));

    t->setTextColor(pal.muted, pal.panel);
    t->setCursor(w - tagW - 4, 3);
    t->print(durTag);

    int y = 18;
    if (titleStr.length()) {
        t->setTextColor(pal.accent2, pal.bg);
        t->setCursor(4, y);
        t->print(truncLine(titleStr, (size_t)maxChars));
        y += 11;
    }

    // Word-wrap body across remaining lines
    t->setTextColor(pal.text, pal.bg);
    int maxLines = (h - y - 4) / 10;
    if (maxLines < 1) maxLines = 1;

    size_t pos = 0;
    size_t blen = bodyStr.length();
    for (int line = 0; line < maxLines && pos < blen; ++line) {
        while (pos < blen && bodyStr[pos] == ' ') pos++;
        if (pos >= blen) break;

        size_t rem = blen - pos;
        size_t take = (rem > (size_t)maxChars) ? (size_t)maxChars : rem;

        // Break at explicit newline first
        int nl = bodyStr.indexOf('\n', pos);
        if (nl >= 0 && (size_t)(nl - pos) < take) {
            take = (size_t)(nl - pos);
        } else if (pos + take < blen && bodyStr[pos + take] != ' ') {
            // Word boundary wrap
            int sp = bodyStr.lastIndexOf(' ', pos + take);
            if (sp > (int)pos) take = (size_t)(sp - pos);
        }

        String seg = bodyStr.substring(pos, pos + take);
        pos += take;
        if (pos < blen && bodyStr[pos] == '\n') pos++;

        // Ellipsis on final line if text still remains
        if (line == maxLines - 1 && pos < blen) {
            if (seg.length() >= (size_t)maxChars) seg = seg.substring(0, maxChars - 1) + "~";
            else seg += "~";
        }

        t->setCursor(4, y);
        t->print(seg);
        y += 10;
    }

    hw::tftUnlock();

    if (item.blinkLed) {
        const RGB notifCyan = {0x00, 0xC8, 0xE0};
        hw::ledNotify(notifCyan, 350);
    }
}

} // anonymous namespace

PushResult push(const String& app, const String& title, const String& body,
                uint32_t durationMs, bool blinkLed) {
    PushResult res;
    if (!title.length() && !body.length()) return res;

    Item it;
    it.app        = app.length() ? app.substring(0, 48) : String("Notification");
    it.title      = title.substring(0, 96);
    it.body       = body.substring(0, 280);
    it.durationMs = calcDurationMs(it.title, it.body, durationMs);
    it.receivedAt = millis();
    it.blinkLed   = blinkLed;

    lock();
    it.id = s_nextId++;
    s_history.push_back(it);
    if (s_history.size() > MAX_HISTORY) {
        s_history.erase(s_history.begin());
    }
    if (s_queue.size() >= MAX_QUEUE) {
        s_queue.erase(s_queue.begin());
    }
    s_queue.push_back(it);
    res.ok         = true;
    res.id         = it.id;
    res.durationMs = it.durationMs;
    res.queued     = s_queue.size();
    unlock();

    logLine("notify: [" + it.app + "] " + it.title + " (" + String(it.durationMs) + "ms)");
    return res;
}

void handle() {
    if (s_dismissReq) {
        s_dismissReq = false;
        if (s_showing) {
            s_showing = false;
            lock();
            bool more = !s_queue.empty();
            unlock();
            if (!more) {
                restorePrevScreen();
            }
        }
    }

    if (s_showing && (int32_t)(millis() - s_expiresAt) >= 0) {
        s_showing = false;
        lock();
        bool more = !s_queue.empty();
        unlock();
        if (!more) {
            restorePrevScreen();
            return;
        }
    }

    if (!s_showing) {
        Item next;
        bool hasNext = false;
        lock();
        if (!s_queue.empty()) {
            next = s_queue.front();
            s_queue.erase(s_queue.begin());
            hasNext = true;
        }
        unlock();

        if (hasNext) {
            capturePrevScreen();
            s_current   = next;
            s_showing   = true;
            s_expiresAt = millis() + next.durationMs;
            renderPopup(next);
        }
    }
}

bool isShowing() {
    return s_showing;
}

bool dismiss() {
    if (!s_showing) return false;
    s_dismissReq = true;
    return true;
}

void clearAll() {
    lock();
    s_history.clear();
    s_queue.clear();
    unlock();
    if (s_showing) s_dismissReq = true;
}

String statusJson() {
    JsonDocument doc;
    lock();
    doc["active"] = s_showing;
    if (s_showing) {
        int32_t rem = (int32_t)(s_expiresAt - millis());
        doc["remainingMs"] = rem > 0 ? rem : 0;
        doc["currentId"]   = s_current.id;
    }
    doc["queued"] = (uint32_t)s_queue.size();
    JsonArray arr = doc["items"].to<JsonArray>();
    for (int i = (int)s_history.size() - 1; i >= 0; --i) {
        const auto& it = s_history[i];
        JsonObject o = arr.add<JsonObject>();
        o["id"]         = it.id;
        o["app"]        = it.app;
        o["title"]      = it.title;
        o["body"]       = it.body;
        o["durationMs"] = it.durationMs;
        o["ageMs"]      = (uint32_t)(millis() - it.receivedAt);
    }
    unlock();
    String out;
    serializeJson(doc, out);
    return out;
}

} // namespace notify
