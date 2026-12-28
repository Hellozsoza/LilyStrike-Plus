// ============================================================================
// ble_remote.cpp - BLE HID Peripheral (Keyboard + Mouse + Presentation Clicker)
// ============================================================================
#include "ble_remote.h"
#include "config.h"
#include "util.h"
#include <NimBLEDevice.h>
#include <NimBLEHIDDevice.h>
#include <ArduinoJson.h>

namespace bleremote {

namespace {

static NimBLEServer*         s_server = nullptr;
static NimBLEHIDDevice*      s_hid    = nullptr;
static NimBLECharacteristic* s_inKbd  = nullptr;
static NimBLECharacteristic* s_inMou  = nullptr;
static NimBLECharacteristic* s_inCon  = nullptr;

// Composite HID Report Descriptor:
//   Report ID 1: Keyboard (8 bytes: mod, reserved, 6 keys)
//   Report ID 2: Relative Mouse (4 bytes: buttons, dx, dy, wheel)
//   Report ID 3: Consumer Control (2 bytes: 16-bit usage)
static const uint8_t kReportMap[] = {
    // ---- Keyboard (Report ID 1) ----
    0x05, 0x01,       // Usage Page (Generic Desktop)
    0x09, 0x06,       // Usage (Keyboard)
    0xA1, 0x01,       // Collection (Application)
    0x85, 0x01,       //   Report ID (1)
    0x05, 0x07,       //   Usage Page (Key Codes)
    0x19, 0xE0,       //   Usage Minimum (224)
    0x29, 0xE7,       //   Usage Maximum (231)
    0x15, 0x00,       //   Logical Minimum (0)
    0x25, 0x01,       //   Logical Maximum (1)
    0x75, 0x01,       //   Report Size (1)
    0x95, 0x08,       //   Report Count (8)
    0x81, 0x02,       //   Input (Data, Variable, Absolute) - Modifiers
    0x95, 0x01,       //   Report Count (1)
    0x75, 0x08,       //   Report Size (8)
    0x81, 0x01,       //   Input (Constant) - Reserved
    0x95, 0x06,       //   Report Count (6)
    0x75, 0x08,       //   Report Size (8)
    0x15, 0x00,       //   Logical Minimum (0)
    0x25, 0x65,       //   Logical Maximum (101)
    0x05, 0x07,       //   Usage Page (Key Codes)
    0x19, 0x00,       //   Usage Minimum (0)
    0x29, 0x65,       //   Usage Maximum (101)
    0x81, 0x00,       //   Input (Data, Array) - Keycodes
    0xC0,             // End Collection

    // ---- Mouse (Report ID 2) ----
    0x05, 0x01,       // Usage Page (Generic Desktop)
    0x09, 0x02,       // Usage (Mouse)
    0xA1, 0x01,       // Collection (Application)
    0x85, 0x02,       //   Report ID (2)
    0x09, 0x01,       //   Usage (Pointer)
    0xA1, 0x00,       //   Collection (Physical)
    0x05, 0x09,       //     Usage Page (Buttons)
    0x19, 0x01,       //     Usage Minimum (1)
    0x29, 0x03,       //     Usage Maximum (3)
    0x15, 0x00,       //     Logical Minimum (0)
    0x25, 0x01,       //     Logical Maximum (1)
    0x95, 0x03,       //     Report Count (3)
    0x75, 0x01,       //     Report Size (1)
    0x81, 0x02,       //     Input (Data, Variable, Absolute)
    0x95, 0x01,       //     Report Count (1)
    0x75, 0x05,       //     Report Size (5)
    0x81, 0x01,       //     Input (Constant)
    0x05, 0x01,       //     Usage Page (Generic Desktop)
    0x09, 0x30,       //     Usage (X)
    0x09, 0x31,       //     Usage (Y)
    0x09, 0x38,       //     Usage (Wheel)
    0x15, 0x81,       //     Logical Minimum (-127)
    0x25, 0x7F,       //     Logical Maximum (127)
    0x75, 0x08,       //     Report Size (8)
    0x95, 0x03,       //     Report Count (3)
    0x81, 0x06,       //     Input (Data, Variable, Relative)
    0xC0,             //   End Collection
    0xC0,             // End Collection

    // ---- Consumer Control (Report ID 3) ----
    0x05, 0x0C,       // Usage Page (Consumer)
    0x09, 0x01,       // Usage (Consumer Control)
    0xA1, 0x01,       // Collection (Application)
    0x85, 0x03,       //   Report ID (3)
    0x15, 0x00,       //   Logical Minimum (0)
    0x26, 0xFF, 0x03, //   Logical Maximum (0x03FF)
    0x19, 0x00,       //   Usage Minimum (0)
    0x2A, 0xFF, 0x03, //   Usage Maximum (0x03FF)
    0x75, 0x10,       //   Report Size (16)
    0x95, 0x01,       //   Report Count (1)
    0x81, 0x00,       //   Input (Data, Array)
    0xC0              // End Collection
};

static bool asciiToHid(char c, uint8_t& mod, uint8_t& key) {
    mod = 0; key = 0;
    if (c >= 'a' && c <= 'z') { key = 0x04 + (c - 'a'); return true; }
    if (c >= 'A' && c <= 'Z') { mod = 0x02; key = 0x04 + (c - 'A'); return true; }
    if (c >= '1' && c <= '9') { key = 0x1E + (c - '1'); return true; }
    if (c == '0') { key = 0x27; return true; }
    switch (c) {
        case '\n': case '\r': key = 0x28; return true;
        case '\t':            key = 0x2B; return true;
        case ' ':             key = 0x2C; return true;
        case '-':             key = 0x2D; return true;
        case '_': mod = 0x02; key = 0x2D; return true;
        case '=':             key = 0x2E; return true;
        case '+': mod = 0x02; key = 0x2E; return true;
        case '[':             key = 0x2F; return true;
        case '{': mod = 0x02; key = 0x2F; return true;
        case ']':             key = 0x30; return true;
        case '}': mod = 0x02; key = 0x30; return true;
        case '\\':            key = 0x31; return true;
        case '|': mod = 0x02; key = 0x31; return true;
        case ';':             key = 0x33; return true;
        case ':': mod = 0x02; key = 0x33; return true;
        case '\'':            key = 0x34; return true;
        case '"': mod = 0x02; key = 0x34; return true;
        case '`':             key = 0x35; return true;
        case '~': mod = 0x02; key = 0x35; return true;
        case ',':             key = 0x36; return true;
        case '<': mod = 0x02; key = 0x36; return true;
        case '.':             key = 0x37; return true;
        case '>': mod = 0x02; key = 0x37; return true;
        case '/':             key = 0x38; return true;
        case '?': mod = 0x02; key = 0x38; return true;
        case '!': mod = 0x02; key = 0x1E; return true;
        case '@': mod = 0x02; key = 0x1F; return true;
        case '#': mod = 0x02; key = 0x20; return true;
        case '$': mod = 0x02; key = 0x21; return true;
        case '%': mod = 0x02; key = 0x22; return true;
        case '^': mod = 0x02; key = 0x23; return true;
        case '&': mod = 0x02; key = 0x24; return true;
        case '*': mod = 0x02; key = 0x25; return true;
        case '(': mod = 0x02; key = 0x26; return true;
        case ')': mod = 0x02; key = 0x27; return true;
        default: return false;
    }
}

} // anonymous namespace

void attachToServer(NimBLEServer* server) {
    if (!server || s_hid) return;
    s_server = server;
    s_hid = new NimBLEHIDDevice(server);
    s_hid->setManufacturer("LilyStrike Plus");
    s_hid->setPnp(0x02, 0xE502, 0xA111, 0x0210);
    s_hid->setHidInfo(0x00, 0x02);
    s_hid->setReportMap((uint8_t*)kReportMap, sizeof(kReportMap));
    s_inKbd = s_hid->getInputReport(1);
    s_inMou = s_hid->getInputReport(2);
    s_inCon = s_hid->getInputReport(3);
    s_hid->setBatteryLevel(100, false);
    logLine("bleremote: HOGP BLE HID Peripheral attached (Keyboard + Mouse + Clicker)");
}

void detach() {
    s_server = nullptr;
    s_inKbd  = nullptr;
    s_inMou  = nullptr;
    s_inCon  = nullptr;
    if (s_hid) {
        delete s_hid;
        s_hid = nullptr;
    }
}

bool isReady()     { return s_hid != nullptr && NimBLEDevice::isInitialized(); }
bool isConnected() { return NimBLEDevice::isInitialized() && s_server && s_server->getConnectedCount() > 0; }

String statusJson() {
    JsonDocument doc;
    doc["ready"]       = isReady();
    doc["connected"]   = isConnected();
    doc["peers"]       = s_server ? (int)s_server->getConnectedCount() : 0;
    doc["deviceName"]  = "LilyStrike-Plus";
    String out;
    serializeJson(doc, out);
    return out;
}

bool sendKey(uint8_t mod, uint8_t hidUsage) {
    if (!s_inKbd || !isConnected()) return false;
    uint8_t down[8] = { mod, 0, hidUsage, 0, 0, 0, 0, 0 };
    uint8_t up[8]   = { 0, 0, 0, 0, 0, 0, 0, 0 };
    s_inKbd->setValue(down, sizeof(down));
    s_inKbd->notify();
    delay(14);
    s_inKbd->setValue(up, sizeof(up));
    s_inKbd->notify();
    delay(10);
    return true;
}

bool sendText(const String& text) {
    if (!s_inKbd || !isConnected()) return false;
    for (size_t i = 0; i < text.length(); i++) {
        uint8_t mod = 0, key = 0;
        if (asciiToHid(text[i], mod, key)) {
            sendKey(mod, key);
        }
    }
    return true;
}

bool sendConsumer(uint16_t usage) {
    if (!s_inCon || !isConnected()) return false;
    uint8_t down[2] = { (uint8_t)(usage & 0xFF), (uint8_t)(usage >> 8) };
    uint8_t up[2]   = { 0, 0 };
    s_inCon->setValue(down, 2);
    s_inCon->notify();
    delay(20);
    s_inCon->setValue(up, 2);
    s_inCon->notify();
    delay(10);
    return true;
}

bool sendMouse(uint8_t buttons, int8_t dx, int8_t dy, int8_t wheel) {
    if (!s_inMou || !isConnected()) return false;
    uint8_t rep[4] = { buttons, (uint8_t)dx, (uint8_t)dy, (uint8_t)wheel };
    s_inMou->setValue(rep, sizeof(rep));
    s_inMou->notify();
    return true;
}

bool sendAction(const String& action) {
    String a = action; a.toLowerCase(); a.trim();
    if (a == "next" || a == "pgdn")       return sendKey(0, 0x4E); // Page Down
    if (a == "prev" || a == "pgup")       return sendKey(0, 0x4B); // Page Up
    if (a == "right")                     return sendKey(0, 0x4F);
    if (a == "left")                      return sendKey(0, 0x50);
    if (a == "down")                      return sendKey(0, 0x51);
    if (a == "up")                        return sendKey(0, 0x52);
    if (a == "start" || a == "f5")        return sendKey(0, 0x3E); // F5
    if (a == "black")                     return sendKey(0, 0x05); // 'b' (black screen in PowerPoint/Slides)
    if (a == "esc")                       return sendKey(0, 0x29);
    if (a == "enter")                     return sendKey(0, 0x28);
    if (a == "space")                     return sendKey(0, 0x2C);
    if (a == "tab")                       return sendKey(0, 0x2B);
    if (a == "backspace")                 return sendKey(0, 0x2A);
    if (a == "play" || a == "pause")      return sendConsumer(0x00CD);
    if (a == "media_next")                return sendConsumer(0x00B5);
    if (a == "media_prev")                return sendConsumer(0x00B6);
    if (a == "volup")                     return sendConsumer(0x00E9);
    if (a == "voldown")                   return sendConsumer(0x00EA);
    if (a == "mute")                      return sendConsumer(0x00E2);
    if (a == "home")                      return sendConsumer(0x0223);
    if (a == "click") {
        sendMouse(1, 0, 0, 0); delay(25); return sendMouse(0, 0, 0, 0);
    }
    if (a == "rclick") {
        sendMouse(2, 0, 0, 0); delay(25); return sendMouse(0, 0, 0, 0);
    }
    return false;
}

} // namespace bleremote
