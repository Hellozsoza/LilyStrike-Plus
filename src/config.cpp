// ============================================================================
// config.cpp - NVS-backed persistent settings + RAM debug log ring buffer
// ============================================================================
#include "config.h"
#include "mcp.h"
#include "crypt.h"
#include "msc.h"
#include "theme.h"
#include "wifiattack.h"
#include <ArduinoJson.h>
#include <SD_MMC.h>

extern void sdLock();
extern void sdUnlock();

DeviceConfig cfg;
RuntimeState g_state;

// NVS namespace
static const char* NS = "pcfg";
static const char* SD_CONFIG_PATH = "/config.json";
static const char* SD_CONFIG_TMP  = "/.config.tmp";
static Preferences prefs;
static bool s_nvsHadConfig = false;

// --------------------------------------------------------------- defaults
static void applyDefaults() {
    strlcpy(cfg.wifiSSID, "Dongle-Setup", sizeof(cfg.wifiSSID));
    strlcpy(cfg.wifiPass, "dongle1234", sizeof(cfg.wifiPass));   // change me!
    strlcpy(cfg.webUser, "admin", sizeof(cfg.webUser));
    strlcpy(cfg.webPass, "admin", sizeof(cfg.webPass));
    strlcpy(cfg.encPassword, "changeme", sizeof(cfg.encPassword));
    cfg.screenOnBoot = false;            // stealth default: all off on boot
    cfg.ledOnBoot = false;
    cfg.screenBrightness = 128;
    cfg.screenRotation = 3;              // default landscape matching dongle shell
    cfg.bootBtnScript[0] = '\0';         // BOOT button does nothing by default
    cfg.autoDetectOS = false;
    cfg.wifiHidden = false;
    strlcpy(cfg.hostname, "lilystrike", sizeof(cfg.hostname));
    cfg.staEnabled = false;
    cfg.staSSID[0] = '\0';
    cfg.staPass[0] = '\0';
    cfg.ifaceDisabledPerm = false;
    cfg.ifaceTempOff = false;
}

void configLoad(bool safeMode) {
    applyDefaults();
    s_nvsHadConfig = false;
    if (safeMode) return;                // defaults only - saved config untouched
    prefs.begin(NS, true);               // read-only
    s_nvsHadConfig = prefs.isKey("init") || prefs.isKey("ssid") ||
                     prefs.isKey("wuser") || prefs.isKey("scrRot");
    prefs.getString("ssid", cfg.wifiSSID, sizeof(cfg.wifiSSID));
    prefs.getString("wpass", cfg.wifiPass, sizeof(cfg.wifiPass));
    prefs.getString("wuser", cfg.webUser, sizeof(cfg.webUser));
    prefs.getString("wpass2", cfg.webPass, sizeof(cfg.webPass));
    prefs.getString("encp", cfg.encPassword, sizeof(cfg.encPassword));
    cfg.screenOnBoot      = prefs.getBool("scrOn", cfg.screenOnBoot);
    cfg.ledOnBoot         = prefs.getBool("ledOn", cfg.ledOnBoot);
    cfg.screenBrightness  = prefs.getUChar("scrBr", cfg.screenBrightness);
    cfg.screenRotation    = prefs.getUChar("scrRot", cfg.screenRotation) & 3;
    prefs.getString("btnScr", cfg.bootBtnScript, sizeof(cfg.bootBtnScript));
    cfg.autoDetectOS      = prefs.getBool("autoOS", cfg.autoDetectOS);
    cfg.wifiHidden        = prefs.getBool("wifiHidden", cfg.wifiHidden);
    prefs.getString("hostname", cfg.hostname, sizeof(cfg.hostname));
    cfg.staEnabled        = prefs.getBool("staEn", cfg.staEnabled);
    prefs.getString("staSsid", cfg.staSSID, sizeof(cfg.staSSID));
    prefs.getString("staPass", cfg.staPass, sizeof(cfg.staPass));
    cfg.ifaceDisabledPerm = prefs.getBool("ifacePerm", cfg.ifaceDisabledPerm);
    cfg.ifaceTempOff      = prefs.getBool("ifaceTemp", cfg.ifaceTempOff);
    prefs.end();
}

// Generic save helper so each group is one line at call sites.
template <typename F> static void withPrefs(F fn) {
    prefs.begin(NS, false);
    prefs.putBool("init", true);
    fn(prefs);
    prefs.end();
    s_nvsHadConfig = true;
}

static void writeAllToNvs() {
    withPrefs([](Preferences& p) {
        p.putString("ssid", cfg.wifiSSID);
        p.putString("wpass", cfg.wifiPass);
        p.putBool("wifiHidden", cfg.wifiHidden);
        p.putString("hostname", cfg.hostname);
        p.putBool("staEn", cfg.staEnabled);
        p.putString("staSsid", cfg.staSSID);
        p.putString("staPass", cfg.staPass);
        p.putString("wuser", cfg.webUser);
        p.putString("wpass2", cfg.webPass);
        p.putString("encp", cfg.encPassword);
        p.putBool("scrOn", cfg.screenOnBoot);
        p.putBool("ledOn", cfg.ledOnBoot);
        p.putUChar("scrBr", cfg.screenBrightness);
        p.putUChar("scrRot", cfg.screenRotation & 3);
        p.putString("btnScr", cfg.bootBtnScript);
        p.putBool("autoOS", cfg.autoDetectOS);
        p.putBool("ifacePerm", cfg.ifaceDisabledPerm);
        p.putBool("ifaceTemp", cfg.ifaceTempOff);
    });
}

bool configSaveToSD() {
    if (msc::active() || SD_MMC.cardType() == CARD_NONE) return false;

    JsonDocument doc;
    doc["version"]          = 1;
    doc["wifiSSID"]         = cfg.wifiSSID;
    doc["wifiPass"]         = cfg.wifiPass;
    doc["wifiHidden"]       = cfg.wifiHidden;
    doc["hostname"]         = cfg.hostname;
    doc["staEnabled"]       = cfg.staEnabled;
    doc["staSSID"]          = cfg.staSSID;
    doc["staPass"]          = cfg.staPass;
    doc["webUser"]          = cfg.webUser;
    doc["webPass"]          = cfg.webPass;
    doc["encPassword"]      = cfg.encPassword;
    doc["screenOnBoot"]     = cfg.screenOnBoot;
    doc["ledOnBoot"]        = cfg.ledOnBoot;
    doc["screenBrightness"] = cfg.screenBrightness;
    doc["screenRotation"]   = (uint8_t)(cfg.screenRotation & 3);
    doc["bootBtnScript"]    = cfg.bootBtnScript;
    doc["autoDetectOS"]     = cfg.autoDetectOS;

    {
        Preferences p; p.begin(NS, true);
        doc["eulaOk"] = p.getBool("eulaOk", false);
        p.end();
    }
    {
        Preferences p; p.begin("power", true);
        doc["powerMode"] = p.getUChar("mode", 1);
        p.end();
    }
    {
        Preferences p; p.begin("mac", true);
        doc["macMode"]   = p.getUChar("mode", 0);
        doc["macCustom"] = p.getString("custom", "");
        p.end();
    }
    {
        Preferences p; p.begin("mcp", true);
        doc["mcpEnabled"] = p.getBool("en", false);
        doc["mcpToken"]   = p.getString("tok", "");
        p.end();
    }
    {
        Preferences p; p.begin("tunnel", true);
        doc["tunnelOn"]    = p.getBool("on", false);
        doc["tunnelUrl"]   = p.getString("url", "");
        doc["tunnelToken"] = p.getString("token", "");
        p.end();
    }
    {
        Preferences p; p.begin("spoof", true);
        if (p.getBool("set", false) || p.isKey("randBoot")) {
            doc["spoofSet"]      = p.getBool("set", false);
            doc["spoofRandBoot"] = p.getBool("randBoot", false);
            doc["spoofVid"]      = p.getUShort("vid", 0);
            doc["spoofPid"]      = p.getUShort("pid", 0);
            doc["spoofVendor"]   = p.getString("vendor", "");
            doc["spoofProduct"]  = p.getString("product", "");
            doc["spoofSerial"]   = p.getString("serial", "");
        }
        p.end();
    }
    {
        JsonObject root = doc.as<JsonObject>();
        theme::exportToJsonObject(&root);
    }

    sdLock();
    File f = SD_MMC.open(SD_CONFIG_TMP, FILE_WRITE);
    bool ok = false;
    if (f) {
        ok = (serializeJsonPretty(doc, f) > 0);
        f.close();
        if (ok) {
            SD_MMC.remove(SD_CONFIG_PATH);
            ok = SD_MMC.rename(SD_CONFIG_TMP, SD_CONFIG_PATH);
        }
        if (!ok) SD_MMC.remove(SD_CONFIG_TMP);
    }
    sdUnlock();
    return ok;
}

static bool configLoadFromSD() {
    if (msc::active() || SD_MMC.cardType() == CARD_NONE) return false;

    sdLock();
    File f = SD_MMC.open(SD_CONFIG_PATH, FILE_READ);
    if (!f || f.isDirectory()) {
        if (f) f.close();
        sdUnlock();
        return false;
    }
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, f);
    f.close();
    sdUnlock();
    if (err || !doc.is<JsonObject>()) return false;

    // Never restore interface kill-switches from SD so a reflash stays recoverable.
    cfg.ifaceDisabledPerm = false;
    cfg.ifaceTempOff = false;

    auto copyStr = [&](const char* key, char* dst, size_t sz, bool allowEmpty) {
        if (!doc[key].is<const char*>()) return;
        const char* val = doc[key].as<const char*>();
        if (val && (allowEmpty || val[0] != '\0')) strlcpy(dst, val, sz);
    };

    copyStr("wifiSSID",      cfg.wifiSSID,      sizeof(cfg.wifiSSID),      false);
    copyStr("wifiPass",      cfg.wifiPass,      sizeof(cfg.wifiPass),      true);
    copyStr("hostname",      cfg.hostname,      sizeof(cfg.hostname),      false);
    copyStr("staSSID",       cfg.staSSID,       sizeof(cfg.staSSID),       true);
    copyStr("staPass",       cfg.staPass,       sizeof(cfg.staPass),       true);
    copyStr("webUser",       cfg.webUser,       sizeof(cfg.webUser),       false);
    copyStr("webPass",       cfg.webPass,       sizeof(cfg.webPass),       true);
    copyStr("encPassword",   cfg.encPassword,   sizeof(cfg.encPassword),   true);
    copyStr("bootBtnScript", cfg.bootBtnScript, sizeof(cfg.bootBtnScript), true);

    if (doc["wifiHidden"].is<bool>())   cfg.wifiHidden   = doc["wifiHidden"].as<bool>();
    if (doc["staEnabled"].is<bool>())   cfg.staEnabled   = doc["staEnabled"].as<bool>();
    if (doc["screenOnBoot"].is<bool>()) cfg.screenOnBoot = doc["screenOnBoot"].as<bool>();
    if (doc["ledOnBoot"].is<bool>())    cfg.ledOnBoot    = doc["ledOnBoot"].as<bool>();
    if (doc["autoDetectOS"].is<bool>()) cfg.autoDetectOS = doc["autoDetectOS"].as<bool>();
    if (doc["screenBrightness"].is<int>()) {
        int b = doc["screenBrightness"].as<int>();
        cfg.screenBrightness = (uint8_t)constrain(b, 0, 255);
    }
    if (doc["screenRotation"].is<int>()) {
        int r = doc["screenRotation"].as<int>();
        cfg.screenRotation = (uint8_t)(constrain(r, 0, 3) & 3);
    }

    writeAllToNvs();

    if (doc["eulaOk"].is<bool>()) {
        Preferences p; p.begin(NS, false);
        p.putBool("eulaOk", doc["eulaOk"].as<bool>());
        p.end();
    }
    if (doc["powerMode"].is<int>()) {
        Preferences p; p.begin("power", false);
        p.putUChar("mode", (uint8_t)constrain(doc["powerMode"].as<int>(), 0, 2));
        p.end();
    }
    if (doc["macMode"].is<int>() || doc["macCustom"].is<const char*>()) {
        Preferences p; p.begin("mac", false);
        if (doc["macMode"].is<int>())
            p.putUChar("mode", (uint8_t)constrain(doc["macMode"].as<int>(), 0, 2));
        if (doc["macCustom"].is<const char*>())
            p.putString("custom", doc["macCustom"].as<const char*>());
        p.end();
    }
    if (doc["mcpEnabled"].is<bool>() || doc["mcpToken"].is<const char*>()) {
        Preferences p; p.begin("mcp", false);
        if (doc["mcpEnabled"].is<bool>()) p.putBool("en", doc["mcpEnabled"].as<bool>());
        if (doc["mcpToken"].is<const char*>()) {
            const char* tok = doc["mcpToken"].as<const char*>();
            if (tok && tok[0]) p.putString("tok", tok);
        }
        p.end();
    }
    if (doc["tunnelOn"].is<bool>() || doc["tunnelUrl"].is<const char*>() || doc["tunnelToken"].is<const char*>()) {
        Preferences p; p.begin("tunnel", false);
        if (doc["tunnelOn"].is<bool>()) p.putBool("on", doc["tunnelOn"].as<bool>());
        if (doc["tunnelUrl"].is<const char*>()) p.putString("url", doc["tunnelUrl"].as<const char*>());
        if (doc["tunnelToken"].is<const char*>()) p.putString("token", doc["tunnelToken"].as<const char*>());
        p.end();
    }
    if (doc["spoofSet"].is<bool>() || doc["spoofRandBoot"].is<bool>()) {
        Preferences p; p.begin("spoof", false);
        if (doc["spoofSet"].is<bool>())      p.putBool("set", doc["spoofSet"].as<bool>());
        if (doc["spoofRandBoot"].is<bool>()) p.putBool("randBoot", doc["spoofRandBoot"].as<bool>());
        if (doc["spoofVid"].is<int>())       p.putUShort("vid", (uint16_t)doc["spoofVid"].as<int>());
        if (doc["spoofPid"].is<int>())       p.putUShort("pid", (uint16_t)doc["spoofPid"].as<int>());
        if (doc["spoofVendor"].is<const char*>())  p.putString("vendor", doc["spoofVendor"].as<const char*>());
        if (doc["spoofProduct"].is<const char*>()) p.putString("product", doc["spoofProduct"].as<const char*>());
        if (doc["spoofSerial"].is<const char*>())  p.putString("serial", doc["spoofSerial"].as<const char*>());
        p.end();
    }
    {
        JsonObjectConst root = doc.as<JsonObjectConst>();
        theme::importFromJsonObject(&root);
    }
    return true;
}

bool configSyncSD() {
    if (msc::active() || SD_MMC.cardType() == CARD_NONE) return false;
    sdLock();
    bool exists = SD_MMC.exists(SD_CONFIG_PATH);
    sdUnlock();

    if (!s_nvsHadConfig) {
        if (exists && configLoadFromSD()) {
            logLine("config: restored settings from SD (/config.json)");
            return true;
        }
        return false;
    }

    if (!exists) {
        if (configSaveToSD()) logLine("config: backed up settings to SD (/config.json)");
    }
    return false;
}

void configSaveWiFi()   { withPrefs([](Preferences& p){ p.putString("ssid", cfg.wifiSSID); p.putString("wpass", cfg.wifiPass); p.putBool("wifiHidden", cfg.wifiHidden); p.putString("hostname", cfg.hostname); p.putBool("staEn", cfg.staEnabled); p.putString("staSsid", cfg.staSSID); p.putString("staPass", cfg.staPass); }); configSaveToSD(); }
void configSaveLogin()  { withPrefs([](Preferences& p){ p.putString("wuser", cfg.webUser); p.putString("wpass2", cfg.webPass); }); configSaveToSD(); }
void configSaveEncryption(){ withPrefs([](Preferences& p){ p.putString("encp", cfg.encPassword); }); configSaveToSD(); }
void configSaveDisplay(){ withPrefs([](Preferences& p){ p.putBool("scrOn", cfg.screenOnBoot); p.putBool("ledOn", cfg.ledOnBoot); p.putUChar("scrBr", cfg.screenBrightness); p.putUChar("scrRot", cfg.screenRotation & 3); p.putString("btnScr", cfg.bootBtnScript); }); configSaveToSD(); }
void configSaveAutoOS() { withPrefs([](Preferences& p){ p.putBool("autoOS", cfg.autoDetectOS); }); configSaveToSD(); }
void configSaveInterfaceFlags() { withPrefs([](Preferences& p){ p.putBool("ifacePerm", cfg.ifaceDisabledPerm); p.putBool("ifaceTemp", cfg.ifaceTempOff); }); configSaveToSD(); }
void configSaveAll()    { writeAllToNvs(); configSaveToSD(); }

void configFactoryReset() {
    prefs.begin(NS, false);
    prefs.clear();
    prefs.end();
    s_nvsHadConfig = false;
    applyDefaults();
    if (!msc::active() && SD_MMC.cardType() != CARD_NONE) {
        sdLock();
        SD_MMC.remove(SD_CONFIG_PATH);
        sdUnlock();
    }
}

// ---------------------------------------------------------------------------
// Debug log ring buffer. Appended encrypted to /logs/system.log.enc when SD
// is mounted; kept last LOG_LINES lines in RAM for the Status page.
// ---------------------------------------------------------------------------
static String s_ring[LOG_LINES];
static int s_head = 0, s_count = 0;
static SemaphoreHandle_t s_logMtx = nullptr;

static String timeStr(time_t t) {
    struct tm tmv; gmtime_r(&t, &tmv);
    char buf[20];
    strftime(buf, sizeof(buf), "%m-%d %H:%M:%S", &tmv);
    return String(buf);
}

static void ringPush(const String& entry) {
    if (!s_logMtx) s_logMtx = xSemaphoreCreateMutex();
    xSemaphoreTake(s_logMtx, portMAX_DELAY);
    s_ring[s_head] = entry;
    s_head = (s_head + 1) % LOG_LINES;
    if (s_count < LOG_LINES) s_count++;
    xSemaphoreGive(s_logMtx);
}

void logRestoreTail() {
    // Boot: pull the last lines of the encrypted SD log into the RAM ring so
    // a crash's final moments survive the reboot.
    if (SD_MMC.cardType() == CARD_NONE) return;
    String existing;
    if (!decryptFromFile("/logs/system.log.enc", existing) || existing.length() < 5) return;
    int nl = 0, cut = 0;
    for (int i = existing.length() - 1; i >= 0; i--)
        if (existing[i] == '\n' && ++nl >= 8) { cut = i + 1; break; }
    String tail = existing.substring(cut);
    int start = 0;
    while (start < (int)tail.length()) {
        int e = tail.indexOf('\n', start);
        if (e < 0) e = tail.length();
        String ln = tail.substring(start, e);
        ln.trim();
        if (ln.length()) ringPush(ln);
        start = e + 1;
    }
}

void logLine(const String& s) {
    if (!s_logMtx) s_logMtx = xSemaphoreCreateMutex();
    // absolute UTC timestamp once NTP has synced; relative seconds before that
    time_t now = time(nullptr);
    String entry = (now > 1000000000)
        ? String("[") + timeStr(now) + "] " + s
        : String(millis() / 1000) + "s " + s;
    xSemaphoreTake(s_logMtx, portMAX_DELAY);
    s_ring[s_head] = entry;
    s_head = (s_head + 1) % LOG_LINES;
    if (s_count < LOG_LINES) s_count++;
    xSemaphoreGive(s_logMtx);
    // Live push to connected web clients (WebSocket event bus). Declared here
    // inline so config.cpp doesn't depend on webserver.cpp's header; if the
    // web stack is down, wsEvent is a no-op that checks ws.count().
    extern void wsEvent(const String&, const String&);
    String esc = entry; esc.replace("\\", "\\\\"); esc.replace("\"", "\\\\\"");
    wsEvent("log", "\"" + esc + "\"");
    mcp::resBump("lilystrike://logs/system");   // Phase 2: resource version bump
    // Encrypted append to SD - but NEVER while the host owns the raw card
    // (USB_STORAGE/False Thumbdrive): concurrent FS access corrupts both.
    // No SD I/O while the radio is attacking/capturing (FS + radio don't
    // mix well during TX bursts) or while MSC owns the card.
    // BATCHED SD PERSISTENCE: rewriting the whole encrypted log per line
    // hammered the card (decrypt+encrypt+write of ~32KB per LOG LINE) and
    // accelerated a marginal card's death (two corruptions in a day).
    // Buffer pending lines and flush to SD at most once per 5 s (or when
    // 12 lines accumulate). The RAM ring is always current regardless.
    static String s_pend;            // lines not yet persisted
    static uint32_t s_lastFlush = 0;
    s_pend += entry + "\n";
    bool due = (millis() - s_lastFlush) > 5000 || s_pend.length() > 1200;
    if (due && !msc::active() && !wifiattack::busy() && SD_MMC.cardType() != CARD_NONE) {
        s_lastFlush = millis();
        extern void sdLock(), sdUnlock();
        String batch = s_pend;
        s_pend = "";
        sdLock();
        String existing;
        decryptFromFile("/logs/system.log.enc", existing);   // empty ok (new/corrupt)
        existing += batch;
        // Keep the file bounded (~32KB) - drop oldest half.
        if (existing.length() > 32768) existing = existing.substring(existing.length()/2);
        // CRASH-SAFE WRITE: a crash mid-write corrupts the FAT (field bug:
        // boot loop). Write to a temp file and atomically rename over it.
        if (encryptToFile("/logs/system.log.tmp", existing)) {
            SD_MMC.remove("/logs/system.log.enc");
            SD_MMC.rename("/logs/system.log.tmp", "/logs/system.log.enc");
        }
        sdUnlock();
    }
    Serial.println("[LOG] " + entry);
}

void bootBtnAbortReset() { g_state.bootBtnAbort = false; }

String logGetAll() {
    if (!s_logMtx) return "";
    String out;
    xSemaphoreTake(s_logMtx, portMAX_DELAY);
    for (int i = 0; i < s_count; i++)
        out += s_ring[(s_head + LOG_LINES - s_count + i + LOG_LINES) % LOG_LINES] + "\n";
    xSemaphoreGive(s_logMtx);
    return out;
}
