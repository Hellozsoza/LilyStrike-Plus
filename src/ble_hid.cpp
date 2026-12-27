// ============================================================================
// ble_hid.cpp - BLE HID Host -> USB HID Pass-through Bridge (Bluetooth Dongle)
// ----------------------------------------------------------------------------
// Uses NimBLE-Arduino 2.x (BLE Central / HOGP Client) to connect & bond with
// up to 3 simultaneous BLE keyboards, BLE mice, and BLE game controllers,
// forwarding incoming HID reports to TinyUSB (USBHIDKeyboard, USBHIDMouse,
// USBHIDGamepad) so the T-Dongle S3 Plus acts as a wireless Bluetooth dongle.
// ============================================================================
#include "ble_hid.h"
#include "config.h"
#include "ducky.h"
#include "hw.h"
#include "msc.h"
#include <NimBLEDevice.h>
#include <ArduinoJson.h>
#include <SD_MMC.h>
#include <LittleFS.h>
#include <vector>

extern void sdLock();
extern void sdUnlock();

namespace blehid {

static const char* BLE_SAVE_PATH = "/ble_devices.json";
static const int   MAX_CONNECTED = 3;

static const NimBLEUUID UUID_HID_SERVICE((uint16_t)0x1812);
static const NimBLEUUID UUID_HID_INFO((uint16_t)0x2A4A);
static const NimBLEUUID UUID_HID_REPORT_MAP((uint16_t)0x2A4B);
static const NimBLEUUID UUID_HID_CONTROL((uint16_t)0x2A4C);
static const NimBLEUUID UUID_HID_REPORT((uint16_t)0x2A4D);
static const NimBLEUUID UUID_HID_PROTO_MODE((uint16_t)0x2A4E);
static const NimBLEUUID UUID_BOOT_KB_IN((uint16_t)0x2A22);
static const NimBLEUUID UUID_BOOT_MOUSE_IN((uint16_t)0x2A33);
static const NimBLEUUID UUID_REPORT_REF((uint16_t)0x2908);

struct ScannedDev {
    String   addr;
    uint8_t  addrType;
    String   name;
    int      rssi;
    uint16_t appearance;
    bool     isHid;
    DeviceKind guess;
};

struct SavedDev {
    String     addr;
    uint8_t    addrType;
    String     name;
    DeviceKind kind;
    bool       autoConnect;
};

struct ConnectedSlot {
    bool          used = false;
    String        addr;
    uint8_t       addrType = 0;
    String        name;
    DeviceKind    configuredKind = KIND_AUTO;
    DeviceKind    detectedKind   = KIND_AUTO;
    NimBLEClient* client = nullptr;
    uint32_t      reports = 0;
    uint32_t      connectedAt = 0;
    bool          hasKbReport = false;
    bool          hasMouseReport = false;
    bool          hasGamepadReport = false;
};

static SemaphoreHandle_t s_mtx = nullptr;
static bool s_bleReady = false;
static volatile bool s_scanning = false;
static volatile bool s_connecting = false;
static String s_connectingAddr;
static String s_lastStatus = "Idle";
static bool s_autoReconnect = true;
static uint32_t s_lastAutoTry = 0;
static bool s_showAllScan = false;

static std::vector<ScannedDev> s_scanResults;
static std::vector<SavedDev>   s_saved;
static ConnectedSlot           s_slots[MAX_CONNECTED];

static void lockBle()   { if (s_mtx) xSemaphoreTake(s_mtx, portMAX_DELAY); }
static void unlockBle() { if (s_mtx) xSemaphoreGive(s_mtx); }

const char* kindName(DeviceKind k) {
    switch (k) {
        case KIND_KEYBOARD: return "keyboard";
        case KIND_MOUSE:    return "mouse";
        case KIND_GAMEPAD:  return "gamepad";
        default:            return "auto";
    }
}

DeviceKind parseKind(const String& s) {
    String l = s; l.toLowerCase(); l.trim();
    if (l == "keyboard" || l == "kb") return KIND_KEYBOARD;
    if (l == "mouse")                 return KIND_MOUSE;
    if (l == "gamepad" || l == "controller" || l == "joystick") return KIND_GAMEPAD;
    return KIND_AUTO;
}

static DeviceKind guessFromAppearance(uint16_t app) {
    if (app == 961) return KIND_KEYBOARD;
    if (app == 962) return KIND_MOUSE;
    if (app == 963 || app == 964) return KIND_GAMEPAD;
    return KIND_AUTO;
}

static DeviceKind guessFromName(const String& n) {
    String l = n; l.toLowerCase();
    if (l.indexOf("keyboard") >= 0 || l.indexOf("keychron") >= 0 || l.indexOf("kbd") >= 0)
        return KIND_KEYBOARD;
    if (l.indexOf("mouse") >= 0 || l.indexOf("mx master") >= 0 || l.indexOf("mx anywhere") >= 0 || l.indexOf("trackball") >= 0)
        return KIND_MOUSE;
    if (l.indexOf("xbox") >= 0 || l.indexOf("controller") >= 0 || l.indexOf("gamepad") >= 0 ||
        l.indexOf("8bitdo") >= 0 || l.indexOf("joy-con") >= 0 || l.indexOf("dual") >= 0 || l.indexOf("pro controller") >= 0)
        return KIND_GAMEPAD;
    return KIND_AUTO;
}

// Scan raw HID Report Map bytes for Generic Desktop usage declarations:
//   0x05 0x01 0x09 0x06 -> Keyboard
//   0x05 0x01 0x09 0x02 -> Mouse
//   0x05 0x01 0x09 0x05 / 0x04 -> Gamepad / Joystick
static void inspectReportMap(const uint8_t* data, size_t len, bool& hasKb, bool& hasMouse, bool& hasPad) {
    for (size_t i = 0; i + 3 < len; i++) {
        if (data[i] == 0x05 && data[i+1] == 0x01 && data[i+2] == 0x09) {
            uint8_t u = data[i+3];
            if (u == 0x06) hasKb = true;
            else if (u == 0x02) hasMouse = true;
            else if (u == 0x05 || u == 0x04) hasPad = true;
        }
    }
}

static int8_t clamp8(int32_t v) {
    if (v > 127)  return 127;
    if (v < -127) return -127;
    return (int8_t)v;
}

static int16_t signExtend12(uint16_t v) {
    v &= 0x0FFF;
    return (v & 0x0800) ? (int16_t)(v | 0xF000) : (int16_t)v;
}

// ---- HID Report Parsers (BLE -> TinyUSB) -----------------------------------
static void forwardKeyboardReport(const uint8_t* d, size_t len) {
    if (len < 3) return;
    // Standard 8-byte boot/input report: [mod, reserved, k0..k5]
    // Some BLE keyboards prepend a 1-byte report ID (9 bytes)
    const uint8_t* p = d;
    size_t n = len;
    if (n == 9 && d[2] == 0) { p = d + 1; n = 8; }
    uint8_t mod = p[0];
    uint8_t keys[6] = {0};
    size_t start = (n >= 8) ? 2 : 1;
    for (size_t i = 0; i < 6 && (start + i) < n; i++) keys[i] = p[start + i];
    ducky::hidKeyboardRaw(mod, keys);
}

static void forwardMouseReport(const uint8_t* d, size_t len) {
    if (len < 3) return;
    uint8_t buttons = d[0] & 0x1F;
    int32_t dx = 0, dy = 0, wheel = 0, pan = 0;
    if (len == 3) {
        dx = (int8_t)d[1];
        dy = (int8_t)d[2];
    } else if (len == 4) {
        dx = (int8_t)d[1];
        dy = (int8_t)d[2];
        wheel = (int8_t)d[3];
    } else if (len == 5) {
        // Either [btn, dx8, dy8, wheel8, pan8] or [btn, 12-bit X/Y (3B), wheel8]
        // 12-bit packed mice use 5 bytes [btn, x_lo, (y_lo<<4)|x_hi, y_hi, wheel]
        // or 6 bytes [btn, 0, x_lo, ...] — standard 5-byte is [btn, dx, dy, wheel, pan]
        dx = (int8_t)d[1];
        dy = (int8_t)d[2];
        wheel = (int8_t)d[3];
        pan = (int8_t)d[4];
    } else if (len == 6) {
        // Common BLE mouse 12-bit XY: [btn, x_lo, x_hi|y_lo, y_hi, wheel, pan]
        // OR 16-bit XY: [btn, dx_lo, dx_hi, dy_lo, dy_hi, wheel]
        int16_t x16 = (int16_t)(d[1] | (d[2] << 8));
        int16_t y16 = (int16_t)(d[3] | (d[4] << 8));
        dx = x16;
        dy = y16;
        wheel = (int8_t)d[5];
    } else {
        // 7+ bytes: common Logitech / modern BLE mouse [btn, 0, 12-bit X/Y, wheel, pan]
        // or [btn, dx16, dy16, wheel, pan]
        if (d[1] == 0 && len >= 7) {
            uint16_t ux = (uint16_t)d[2] | (((uint16_t)(d[3] & 0x0F)) << 8);
            uint16_t uy = (uint16_t)((d[3] >> 4) & 0x0F) | (((uint16_t)d[4]) << 4);
            dx = signExtend12(ux);
            dy = signExtend12(uy);
            wheel = (int8_t)d[5];
            pan   = (int8_t)d[6];
        } else {
            dx = (int16_t)(d[1] | (d[2] << 8));
            dy = (int16_t)(d[3] | (d[4] << 8));
            wheel = (int8_t)d[5];
            if (len > 6) pan = (int8_t)d[6];
        }
    }
    ducky::hidMouseRaw(buttons, clamp8(dx), clamp8(dy), clamp8(wheel), clamp8(pan));
}

static void forwardGamepadReport(const uint8_t* d, size_t len) {
    if (len < 6) return;
    // Xbox One S / Series X|S BLE standard 16-byte input report:
    //   [0..1]  LX (u16 LE, 0..65535, center 32768)
    //   [2..3]  LY (u16 LE, 0..65535, center 32768)
    //   [4..5]  RX (u16 LE, 0..65535, center 32768)
    //   [6..7]  RY (u16 LE, 0..65535, center 32768)
    //   [8..9]  LT (u16 LE, 0..1023)
    //   [10..11] RT (u16 LE, 0..1023)
    //   [12]    HAT (0=center, 1=N..8=NW)
    //   [13..14] Buttons (bit0=A, bit1=B, bit3=X, bit4=Y, bit6=LB, bit7=RB,
    //                     bit10=View/Select, bit11=Menu/Start, bit12=Guide,
    //                     bit13=LS, bit14=RS)
    //   [15]    Share / extra
    if (len >= 15) {
        auto u16 = [&](size_t off) -> uint16_t { return (uint16_t)d[off] | ((uint16_t)d[off+1] << 8); };
        int8_t lx = clamp8(((int32_t)u16(0) - 32768) / 256);
        int8_t ly = clamp8(((int32_t)u16(2) - 32768) / 256);
        int8_t rx = clamp8(((int32_t)u16(4) - 32768) / 256);
        int8_t ry = clamp8(((int32_t)u16(6) - 32768) / 256);
        int8_t lt = clamp8(((int32_t)(u16(8)  & 0x3FF) * 254 / 1023) - 127);
        int8_t rt = clamp8(((int32_t)(u16(10) & 0x3FF) * 254 / 1023) - 127);
        uint8_t hat = (d[12] <= 8) ? d[12] : 0;
        uint16_t raw = u16(13);
        uint32_t btns = 0;
        if (raw & (1 << 0))  btns |= (1UL << 0);   // A
        if (raw & (1 << 1))  btns |= (1UL << 1);   // B
        if (raw & (1 << 3))  btns |= (1UL << 3);   // X
        if (raw & (1 << 4))  btns |= (1UL << 4);   // Y
        if (raw & (1 << 6))  btns |= (1UL << 6);   // LB / TL
        if (raw & (1 << 7))  btns |= (1UL << 7);   // RB / TR
        if (raw & (1 << 10)) btns |= (1UL << 10);  // Select / View
        if (raw & (1 << 11)) btns |= (1UL << 11);  // Start / Menu
        if (raw & (1 << 12)) btns |= (1UL << 12);  // Mode / Guide
        if (raw & (1 << 13)) btns |= (1UL << 13);  // ThumbL
        if (raw & (1 << 14)) btns |= (1UL << 14);  // ThumbR
        ducky::hidGamepadRaw(lx, ly, rx, ry, lt, rt, hat, btns);
        return;
    }
    // Generic 8-bit BLE gamepad (e.g. 8BitDo / Android HID):
    //   [0] LX (0..255), [1] LY (0..255), [2] RX (0..255), [3] RY (0..255),
    //   [4] HAT (low nibble), [5..6] buttons, [7..8] triggers (optional)
    int8_t lx = clamp8((int32_t)d[0] - 128);
    int8_t ly = clamp8((int32_t)d[1] - 128);
    int8_t rx = clamp8((int32_t)d[2] - 128);
    int8_t ry = clamp8((int32_t)d[3] - 128);
    uint8_t hat = d[4] & 0x0F;
    if (hat > 8) hat = 0;
    uint32_t btns = d[5];
    if (len > 6) btns |= ((uint32_t)d[6] << 8);
    int8_t lt = (len > 7) ? clamp8((int32_t)d[7] - 128) : -127;
    int8_t rt = (len > 8) ? clamp8((int32_t)d[8] - 128) : -127;
    ducky::hidGamepadRaw(lx, ly, rx, ry, lt, rt, hat, btns);
}

static void releaseAllForKind(DeviceKind k) {
    if (k == KIND_KEYBOARD || k == KIND_AUTO) {
        uint8_t z[6] = {0};
        ducky::hidKeyboardRaw(0, z);
    }
    if (k == KIND_MOUSE || k == KIND_AUTO) {
        ducky::hidMouseRaw(0, 0, 0, 0, 0);
    }
    if (k == KIND_GAMEPAD || k == KIND_AUTO) {
        ducky::hidGamepadRaw(0, 0, 0, 0, -127, -127, 0, 0);
    }
}

// ---- Persistence (/ble_devices.json on SD or LittleFS) ----------------------
static void saveDevicesToStorage() {
    JsonDocument doc;
    doc["autoReconnect"] = s_autoReconnect;
    JsonArray arr = doc["devices"].to<JsonArray>();
    for (const auto& d : s_saved) {
        JsonObject o = arr.add<JsonObject>();
        o["addr"]        = d.addr;
        o["addrType"]    = d.addrType;
        o["name"]        = d.name;
        o["kind"]        = kindName(d.kind);
        o["autoConnect"] = d.autoConnect;
    }
    String json;
    serializeJsonPretty(doc, json);

    if (!msc::active() && SD_MMC.cardType() != CARD_NONE) {
        sdLock();
        File f = SD_MMC.open(BLE_SAVE_PATH, FILE_WRITE);
        if (f) { f.print(json); f.close(); }
        sdUnlock();
    }
    File lf = LittleFS.open(BLE_SAVE_PATH, FILE_WRITE);
    if (lf) { lf.print(json); lf.close(); }
}

static void loadDevicesFromStorage() {
    s_saved.clear();
    String json;
    if (!msc::active() && SD_MMC.cardType() != CARD_NONE) {
        sdLock();
        File f = SD_MMC.open(BLE_SAVE_PATH, FILE_READ);
        if (f && !f.isDirectory()) { json = f.readString(); f.close(); }
        else if (f) f.close();
        sdUnlock();
    }
    if (!json.length() && LittleFS.exists(BLE_SAVE_PATH)) {
        File lf = LittleFS.open(BLE_SAVE_PATH, FILE_READ);
        if (lf) { json = lf.readString(); lf.close(); }
    }
    if (!json.length()) return;
    JsonDocument doc;
    if (deserializeJson(doc, json)) return;
    if (doc["autoReconnect"].is<bool>()) s_autoReconnect = doc["autoReconnect"].as<bool>();
    if (!doc["devices"].is<JsonArray>()) return;
    for (JsonObject o : doc["devices"].as<JsonArray>()) {
        SavedDev d;
        d.addr        = o["addr"] | "";
        d.addrType    = o["addrType"] | 0;
        d.name        = o["name"] | "BLE Device";
        d.kind        = parseKind(o["kind"] | "auto");
        d.autoConnect = o["autoConnect"] | true;
        if (d.addr.length() >= 11) s_saved.push_back(d);
    }
}

static void upsertSavedDevice(const String& addr, uint8_t addrType, const String& name, DeviceKind kind) {
    for (auto& d : s_saved) {
        if (d.addr.equalsIgnoreCase(addr)) {
            d.addrType = addrType;
            if (name.length()) d.name = name;
            if (kind != KIND_AUTO || d.kind == KIND_AUTO) d.kind = kind;
            d.autoConnect = true;
            saveDevicesToStorage();
            return;
        }
    }
    SavedDev nd;
    nd.addr = addr;
    nd.addrType = addrType;
    nd.name = name.length() ? name : addr;
    nd.kind = kind;
    nd.autoConnect = true;
    s_saved.push_back(nd);
    saveDevicesToStorage();
}

// ---- NimBLE Init & Callbacks ------------------------------------------------
void ensureInitialized() {
    if (s_bleReady) return;
    if (!NimBLEDevice::isInitialized()) {
        NimBLEDevice::init("LilyStrike-Plus");
        NimBLEDevice::setMTU(517);
        NimBLEDevice::setPower(ESP_PWR_LVL_P9);
        // Bonding + Secure Connections (Just Works) — required by BLE keyboards/mice/Xbox
        NimBLEDevice::setSecurityAuth(true, false, true);
        NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
    }
    s_bleReady = true;
    logLine("ble: NimBLE stack initialized (dual-role Central + Peripheral)");
}

static void ensureBleInit() {
    ensureInitialized();
}

class HidClientCallbacks : public NimBLEClientCallbacks {
    void onDisconnect(NimBLEClient* pClient, int reason) override {
        String addr = String(pClient->getPeerAddress().toString().c_str());
        DeviceKind relKind = KIND_AUTO;
        lockBle();
        for (int i = 0; i < MAX_CONNECTED; i++) {
            if (s_slots[i].used && s_slots[i].client == pClient) {
                relKind = (s_slots[i].configuredKind != KIND_AUTO) ? s_slots[i].configuredKind : s_slots[i].detectedKind;
                s_slots[i].used = false;
                s_slots[i].client = nullptr;
                break;
            }
        }
        s_lastStatus = "Disconnected: " + addr;
        unlockBle();
        releaseAllForKind(relKind);
        logLine("ble: disconnected " + addr + " (reason " + String(reason) + ")");
    }
};
static HidClientCallbacks s_clientCb;

static int findSlotByAddr(const String& addr) {
    for (int i = 0; i < MAX_CONNECTED; i++) {
        if (s_slots[i].used && s_slots[i].addr.equalsIgnoreCase(addr)) return i;
    }
    return -1;
}

static int findFreeSlot() {
    for (int i = 0; i < MAX_CONNECTED; i++) if (!s_slots[i].used) return i;
    return -1;
}

// ---- Background Scan Task ---------------------------------------------------
struct ScanArgs { uint32_t durationMs; bool showAll; };

static void scanTask(void* pv) {
    auto* a = (ScanArgs*)pv;
    uint32_t dur = a->durationMs;
    bool showAll = a->showAll;
    delete a;

    ensureBleInit();
    NimBLEScan* scan = NimBLEDevice::getScan();
    scan->setActiveScan(true);
    scan->setInterval(45);
    scan->setWindow(15);
    scan->clearResults();

    logLine("ble: scanning for " + String(dur / 1000) + "s...");
    NimBLEScanResults results = scan->getResults(dur, false);

    std::vector<ScannedDev> found;
    int count = results.getCount();
    for (int i = 0; i < count; i++) {
        const NimBLEAdvertisedDevice* dev = results.getDevice(i);
        if (!dev) continue;
        bool hasHidSvc = dev->isAdvertisingService(UUID_HID_SERVICE);
        uint16_t app = dev->haveAppearance() ? dev->getAppearance() : 0;
        bool isHidApp = (app >= 960 && app <= 968);
        String name = dev->haveName() ? String(dev->getName().c_str()) : String("");
        DeviceKind guess = guessFromAppearance(app);
        if (guess == KIND_AUTO && name.length()) guess = guessFromName(name);
        bool isHid = hasHidSvc || isHidApp || (guess != KIND_AUTO);

        if (!showAll && !isHid) continue;

        ScannedDev sd;
        sd.addr       = String(dev->getAddress().toString().c_str());
        sd.addrType   = dev->getAddress().getType();
        sd.name       = name.length() ? name : String("(unnamed)");
        sd.rssi       = dev->getRSSI();
        sd.appearance = app;
        sd.isHid      = isHid;
        sd.guess      = guess;
        found.push_back(sd);
    }
    // Sort HID devices first, then by strongest RSSI
    for (size_t i = 0; i < found.size(); i++) {
        for (size_t j = i + 1; j < found.size(); j++) {
            bool swap = false;
            if (found[j].isHid && !found[i].isHid) swap = true;
            else if (found[j].isHid == found[i].isHid && found[j].rssi > found[i].rssi) swap = true;
            if (swap) std::swap(found[i], found[j]);
        }
    }

    lockBle();
    s_scanResults = std::move(found);
    s_scanning = false;
    s_lastStatus = "Scan complete: " + String(s_scanResults.size()) + " device(s) found";
    unlockBle();
    logLine("ble: " + s_lastStatus);
    vTaskDelete(nullptr);
}

// ---- Background Connect Task ------------------------------------------------
struct ConnectArgs {
    String addr;
    uint8_t addrType;
    String name;
    DeviceKind kind;
    bool fromAuto;
};

static void connectTask(void* pv) {
    auto* a = (ConnectArgs*)pv;
    String addr = a->addr;
    uint8_t addrType = a->addrType;
    String name = a->name;
    DeviceKind kind = a->kind;
    bool fromAuto = a->fromAuto;
    delete a;

    ensureBleInit();

    lockBle();
    if (findSlotByAddr(addr) >= 0) {
        s_connecting = false;
        s_connectingAddr = "";
        unlockBle();
        vTaskDelete(nullptr);
        return;
    }
    int slotIdx = findFreeSlot();
    if (slotIdx < 0) {
        s_lastStatus = "Max 3 BLE devices already connected";
        s_connecting = false;
        s_connectingAddr = "";
        unlockBle();
        vTaskDelete(nullptr);
        return;
    }
    unlockBle();

    NimBLEAddress bleAddr(addr.c_str(), addrType);
    NimBLEClient* client = NimBLEDevice::getClientByPeerAddress(bleAddr);
    if (!client) client = NimBLEDevice::createClient(bleAddr);
    if (!client) {
        lockBle();
        s_lastStatus = "Failed to allocate BLE client";
        s_connecting = false;
        s_connectingAddr = "";
        unlockBle();
        vTaskDelete(nullptr);
        return;
    }
    client->setClientCallbacks(&s_clientCb, false);
    client->setConnectionParams(6, 12, 0, 200); // fast low-latency HID interval (7.5-15ms)
    client->setConnectTimeout(6000);

    if (!fromAuto) logLine("ble: connecting to " + name + " (" + addr + ")...");
    if (!client->connect()) {
        if (!fromAuto) logLine("ble: connect failed to " + addr);
        lockBle();
        if (!fromAuto) s_lastStatus = "Failed to connect to " + name;
        s_connecting = false;
        s_connectingAddr = "";
        unlockBle();
        vTaskDelete(nullptr);
        return;
    }

    // BLE HID devices require an encrypted/bonded link before reporting
    if (!client->secureConnection(false)) {
        logLine("ble: pairing/security warning for " + addr + " (continuing)");
    }

    NimBLERemoteService* hidSvc = client->getService(UUID_HID_SERVICE);
    if (!hidSvc) {
        logLine("ble: device " + addr + " has no HID service (0x1812)");
        client->disconnect();
        lockBle();
        s_lastStatus = name + " has no BLE HID service (0x1812)";
        s_connecting = false;
        s_connectingAddr = "";
        unlockBle();
        vTaskDelete(nullptr);
        return;
    }

    bool hasKb = false, hasMouse = false, hasPad = false;
    // Inspect HID Report Map (0x2A4B) to auto-detect Keyboard / Mouse / Gamepad
    NimBLERemoteCharacteristic* rmap = hidSvc->getCharacteristic(UUID_HID_REPORT_MAP);
    if (rmap && rmap->canRead()) {
        NimBLEAttValue val = rmap->readValue();
        if (val.size() > 0) {
            inspectReportMap(val.data(), val.size(), hasKb, hasMouse, hasPad);
        }
    }

    // Ensure Report Protocol Mode (1) if characteristic exists
    NimBLERemoteCharacteristic* pmode = hidSvc->getCharacteristic(UUID_HID_PROTO_MODE);
    if (pmode && pmode->canWriteNoResponse()) {
        uint8_t reportMode = 1;
        pmode->writeValue(&reportMode, 1, false);
    }

    DeviceKind detKind = kind;
    if (detKind == KIND_AUTO) {
        if (hasPad)        detKind = KIND_GAMEPAD;
        else if (hasKb && !hasMouse) detKind = KIND_KEYBOARD;
        else if (hasMouse && !hasKb) detKind = KIND_MOUSE;
        else               detKind = guessFromName(name);
    }

    lockBle();
    ConnectedSlot& sl = s_slots[slotIdx];
    sl.used             = true;
    sl.addr             = addr;
    sl.addrType         = addrType;
    sl.name             = name;
    sl.configuredKind   = kind;
    sl.detectedKind     = detKind;
    sl.client           = client;
    sl.reports          = 0;
    sl.connectedAt      = millis();
    sl.hasKbReport      = hasKb;
    sl.hasMouseReport   = hasMouse;
    sl.hasGamepadReport = hasPad;
    unlockBle();

    // Subscribe to all Input Report characteristics (0x2A4D, plus boot chars fallback)
    int subCount = 0;
    const auto& chars = hidSvc->getCharacteristics(true);
    for (NimBLERemoteCharacteristic* ch : chars) {
        if (!ch || !ch->canNotify()) continue;
        bool isReport    = (ch->getUUID() == UUID_HID_REPORT);
        bool isBootKb    = (ch->getUUID() == UUID_BOOT_KB_IN);
        bool isBootMouse = (ch->getUUID() == UUID_BOOT_MOUSE_IN);
        if (!isReport && !isBootKb && !isBootMouse) continue;

        if (isReport) {
            NimBLERemoteDescriptor* ref = ch->getDescriptor(UUID_REPORT_REF);
            if (ref) {
                NimBLEAttValue rv = ref->readValue();
                // Byte 1 = Report Type (1 = Input, 2 = Output, 3 = Feature)
                if (rv.size() >= 2 && rv.data()[1] != 1) continue;
            }
        }

        DeviceKind charHint = KIND_AUTO;
        if (isBootKb)    charHint = KIND_KEYBOARD;
        if (isBootMouse) charHint = KIND_MOUSE;

        bool ok = ch->subscribe(true, [slotIdx, charHint](NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
            if (!data || len == 0 || slotIdx < 0 || slotIdx >= MAX_CONNECTED) return;
            ConnectedSlot& s = s_slots[slotIdx];
            if (!s.used) return;
            s.reports++;

            DeviceKind k = (s.configuredKind != KIND_AUTO) ? s.configuredKind : charHint;
            if (k == KIND_AUTO) k = s.detectedKind;
            if (k == KIND_AUTO) {
                // Length-based fallback if neither Report Map nor Appearance gave a hint
                if (len >= 14)      k = KIND_GAMEPAD;
                else if (len == 8)  k = KIND_KEYBOARD;
                else if (len <= 7)  k = KIND_MOUSE;
                else                k = KIND_GAMEPAD;
            }

            if (k == KIND_KEYBOARD)     forwardKeyboardReport(data, len);
            else if (k == KIND_MOUSE)   forwardMouseReport(data, len);
            else if (k == KIND_GAMEPAD) forwardGamepadReport(data, len);
        }, true);
        if (ok) subCount++;
    }

    lockBle();
    upsertSavedDevice(addr, addrType, name, kind != KIND_AUTO ? kind : detKind);
    s_lastStatus = "Connected to " + name + " (" + String(kindName(detKind)) + ", " + String(subCount) + " report stream" + (subCount == 1 ? "" : "s") + ")";
    s_connecting = false;
    s_connectingAddr = "";
    unlockBle();

    logLine("ble: " + s_lastStatus);
    vTaskDelete(nullptr);
}

// ---- Public API -------------------------------------------------------------
void init() {
    if (!s_mtx) s_mtx = xSemaphoreCreateMutex();
    loadDevicesFromStorage();
    if (!s_saved.empty() && s_autoReconnect) {
        ensureBleInit();
        logLine("ble: " + String(s_saved.size()) + " saved BLE HID device(s) ready for auto-reconnect");
    }
}

void handle() {
    if (!s_autoReconnect || !s_bleReady || s_scanning || s_connecting) return;
    if (millis() - s_lastAutoTry < 12000) return;
    s_lastAutoTry = millis();

    lockBle();
    SavedDev target;
    bool haveTarget = false;
    for (const auto& d : s_saved) {
        if (!d.autoConnect) continue;
        if (findSlotByAddr(d.addr) < 0 && findFreeSlot() >= 0) {
            target = d;
            haveTarget = true;
            break;
        }
    }
    if (haveTarget) {
        s_connecting = true;
        s_connectingAddr = target.addr;
    }
    unlockBle();

    if (haveTarget) {
        auto* a = new ConnectArgs{target.addr, target.addrType, target.name, target.kind, true};
        xTaskCreatePinnedToCore(connectTask, "ble_reconn", 6144, a, 1, nullptr, 0);
    }
}

bool startScan(uint32_t durationMs, bool showAll) {
    if (s_scanning || s_connecting) return false;
    if (durationMs < 1500) durationMs = 1500;
    if (durationMs > 10000) durationMs = 10000;
    lockBle();
    s_scanning = true;
    s_showAllScan = showAll;
    s_lastStatus = "Scanning for BLE HID devices...";
    unlockBle();
    auto* a = new ScanArgs{durationMs, showAll};
    xTaskCreatePinnedToCore(scanTask, "ble_scan", 6144, a, 1, nullptr, 0);
    return true;
}

bool connect(const String& addr, uint8_t addrType, const String& name, DeviceKind kind) {
    if (!addr.length() || s_connecting) return false;
    if (s_scanning && s_bleReady) {
        NimBLEDevice::getScan()->stop();
        s_scanning = false;
    }
    lockBle();
    if (findSlotByAddr(addr) >= 0) { unlockBle(); return true; }
    s_connecting = true;
    s_connectingAddr = addr;
    s_lastStatus = "Connecting to " + (name.length() ? name : addr) + "...";
    unlockBle();
    auto* a = new ConnectArgs{addr, addrType, name.length() ? name : addr, kind, false};
    xTaskCreatePinnedToCore(connectTask, "ble_conn", 6144, a, 1, nullptr, 0);
    return true;
}

bool disconnect(const String& addr) {
    lockBle();
    NimBLEClient* c = nullptr;
    for (int i = 0; i < MAX_CONNECTED; i++) {
        if (s_slots[i].used && s_slots[i].addr.equalsIgnoreCase(addr)) {
            c = s_slots[i].client;
            break;
        }
    }
    // Pause auto-reconnect on manual disconnect until user connects again
    for (auto& d : s_saved) {
        if (d.addr.equalsIgnoreCase(addr)) { d.autoConnect = false; saveDevicesToStorage(); break; }
    }
    unlockBle();
    if (c && c->isConnected()) c->disconnect();
    return true;
}

bool forget(const String& addr) {
    disconnect(addr);
    uint8_t addrType = 0;
    lockBle();
    for (auto it = s_saved.begin(); it != s_saved.end(); ++it) {
        if (it->addr.equalsIgnoreCase(addr)) {
            addrType = it->addrType;
            s_saved.erase(it);
            break;
        }
    }
    saveDevicesToStorage();
    s_lastStatus = "Forgot " + addr;
    unlockBle();
    if (s_bleReady) {
        NimBLEDevice::deleteBond(NimBLEAddress(addr.c_str(), addrType));
    }
    logLine("ble: forgot " + addr);
    return true;
}

bool setKind(const String& addr, DeviceKind kind) {
    lockBle();
    for (int i = 0; i < MAX_CONNECTED; i++) {
        if (s_slots[i].used && s_slots[i].addr.equalsIgnoreCase(addr)) {
            s_slots[i].configuredKind = kind;
        }
    }
    for (auto& d : s_saved) {
        if (d.addr.equalsIgnoreCase(addr)) { d.kind = kind; saveDevicesToStorage(); break; }
    }
    unlockBle();
    return true;
}

void setAutoReconnect(bool enabled) {
    lockBle();
    s_autoReconnect = enabled;
    saveDevicesToStorage();
    unlockBle();
}

bool isScanning()   { return (bool)s_scanning; }
bool isConnecting() { return (bool)s_connecting; }

int connectedCount() {
    int n = 0;
    lockBle();
    for (int i = 0; i < MAX_CONNECTED; i++) {
        if (s_slots[i].used) n++;
    }
    unlockBle();
    return n;
}

static bool looksLikeMac(const String& s) {
    if (s.length() != 17) return false;
    for (int i = 0; i < 17; i++) {
        char c = s[i];
        if ((i % 3) == 2) { if (c != ':') return false; }
        else if (!isxdigit((unsigned char)c)) return false;
    }
    return true;
}

// Resolve a MAC address or device name (case-insensitive) across connected,
// saved, and recently scanned lists. Caller must NOT hold lockBle().
static bool resolveQuery(const String& q, String& outAddr, uint8_t& outType,
                         String& outName, DeviceKind& outKind) {
    String needle = q; needle.trim();
    if (!needle.length()) return false;
    lockBle();
    for (int i = 0; i < MAX_CONNECTED; i++) {
        if (!s_slots[i].used) continue;
        if (s_slots[i].addr.equalsIgnoreCase(needle) ||
            (s_slots[i].name.length() && s_slots[i].name.equalsIgnoreCase(needle))) {
            outAddr = s_slots[i].addr;
            outType = s_slots[i].addrType;
            outName = s_slots[i].name;
            outKind = s_slots[i].configuredKind != KIND_AUTO ? s_slots[i].configuredKind : s_slots[i].detectedKind;
            unlockBle();
            return true;
        }
    }
    for (const auto& d : s_saved) {
        if (d.addr.equalsIgnoreCase(needle) ||
            (d.name.length() && d.name.equalsIgnoreCase(needle))) {
            outAddr = d.addr;
            outType = d.addrType;
            outName = d.name;
            outKind = d.kind;
            unlockBle();
            return true;
        }
    }
    for (const auto& s : s_scanResults) {
        if (s.addr.equalsIgnoreCase(needle) ||
            (s.name.length() && s.name.equalsIgnoreCase(needle))) {
            outAddr = s.addr;
            outType = s.addrType;
            outName = s.name;
            outKind = s.guess;
            unlockBle();
            return true;
        }
    }
    unlockBle();
    if (looksLikeMac(needle)) {
        outAddr = needle;
        outType = 0;
        outName = needle;
        outKind = KIND_AUTO;
        return true;
    }
    return false;
}

bool isConnected(const String& addrOrName) {
    String needle = addrOrName; needle.trim();
    lockBle();
    if (!needle.length()) {
        bool any = false;
        for (int i = 0; i < MAX_CONNECTED; i++) if (s_slots[i].used) { any = true; break; }
        unlockBle();
        return any;
    }
    for (int i = 0; i < MAX_CONNECTED; i++) {
        if (!s_slots[i].used) continue;
        if (s_slots[i].addr.equalsIgnoreCase(needle) ||
            (s_slots[i].name.length() && s_slots[i].name.equalsIgnoreCase(needle))) {
            unlockBle();
            return true;
        }
    }
    unlockBle();
    return false;
}

bool connectByQuery(const String& addrOrName, DeviceKind kind) {
    String addr, name;
    uint8_t addrType = 0;
    DeviceKind resolvedKind = KIND_AUTO;
    if (!resolveQuery(addrOrName, addr, addrType, name, resolvedKind)) return false;
    DeviceKind useKind = (kind != KIND_AUTO) ? kind : resolvedKind;
    return connect(addr, addrType, name, useKind);
}

bool disconnectByQuery(const String& addrOrName) {
    String addr, name;
    uint8_t addrType = 0;
    DeviceKind k = KIND_AUTO;
    if (!resolveQuery(addrOrName, addr, addrType, name, k)) return false;
    return disconnect(addr);
}

bool disconnectAll() {
    std::vector<String> addrs;
    lockBle();
    for (int i = 0; i < MAX_CONNECTED; i++) {
        if (s_slots[i].used) addrs.push_back(s_slots[i].addr);
    }
    unlockBle();
    for (const auto& a : addrs) disconnect(a);
    return true;
}

bool forgetByQuery(const String& addrOrName) {
    String addr, name;
    uint8_t addrType = 0;
    DeviceKind k = KIND_AUTO;
    if (!resolveQuery(addrOrName, addr, addrType, name, k)) return false;
    return forget(addr);
}

bool setKindByQuery(const String& addrOrName, DeviceKind kind) {
    String addr, name;
    uint8_t addrType = 0;
    DeviceKind k = KIND_AUTO;
    if (!resolveQuery(addrOrName, addr, addrType, name, k)) return false;
    return setKind(addr, kind);
}

String statusJson() {
    JsonDocument doc;
    lockBle();
    doc["ready"]          = s_bleReady;
    doc["scanning"]       = (bool)s_scanning;
    doc["connecting"]     = (bool)s_connecting;
    doc["connectingAddr"] = s_connectingAddr;
    doc["autoReconnect"]  = s_autoReconnect;
    doc["status"]         = s_lastStatus;

    JsonArray conn = doc["connected"].to<JsonArray>();
    for (int i = 0; i < MAX_CONNECTED; i++) {
        if (!s_slots[i].used) continue;
        JsonObject o = conn.add<JsonObject>();
        o["addr"]     = s_slots[i].addr;
        o["addrType"] = s_slots[i].addrType;
        o["name"]     = s_slots[i].name;
        o["kind"]     = kindName(s_slots[i].configuredKind != KIND_AUTO ? s_slots[i].configuredKind : s_slots[i].detectedKind);
        o["configured"] = kindName(s_slots[i].configuredKind);
        o["reports"]  = s_slots[i].reports;
        o["rssi"]     = (s_slots[i].client && s_slots[i].client->isConnected()) ? s_slots[i].client->getRssi() : 0;
    }

    JsonArray saved = doc["saved"].to<JsonArray>();
    for (const auto& d : s_saved) {
        JsonObject o = saved.add<JsonObject>();
        o["addr"]        = d.addr;
        o["addrType"]    = d.addrType;
        o["name"]        = d.name;
        o["kind"]        = kindName(d.kind);
        o["autoConnect"] = d.autoConnect;
        o["connected"]   = (findSlotByAddr(d.addr) >= 0);
    }

    JsonArray scanned = doc["scanned"].to<JsonArray>();
    for (const auto& s : s_scanResults) {
        JsonObject o = scanned.add<JsonObject>();
        o["addr"]       = s.addr;
        o["addrType"]   = s.addrType;
        o["name"]       = s.name;
        o["rssi"]       = s.rssi;
        o["appearance"] = s.appearance;
        o["isHid"]      = s.isHid;
        o["guess"]      = kindName(s.guess);
        o["connected"]  = (findSlotByAddr(s.addr) >= 0);
    }
    unlockBle();

    String out;
    serializeJson(doc, out);
    return out;
}

} // namespace blehid
