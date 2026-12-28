// ============================================================================
// ble_scanner.cpp - Passive BLE Scanner, Tracker Detector & SD Proximity Logger
// ============================================================================
#include "ble_scanner.h"
#include "ble_hid.h"
#include "config.h"
#include "hw.h"
#include "phys_ui.h"
#include "util.h"
#include <NimBLEDevice.h>
#include <ArduinoJson.h>
#include <SD_MMC.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <time.h>
#include <vector>

namespace blescan {

namespace {

struct SeenDevice {
    String   addr;
    String   name;
    String   category;    // "AirTag / FindMy", "Tile", "SmartTag", "iBeacon", "Eddystone", "Flipper", "Apple", "BLE"
    bool     isTracker = false;
    uint16_t companyId = 0;
    int      rssi      = -100;
    int      maxRssi   = -100;
    uint32_t seenCount = 0;
    uint32_t lastMs    = 0;
};

static std::vector<SeenDevice> s_devices;
static SemaphoreHandle_t       s_mtx         = nullptr;
static volatile bool           s_running     = false;
static volatile bool           s_stopReq     = false;
static volatile bool           s_continuous  = false;
static volatile bool           s_logToSd     = true;
static uint32_t                s_totalPkts   = 0;
static uint32_t                s_trackerHits = 0;
static constexpr const char*   CSV_PATH      = "/ble_scan.csv";
static constexpr size_t        MAX_DEVICES   = 80;

static void ensureMutex() {
    if (!s_mtx) s_mtx = xSemaphoreCreateMutex();
}

static const char* proximityLabel(int rssi) {
    if (rssi >= -55) return "Immediate";
    if (rssi >= -72) return "Near";
    if (rssi >= -85) return "Far";
    return "Very Far";
}

static void classifyDevice(const NimBLEAdvertisedDevice* dev, String& category,
                           bool& isTracker, uint16_t& companyId) {
    category  = "BLE Device";
    isTracker = false;
    companyId = 0;

    String name = dev->haveName() ? String(dev->getName().c_str()) : String("");
    if (name.startsWith("Flipper")) {
        category = "Flipper Zero";
        return;
    }

    if (dev->isAdvertisingService(NimBLEUUID((uint16_t)0xFEED))) {
        category = "Tile Tracker";
        isTracker = true;
        return;
    }
    if (dev->isAdvertisingService(NimBLEUUID((uint16_t)0xFD5A))) {
        category = "Samsung SmartTag";
        isTracker = true;
        return;
    }
    if (dev->isAdvertisingService(NimBLEUUID((uint16_t)0xFEAA))) {
        category = "Eddystone Beacon";
        return;
    }
    if (dev->isAdvertisingService(NimBLEUUID((uint16_t)0xFE2C))) {
        category = "Google FastPair/FindMy";
        return;
    }

    if (dev->haveManufacturerData()) {
        std::string mfg = dev->getManufacturerData();
        if (mfg.size() >= 2) {
            companyId = (uint16_t)(uint8_t)mfg[0] | ((uint16_t)(uint8_t)mfg[1] << 8);
            if (companyId == 0x004C) { // Apple
                if (mfg.size() >= 4 && (uint8_t)mfg[2] == 0x02 && (uint8_t)mfg[3] == 0x15) {
                    category = "iBeacon";
                } else if (mfg.size() >= 3 && (uint8_t)mfg[2] == 0x12) {
                    category = "AirTag / FindMy";
                    isTracker = true;
                } else if (mfg.size() >= 3 && (uint8_t)mfg[2] == 0x07) {
                    category = "Apple Audio/Proximity";
                } else {
                    category = "Apple Device";
                }
            } else if (companyId == 0x0075) {
                category = "Samsung Device";
            } else if (companyId == 0x0006) {
                category = "Microsoft Device";
            } else if (companyId == 0x00E0) {
                category = "Google Device";
            }
        }
    }
}

static void appendCsvRows(const std::vector<SeenDevice>& batch) {
    if (!s_logToSd || !batch.size() || !hw::sdMount()) return;
    bool needHeader = !SD_MMC.exists(CSV_PATH);
    File f = SD_MMC.open(CSV_PATH, FILE_APPEND);
    if (!f) return;
    if (needHeader) {
        f.println("timestamp,addr,name,category,tracker,rssi,proximity,companyId,seenCount");
    }
    time_t now = time(nullptr);
    String ts = (now >= 1700000000) ? String((unsigned long)now) : String(millis() / 1000);
    for (const auto& d : batch) {
        String safeName = d.name; safeName.replace(",", " "); safeName.replace("\"", "");
        f.printf("%s,%s,%s,%s,%d,%d,%s,0x%04X,%lu\n",
                 ts.c_str(), d.addr.c_str(), safeName.c_str(), d.category.c_str(),
                 d.isTracker ? 1 : 0, d.rssi, proximityLabel(d.rssi),
                 d.companyId, (unsigned long)d.seenCount);
    }
    f.close();
}

struct ScanArgs {
    uint32_t durationMs;
};

static void scanTask(void* param) {
    auto* a = (ScanArgs*)param;
    uint32_t durMs = a->durationMs;
    delete a;

    if (!NimBLEDevice::isInitialized()) {
        NimBLEDevice::init("LilyStrike-Plus");
    }

    do {
        if (s_stopReq) break;
        if (blehid::isScanning()) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }

        NimBLEScan* scan = NimBLEDevice::getScan();
        scan->setActiveScan(false); // Passive advertisement listening
        scan->setInterval(60);
        scan->setWindow(30);
        scan->clearResults();

        uint32_t windowMs = s_continuous ? 4000 : durMs;
        NimBLEScanResults results = scan->getResults(windowMs, false);

        std::vector<SeenDevice> csvBatch;
        int count = results.getCount();
        uint32_t nowMs = millis();

        if (xSemaphoreTake(s_mtx, pdMS_TO_TICKS(500)) == pdTRUE) {
            for (int i = 0; i < count; i++) {
                const NimBLEAdvertisedDevice* dev = results.getDevice(i);
                if (!dev) continue;
                s_totalPkts++;

                String addr = String(dev->getAddress().toString().c_str());
                String name = dev->haveName() ? String(dev->getName().c_str()) : String("");
                int    rssi = dev->getRSSI();
                String cat;
                bool   isTrk = false;
                uint16_t cid = 0;
                classifyDevice(dev, cat, isTrk, cid);

                bool found = false;
                for (auto& e : s_devices) {
                    if (e.addr.equalsIgnoreCase(addr)) {
                        if (name.length()) e.name = name;
                        if (cat != "BLE Device") e.category = cat;
                        if (isTrk) e.isTracker = true;
                        if (cid) e.companyId = cid;
                        e.rssi = rssi;
                        if (rssi > e.maxRssi) e.maxRssi = rssi;
                        e.seenCount++;
                        e.lastMs = nowMs;
                        csvBatch.push_back(e);
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    if (s_devices.size() >= MAX_DEVICES) {
                        // Evict oldest entry
                        size_t oldest = 0;
                        for (size_t k = 1; k < s_devices.size(); k++) {
                            if (s_devices[k].lastMs < s_devices[oldest].lastMs) oldest = k;
                        }
                        s_devices.erase(s_devices.begin() + oldest);
                    }
                    SeenDevice nd;
                    nd.addr      = addr;
                    nd.name      = name;
                    nd.category  = cat;
                    nd.isTracker = isTrk;
                    nd.companyId = cid;
                    nd.rssi      = rssi;
                    nd.maxRssi   = rssi;
                    nd.seenCount = 1;
                    nd.lastMs    = nowMs;
                    if (isTrk) s_trackerHits++;
                    s_devices.push_back(nd);
                    csvBatch.push_back(nd);
                }
            }
            xSemaphoreGive(s_mtx);
        }

        appendCsvRows(csvBatch);
        if (!s_continuous) break;
        physui::requestRedraw(physui::PAGE_BLE);
        vTaskDelay(pdMS_TO_TICKS(300));
    } while (!s_stopReq);

    s_running = false;
    s_stopReq = false;
    physui::requestRedraw(physui::PAGE_BLE);
    vTaskDelete(nullptr);
}

} // anonymous namespace

bool start(uint32_t durationSec, bool continuous, bool logToSd) {
    ensureMutex();
    if (s_running || blehid::isScanning()) return false;
    s_stopReq    = false;
    s_continuous = continuous;
    s_logToSd    = logToSd;
    s_running    = true;

    auto* a = new ScanArgs{ constrain(durationSec, 2UL, 30UL) * 1000UL };
    if (xTaskCreatePinnedToCore(scanTask, "ble_prox", 4608, a, 1, nullptr, 0) != pdPASS) {
        delete a;
        s_running = false;
        return false;
    }
    logLine("blescan: started passive scan (" + String(continuous ? "continuous" : String(durationSec) + "s") + ")");
    physui::requestRedraw(physui::PAGE_BLE);
    return true;
}

void stop() {
    s_stopReq = true;
    if (s_running) {
        NimBLEDevice::getScan()->stop();
    }
    physui::requestRedraw(physui::PAGE_BLE);
}

bool isRunning() { return s_running; }

void clearDevices() {
    ensureMutex();
    if (xSemaphoreTake(s_mtx, pdMS_TO_TICKS(300)) == pdTRUE) {
        s_devices.clear();
        s_totalPkts   = 0;
        s_trackerHits = 0;
        xSemaphoreGive(s_mtx);
    }
}

String statusJson() {
    ensureMutex();
    JsonDocument doc;
    doc["running"]     = (bool)s_running;
    doc["continuous"]  = (bool)s_continuous;
    doc["logToSd"]     = (bool)s_logToSd;
    doc["totalPkts"]   = s_totalPkts;
    doc["trackerHits"] = s_trackerHits;
    doc["hasCsv"]      = hw::sdMount() && SD_MMC.exists(CSV_PATH);

    JsonArray arr = doc["devices"].to<JsonArray>();
    if (xSemaphoreTake(s_mtx, pdMS_TO_TICKS(300)) == pdTRUE) {
        uint32_t nowMs = millis();
        for (const auto& d : s_devices) {
            JsonObject o = arr.add<JsonObject>();
            o["addr"]      = d.addr;
            o["name"]      = d.name;
            o["category"]  = d.category;
            o["tracker"]   = d.isTracker;
            o["rssi"]      = d.rssi;
            o["maxRssi"]   = d.maxRssi;
            o["proximity"] = proximityLabel(d.rssi);
            o["seen"]      = d.seenCount;
            o["ageSec"]    = (nowMs >= d.lastMs) ? (nowMs - d.lastMs) / 1000 : 0;
            char cid[8];
            snprintf(cid, sizeof(cid), "0x%04X", d.companyId);
            o["companyId"] = cid;
        }
        xSemaphoreGive(s_mtx);
    }
    String out;
    serializeJson(doc, out);
    return out;
}

String readCsvLog(size_t maxBytes) {
    if (!hw::sdMount() || !SD_MMC.exists(CSV_PATH)) return "";
    File f = SD_MMC.open(CSV_PATH, FILE_READ);
    if (!f) return "";
    size_t sz = f.size();
    if (sz > maxBytes) f.seek(sz - maxBytes);
    String out = f.readString();
    f.close();
    return out;
}

bool clearCsvLog() {
    if (!hw::sdMount()) return false;
    if (SD_MMC.exists(CSV_PATH)) return SD_MMC.remove(CSV_PATH);
    return true;
}

void summary(size_t& devCount, uint32_t& trackerHits, uint32_t& totalPkts, String& topLabel, int& topRssi) {
    ensureMutex();
    devCount    = 0;
    trackerHits = s_trackerHits;
    totalPkts   = s_totalPkts;
    topLabel    = "";
    topRssi     = -120;
    if (xSemaphoreTake(s_mtx, pdMS_TO_TICKS(100)) == pdTRUE) {
        devCount = s_devices.size();
        for (const auto& d : s_devices) {
            if (d.rssi > topRssi) {
                topRssi  = d.rssi;
                topLabel = d.name.length() ? d.name : d.category;
            }
        }
        xSemaphoreGive(s_mtx);
    }
}

} // namespace blescan
