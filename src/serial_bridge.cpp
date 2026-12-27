// ============================================================================
// serial_bridge.cpp - Transparent UART / USB-CDC Serial-to-WebSocket Bridge
// ============================================================================
#include "serial_bridge.h"
#include "config.h"
#include "util.h"
#include <ArduinoJson.h>

extern void wsEvent(const String& event, const String& payload);

namespace serialbridge {

namespace {

static bool     s_active   = false;
static String   s_mode     = "uart";  // "uart" (Serial1) or "usb" (USB-CDC Serial)
static uint32_t s_baud     = 115200;
static int      s_rxPin    = 44;
static int      s_txPin    = 43;
static uint32_t s_rxBytes  = 0;
static uint32_t s_txBytes  = 0;
static String   s_scroll;             // last ~4 KB scrollback
static String   s_pending;            // chunk waiting to push over WS
static uint32_t s_lastPush = 0;

static constexpr size_t MAX_SCROLL  = 4096;
static constexpr size_t MAX_CHUNK   = 512;
static constexpr uint32_t PUSH_MS   = 50;

static Stream* activeStream() {
    if (!s_active) return nullptr;
    if (s_mode == "usb") return &Serial;
    return &Serial1;
}

static void pushPending() {
    if (!s_pending.length()) return;
    JsonDocument doc;
    doc["data"]    = s_pending;
    doc["rxBytes"] = s_rxBytes;
    doc["txBytes"] = s_txBytes;
    String out;
    serializeJson(doc, out);
    wsEvent("serial", out);
    s_pending = "";
    s_lastPush = millis();
}

} // anonymous namespace

bool start(const String& mode, uint32_t baud, int rxPin, int txPin, String& errOut) {
    stop();
    String m = mode; m.toLowerCase(); m.trim();
    if (m != "uart" && m != "usb") m = "uart";
    if (baud < 1200 || baud > 2000000) baud = 115200;

    s_mode  = m;
    s_baud  = baud;
    s_rxPin = rxPin;
    s_txPin = txPin;

    if (s_mode == "uart") {
        if (rxPin < 0 || rxPin > 48 || txPin < 0 || txPin > 48 || rxPin == txPin) {
            errOut = "Invalid RX/TX GPIO pins";
            return false;
        }
        Serial1.begin(s_baud, SERIAL_8N1, s_rxPin, s_txPin);
    } else {
        // USB-CDC Serial is already initialized by Arduino core
        Serial.updateBaudRate(s_baud);
    }

    s_active   = true;
    s_rxBytes  = 0;
    s_txBytes  = 0;
    s_pending  = "";
    s_lastPush = millis();
    logLine("serialbridge: started (" + s_mode + " @ " + String(s_baud) +
            (s_mode == "uart" ? (" RX=" + String(s_rxPin) + " TX=" + String(s_txPin)) : "") + ")");
    return true;
}

void stop() {
    if (!s_active) return;
    if (s_mode == "uart") Serial1.end();
    s_active = false;
    s_pending = "";
    logLine("serialbridge: stopped");
}

bool isActive() { return s_active; }

void handle() {
    Stream* st = activeStream();
    if (!st) return;

    int readNow = 0;
    while (st->available() > 0 && readNow < 256) {
        int b = st->read();
        if (b < 0) break;
        char c = (char)b;
        // Keep printable ASCII + common control chars (\r, \n, \t)
        if ((c >= 0x20 && c <= 0x7E) || c == '\r' || c == '\n' || c == '\t') {
            s_pending += c;
            s_scroll  += c;
        } else {
            char hex[6];
            snprintf(hex, sizeof(hex), "\\x%02X", (uint8_t)c);
            s_pending += hex;
            s_scroll  += hex;
        }
        s_rxBytes++;
        readNow++;
        if (s_pending.length() >= MAX_CHUNK) break;
    }

    if (s_scroll.length() > MAX_SCROLL) {
        s_scroll.remove(0, s_scroll.length() - MAX_SCROLL);
    }

    if (s_pending.length() >= MAX_CHUNK ||
        (s_pending.length() > 0 && (millis() - s_lastPush) >= PUSH_MS)) {
        pushPending();
    }
}

bool send(const String& data, bool addNewline) {
    Stream* st = activeStream();
    if (!st) return false;
    size_t n = st->print(data);
    if (addNewline) n += st->print("\r\n");
    s_txBytes += n;
    return true;
}

void clearBuffer() {
    s_scroll = "";
    s_pending = "";
}

String statusJson(bool includeBuffer) {
    JsonDocument doc;
    doc["active"]  = s_active;
    doc["mode"]    = s_mode;
    doc["baud"]    = s_baud;
    doc["rxPin"]   = s_rxPin;
    doc["txPin"]   = s_txPin;
    doc["rxBytes"] = s_rxBytes;
    doc["txBytes"] = s_txBytes;
    if (includeBuffer) doc["buffer"] = s_scroll;
    String out;
    serializeJson(doc, out);
    return out;
}

} // namespace serialbridge
