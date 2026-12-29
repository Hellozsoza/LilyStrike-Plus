// ============================================================================
// ble_app.cpp - BLE Companion App GATT Server (Full WebUI API over BLE)
// ============================================================================
#include "ble_app.h"
#include "ble_hid.h"
#include "ble_remote.h"
#include "ble_scanner.h"
#include "config.h"
#include "ducky.h"
#include "hw.h"
#include "phys_ui.h"
#include "version.h"
#include "webserver.h"
#include "websrv_shim.h"
#include <NimBLEDevice.h>
#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

namespace bleapp {

// Custom 128-bit UUIDs for LilyStrike Companion Service
static const char* UUID_SERVICE = "7c4a0001-5b3e-4e8a-9c2d-8f1a2b3c4d00";
static const char* UUID_RPC_RX  = "7c4a0002-5b3e-4e8a-9c2d-8f1a2b3c4d00"; // Phone -> Dongle (WRITE / WRITE_NR)
static const char* UUID_RPC_TX  = "7c4a0003-5b3e-4e8a-9c2d-8f1a2b3c4d00"; // Dongle -> Phone (NOTIFY)
static const char* UUID_EVENTS  = "7c4a0004-5b3e-4e8a-9c2d-8f1a2b3c4d00"; // Dongle -> Phone (NOTIFY, /ws mirror)
static const char* UUID_HID_IN  = "7c4a0005-5b3e-4e8a-9c2d-8f1a2b3c4d00"; // Phone -> Dongle (WRITE_NR, fast binary HID)
static const char* UUID_INFO    = "7c4a0006-5b3e-4e8a-9c2d-8f1a2b3c4d00"; // READ: device/protocol JSON

static const uint8_t FLAG_START = 0x01;
static const uint8_t FLAG_END   = 0x02;
static const size_t  MAX_RX_MSG = 65536;

struct RxMessage {
    uint16_t msgId;
    String   payload;
};

struct HidPacket {
    uint8_t len;
    uint8_t data[24];
};

static NimBLEServer*         s_server  = nullptr;
static NimBLECharacteristic* s_chRx    = nullptr;
static NimBLECharacteristic* s_chTx    = nullptr;
static NimBLECharacteristic* s_chEvt   = nullptr;
static NimBLECharacteristic* s_chHid   = nullptr;
static NimBLECharacteristic* s_chInfo  = nullptr;

static SemaphoreHandle_t     s_stateMtx  = nullptr;
static QueueHandle_t         s_rxQueue   = nullptr;
static QueueHandle_t         s_evtQueue  = nullptr;
static QueueHandle_t         s_hidQueue  = nullptr;

static volatile bool         s_awake     = false;
static volatile bool         s_pairing   = false;
static volatile bool         s_bootAutoBle = false;
static volatile bool         s_wakeReq   = false;
static volatile bool         s_sleepReq  = false;
static volatile bool         s_connected = false;
static volatile bool         s_txSub     = false;
static volatile bool         s_evtSub    = false;
static TaskHandle_t          s_rpcTask   = nullptr;
static volatile uint16_t     s_connHandle = BLE_HS_CONN_HANDLE_NONE;
static volatile uint16_t     s_connMtu    = 23;
static String                s_bleSessionCookie; // "sid=..." bound to active BLE phone connection

// RX chunk reassembly state (accessed only from NimBLE host callback task)
static bool     s_rxActive = false;
static uint16_t s_rxMsgId  = 0;
static uint8_t  s_rxNextSeq = 0;
static String   s_rxBuf;

static uint16_t s_evtMsgId = 1;

static void lockState()   { if (s_stateMtx) xSemaphoreTake(s_stateMtx, portMAX_DELAY); }
static void unlockState() { if (s_stateMtx) xSemaphoreGive(s_stateMtx); }

static void updateInfoChar() {
    if (!s_chInfo) return;
    JsonDocument doc;
    doc["name"]         = "LilyStrike-Plus";
    doc["fw"]           = FW_VERSION;
    doc["proto"]        = 1;
    doc["mtu"]          = (uint16_t)s_connMtu;
    doc["authRequired"] = true;
    doc["maxPayload"]   = (uint32_t)MAX_RX_MSG;
    String out;
    serializeJson(doc, out);
    s_chInfo->setValue(out.c_str());
}

static void releaseAllHid() {
    const uint8_t zeros[6] = {0, 0, 0, 0, 0, 0};
    ducky::hidKeyboardRaw(0, zeros);
    ducky::hidMouseRaw(0, 0, 0, 0, 0);
    ducky::hidGamepadRaw(0, 0, 0, 0, 0, 0, 0, 0);
}

static void sendFramedNotify(NimBLECharacteristic* ch, uint16_t msgId, const String& payload) {
    if (!ch || !s_connected) return;
    uint16_t mtu = s_connMtu;
    size_t maxAtt = (mtu > 23) ? (size_t)(mtu - 3) : 20;
    if (maxAtt > 512) maxAtt = 512;
    size_t maxChunk = (maxAtt > 4) ? (maxAtt - 4) : 16;

    const uint8_t* ptr = (const uint8_t*)payload.c_str();
    size_t total = payload.length();
    size_t offset = 0;
    uint8_t seq = 0;
    std::vector<uint8_t> pkt;
    pkt.reserve(maxAtt);

    do {
        size_t take = (total - offset > maxChunk) ? maxChunk : (total - offset);
        uint8_t flags = 0;
        if (offset == 0) flags |= FLAG_START;
        if (offset + take >= total) flags |= FLAG_END;

        pkt.resize(4 + take);
        pkt[0] = flags;
        pkt[1] = seq++;
        pkt[2] = (uint8_t)(msgId & 0xFF);
        pkt[3] = (uint8_t)((msgId >> 8) & 0xFF);
        if (take > 0) memcpy(pkt.data() + 4, ptr + offset, take);

        ch->setValue(pkt.data(), pkt.size());
        ch->notify();

        offset += take;
        if (offset < total) {
            vTaskDelay(pdMS_TO_TICKS(6)); // gentle pacing so phone BLE buffers don't drop chunks
        }
    } while (offset < total && s_connected);
}

static String extractSidFromHeaders(const String& headers) {
    int start = 0;
    while (start < (int)headers.length()) {
        int nl = headers.indexOf('\n', start);
        if (nl < 0) nl = headers.length();
        String line = headers.substring(start, nl);
        String lower = line; lower.toLowerCase();
        if (lower.startsWith("set-cookie:")) {
            int p = line.indexOf("sid=");
            if (p >= 0) {
                String rest = line.substring(p);
                int semi = rest.indexOf(';');
                if (semi >= 0) rest = rest.substring(0, semi);
                rest.trim();
                return rest; // "sid=..."
            }
        }
        start = nl + 1;
    }
    return "";
}

static void processRpcMessage(const RxMessage& msg) {
    JsonDocument reqDoc;
    DeserializationError err = deserializeJson(reqDoc, msg.payload);
    if (err) {
        JsonDocument errDoc;
        errDoc["id"] = msg.msgId;
        errDoc["s"]  = 400;
        errDoc["b"]  = "{\"ok\":false,\"error\":\"invalid rpc json\"}";
        String out;
        serializeJson(errDoc, out);
        if (s_txSub) sendFramedNotify(s_chTx, msg.msgId, out);
        return;
    }

    uint16_t rpcId = reqDoc["id"] | msg.msgId;
    VirtualRequest vreq;
    vreq.method      = reqDoc["m"] | "GET";
    vreq.path        = reqDoc["p"] | "/";
    vreq.query       = reqDoc["q"] | "";
    vreq.auth        = reqDoc["a"] | "";
    vreq.contentType = reqDoc["ct"] | "application/json";

    if (reqDoc["b"].is<const char*>()) {
        vreq.body = reqDoc["b"].as<const char*>();
    } else if (!reqDoc["b"].isNull()) {
        serializeJson(reqDoc["b"], vreq.body);
    }

    if (reqDoc["c"].is<const char*>()) {
        vreq.cookie = reqDoc["c"].as<const char*>();
    } else {
        lockState();
        vreq.cookie = s_bleSessionCookie;
        unlockState();
    }

    VirtualResponse vresp;
    WebSrvShim* srv = web::webServerPtr();
    if (srv) {
        srv->dispatchVirtual(vreq, vresp);
    } else {
        vresp.code = 503;
        vresp.contentType = "application/json";
        vresp.body = "{\"ok\":false,\"error\":\"web dispatcher unavailable\"}";
    }

    // Track BLE session cookie on login / logout
    if (vreq.path == "/api/login" && vresp.code == 200) {
        String sid = extractSidFromHeaders(vresp.headers);
        if (sid.length()) {
            lockState();
            s_bleSessionCookie = sid;
            unlockState();
            logLine("bleapp: phone app authenticated");
        }
    } else if (vreq.path == "/api/logout") {
        lockState();
        s_bleSessionCookie = "";
        unlockState();
    }

    JsonDocument respDoc;
    respDoc["id"] = rpcId;
    respDoc["s"]  = vresp.code;
    respDoc["ct"] = vresp.contentType;
    if (vresp.headers.length()) respDoc["h"] = vresp.headers;
    respDoc["b"]  = vresp.body;

    String out;
    serializeJson(respDoc, out);
    if (s_txSub) {
        sendFramedNotify(s_chTx, rpcId, out);
    }
}

static void rpcWorkerTask(void*) {
    for (;;) {
        RxMessage* msg = nullptr;
        if (xQueueReceive(s_rxQueue, &msg, pdMS_TO_TICKS(20)) == pdTRUE && msg) {
            processRpcMessage(*msg);
            delete msg;
        }
        // Drain pending live events while connected & subscribed
        String* evt = nullptr;
        int burst = 0;
        while (burst < 4 && xQueueReceive(s_evtQueue, &evt, 0) == pdTRUE) {
            if (evt) {
                if (s_connected && s_evtSub) {
                    sendFramedNotify(s_chEvt, s_evtMsgId++, *evt);
                    if (s_evtMsgId == 0) s_evtMsgId = 1;
                }
                delete evt;
            }
            burst++;
        }
    }
}

static volatile bool s_connBlinkTrigger = false;
static uint8_t       s_connBlinkStep    = 0;     // 0 = idle, 1..6 = 3 blinks (on/off pairs)
static uint32_t      s_connBlinkAt      = 0;

// ---- NimBLE Server & Characteristic Callbacks -------------------------------
class AppServerCallbacks : public NimBLEServerCallbacks {
    void onConnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo) override {
        s_connected   = true;
        s_pairing     = false; // stop discoverable pairing once connected
        s_bootAutoBle = false; // boot window satisfied by BLE connection
        s_sleepReq    = false;
        s_connHandle = connInfo.getConnHandle();
        s_connMtu    = pServer->getPeerMTU(s_connHandle);
        if (s_connMtu < 23) s_connMtu = 23;
        s_rxActive   = false;
        s_rxBuf      = "";
        s_connBlinkTrigger = true;
        updateInfoChar();
        physui::requestRedraw(physui::PAGE_STATUS);
        physui::requestRedraw(physui::PAGE_BLE);
        logLine("bleapp: phone connected (" + String(connInfo.getAddress().toString().c_str()) +
                ", MTU " + String(s_connMtu) + ")");
    }

    void onDisconnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo, int reason) override {
        s_connected  = false;
        s_txSub      = false;
        s_evtSub     = false;
        s_connHandle = BLE_HS_CONN_HANDLE_NONE;
        s_rxActive   = false;
        s_rxBuf      = "";
        lockState();
        s_bleSessionCookie = "";
        unlockState();
        releaseAllHid();
        logLine("bleapp: phone disconnected (reason " + String(reason) + ")");
        if (s_pairing) {
            NimBLEDevice::startAdvertising();
        } else {
            // Return BLE to sleep once idle (handled safely on main loop)
            s_sleepReq = true;
        }
        physui::requestRedraw(physui::PAGE_STATUS);
        physui::requestRedraw(physui::PAGE_BLE);
    }

    void onMTUChange(uint16_t MTU, NimBLEConnInfo& connInfo) override {
        s_connMtu = MTU;
        updateInfoChar();
        logLine("bleapp: negotiated MTU " + String(MTU));
    }
};

class RpcRxCallbacks : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic* pChar, NimBLEConnInfo& connInfo) override {
        std::string val = pChar->getValue();
        if (val.size() < 4) return;

        const uint8_t* d = (const uint8_t*)val.data();
        uint8_t  flags = d[0];
        uint8_t  seq   = d[1];
        uint16_t msgId = (uint16_t)d[2] | ((uint16_t)d[3] << 8);
        const char* body = (const char*)(d + 4);
        size_t bodyLen = val.size() - 4;

        if (flags & FLAG_START) {
            s_rxActive  = true;
            s_rxMsgId   = msgId;
            s_rxNextSeq = (uint8_t)(seq + 1);
            s_rxBuf     = "";
        } else {
            if (!s_rxActive || msgId != s_rxMsgId || seq != s_rxNextSeq) {
                s_rxActive = false;
                s_rxBuf = "";
                return;
            }
            s_rxNextSeq = (uint8_t)(seq + 1);
        }

        if (s_rxBuf.length() + bodyLen > MAX_RX_MSG) {
            s_rxActive = false;
            s_rxBuf = "";
            return;
        }
        if (bodyLen > 0) s_rxBuf.concat(body, bodyLen);

        if (flags & FLAG_END) {
            s_rxActive = false;
            auto* m = new RxMessage{ s_rxMsgId, s_rxBuf };
            s_rxBuf = "";
            if (xQueueSend(s_rxQueue, &m, 0) != pdTRUE) {
                delete m;
            }
        }
    }
};

class NotifySubCallbacks : public NimBLECharacteristicCallbacks {
    void onSubscribe(NimBLECharacteristic* pChar, NimBLEConnInfo& connInfo, uint16_t subValue) override {
        bool en = (subValue != 0);
        if (pChar == s_chTx)  s_txSub  = en;
        if (pChar == s_chEvt) s_evtSub = en;
    }
};

class FastHidCallbacks : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic* pChar, NimBLEConnInfo& connInfo) override {
        std::string val = pChar->getValue();
        if (val.empty() || val.size() > sizeof(HidPacket::data)) return;

        // Require authenticated BLE session before accepting any HID input
        bool authed = false;
        lockState();
        authed = (s_bleSessionCookie.length() > 0);
        unlockState();
        if (!authed) return;

        HidPacket pkt;
        pkt.len = (uint8_t)val.size();
        memcpy(pkt.data, val.data(), pkt.len);
        xQueueSend(s_hidQueue, &pkt, 0);
    }
};

static AppServerCallbacks s_srvCb;
static RpcRxCallbacks     s_rxCb;
static NotifySubCallbacks s_subCb;
static FastHidCallbacks   s_hidCb;

static void ensureServerReady() {
    if (s_awake && s_server && NimBLEDevice::isInitialized()) return;
    if (!s_stateMtx) s_stateMtx = xSemaphoreCreateMutex();
    if (!s_rxQueue)  s_rxQueue  = xQueueCreate(8, sizeof(RxMessage*));
    if (!s_evtQueue) s_evtQueue = xQueueCreate(16, sizeof(String*));
    if (!s_hidQueue) s_hidQueue = xQueueCreate(32, sizeof(HidPacket));

    blehid::ensureInitialized();

    s_server = NimBLEDevice::createServer();
    if (!s_server) {
        logLine("bleapp: failed to create NimBLEServer");
        return;
    }
    s_server->setCallbacks(&s_srvCb, false);
    s_server->advertiseOnDisconnect(false);

    NimBLEService* svc = s_server->createService(UUID_SERVICE);

    s_chRx = svc->createCharacteristic(
        UUID_RPC_RX,
        NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR
    );
    s_chRx->setCallbacks(&s_rxCb);

    s_chTx = svc->createCharacteristic(
        UUID_RPC_TX,
        NIMBLE_PROPERTY::NOTIFY
    );
    s_chTx->setCallbacks(&s_subCb);

    s_chEvt = svc->createCharacteristic(
        UUID_EVENTS,
        NIMBLE_PROPERTY::NOTIFY
    );
    s_chEvt->setCallbacks(&s_subCb);

    s_chHid = svc->createCharacteristic(
        UUID_HID_IN,
        NIMBLE_PROPERTY::WRITE_NR
    );
    s_chHid->setCallbacks(&s_hidCb);

    s_chInfo = svc->createCharacteristic(
        UUID_INFO,
        NIMBLE_PROPERTY::READ
    );
    updateInfoChar();

    // Attach BLE HID Peripheral (wireless keyboard + mouse + presentation clicker)
    bleremote::attachToServer(s_server);

    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    adv->setAppearance(0x03C1); // HID Keyboard appearance
    adv->addServiceUUID(NimBLEUUID((uint16_t)0x1812)); // HID Service
    adv->setName("LilyStrike-Plus");
    NimBLEAdvertisementData scanResp;
    scanResp.addServiceUUID(UUID_SERVICE);
    adv->setScanResponseData(scanResp);
    adv->enableScanResponse(true);

    if (!s_rpcTask) {
        // Task stack stays in internal DRAM because BLE RPC dispatches NVS/LittleFS routes
        xTaskCreatePinnedToCore(rpcWorkerTask, "ble_rpc", 8192, nullptr, 1, &s_rpcTask, 0);
    }
    s_awake = true;
}

static void sleepIfIdle() {
    if (!s_awake || s_connected || s_pairing) return;
    if (blescan::isRunning() || blehid::isScanning() || blehid::isConnecting() || blehid::connectedCount() > 0) {
        if (NimBLEDevice::isInitialized()) NimBLEDevice::stopAdvertising();
        return;
    }
    // Detach all server/HID pointers BEFORE NimBLEDevice::deinit(true) frees them!
    if (NimBLEDevice::isInitialized()) {
        NimBLEDevice::stopAdvertising();
    }
    bleremote::detach();
    s_server = nullptr;
    s_chRx = s_chTx = s_chEvt = s_chHid = s_chInfo = nullptr;
    if (NimBLEDevice::isInitialized()) {
        NimBLEDevice::deinit(true);
    }
    blehid::markDeinitialized();
    s_awake = false;
    logLine("bleapp: BLE asleep (internal DRAM reclaimed)");
    physui::requestRedraw(physui::PAGE_STATUS);
    physui::requestRedraw(physui::PAGE_BLE);
}

void init() {
    // Enable BLE at boot until a device connects (via BLE or hotspot) or STA connects to an AP.
    s_awake       = false;
    s_pairing     = true;
    s_bootAutoBle = true;
    s_wakeReq     = true;
    s_sleepReq    = false;
    logLine("bleapp: BLE enabled at boot (auto-sleeps on AP/hotspot/BLE connect)");
}

void setPairingMode(bool on) {
    s_bootAutoBle = false; // explicit user choice overrides boot auto-sleep
    s_pairing     = on;
    // Defer NimBLE init/deinit to main loop() inside bleapp::handle() so
    // async_tcp web handlers never block or run NimBLE teardown on a small stack.
    if (on) {
        s_sleepReq = false;
        s_wakeReq  = true;
    } else {
        s_wakeReq  = false;
        s_sleepReq = true;
    }
    physui::requestRedraw(physui::PAGE_STATUS);
    physui::requestRedraw(physui::PAGE_BLE);
}

void cancelBootAutoBle(const char* reason) {
    if (!s_bootAutoBle) return;
    s_bootAutoBle = false;
    if (s_connected) return; // keep active BLE client session alive
    s_pairing  = false;
    s_wakeReq  = false;
    s_sleepReq = true;
    logLine(String("bleapp: auto-sleeping boot BLE (") + (reason ? reason : "connected") + ")");
    physui::requestRedraw(physui::PAGE_STATUS);
    physui::requestRedraw(physui::PAGE_BLE);
}

bool isPairingMode() { return s_pairing; }
bool isAwake()       { return s_awake || NimBLEDevice::isInitialized(); }

static void tickConnectBlink() {
    static const RGB BLINK_PINK  = {0xFF, 0x20, 0x90};
    static const RGB BLINK_GREEN = {0x00, 0xE8, 0x38};
    static constexpr uint32_t ON_MS  = 150;
    static constexpr uint32_t OFF_MS = 110;

    if (s_connBlinkTrigger) {
        s_connBlinkTrigger = false;
        s_connBlinkStep = 1;
        s_connBlinkAt = millis();
        hw::ledSet(BLINK_PINK); // Blink 1: Pink ON
        return;
    }
    if (s_connBlinkStep == 0) return;

    uint32_t elapsed = millis() - s_connBlinkAt;
    bool isOnStep = (s_connBlinkStep % 2 == 1);
    if (elapsed < (isOnStep ? ON_MS : OFF_MS)) return;

    s_connBlinkStep++;
    s_connBlinkAt = millis();
    switch (s_connBlinkStep) {
        case 2: hw::ledOff();            break; // Blink 1 OFF
        case 3: hw::ledSet(BLINK_GREEN); break; // Blink 2: Green ON
        case 4: hw::ledOff();            break; // Blink 2 OFF
        case 5: hw::ledSet(BLINK_PINK);  break; // Blink 3: Pink ON
        case 6: hw::ledRestoreUser(); // Blink 3 OFF -> restore user LED
        default:
            s_connBlinkStep = 0;
            break;
    }
}

void handle() {
    tickConnectBlink();
    if (s_wakeReq) {
        s_wakeReq = false;
        if (s_pairing) {
            ensureServerReady();
            if (s_awake && !s_connected) {
                NimBLEDevice::startAdvertising();
                logLine("bleapp: Pairing Mode ON (advertising as LilyStrike-Plus)");
            }
            physui::requestRedraw(physui::PAGE_STATUS);
            physui::requestRedraw(physui::PAGE_BLE);
        }
    }
    if (s_sleepReq) {
        s_sleepReq = false;
        if (!s_pairing) {
            if (NimBLEDevice::isInitialized()) {
                NimBLEDevice::stopAdvertising();
            }
            logLine("bleapp: Pairing Mode OFF");
            if (!s_connected) {
                sleepIfIdle();
            }
        }
    }
    if (!s_hidQueue) return;
    HidPacket pkt;
    int processed = 0;
    while (processed < 12 && xQueueReceive(s_hidQueue, &pkt, 0) == pdTRUE) {
        processed++;
        if (pkt.len < 1) continue;
        uint8_t op = pkt.data[0];
        if (op == 0x01 && pkt.len >= 5) {
            // Mouse: [0x01, buttons, dx, dy, wheel, (pan)]
            uint8_t buttons = pkt.data[1];
            int8_t  dx      = (int8_t)pkt.data[2];
            int8_t  dy      = (int8_t)pkt.data[3];
            int8_t  wheel   = (int8_t)pkt.data[4];
            int8_t  pan     = (pkt.len >= 6) ? (int8_t)pkt.data[5] : 0;
            ducky::hidMouseRaw(buttons, dx, dy, wheel, pan);
        } else if (op == 0x02 && pkt.len >= 8) {
            // Keyboard raw report: [0x02, modifiers, k0..k5]
            ducky::hidKeyboardRaw(pkt.data[1], &pkt.data[2]);
        } else if (op == 0x03 && pkt.len >= 12) {
            // Gamepad raw report: [0x03, x, y, z, rz, rx, ry, hat, btn0..btn3]
            uint32_t btns = (uint32_t)pkt.data[8]
                          | ((uint32_t)pkt.data[9]  << 8)
                          | ((uint32_t)pkt.data[10] << 16)
                          | ((uint32_t)pkt.data[11] << 24);
            ducky::hidGamepadRaw((int8_t)pkt.data[1], (int8_t)pkt.data[2],
                                 (int8_t)pkt.data[3], (int8_t)pkt.data[4],
                                 (int8_t)pkt.data[5], (int8_t)pkt.data[6],
                                 pkt.data[7], btns);
        } else if (op == 0x04 && pkt.len >= 3) {
            // Named key: [0x04, mode(0=up,1=down,2=tap), utf8...]
            uint8_t mode = pkt.data[1];
            String keyName((const char*)&pkt.data[2], pkt.len - 2);
            if (mode == 0)      ducky::hidKey(keyName, false);
            else if (mode == 1) ducky::hidKey(keyName, true);
            else { ducky::hidKey(keyName, true); delay(15); ducky::hidKey(keyName, false); }
        } else if (op == 0x05) {
            releaseAllHid();
        }
    }
}

bool isConnected()       { return s_connected; }
bool isEventSubscribed() { return s_connected && s_evtSub; }
int  clientCount()       { return s_connected ? 1 : 0; }

void pushEvent(const String& json) {
    if (!s_evtQueue || !s_connected || !s_evtSub) return;
    String* copy = new String(json);
    if (xQueueSend(s_evtQueue, &copy, 0) != pdTRUE) {
        delete copy;
    }
}

} // namespace bleapp
