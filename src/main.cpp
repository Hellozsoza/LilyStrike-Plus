// ============================================================================
// main.cpp - ProjectCodename firmware entry point (Step 1)
// ----------------------------------------------------------------------------
// Boot flow:
//   1. Load NVS settings (factory defaults on first boot)
//   2. Init hardware: APA102 LED off, TFT (off by default), SD card
//   3. Start WiFi AP + web interface (unless disabled via Settings)
//   4. Loop: serve web, watch BOOT button (re-enables temp-disabled UI),
//      detect USB host plug-in to fire autostart script chain.
//
// Autostart: /autostart.enc on SD holds an ordered list of script names.
// When a host computer is detected, each runs to completion in order.
// ============================================================================
#include <Arduino.h>
#include <WiFi.h>
#include "config.h"
#include "hw.h"
#include "ir.h"
#include "media.h"
#include "ble_hid.h"
#include "ble_app.h"
#include "totp.h"
#include "serial_bridge.h"
#include "desk_timer.h"
#include "notify.h"
#include "phys_ui.h"
#include "theme.h"
#include "cloud_ota.h"
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include "pins.h"
#include "ducky.h"
#include "webserver.h"
#include "crypt.h"
#include <USB.h>
#include "detect_os.h"
#include "msc.h"
#include "spoof.h"
#include "evilap.h"
#include "version.h"
#include "power.h"
#include "tunnel.h"
#include "scheduler.h"
#include <Preferences.h>
#include <esp_mac.h>
#include "tusb.h"   // tud_connected(): true once a host configures the device
#include <SD_MMC.h>

static bool s_lastUsb = false;
static TaskHandle_t s_chainTask = nullptr;
static volatile bool s_apClientJoined = false;

// Runs every autostart script in order inside one dedicated task so delays
// inside scripts never block the web UI. If autoDetectOS is enabled the
// detection runs FIRST here so autostart scripts can rely on its result.
struct ChainCtx { std::vector<String> names; bool detect; };
static void plugInTask(void* pv) {
    auto* ctx = (ChainCtx*)pv;
    if (ctx->detect && !ducky::isRunning()) {
        logLine("plug-in: auto-running DETECT_OS");
        HostOS h = detectos::detect();
        g_state.detectedOS = detectos::nameOf(h);
        logLine("plug-in: detected " + g_state.detectedOS);
    }
    logLine("autostart: running " + String(ctx->names.size()) + " script(s)");
    for (auto& n : ctx->names) {
        String text;
        decryptFromFile(("/scripts/" + n).c_str(), text);
        if (text.length()) ducky::run(text, n);
        else logLine("autostart: cannot read/decrypt " + n);
        // Only a user-initiated stop may abort the chain here: checking
        // isRunning() would see false after each script finished and kill
        // the remaining autostart entries.
        if (ducky::wasStopped()) {
            logLine("autostart: chain aborted by stop");
            break;
        }
    }
    delete ctx;
    s_chainTask = nullptr;
    vTaskDelete(nullptr);
}

// Apply MAC spoof per mode: 0=hardware default, 1=random per boot,
// 2=custom from NVS. Must run after WiFi.mode() and before softAP.
static void applyMacSpoof() {
    Preferences p; p.begin("mac", true);
    uint8_t mode = p.getUChar("mode", 0);
    String custom = p.getString("custom", "");
    p.end();
    if (mode == 0) return;
    uint8_t mac[6];
    if (mode == 1) {
        uint8_t r[6]; esp_fill_random(r, 6);
        memcpy(mac, r, 6);
        mac[0] = (mac[0] & 0xFC) | 0x02;   // locally-administered, unicast
    } else if (mode == 2) {
        if (custom.length() != 17) { logLine("MAC: bad custom format"); return; }
        for (int i = 0; i < 6; i++)
            mac[i] = (uint8_t)strtol(custom.substring(i*3, i*3+2).c_str(), nullptr, 16);
    } else return;
    // Arduino WiFi only EXPOSES getters - the real setter is the IDF base
    // MAC, which must be applied before the radio starts. AP derives from
    // base+1 automatically. Note: WiFi.macAddress() is a getter - only
    // esp_base_mac_addr_set() changes the address.
    esp_base_mac_addr_set(mac);
    logLine("MAC spoofed: " + WiFi.macAddress());
}

void setup() {
    Serial.begin(115200);
    // Let general heap allocations overflow freely into 8 MB PSRAM (like swap)
    // while keeping small hot buffers, DMA, and FreeRTOS task stacks in internal DRAM.
    if (psramFound()) {
        heap_caps_malloc_extmem_enable(1024);
    }

    // ---- Safe mode: detect crash loops -----------------------------------
    // Counter increments at boot, cleared once the web UI is up. 3+ means
    // the last N boots never reached a usable state -> skip loading saved
    // settings (factory defaults in RAM only) so the interface is always
    // reachable even if bad settings/payloads keep crashing the device.
    {
        Preferences p; p.begin("safemode", false);
        uint32_t crashes = p.getULong("count", 0) + 1;
        p.putULong("count", crashes);
        p.end();
        g_state.safeMode = (crashes >= 3);
    }

    configLoad(g_state.safeMode);   // true = ignore NVS, use defaults
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();
    theme::init();                  // load saved screen + Web UI theme palette
    if (g_state.safeMode)
        logLine("SAFE MODE: 3+ consecutive failed boots - running with DEFAULTS (your saved settings are untouched)");
    logLine(String("boot: ") + FW_NAME + " v" + FW_VERSION +
            " (partition: " + esp_ota_get_running_partition()->label + ")");

    msc::loadSettings();
    spoof::load();                 // read saved (or first-boot random) identity

    // ---- stealth boot: False Thumbdrive ----
    if (msc::shouldBootAsThumbdrive()) {
        logLine("boot: FALSE THUMBDRIVE MODE");
        hw::initAll();                 // SD must be mounted; screen/LED stay off
        spoof::applyToUsb();                  // innocent identity (loaded above)
        msc::beginCard(true);          // read-only drive
        USB.begin();
        g_state.thumbMode = true;
        return;                        // no WiFi, no web, no HID, no autostart
    }

    // Hardware first: MSC (USB_STORAGE) needs the SD mounted before the
    // USB stack comes up, otherwise beginCard bails with "no SD".
    bool sdOk = hw::initAll();
    if (sdOk && !g_state.safeMode) {
        if (configSyncSD()) {
            hw::applyRotation();
            hw::applyBrightness();
            if (cfg.screenOnBoot) hw::screenOn(); else hw::screenOff();
            spoof::load();
        }
    }
    logRestoreTail();   // crash context: pre-reboot log lines back in the ring
    if (!sdOk) {
        // SD missing is non-fatal but note it on screen briefly
        hw::screenText("SD CARD ERROR");
    }

    ducky::initOnce();
    detectos::initHook();
    ir::init();
    media::init();
    cloudota::initTlsAllocator();
    blehid::init();

    // USB HID device presence detection:
    // TinyUSB reports "connected" when a host enumerates/configures the CDC -
    // good enough to tell "plugged into computer" from "powerbank".
    g_state.usbHostPresent = tud_connected();

    power::load();
    applyMacSpoof();                    // BEFORE softAP - base MAC seeds STA+AP
    // UI is up -> boot counted as successful; clear the crash counter.
    {
        Preferences p; p.begin("safemode", false);
        p.putULong("count", 0);
        p.end();
    }
    // Light LED teal for 1.5 s (handled non-blocking in loop()) on new hotspot client
    WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t) {
        s_apClientJoined = true;
    }, ARDUINO_EVENT_WIFI_AP_STACONNECTED);
    web::begin();
    bleapp::init();
    totp::init();
    if (g_state.safeMode) logLine("safe mode: fix settings, reboot to restore your config");
    power::apply();                     // CPU clock + TX power

    // Boot-ready LED indicator: 2 orange + 2 teal blinks
    const RGB bootOrange = {0xFF, 0x48, 0x00};
    const RGB bootTeal   = {0x00, 0xD0, 0xB0};
    for (int i = 0; i < 2; i++) {
        hw::ledSet(bootOrange); delay(140);
        hw::ledOff();           delay(110);
    }
    for (int i = 0; i < 2; i++) {
        hw::ledSet(bootTeal);   delay(140);
        hw::ledOff();           delay(110);
    }

    if (cfg.ledOnBoot) { RGB p = {0x80, 0x00, 0xC0}; hw::ledSet(p); }   // purple

    // Load Physical UI on the IP / Status stats screen at boot
    if (sdOk) {
        physui::setPage(physui::PAGE_STATUS);
    }
}

void loop() {
    if (g_state.thumbMode) { delay(100); return; }   // stealth: MSC only
    web::handle();
    evilap::handle();
    blehid::handle();
    bleapp::handle();
    totp::handle();
    serialbridge::handle();
    desktimer::handle();
    physui::handle();
    notify::handle();
    // Hotspot client connect indicator: 1.5 s solid teal LED (non-blocking)
    if (s_apClientJoined) {
        s_apClientJoined = false;
        const RGB apTeal = {0x00, 0xD0, 0xB0};
        hw::ledNotify(apTeal, 1500);
        bleapp::cancelBootAutoBle("hotspot client connected");
        logLine("wifi: new hotspot client connected");
    }
    hw::ledTick();
    // EvilAP kill switch: hold BOOT ~1.5s while the portal is running.
    static uint32_t evilBtnAt = 0;
    if (evilap::running() && digitalRead(PIN_BTN_BOOT) == LOW) {
        if (!evilBtnAt) evilBtnAt = millis();
        else if (millis() - evilBtnAt > 1500) { evilap::stop(); evilBtnAt = 0; }
    } else evilBtnAt = 0;
    delay(2);
    // Network services: relay tunnel + script scheduler (cheap no-ops when
    // offline / disabled).
    tunnel::loadAndMaybeStart();
    scheduler::handle();

    // ---- BOOT button (Short / Double / Long Press) -------------------------
    // - Hold >1.5 s while interface is temp-disabled: re-enable UI.
    // - Long press (>=700 ms): Physical UI action (type TOTP / reset timer / screen off).
    // - Double press (within 320 ms): Physical UI action (open UI / next TOTP / toggle scan / start-pause timer).
    // - Short press: runs cfg.bootBtnScript if configured while UI is OFF, else cycles physical UI pages.
    static uint32_t btnDownAt    = 0;
    static bool     btnLongFired = false;
    static uint32_t pendingTapAt = 0;
    if (hw::buttonWaiting() || hw::buttonConsumedRecently()) {
        btnDownAt = 0;
        btnLongFired = false;
        pendingTapAt = 0;
    } else if (digitalRead(PIN_BTN_BOOT) == LOW) {
        if (!btnDownAt) {
            btnDownAt = millis();
            btnLongFired = false;
        } else {
            uint32_t held = millis() - btnDownAt;
            if (held > 1500 && cfg.ifaceTempOff) {
                cfg.ifaceTempOff = false;
                configSaveInterfaceFlags();
                logLine("btn: interface re-enabled");
                btnLongFired = true;
                pendingTapAt = 0;
            } else if (held >= 700 && !btnLongFired && !cfg.ifaceTempOff) {
                btnLongFired = true;
                pendingTapAt = 0;
                physui::onLongPress();
            }
        }
    } else {
        if (btnDownAt) {
            uint32_t held = millis() - btnDownAt;
            btnDownAt = 0;
            if (!btnLongFired && held >= 40 && held < 700) {
                if (pendingTapAt && (millis() - pendingTapAt) <= 320) {
                    pendingTapAt = 0;
                    physui::onDoublePress();
                } else {
                    pendingTapAt = millis();
                }
            }
            btnLongFired = false;
        }
        if (pendingTapAt && (millis() - pendingTapAt) > 320) {
            pendingTapAt = 0;
            if (!physui::onShortPress() && cfg.bootBtnScript[0] != '\0' && !ducky::isRunning()) {
                String sname = String(cfg.bootBtnScript);
                String stext;
                if (hw::sdMount() && decryptFromFile(("/scripts/" + sname).c_str(), stext) && stext.length()) {
                    logLine("btn: running script " + sname);
                    auto* p = new std::pair<String,String>(stext, sname);
                    xTaskCreatePinnedToCore([](void* pv){
                        auto* pr = (std::pair<String,String>*)pv;
                        ducky::run(pr->first, pr->second);
                        delete pr;
                        vTaskDelete(nullptr);
                    }, "btn_ducky", 8192, p, 1, nullptr, 0);
                } else {
                    logLine("btn: script not found or unreadable: " + sname);
                }
            }
        }
    }

    // ---- USB host detection / autostart chain -------------------------------
    bool nowUsb = tud_connected();
    g_state.usbHostPresent = nowUsb;
    // Unplug: clear the cached OS result so stale detections never persist
    // across hosts (a new computer may be a different OS).
    if (!nowUsb && s_lastUsb) g_state.detectedOS = "Unknown";

    if (nowUsb && !s_lastUsb && s_chainTask == nullptr && !ducky::isRunning()) {
        // Host just plugged in: auto-detect OS if enabled, then run the
        // /autostart.enc queue (one script name per line, PCE1 envelope).
        String t;
        if (decryptFromFile("/autostart.enc", t) && t.length()) {
            auto* ctx = new ChainCtx();
            int start = 0;
            while (start < (int)t.length()) {
                int nl = t.indexOf('\n', start);
                String name = t.substring(start, nl < 0 ? t.length() : nl);
                name.trim();
                if (name.length()) ctx->names.push_back(name);
                if (nl < 0) break;
                start = nl + 1;
            }
            ctx->detect = cfg.autoDetectOS;
            if (ctx->names.size() || ctx->detect)
                xTaskCreatePinnedToCore(plugInTask, "plugin", 8192, ctx, 1, &s_chainTask, 0);
            else delete ctx;
        } else if (cfg.autoDetectOS) {
            // No autostart scripts but detection enabled -> still detect.
            auto* ctx = new ChainCtx{{}, true};
            xTaskCreatePinnedToCore(plugInTask, "plugin", 8192, ctx, 1, &s_chainTask, 0);
        }
    }
    s_lastUsb = nowUsb;
}
