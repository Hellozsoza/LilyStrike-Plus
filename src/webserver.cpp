// ============================================================================
// webserver.cpp - WiFi AP + auth + REST API + WebSocket events for the web UI
// ----------------------------------------------------------------------------
// ARCHITECTURE (post async-migration):
//   - The HTTP engine is ESPAsyncWebServer, wrapped by WebSrvShim
//     (include/websrv_shim.h, src/websrv_shim.cpp) so handlers keep the old
//     sync WebServer API surface (server.arg/send/header/...).
//   - The shim object OWNS the AsyncWebServer; the WebSocket endpoint (/ws)
//     is attached here and broadcasts {"e":event,"d":payload} frames from a
//     FreeRTOS queue (thread-safe: never call ws.textAll from other tasks).
//   - Sessions: 6-slot RAM token table (multi-tab/multi-device); a reboot
//     clears all sessions by design.
//   - SD card access is serialized with sdLock()/sdUnlock() (crypt.h) because
//     handlers (async_tcp task) race the loop task (logLine, stats).
//
// FILE LAYOUT:
//   1. includes + globals (shim, WS, session table)
//   2. WebSocket event bus (wsEvent/wsPushStatus - global, thread-safe)
//   3. namespace web: auth helpers, per-feature handlers, buildStatusJson,
//      route table (setupRoutes), lifecycle (begin/handle/suspend/resume)
//
// API SURFACE (all JSON unless noted; every /api/* requires the sid cookie
// except /api/login; /mcp requires X-MCP-Token and is registered by mcp.cpp):
//   POST /api/login {user,pass}               POST /api/logout
//   GET  /api/status (also pushed over /ws)   GET  /api/log
//   POST /api/reboot | /api/reset | /api/format-sd | /api/selfdestruct
//   GET  /api/scripts                         GET/POST/DELETE /api/script?name=
//   POST /api/run {name?|text?}               POST /api/stop
//   GET  /api/autostart                       POST /api/autostart {names:[]}
//   GET  /api/files?path=/x                   GET/POST/DELETE /api/file?path=
//   POST /api/filebin?path=/x {b64}           POST /api/mkdir {path}
//   GET/POST /api/scriptmeta                  GET  /api/layouts
//   POST/GET /api/evilap/start|stop|status    GET  /api/evilap/creds
//   GET/POST /api/evilap/html                 GET/POST /api/msc
//   GET/POST /api/sys                         GET/POST /api/settings
//   GET/POST /api/eula                        GET/POST /api/mcptoken
//   GET/POST /api/spoof                       POST /api/deauth/start|stop
//   GET  /api/deauth/status                   POST /api/pcap/start
//   POST /api/karma/start|stop|spawn          GET  /api/karma/probes
//   GET/POST/DELETE /api/sched                POST /api/sched/clear
//   POST /api/analyzer/start|stop             GET  /api/analyzer/live
//   GET  /api/wifiscan                        POST /api/recon/arp|ports
//   POST /api/hid/key|mods|mouse              GET  /api/dev/led|screen
// ============================================================================
#include "webserver.h"
#include "config.h"
#include "crypt.h"
#include "hw.h"
#include "ir.h"
#include "ble_app.h"
#include "ble_remote.h"
#include "ble_scanner.h"
#include "totp.h"
#include "serial_bridge.h"
#include "desk_timer.h"
#include "notify.h"
#include "phys_ui.h"
#include "theme.h"
#include "media.h"
#include "ble_hid.h"
#include "cloud_ota.h"
#include "ducky.h"
#include <WiFi.h>
#include "websrv_shim.h"
#include <map>
#include <LittleFS.h>
#include <SD_MMC.h>
#include "util.h"
#include "spoof.h"
#include <Preferences.h>
#include <esp_system.h>
#include <esp32-hal.h>
#include <esp_ota_ops.h>
#include <mbedtls/base64.h>
#include <ESPmDNS.h>
#include <Update.h>
#include <StreamString.h>
#include <esp_partition.h>
#include "power.h"
#include "detect_os.h"
#include "sys.h"
#include "msc.h"
#include "evilap.h"
#include "tunnel.h"
#include "scheduler.h"
#include "mcp.h"
#include "wifiattack.h"
#include "hostrecon.h"
#include "hc22000.h"
#include "version.h"

static WebSrvShim server(80);                   // owns the AsyncWebServer; all 68
                                                // handlers compile untouched
static AsyncWebSocket ws("/ws");                // live event push
// MULTI-SESSION: a single global token meant every login (second tab,
// another device, an operator's curl test) instantly invalidated every other
// session - users got "logged out" minutes after login for no visible reason.
// Small token table instead; reboot still clears everything (RAM-only).
#define MAX_SESSIONS 6
static String s_tokens[MAX_SESSIONS];
static bool s_running = false;

static bool sessionActive(const String& tok) {
    for (auto& t : s_tokens) if (t.length() && t == tok) return true;
    return false;
}
int sessionCount() {
    int n = 0;
    for (auto& t : s_tokens) if (t.length()) n++;
    return n;
}
static void sessionAdd(const String& tok) {
    for (auto& t : s_tokens) if (!t.length()) { t = tok; return; }
    // table full: evict the oldest (index 0) and shift. LOG IT - a flood of
    // logins here means something is re-authing repeatedly (field bug hunt).
    logLine("web: session table FULL - evicting oldest");
    for (int i = 0; i < MAX_SESSIONS - 1; i++) s_tokens[i] = s_tokens[i + 1];
    s_tokens[MAX_SESSIONS - 1] = tok;
}
static void sessionRemove(const String& tok) {
    for (auto& t : s_tokens) if (t == tok) { t = ""; return; }
}
static String sessionFromCookie() {
    if (!server.hasHeader("Cookie")) return "";
    String c = server.header("Cookie");
    int p = c.indexOf("sid=");
    if (p < 0) return "";
    c = c.substring(p + 4);
    int e = c.indexOf(';');
    if (e >= 0) c = c.substring(0, e);
    c.trim();
    return c;
}



// ---- WebSocket event bus: push JSON events to every connected client ----
// Wire-in points: status changes (script/attack state), log lines. The UI
// subscribes once and replaces most polling. (see websrv_shim.cpp for the
// shim implementation; the handlers below live in namespace web)
struct AutostartEntry { char name[64]; };   // ordered list of scripts to run on USB plug-in



// THREAD SAFETY: AsyncWebSocket is NOT safe to call from arbitrary tasks
// (logLine fires from ducky/sniffer/MCP/loop contexts). Field crash: calling
// textAll directly from another task corrupted the client list -> hang ->
// watchdog reboot -> RAM session token gone -> "logged out everywhere".
// Fix: events go through a FreeRTOS queue, drained to textAll by the loop
// task in web::handle() - the same task that owns the async server.
static QueueHandle_t s_wsQueue = nullptr;
#define WS_QUEUE_LEN 24
void wsEvent(const String& event, const String& payload) {
    if (!s_wsQueue) return;                 // web stack down: drop silently
    String* j = new String("{\"e\":\"" + event + "\",\"d\":" + payload + "}");
    if (xQueueSend(s_wsQueue, &j, 0) != pdTRUE) delete j;   // full: drop (log flood guard)
}
namespace web { String buildStatusJson(); }   // defined below with hStatus
void wsPushStatus() {
    if (ws.count() == 0 && !bleapp::isEventSubscribed()) return;
    wsEvent("status", web::buildStatusJson());
}

namespace web {

// ------------------------------------------------------------------ helpers
static bool isAuthed() {
    return sessionActive(sessionFromCookie());
}

static void json(int code, const String& body) {
    server.send(code, "application/json", body);
}
static void jsonErr(int code, const String& msg) {
    json(code, "{\"ok\":false,\"error\":\"" + msg + "\"}");
}

// Wrap handler bodies with the auth gate. 401 diagnosis matters: after a
// REBOOT the RAM token is gone (by design) - that 401s EVERYONE. A cookie
// mismatch on a live token is a different beast (host flip via mDNS, stale
// tab). Log which, throttled so a 401-storm doesn't spam the SD log.
static uint32_t s_last401Log = 0;
static volatile bool s_otaReboot = false;   // set after a successful OTA write
static bool s_otaActive = false;            // Update begun and streaming
static volatile bool s_fsRemount = false;   // littlefs.bin written -> remount
static void requireAuth() {
    if (isAuthed()) return;
    jsonErr(401, "unauthorized");
    if (millis() - s_last401Log < 5000) return;
    s_last401Log = millis();
    if (!sessionFromCookie().length())
        logLine("web: 401 " + server.uri() + " (no session - rebooted?)");
    else if (!server.hasHeader("Cookie"))
        logLine("web: 401 " + server.uri() + " (no Cookie header)");
    else
        logLine("web: 401 " + server.uri() + " (cookie mismatch)");
}

static bool sendArgJson(const char* key, String& out) {
    out = server.arg(key); return true;
}

// ------------------------------------------------------------------- routes
// Login lockout: 5 consecutive failures -> 30s cooldown, doubling to 5 min.
// Brute-forcing web creds must not be cheaper than brute-forcing the AP.
static uint8_t s_loginFails = 0;
static uint32_t s_loginLockUntil = 0;
static uint32_t s_loginLockMs() {
    uint32_t ms = 30000;
    for (uint8_t i = 5; i < s_loginFails && ms < 300000; i++) ms *= 2;
    return ms;
}

static void hLogin() {
    if (millis() < s_loginLockUntil) {
        server.sendHeader("Retry-After", String((s_loginLockUntil - millis()) / 1000 + 1));
        return jsonErr(429, "locked out - retry later");
    }
    String u = server.arg("plain");
    // parse tiny JSON by hand to avoid ArduinoJson dependency here
    String user, pass;
    if (!extractJsonStr(u, "user", user) || !extractJsonStr(u, "pass", pass))
        return jsonErr(400, "bad request");
    if (user != cfg.webUser || pass != cfg.webPass) {
        s_loginFails++;
        if (s_loginFails >= 5) {
            s_loginLockUntil = millis() + s_loginLockMs();
            logLine("web: login lockout " + String(s_loginLockMs() / 1000) + "s after " +
                    String(s_loginFails) + " failures");
        }
        logLine("web: failed login");
        return jsonErr(401, "bad credentials");
    }
    s_loginFails = 0;   // success clears the ladder
    // 24 hex chars from hardware RNG
    uint8_t rnd[12]; esp_fill_random(rnd, sizeof(rnd));
    String tok;
    for (uint8_t b : rnd) { char t[3]; snprintf(t, 3, "%02x", b); tok += t; }
    sessionAdd(tok);
    // SameSite=Strict: all state-changing endpoints are cookie-gated, so a
    // cross-site form/fetch from a malicious webpage the operator visits
    // must NOT ride this cookie (CSRF -> selfdestruct/factory-reset).
    server.sendHeader("Set-Cookie",
        "sid=" + tok + "; Path=/; HttpOnly; SameSite=Strict");
    logLine("web: login ok");
    json(200, "{\"ok\":true}");
}

// shared status JSON: REST endpoint AND WebSocket push use the same builder
String buildStatusJson() {
    String s = "{\"sessions\":" + String(sessionCount()) + ",";
    size_t psFree  = psramFound() ? ESP.getFreePsram() : 0;
    size_t psTotal = psramFound() ? ESP.getPsramSize() : 0;
    s += "\"heap\":" + String(ESP.getFreeHeap()) +
         ",\"heapMin\":" + String(ESP.getMinFreeHeap()) +
         ",\"psramFree\":" + String(psFree) +
         ",\"psramTotal\":" + String(psTotal) +
         ",\"cpuMhz\":" + String(getCpuFrequencyMhz()) +
         ",\"uptime\":" + String(millis() / 1000) +
         ",\"flashSize\":" + String(ESP.getFlashChipSize()) +
         ",\"sdTotal\":" + String(hw::sdTotalBytes()) +
         ",\"sdFree\":" + String(hw::sdFreeBytes()) +
         ",\"usbHost\":" + String(g_state.usbHostPresent ? "true" : "false") +
         ",\"bleAppConnected\":" + String(bleapp::isConnected() ? "true" : "false") +
         ",\"blePairing\":" + String(bleapp::isPairingMode() ? "true" : "false") +
         ",\"bleAwake\":" + String(bleapp::isAwake() ? "true" : "false") +
         ",\"apOn\":" + String(isHotspotActive() ? "true" : "false") +
         ",\"wifiClients\":" + String(isHotspotActive() ? WiFi.softAPgetStationNum() : 0) +
         ",\"ip\":\"" + web::localIP() + "\"" +
         ",\"netConnected\":" + String(WiFi.status()==WL_CONNECTED ? "true":"false") +
         ",\"netSsid\":\"" + String(WiFi.SSID()) + "\"" +
         ",\"netIp\":\"" + (WiFi.status()==WL_CONNECTED ? WiFi.localIP().toString() : String("")) + "\"" +
         ",\"scriptState\":\"" + ducky::stateString() + "\"" +
         ",\"scriptName\":\"" + g_state.lastScriptName + "\"" +
         ",\"detectedOS\":\"" + g_state.detectedOS + "\"" +
         ",\"lockKeys\":\"" + detectos::lockState() + "\"" +
         ",\"scriptSince\":" + String((uint32_t)g_state.scriptStateSince) +
         ",\"fw\":\"" FW_VERSION "\",\"fwName\":\"" FW_NAME "\"" +
         ",\"otaPart\":\"" + String(esp_ota_get_running_partition()->label) + "\"" +
         ",\"safeMode\":" + String(g_state.safeMode ? "true":"false") +
         ",\"mcpEnabled\":" + String(mcp::enabled() ? "true":"false") +
         ",\"mcpCalls\":" + String(mcp::totalCalls()) +
         ",\"mcpAiConnected\":" + String(mcp::everInitialized() &&
             mcp::lastInitAgoMs() < 300000 ? "true":"false") +
         "}";
    return s;
}

static void hStatus() {
    requireAuth(); if (!isAuthed()) return;
    json(200, buildStatusJson());
}

static void hLogout() {
    // Logout = drop THIS session only (other tabs/devices stay logged in).
    sessionRemove(sessionFromCookie());
    json(200, "{\"ok\":true}");
}
static void hLogGet() {
    requireAuth(); if (!isAuthed()) return;
    server.send(200, "text/plain", logGetAll());
}

static void hReboot() {
    requireAuth(); if (!isAuthed()) return;
    json(200, "{\"ok\":true}");
    logLine("web: reboot requested");
    delay(300);
    ESP.restart();
}

static void hFactoryReset() {
    requireAuth(); if (!isAuthed()) return;
    configFactoryReset();
    logLine("web: factory reset done");
    json(200, "{\"ok\":true}");
}

static void hFormatSD() {
    requireAuth(); if (!isAuthed()) return;
    bool ok = hw::sdWipe();
    logLine(String("web: SD wipe ") + (ok ? "OK" : "FAILED"));
    json(ok ? 200 : 500, String("{\"ok\":") + (ok?"true":"false") + "}");
}

// ---- scripts ---------------------------------------------------------------
// Script descriptions are NOT secret - they live in a PLAINTEXT index
// (/scripts/index.json) instead of encrypted per-script sidecars. The old
// encrypted .meta files forced PBKDF2+AES inside every /api/scripts call,
// which runs in the async_tcp task: heavy crypto there overflowed its
// stack and hard-crashed the device on every login (the Script Studio
// lists scripts right after login).
static String metaIndexLoad() {
    sdLock();
    File f = SD_MMC.open("/scripts/index.json", FILE_READ);
    String j;
    if (f) { j = f.readString(); f.close(); }
    sdUnlock();
    return j.length() ? j : String("{}");
}
static void metaIndexSave(const String& j) {
    sdLock();
    SD_MMC.remove("/scripts/index.json");
    File f = SD_MMC.open("/scripts/index.json", FILE_WRITE);
    if (f) { f.print(j); f.close(); }
    sdUnlock();
}
// One-time migration: old encrypted .meta sidecars -> plaintext index.
// Runs at web::begin (loop task) where crypto is safe - never in the
// async_tcp task.
static void metaIndexMigrate() {
    if (!hw::sdMount() || SD_MMC.exists("/scripts/index.json")) return;
    String idx = "{";
    bool first = true;
    File dir = SD_MMC.open("/scripts");
    if (dir && dir.isDirectory()) {
        File f;
        while ((f = dir.openNextFile())) {
            String fn = String(f.name());
            if (!f.isDirectory() && fn.endsWith(".meta")) {
                String base = fn; base.remove(base.length() - 5);   // strip .meta
                String j;
                if (decryptFromFile(("/scripts/" + fn).c_str(), j) && j.length()) {
                    String desc, layout;
                    extractJsonStr(j, "desc", desc);
                    extractJsonStr(j, "layout", layout);
                    if (!first) idx += ",";
                    first = false;
                    idx += "\"" + base + "\":{\"desc\":\"" + desc + "\",\"layout\":\"" +
                           (layout.length() ? layout : String("hu_HU")) + "\"}";
                }
                SD_MMC.remove(("/scripts/" + fn).c_str());
            }
            f.close();
        }
    }
    idx += "}";
    metaIndexSave(idx);
    logLine("scripts: migrated metadata to index.json");
}
// desc+layout lookup for one script (plaintext, async-safe)
static void metaGet(const String& name, String& desc, String& layout) {
    String j = metaIndexLoad();
    desc = ""; layout = "";
    // entry format: "name":{"desc":"...","layout":"..."}
    int p = j.indexOf("\"" + name + "\":");
    if (p >= 0) {
        String entry = j.substring(p);
        int e = entry.indexOf("}");   // end of this entry (desc has no })
        if (e > 0) entry = entry.substring(0, e);
        extractJsonStr(entry, "desc", desc);
        extractJsonStr(entry, "layout", layout);
        if (desc.length() > 60) desc = desc.substring(0, 60);
    }
    if (!layout.length()) layout = "hu_HU";
}
static void metaSet(const String& name, const String& desc, const String& layout) {
    String j = metaIndexLoad();
    // strip existing entry for name
    String key = "\"" + name + "\":";
    int p = j.indexOf(key);
    if (p >= 0) {
        int depth = 0, i = p + key.length() - 1;
        for (; i < (int)j.length(); i++) {
            if (j[i] == '{') depth++;
            else if (j[i] == '}') { depth--; if (!depth) break; }
        }
        if (i + 1 < (int)j.length() && j[i+1] == ',') i++;   // eat trailing comma
        j = j.substring(0, p) + j.substring(i + 1);
        // avoid ,} and {,
        j.replace(",}", "}"); j.replace("{,", "{");
    }
    if (desc.length() || layout.length()) {
        String entry = "\"" + name + "\":{\"desc\":\"" + desc + "\",\"layout\":\"" +
                       (layout.length() ? layout : String("hu_HU")) + "\"}";
        if (j.length() <= 2) j = "{" + entry + "}";
        else { j = j.substring(0, j.length() - 1) + (j.length() > 2 ? "," : "") + entry + "}"; }
    }
    metaIndexSave(j);
}

static String sanitizeName(const String& n) {
    String s = n;
    s.replace("/", ""); s.replace("..", "");
    return s.isEmpty() ? String("untitled.ds") : s;
}

static void hScriptsList() {
    requireAuth(); if (!isAuthed()) return;
    String out = "[";
    File dir = SD_MMC.open("/scripts");
    if (dir && dir.isDirectory()) {
        bool first = true;
        File f;
        while ((f = dir.openNextFile())) {
            // Only user scripts belong here: .ds files. Hides the plaintext
            // index.json (metadata store) and any stray sidecars.
            String fn = String(f.name());
            if (!f.isDirectory() && !fn.endsWith(".ds")) { f.close(); continue; }
            if (!f.isDirectory()) {
                if (!first) out += ",";
                first = false;
                String desc, mlayout;
                metaGet(String(f.name()), desc, mlayout);
                out += "{\"name\":\"" + String(f.name()) + "\",\"size\":" + String(f.size()) +
                       ",\"desc\":\"" + desc + "\"}";
            }
            f.close();
        }
    }
    out += "]";
    json(200, out);
}

static void hScriptGet() {
    requireAuth(); if (!isAuthed()) return;
    String name = sanitizeName(server.arg("name"));
    String txt;
    if (!decryptFromFile(("/scripts/" + name).c_str(), txt))
        return jsonErr(404, "not found or wrong encryption password");
    server.send(200, "text/plain", txt);
}

static void hScriptSave() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), name, text;
    if (!extractJsonStr(body, "name", name) || !extractJsonStr(body, "text", text))
        return jsonErr(400, "bad request");
    name = sanitizeName(name);
    text = normalizeEol(text);   // cross-platform line-ending hygiene
    bool ok = encryptToFile(("/scripts/" + name).c_str(), text);
    logLine("web: saved script " + name);
    mcp::resBump("lilystrike://scripts");   // resource list changed
    json(ok ? 200 : 500, String("{\"ok\":") + (ok?"true":"false") + "}");
}

static void hScriptDelete() {
    requireAuth(); if (!isAuthed()) return;
    String name = sanitizeName(server.arg("name"));
    bool ok = SD_MMC.remove(("/scripts/" + name).c_str());
    // meta sidecar (description + layout) dies with its script
    if (ok) { metaSet(name, "", ""); metaIndexSave(metaIndexLoad()); }
    mcp::resBump("lilystrike://scripts");   // resource list changed
    json(ok ? 200 : 500, String("{\"ok\":") + (ok ? "true" : "false") + "}");
}

// ---- run/stop/autostart -----------------------------------------------------
static AutostartEntry s_autostart[8]; static int s_autostartCount = 0;

static void loadAutostart() {
    s_autostartCount = 0;
    String t;
    if (decryptFromFile("/autostart.enc", t)) {
        int start = 0;
        while (start < (int)t.length() && s_autostartCount < 8) {
            int nl = t.indexOf('\n', start);
            String line = t.substring(start, nl < 0 ? t.length() : nl);
            line.trim();
            if (line.length()) strlcpy(s_autostart[s_autostartCount++].name, line.c_str(), 64);
            if (nl < 0) break; start = nl + 1;
        }
    }
}
// Returns false if the SD write failed (surfaced to the UI).
// NOTE: an EMPTY list must DELETE the file - encryptToFile refuses zero-length
// plaintext, and leaving the stale file behind made removed scripts reappear
// on every reload.
static bool saveAutostart() {
    if (s_autostartCount == 0) {
        SD_MMC.remove("/autostart.enc");
        return true;
    }
    String t;
    for (int i = 0; i < s_autostartCount; i++) t += String(s_autostart[i].name) + "\n";
    return encryptToFile("/autostart.enc", t);
}

static void runScriptTask(void* pv) {
    auto* p = (std::pair<String,String>*)pv;   // <text,name>
    ducky::run(p->first, p->second);
    delete p;
    vTaskDelete(nullptr);
}

static void startRun(const String& text, const String& name) {
    // Per-script keyboard layout (plaintext index), applied before typing starts.
    String sdesc, mlayout;
    metaGet(name, sdesc, mlayout);
    if (mlayout.length()) ducky::setLayout(mlayout);
    auto* p = new std::pair<String,String>(text, name);
    xTaskCreatePinnedToCore(runScriptTask, "ducky", 8192, p, 1, nullptr, 0);
}

static void hRun() {
    requireAuth(); if (!isAuthed()) return;
    if (!hw::sdMount() && !server.arg("plain").length()) return jsonErr(500, "no sd");
    String body = server.arg("plain"), name, text;
    extractJsonStr(body, "name", name);
    extractJsonStr(body, "text", text);
    if (name.length() && !text.length())
        decryptFromFile(("/scripts/" + sanitizeName(name)).c_str(), text);
    if (!text.length()) return jsonErr(400, "nothing to run");
    logLine("web: running script " + (name.isEmpty()?String("(inline)"):name));
    startRun(text, name.isEmpty() ? String("inline") : name);
    json(200, "{\"ok\":true}");
}

static void hStop() {
    requireAuth(); if (!isAuthed()) return;
    ducky::stop();
    json(200, "{\"ok\":true}");
}

static void hAutostartGet() {
    requireAuth(); if (!isAuthed()) return;
    loadAutostart();
    String out = "[";
    for (int i = 0; i < s_autostartCount; i++) {
        if (i) out += ",";
        out += "\"" + String(s_autostart[i].name) + "\"";
    }
    json(200, out + "]");
}

static void hAutostartSet() {
    requireAuth(); if (!isAuthed()) return;
    // body: {"names":["a.ds","b.ds"]}
    std::vector<String> names;
    if (!extractJsonArr(server.arg("plain"), "names", names)) return jsonErr(400, "bad request");
    s_autostartCount = 0;
    for (auto& n : names) {
        if (s_autostartCount >= 5) break;   // product limit: 5 autostart slots
        strlcpy(s_autostart[s_autostartCount++].name, sanitizeName(n).c_str(), 64);
    }
    bool ok = true;   // track SD write result so failures aren't silent
    if (!hw::sdMount()) ok = false;
    else ok = saveAutostart();
    logLine("web: autostart set to " + String(s_autostartCount) + " script(s)" +
            (ok ? "" : " (SD WRITE FAILED)"));
    json(ok ? 200 : 500,
        String("{\"ok\":") + (ok?"true":"false") + ",\"count\":" + s_autostartCount + "}");
}

// ---- file browser ------------------------------------------------------------
static void hFilesList() {
    requireAuth(); if (!isAuthed()) return;
    String path = server.arg("path"); if (!path.length()) path = "/";
    if (path.endsWith("/") && path.length() > 1) path.remove(path.length()-1);
    File dir = SD_MMC.open(path);
    if (!dir || !dir.isDirectory()) return jsonErr(404, "no such dir");
    String out = "["; bool first = true; File f;
    while ((f = dir.openNextFile())) {
        String fn = String(f.name());
        // sidecars + internal files stay out of the browser
        if (fn.endsWith(".meta") || fn == "autostart.enc" ||
            fn == "system.log.enc" || fn == "disk.img" || fn == "portal.html.enc") {
            f.close(); continue;
        }
        if (!first) out += ",";
        first = false;
        out += "{\"name\":\"" + String(f.name()) + "\",\"dir\":" +
               (f.isDirectory() ? String("true") : String("false")) +
               ",\"size\":" + String(f.size()) + "}";
        f.close();
    }
    json(200, out + "]");
}

static void hFileGet() {
    requireAuth(); if (!isAuthed()) return;
    String path = server.arg("path"); if (!path.length()) return jsonErr(400, "?path=");
    // Decrypt by CONTENT, not filename: if the file carries our "PCE1"
    // envelope it gets decrypted transparently; anything else streams raw.
    sdLock();
    File f = SD_MMC.open(path, FILE_READ);
    if (!f) { sdUnlock(); return jsonErr(404, "not found"); }
    uint8_t magic[4] = {0};
    f.read(magic, 4);
    bool encrypted = (magic[0]=='P' && magic[1]=='C' && magic[2]=='E' && magic[3]=='1');
    f.close();
    sdUnlock();
    if (encrypted) {
        String txt;
        if (!decryptFromFile(path.c_str(), txt))
            return jsonErr(500, "decrypt failed (wrong encryption password?)");
        server.sendHeader("Cache-Control", "no-cache");
        return server.send(200, "text/plain", txt);
    }
    // Binary-safe: stream via the FS-based response (chunked, no String).
    // The old String-buffered path truncated at the first NUL byte (PCAP
    // header has \0 at offset 5 -> 5-byte downloads).
    server.sendFSFile(SD_MMC, path, "application/octet-stream");
}

static void hFileSave() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), path, content;
    if (!extractJsonStr(body, "path", path) || !extractJsonStr(body, "content", content))
        return jsonErr(400, "bad request");
    // Keep the on-disk format consistent with what's already there: files
    // with our PCE1 envelope (or .ds scripts) get written back encrypted.
    bool wasEncrypted = false;
    sdLock();
    File chk = SD_MMC.open(path, FILE_READ);
    if (chk) {
        uint8_t m[4] = {0}; chk.read(m, 4); chk.close();
        wasEncrypted = (m[0]=='P' && m[1]=='C' && m[2]=='E' && m[3]=='1');
    }
    sdUnlock();
    bool ok;
    content = normalizeEol(content);
    if (wasEncrypted || path.endsWith(".ds")) {
        ok = encryptToFile(path.c_str(), content);
    } else {
        sdLock();
        File f = SD_MMC.open(path, FILE_WRITE);
        if (!f) { sdUnlock(); return jsonErr(500, "cannot open"); }
        size_t w = f.print(content);
        f.close();
        sdUnlock();
        ok = (w == content.length());
    }
    logLine("web: saved " + path);
    json(ok ? 200 : 500, String("{\"ok\":") + (ok ? "true":"false") + "}");
}

static void hMkdir() {
    requireAuth(); if (!isAuthed()) return;
    String path = server.arg("path"); if (!path.length()) return jsonErr(400, "?path=");
    json(SD_MMC.mkdir(path) ? 200 : 500, "{\"ok\":true}");
}

// ---- EvilAP / captive portal --------------------------------------------------
static void hEvilStart() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), ssid, tpl;
    if (!extractJsonStr(body, "ssid", ssid)) return jsonErr(400, "ssid required");
    extractJsonStr(body, "template", tpl);
    if (!evilap::start(ssid, tpl))
        return jsonErr(500, "failed to start");
    json(200, "{\"ok\":true,\"warn\":\"management AP replaced until stopped\"}");
}
static void hEvilStop() {
    requireAuth(); if (!isAuthed()) return;
    evilap::stop();
    json(200, "{\"ok\":true}");
}
static void hEvilCreds() {
    requireAuth(); if (!isAuthed()) return;
    String txt;
    if (!decryptFromFile("/logs/creds.enc", txt)) txt = "";  // none yet
    server.sendHeader("Cache-Control", "no-cache");
    server.send(200, "text/plain", txt);
}

static void hEvilStatus() {
    requireAuth(); if (!isAuthed()) return;
    auto st = evilap::stats();
    json(200, String("{\"running\":") + (evilap::running()?"true":"false") +
              ",\"hits\":" + st.hits + ",\"captures\":" + st.captures + "}");
}
static void hEvilHtmlGet() {
    requireAuth(); if (!isAuthed()) return;
    String html;
    if (decryptFromFile("/portal.html.enc", html) && html.length())
        return server.send(200, "text/html", html);
    File f = SD_MMC.open("/portal.html", FILE_READ);
    if (f) { server.streamFile(f, "text/html"); f.close(); return; }
    server.send(200, "text/plain", "");   // none yet - editor shows empty
}
static void hEvilHtmlSet() {
    requireAuth(); if (!isAuthed()) return;
    String body, content;
    if (!extractJsonStr(body=server.arg("plain"), "content", content)) return jsonErr(400,"bad");
    // store encrypted so the page can't be read straight off the card
    bool ok = encryptToFile("/portal.html.enc", normalizeEol(content));
    json(ok?200:500, String("{\"ok\":")+ (ok?"true":"false") +"}");
}

// ---- MSC / thumbdrive modes ---------------------------------------------------
static void hMscGet() {
    requireAuth(); if (!isAuthed()) return;
    json(200, String("{\"thumb\":") + (int)msc::thumbMode() +
              ",\"storage\":" + (msc::storageEnabled()?"true":"false") + "}");
}
static void hMscSet() {
    requireAuth(); if (!isAuthed()) return;
    long t = extractJsonNum(server.arg("plain"), "thumb", -1);
    if (t >= 0 && t <= 2) msc::setThumbMode((msc::ThumbMode)t);
    bool st = server.arg("plain").indexOf("\"storage\":true") >= 0;
    bool st2 = server.arg("plain").indexOf("\"storage\":false") >= 0;
    if (st || st2) msc::setStorageEnabled(st);
    logLine("web: msc settings updated");
    json(200, "{\"ok\":true,\"note\":\"applies on next boot/plug-in\"}");
}

// ---- System config: power mode / MAC spoof / tunnel (Step 4) ------------------
static void hSysGet() {
    requireAuth(); if (!isAuthed()) return;
    Preferences p; p.begin("mac", true);
    uint8_t macMode = p.getUChar("mode", 0);
    String macCustom = p.getString("custom", "");
    p.end();
    Preferences t; t.begin("tunnel", true);
    String tok = t.getString("token", "");
    t.end();
    if (tok.length() < 4) {
        // First visit: generate a random token (still user-editable).
        uint8_t rnd[8]; esp_fill_random(rnd, 8);
        tok = "";
        for (uint8_t b : rnd) { char hx[3]; snprintf(hx, 3, "%02x", b); tok += hx; }
        Preferences tw; tw.begin("tunnel", false); tw.putString("token", tok); tw.end();
    }
    Preferences t2; t2.begin("tunnel", true);
    String j = String("{\"powerMode\":") + (int)power::mode() +
      ",\"macMode\":" + macMode +
      ",\"macCustom\":\"" + macCustom + "\"" +
      ",\"tunnelEnabled\":" + (t.getBool("on", false)?"true":"false") +
      ",\"tunnelUrl\":\"" + t.getString("url", "") + "\"" +
      ",\"tunnelToken\":\"" + tok + "\"}";
    t.end();
    json(200, j);
}
static void hSysSet() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), v;

    long pm = extractJsonNum(body, "powerMode", -1);
    if (pm >= 0 && pm <= 2) { power::set((power::Mode)pm); power::apply(); }

    long mm = extractJsonNum(body, "macMode", -1);
    if (mm >= 0 && mm <= 2) {
        Preferences p; p.begin("mac", false); p.putUChar("mode", (uint8_t)mm); p.end();
    }
    if (extractJsonStr(body, "macCustom", v)) {
        Preferences p; p.begin("mac", false); p.putString("custom", v); p.end();
    }
    if (body.indexOf("\"mcpEnabled\":true") >= 0)   mcp::setEnabled(true);
    if (body.indexOf("\"mcpEnabled\":false") >= 0)  mcp::setEnabled(false);
    Preferences t; t.begin("tunnel", false);
    if (extractJsonStr(body, "tunnelToken", v) && v.length()) t.putString("token", v);
    if (body.indexOf("\"tunnelEnabled\":true") >= 0)  t.putBool("on", true);
    if (body.indexOf("\"tunnelEnabled\":false") >= 0) t.putBool("on", false);
    if (extractJsonStr(body, "tunnelUrl", v))   t.putString("url", v);
    if (extractJsonStr(body, "tunnelToken", v)) t.putString("token", v);
    t.end();
    configSaveToSD();
    logLine("web: system config updated");
    json(200, "{\"ok\":true,\"note\":\"MAC changes apply at next boot\"}");
}

// ---- EULA acceptance (one-time gate on first login) ---------------------------
static void hEulaGet() {
    Preferences p; p.begin("pcfg", true);
    bool agreed = p.getBool("eulaOk", false);
    p.end();
    json(200, String("{\"agreed\":") + (agreed?"true":"false") + "}");
}
static void hEulaSet() {
    requireAuth(); if (!isAuthed()) return;
    if (server.arg("plain").indexOf("\"agreed\":true") < 0)
        return jsonErr(400, "must agree");
    Preferences p; p.begin("pcfg", false);
    p.putBool("eulaOk", true);
    p.end();
    configSaveToSD();
    logLine("web: EULA accepted");
    json(200, "{\"ok\":true}");
}

// ---- Host recon (ARP sweep + port scan) ----
static void hArpSweep() {
    requireAuth(); if (!isAuthed()) return;
    if (server.method() == HTTP_POST) {
        bool ok = hostrecon::arpStart();
        if (!ok && !hostrecon::scanning()) return jsonErr(400, "no station network (CONNECT_AP first) or sweep already running");
        json(202, "{\"ok\":true,\"started\":true}");
        return;
    }
    // GET: poll results
    bool sc = hostrecon::scanning();
    String hosts = "\"hosts\":[";
    if (!sc) {
        auto v = hostrecon::arpResults();
        bool first = true;
        for (auto& h : v) {
            if (!first) hosts += ",";
            first = false;
            hosts += "{\"ip\":\"" + h.ip + "\",\"mac\":\"" + h.mac + "\"}";
        }
    }
    hosts += "]";
    json(200, "{\"ok\":true,\"scanning\":" + String(sc ? "true" : "false") +
              ",\"progress\":" + String(hostrecon::arpProgress()) + "," + hosts + "}");
}

static const uint16_t TOP_PORTS[] = {80,443,22,445,3389,8080,8000,8443,21,23,25,53,
110,111,135,139,143,161,389,631,993,995,1080,1433,3306,3389,5432,5900,6379,8080,9100};
static void hPortScan() {
    requireAuth(); if (!isAuthed()) return;
    if (WiFi.status() != WL_CONNECTED) return jsonErr(409, "not connected");
    if (hostrecon::scanning()) return jsonErr(409, "scan in progress");
    String body = server.arg("plain"), ip;
    if (!extractJsonStr(body, "ip", ip)) return jsonErr(400, "ip required");
    // optional custom port list "22,80,443" - default top ports
    std::vector<uint16_t> ports;
    String plist;
    if (extractJsonStr(body, "ports", plist) && plist.length()) {
        int start = 0;
        while (start <= (int)plist.length()) {
            int c = plist.indexOf(',', start);
            String p = (c<0)?plist.substring(start):plist.substring(start,c);
            p.trim();
            long v = p.toInt();
            if (v > 0 && v < 65536) ports.push_back((uint16_t)v);
            if (c < 0) break;
            start = c + 1;
        }
    } else {
        for (uint16_t p : TOP_PORTS) ports.push_back(p);
    }
    auto open = hostrecon::portScan(ip, ports);
    String out = "{\"ip\":\"" + ip + "\",\"open\":[";
    for (size_t i = 0; i < open.size(); i++) {
        if (i) out += ",";
        out += String(open[i]);
    }
    json(200, out + "]}");
}

// ---- Karma attack ----
static void hKarmaStart() {
    requireAuth(); if (!isAuthed()) return;
    if (evilap::running()) return jsonErr(409, "portal already running");
    evilap::karmaStart();
    json(200, "{\"ok\":true,\"note\":\"sniffing probe requests\"}");
}
static void hKarmaProbes() {
    requireAuth(); if (!isAuthed()) return;
    auto list = evilap::karmaProbeList();
    String out = "[";
    for (size_t i = 0; i < list.size(); i++) {
        if (i) out += ",";
        String ssid = list[i].first; ssid.replace("\"","'");
        out += "{\"ssid\":\"" + ssid + "\",\"count\":" + String(list[i].second) + "}";
    }
    json(200, out + "]");
}
static void hKarmaSpawn() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), ssid;
    if (!extractJsonStr(body, "ssid", ssid) || !ssid.length())
        return jsonErr(400, "ssid required");
    if (ducky::isRunning()) return jsonErr(409, "script running - wait for it to finish");
    if (!evilap::karmaSpawn(ssid)) return jsonErr(500, "cannot spawn portal");
    json(200, "{\"ok\":true,\"warn\":\"device offline while portal runs\"}");
}

// ---- WiFi attack (deauth + pcap, Step 3b) --------------------------------------
// During an attack the device AP goes DOWN (channel conflict) - the UI warns.
// Attacks are "attempt once": bounded time, then normal operation restores.
static void hDeauthStart() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), ssid;
    long secs = extractJsonNum(body, "seconds", 30);
    long method = extractJsonNum(body, "method", 0);
    if (!extractJsonStr(body, "ssid", ssid) || !ssid.length())
        return jsonErr(400, "ssid required");
    if (ducky::isRunning()) return jsonErr(409, "script running - wait for it to finish");
    if (wifiattack::attacking()) return jsonErr(409, "attack already running");
    logLine("web: DEAUTH requested for '" + ssid + "' method " + String(method));
    if (!wifiattack::startDeauth(ssid, constrain((long)secs, 5, 300), (uint8_t)constrain((long)method,0,4)))
        return jsonErr(500, "cannot start (busy or script running)");
    server.send(200, "application/json", "{\"ok\":true,\"warn\":\"device goes offline during attack\"}");
}
static void hDeauthStop() {
    requireAuth(); if (!isAuthed()) return;
    wifiattack::stop();
    json(200, "{\"ok\":true}");
}
static void hDeauthStatus() {
    requireAuth(); if (!isAuthed()) return;
    auto st = wifiattack::stats();
    json(200, String("{\"attacking\":") + (wifiattack::attacking()?"true":"false") +
              ",\"deauths\":" + st.deauths + ",\"drops\":" + st.deauthDrops +
              ",\"stations\":" + st.stations +
              ",\"eapol\":" + st.eapol + "}");
}
static void hPcapStart() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), name;
    long secs = extractJsonNum(body, "seconds", 30);
    long ch = extractJsonNum(body, "channel", 1);
    if (!extractJsonStr(body, "name", name)) name = "cap";
    if (wifiattack::sniffing()) return jsonErr(409, "capture already running");
    if (!wifiattack::startPcap(name, (uint8_t)constrain((long)ch,1,13), constrain((long)secs,5,600)))
        return jsonErr(500, "cannot start");
    server.send(200, "application/json", "{\"ok\":true,\"warn\":\"device goes offline during capture\"}");
}
static void hPcapList() {
    requireAuth(); if (!isAuthed()) return;
    String out = "[";
    File dir = SD_MMC.open("/pcap");
    if (dir && dir.isDirectory()) {
        File f; bool first = true;
        while ((f = dir.openNextFile())) {
            if (!first) out += ",";
            first = false;
            out += "{\"name\":\"" + String(f.name()) + "\",\"size\":" + String(f.size()) + "}";
            f.close();
        }
    }
    json(200, out + "]");
}


// ---- config backup / restore -------------------------------------------------
// Encrypted snapshot of every operator setting to /backup.enc on the SD card.
// Requires the encryption password (the blob holds web/AP/MCP secrets).
// Restores everything except the kill switches, then reboots.
static String jesc(String v) { v.replace("\\", "\\\\"); v.replace("\"", "\\\""); return v; }

static void hPcap22000() {
    requireAuth(); if (!isAuthed()) return;
    String path = server.arg("path");
    if (!path.length() || !path.endsWith(".pcap")) return jsonErr(400, "?path=/pcap/x.pcap");
    String hc = hc::fromPcap(path);
    if (!hc.length()) return jsonErr(404, "no handshake pairs found");
    String out = path.substring(0, path.length() - 5) + ".22000";
    {
        sdLock();
        File o = SD_MMC.open(out, FILE_WRITE);
        if (o) { o.print(hc); o.close(); }
        sdUnlock();
    }
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "text/plain", hc);
}

static void hConfigExport() {
    requireAuth(); if (!isAuthed()) return;
    if (!strlen(cfg.encPassword))
        return jsonErr(400, "set an encryption password first (Settings > Encryption)");
    Preferences t; t.begin("tunnel", true);
    String tok = t.getString("token", "");
    t.end();
    String j = "{";
    j += "\"wifiSSID\":\"" + jesc(cfg.wifiSSID) + "\",";
    j += "\"wifiPass\":\"" + jesc(cfg.wifiPass) + "\",";
    j += "\"wifiHidden\":" + String(cfg.wifiHidden ? "true" : "false") + ",";
    j += "\"webUser\":\"" + jesc(cfg.webUser) + "\",";
    j += "\"webPass\":\"" + jesc(cfg.webPass) + "\",";
    j += "\"hostname\":\"" + jesc(cfg.hostname) + "\",";
    j += "\"encPassword\":\"" + jesc(cfg.encPassword) + "\",";
    j += "\"screenOnBoot\":" + String(cfg.screenOnBoot ? "true" : "false") + ",";
    j += "\"ledOnBoot\":" + String(cfg.ledOnBoot ? "true" : "false") + ",";
    j += "\"brightness\":" + String(cfg.screenBrightness) + ",";
    j += "\"autoDetectOS\":" + String(cfg.autoDetectOS ? "true" : "false") + ",";
    j += "\"mcpEnabled\":" + String(mcp::enabled() ? "true" : "false") + ",";
    j += "\"mcpToken\":\"" + jesc(mcp::token()) + "\",";
    j += "\"powerMode\":" + String((int)power::mode()) + ",";
    { Preferences sp; sp.begin("spoof", true);
      j += "\"macMode\":" + String(sp.getUChar("mode", 0)) + ",";
      j += "\"macCustom\":\"" + jesc(sp.getString("custom", "")) + "\",";
      j += "\"usbVendor\":\"" + jesc(sp.getString("vendor", "")) + "\",";
      j += "\"usbProduct\":\"" + jesc(sp.getString("product", "")) + "\",";
      j += "\"usbSerial\":\"" + jesc(sp.getString("serial", "")) + "\",";
      sp.end(); }
    j += "\"tunnelUrl\":\"" + jesc(t.getString("url", "")) + "\",";
    j += "\"tunnelToken\":\"" + jesc(tok) + "\"";
    j += "}";
    if (!encryptToFile("/backup.enc", j)) return jsonErr(500, "write failed (SD?)");
    logLine("web: config backup exported");
    json(200, "{\"ok\":true,\"file\":\"/backup.enc\"}");
}

static void hConfigImport() {
    requireAuth(); if (!isAuthed()) return;
    String j;
    if (!decryptFromFile("/backup.enc", j) || j.length() < 10)
        return jsonErr(404, "no valid /backup.enc (wrong encryption password?)");
    String v;
    // never restore the kill switches from a backup - safety
    cfg.ifaceTempOff = false; cfg.ifaceDisabledPerm = false;
    if (extractJsonStr(j, "wifiSSID", v) && v.length()) strlcpy(cfg.wifiSSID, v.c_str(), sizeof(cfg.wifiSSID));
    if (extractJsonStr(j, "wifiPass", v)) strlcpy(cfg.wifiPass, v.c_str(), sizeof(cfg.wifiPass));
    if (extractJsonStr(j, "webUser", v) && v.length()) strlcpy(cfg.webUser, v.c_str(), sizeof(cfg.webUser));
    if (extractJsonStr(j, "webPass", v) && v.length()) strlcpy(cfg.webPass, v.c_str(), sizeof(cfg.webPass));
    if (extractJsonStr(j, "hostname", v) && v.length()) strlcpy(cfg.hostname, v.c_str(), sizeof(cfg.hostname));
    if (extractJsonStr(j, "encPassword", v)) strlcpy(cfg.encPassword, v.c_str(), sizeof(cfg.encPassword));
    if (extractJsonStr(j, "mcpToken", v) && v.length()) mcp::setToken(v);
    { Preferences sp; sp.begin("spoof", false);
      if (extractJsonStr(j, "macCustom", v)) sp.putString("custom", v);
      if (extractJsonNum(j, "macMode", -1) >= 0) sp.putUChar("mode", (uint8_t)constrain((int)extractJsonNum(j, "macMode", 0), 0, 2));
      if (extractJsonStr(j, "usbVendor", v)) sp.putString("vendor", v);
      if (extractJsonStr(j, "usbProduct", v)) sp.putString("product", v);
      if (extractJsonStr(j, "usbSerial", v)) sp.putString("serial", v);
      sp.end(); }
    if (extractJsonNum(j, "powerMode", -1) >= 0) power::set((power::Mode)constrain((int)extractJsonNum(j, "powerMode", 1), 0, 2));
    if (extractJsonNum(j, "screenBrightness", -1) >= 0) cfg.screenBrightness = constrain((int)extractJsonNum(j, "screenBrightness", 128), 0, 255);
    if (j.indexOf("\"wifiHidden\":true") >= 0) cfg.wifiHidden = true;
    if (j.indexOf("\"wifiHidden\":false") >= 0) cfg.wifiHidden = false;
    if (j.indexOf("\"screenOnBoot\":true") >= 0) cfg.screenOnBoot = true;
    if (j.indexOf("\"screenOnBoot\":false") >= 0) cfg.screenOnBoot = false;
    if (j.indexOf("\"ledOnBoot\":true") >= 0) cfg.ledOnBoot = true;
    if (j.indexOf("\"ledOnBoot\":false") >= 0) cfg.ledOnBoot = false;
    if (j.indexOf("\"autoDetectOS\":true") >= 0) cfg.autoDetectOS = true;
    if (j.indexOf("\"autoDetectOS\":false") >= 0) cfg.autoDetectOS = false;
    bool mcpOn = j.indexOf("\"mcpEnabled\":true") >= 0;
    Preferences t; t.begin("tunnel", false);
    if (extractJsonStr(j, "tunnelUrl", v)) t.putString("url", v);
    if (extractJsonStr(j, "tunnelToken", v)) t.putString("token", v);
    t.end();
    mcp::setEnabled(mcpOn);
    configSaveAll();
    tunnel::loadAndMaybeStart();
    logLine("web: config backup restored - rebooting");
    json(200, "{\"ok\":true,\"reboot\":true}");
    delay(800);
    ESP.restart();
}

// ---- Script scheduler (cron-lite) ---------------------------------------------
static void hSchedGet() {
    requireAuth(); if (!isAuthed()) return;
    json(200, scheduler::statusJson());
}
static void hSchedAdd() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), script;
    long interval = extractJsonNum(body, "intervalMin", 0);
    long at = extractJsonNum(body, "at", 0);
    if (!extractJsonStr(body, "script", script) || !script.length())
        return jsonErr(400, "script required");
    if (interval <= 0 && at <= 0) return jsonErr(400, "need intervalMin or at");
    scheduler::Entry e;
    e.script = sanitizeName(script);
    e.intervalMin = (interval > 0) ? (uint32_t)interval : 0;
    e.atEpoch = (uint32_t)at;
    e.lastRunEpoch = 0;
    scheduler::add(e);
    logLine("scheduler: + " + e.script);
    json(200, scheduler::statusJson());
}
static void hSchedDelete() {
    requireAuth(); if (!isAuthed()) return;
    long idx = extractJsonNum(server.arg("plain"), "index", -1);
    if (idx < 0 || !scheduler::remove((size_t)idx)) return jsonErr(400, "bad index");
    json(200, scheduler::statusJson());
}
static void hSchedClear() {
    requireAuth(); if (!isAuthed()) return;
    scheduler::clearAll();
    json(200, "[]");
}

// ---- WiFi scanner (recon + diagnostics) ---------------------------------------
static void hWifiScan() {
    requireAuth(); if (!isAuthed()) return;
    // Scan in AP+STA so our own management AP stays up during the scan.
    WiFi.mode(WIFI_AP_STA);
    int n = WiFi.scanNetworks();
    if (n < 0) return jsonErr(500, "scan failed");
    String out = "[";
    for (int i = 0; i < n; i++) {
        if (i) out += ",";
        String ssid = WiFi.SSID(i);
        ssid.replace("\"","'");   // keep JSON valid
        bool hidden = ssid.length()==0;
        uint8_t* b = WiFi.BSSID(i);
        char bmac[18]; snprintf(bmac, sizeof(bmac), "%02X:%02X:%02X:%02X:%02X:%02X",
            b[0],b[1],b[2],b[3],b[4],b[5]);
        out += "{\"ssid\":\"" + (hidden?"(hidden)":ssid) + "\"" +
               ",\"bssid\":\"" + bmac + "\"" +
               ",\"rssi\":" + String(WiFi.RSSI(i)) +
               ",\"ch\":" + String(WiFi.channel(i)) +
               ",\"secure\":" + String(WiFi.encryptionType(i)!=WIFI_AUTH_OPEN?"true":"false") +
               ",\"hidden\":" + String(hidden?"true":"false") + "}";
    }
    WiFi.scanDelete();
    json(200, out + "]");
}

// ---- WiFi LAN (Station) connection + Hotspot control ------------------------
static volatile bool s_staGotIp = false;
static uint32_t s_lastStaRetry  = 0;
static uint32_t s_staLostSince  = 0;
static bool     s_hotspotOn     = true;
static bool     s_hotspotForced = false;

bool isHotspotActive() { return s_hotspotOn; }

void setHotspotEnabled(bool on) {
    if (on) {
        s_hotspotForced = true;
        s_hotspotOn     = true;
        bool wantSta = (cfg.staEnabled && strlen(cfg.staSSID) > 0) || (WiFi.status() == WL_CONNECTED);
        WiFi.mode(wantSta ? WIFI_AP_STA : WIFI_AP);
        WiFi.softAP(cfg.wifiSSID, strlen(cfg.wifiPass) >= 8 ? cfg.wifiPass : "dongle1234",
                    6, cfg.wifiHidden ? 1 : 0);
        MDNS.enableWorkstation(ESP_IF_WIFI_AP);
        logLine(String("wifi: hotspot ON (\"") + cfg.wifiSSID + "\" @ " + WiFi.softAPIP().toString() + ")");
    } else {
        s_hotspotForced = false;
        s_hotspotOn     = false;
        WiFi.softAPdisconnect(true);
        WiFi.mode(WIFI_STA);
        logLine("wifi: hotspot OFF (STA-only mode)");
    }
    physui::requestRedraw(physui::PAGE_STATUS);
    wsPushStatus();
}

static void hWifiHotspotGet() {
    requireAuth(); if (!isAuthed()) return;
    bool conn = (WiFi.status() == WL_CONNECTED);
    String j = "{\"hotspot\":" + String(s_hotspotOn ? "true" : "false") +
               ",\"staConnected\":" + String(conn ? "true" : "false") +
               ",\"staIp\":\"" + (conn ? WiFi.localIP().toString() : String("")) + "\"" +
               ",\"apIp\":\"" + (s_hotspotOn ? WiFi.softAPIP().toString() : String("")) + "\"}";
    json(200, j);
}

static void hWifiHotspotSet() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain");
    bool on = (body.indexOf("\"enabled\":true") >= 0) || (body.indexOf("\"on\":true") >= 0);
    // Safety: refuse turning off hotspot if LAN STA is not connected and not forced
    if (!on && WiFi.status() != WL_CONNECTED && body.indexOf("\"force\":true") < 0) {
        return jsonErr(400, "Connect to a LAN WiFi network before disabling the hotspot");
    }
    setHotspotEnabled(on);
    hWifiHotspotGet();
}

static void hBlePairingGet() {
    requireAuth(); if (!isAuthed()) return;
    String j = "{\"awake\":" + String(bleapp::isAwake() ? "true" : "false") +
               ",\"pairing\":" + String(bleapp::isPairingMode() ? "true" : "false") +
               ",\"connected\":" + String(bleapp::isConnected() ? "true" : "false") + "}";
    json(200, j);
}

static void hBlePairingSet() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain");
    bool on = (body.indexOf("\"enabled\":true") >= 0) || (body.indexOf("\"on\":true") >= 0);
    bleapp::setPairingMode(on);
    wsPushStatus();
    hBlePairingGet();
}

static void hWifiStatus() {
    requireAuth(); if (!isAuthed()) return;
    bool conn = (WiFi.status() == WL_CONNECTED);
    String j = "{";
    j += "\"enabled\":" + String(cfg.staEnabled ? "true" : "false");
    j += ",\"savedSsid\":\"" + jesc(cfg.staSSID) + "\"";
    j += ",\"connected\":" + String(conn ? "true" : "false");
    j += ",\"ssid\":\"" + jesc(conn ? WiFi.SSID() : String("")) + "\"";
    j += ",\"ip\":\"" + (conn ? WiFi.localIP().toString() : String("")) + "\"";
    j += ",\"rssi\":" + String(conn ? WiFi.RSSI() : 0);
    j += ",\"apOn\":" + String(s_hotspotOn ? "true" : "false");
    j += ",\"apIp\":\"" + (s_hotspotOn ? WiFi.softAPIP().toString() : String("")) + "\"";
    j += ",\"hostname\":\"" + jesc(cfg.hostname) + "\"";
    j += "}";
    json(200, j);
}

static void hWifiConnect() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), ssid, pass;
    if (!extractJsonStr(body, "ssid", ssid) || !ssid.length())
        return jsonErr(400, "ssid required");
    bool hasPass = extractJsonStr(body, "pass", pass);
    // Keep existing saved password if reconnecting to same SSID with blank pass box
    if (!hasPass || (!pass.length() && ssid == cfg.staSSID && strlen(cfg.staPass))) {
        if (ssid == cfg.staSSID) pass = cfg.staPass;
    }
    strlcpy(cfg.staSSID, ssid.c_str(), sizeof(cfg.staSSID));
    strlcpy(cfg.staPass, pass.c_str(), sizeof(cfg.staPass));
    cfg.staEnabled = true;
    configSaveWiFi();
    // Also mirror to "sta" NVS namespace for wifiattack/ducky compatibility
    {
        Preferences p; p.begin("sta", false);
        p.putString("ssid", cfg.staSSID);
        p.putString("pass", cfg.staPass);
        p.end();
    }
    // Simultaneous AP+STA: hotspot stays up while joining the LAN network
    WiFi.mode(WIFI_AP_STA);
    WiFi.setSleep(WIFI_PS_NONE);
    WiFi.setHostname(cfg.hostname);
    WiFi.setAutoReconnect(true);
    WiFi.disconnect(false);
    s_lastStaRetry = millis();
    if (strlen(cfg.staPass)) WiFi.begin(cfg.staSSID, cfg.staPass);
    else                     WiFi.begin(cfg.staSSID);
    logLine(String("wifi: connecting to LAN \"") + cfg.staSSID + "\" (AP stays active)");
    json(202, "{\"ok\":true,\"connecting\":true,\"ssid\":\"" + jesc(cfg.staSSID) + "\"}");
}

static void hWifiDisconnect() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain");
    bool forget = (body.indexOf("\"forget\":true") >= 0);
    cfg.staEnabled = false;
    if (forget) {
        cfg.staSSID[0] = '\0';
        cfg.staPass[0] = '\0';
    }
    configSaveWiFi();
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false);
    setHotspotEnabled(true);
    logLine(forget ? "wifi: disconnected and forgot LAN network (AP re-enabled)"
                   : "wifi: disconnected from LAN (AP re-enabled)");
    wsPushStatus();
    json(200, "{\"ok\":true}");
}

// ---- Script metadata (description + keyboard layout) --------------------------
static void hScriptMetaGet() {
    requireAuth(); if (!isAuthed()) return;
    String name = sanitizeName(server.arg("name"));
    String desc, layout;
    metaGet(name, desc, layout);
    json(200, "{\"desc\":\"" + desc + "\",\"layout\":\"" + layout + "\"}");
}
static void hScriptMetaSet() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), name, desc, layout;
    if (!extractJsonStr(body, "name", name)) return jsonErr(400, "name required");
    extractJsonStr(body, "desc", desc);
    if (desc.length() > 60) desc = desc.substring(0, 60);   // hard limit
    extractJsonStr(body, "layout", layout);
    name = sanitizeName(name);
    metaSet(name, desc, layout);
    json(200, "{\"ok\":true}");
}
static void hLayouts() {
    requireAuth(); if (!isAuthed()) return;
    auto names = ducky::layoutNames();
    String out = "[";
    for (size_t i = 0; i < names.size(); i++) {
        if (i) out += ",";
        out += "\"" + names[i] + "\"";
    }
    json(200, out + "]");
}

// ---- Self destruct -----------------------------------------------------------
static void hSelfDestruct() {
    requireAuth(); if (!isAuthed()) return;
    if (server.arg("confirm") != "DESTROY") return jsonErr(400, "confirm=DESTROY required");
    json(200, "{\"ok\":true}");
    delay(500);              // let the response flush before we die
    sys::selfDestruct();
}

// ---- HID control (Control Page) ---------------------------------------------
static void hHidKey() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), key, typ;
    if (!extractJsonStr(body, "key", key)) return jsonErr(400, "bad request");
    extractJsonStr(body, "type", typ);
    // "tap" (default) = press + release. Only explicit "up"/"down" hold keys,
    // otherwise the host auto-repeats forever (stuck-key behavior).
    typ.toLowerCase();
    if (typ == "up")          { ducky::hidKey(key, false); }
    else if (typ == "down")   { ducky::hidKey(key, true); }
    else                      { ducky::hidKey(key, true); delay(15); ducky::hidKey(key, false); }
    json(200, "{\"ok\":true}");
}
static void hHidMods() {
    requireAuth(); if (!isAuthed()) return;
    std::vector<String> mods;
    if (!extractJsonArr(server.arg("plain"), "mods", mods)) return jsonErr(400, "bad request");
    // Toggle model: UI sends the FULL desired set; we diff against last set.
    static std::vector<String> s_held;
    for (auto& m : s_held) {
        bool stillWanted = false;
        for (auto& n : mods) if (n.equalsIgnoreCase(m)) { stillWanted = true; break; }
        if (!stillWanted) ducky::hidModifier(m, false);   // released
    }
    for (auto& m : mods) {
        bool already = false;
        for (auto& h : s_held) if (h.equalsIgnoreCase(m)) { already = true; break; }
        if (!already && ducky::isModifierName(m)) { ducky::hidModifier(m, true); }
    }
    s_held = mods;
    json(200, "{\"ok\":true}");
}
static void hHidMouse() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain");
    if (body.indexOf("\"button\"") >= 0) {
        String b; extractJsonStr(body, "button", b);
        bool down = body.indexOf("\"down\":true") >= 0;
        ducky::hidMouseButton(b, down);
        return json(200, "{\"ok\":true}");
    }
    if (body.indexOf("\"scroll\"") >= 0) {
        ducky::hidMouseScroll((int)extractJsonNum(body, "scroll", 0));
        return json(200, "{\"ok\":true}");
    }
    int dx = (int)extractJsonNum(body, "dx", 0), dy = (int)extractJsonNum(body, "dy", 0);
    ducky::hidMouseMove(dx, dy);
    json(200, "{\"ok\":true}");
}

// ---- USB identity spoofing -------------------------------------------------
static void hSpoofGet() {
    requireAuth(); if (!isAuthed()) return;
    char hex[12];
    String presets = "[";
    for (size_t i = 0; i < spoof::PRESET_COUNT; i++) {
        snprintf(hex, sizeof(hex), "%04X", spoof::PRESETS[i].vid);
        char hex2[8]; snprintf(hex2, sizeof(hex2), "%04X", spoof::PRESETS[i].pid);
        if (i) presets += ",";
        presets += "{\"vid\":\"" + String(hex) + "\",\"pid\":\"" + hex2 +
                   "\",\"vendor\":\"" + String(spoof::PRESETS[i].vendor) +
                   "\",\"product\":\"" + String(spoof::PRESETS[i].product) + "\"}";
    }
    presets += "]";
    snprintf(hex, sizeof(hex), "%04X", spoof::vid());
    char hex2[8]; snprintf(hex2, sizeof(hex2), "%04X", spoof::pid());
    json(200, "{\"vid\":\"" + String(hex) + "\",\"pid\":\"" + hex2 +
              "\",\"vendor\":\"" + spoof::vendor() +
              "\",\"product\":\"" + spoof::product() +
              "\",\"serial\":\"" + spoof::serial() +
              "\",\"presets\":" + presets + "}");
}

static void hSpoofSet() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), v;
    // randomPerBoot toggles the identity mode (persists separately)
    if (body.indexOf("\"randomPerBoot\":true") >= 0 ||
        body.indexOf("\"randomPerBoot\":false") >= 0) {
        bool rp = body.indexOf("\"randomPerBoot\":true") >= 0;
        Preferences p; p.begin("spoof", false);
        p.putBool("randBoot", rp);
        p.end();
        if (rp) spoof::randomize();   // immediate effect this boot
        configSaveToSD();
        logLine(String("web: identity random-per-boot ") + (rp?"ON":"OFF"));
        return json(200, "{\"ok\":true}");
    }
    if (body.indexOf("\"randomize\":true") >= 0) {
        spoof::randomize();
    } else {
        uint16_t vid = 0, pid = 0;
        long vidIn = extractJsonNum(body, "vid", -1);
        long pidIn = extractJsonNum(body, "pid", -1);
        if (vidIn < 0 || pidIn < 0) {
            // accept hex strings too ("1E7D")
            if (extractJsonStr(body, "vid", v))  vid = (uint16_t)strtol(v.c_str(), nullptr, 16);
            if (extractJsonStr(body, "pid", v))  pid = (uint16_t)strtol(v.c_str(), nullptr, 16);
        } else { vid = (uint16_t)vidIn; pid = (uint16_t)pidIn; }
        if (!vid || !pid) return jsonErr(400, "invalid VID/PID");
        String vendor, product, serial;
        extractJsonStr(body, "vendor", vendor);
        extractJsonStr(body, "product", product);
        extractJsonStr(body, "serial", serial);   // empty -> new random serial
        spoof::set(vid, pid, vendor, product, serial);
    }
    spoof::save();
    configSaveToSD();
    logLine("web: identity spoofed -> " + spoof::vendor() + " " + spoof::product());
    json(200, "{\"ok\":true,\"note\":\"applies on next boot/plug-in\"}");
}

// ---- hardware test endpoints (also used by Step-2 SCREEN_/LED_ commands) ---
static void hDevLed() {
    requireAuth(); if (!isAuthed()) return;
    // /api/dev/led?r=255&g=0&b=0[&brightness=10]   /api/dev/led?off=1
    bool curOn; RGB curC; uint8_t curB;
    hw::ledGetState(curOn, curC, curB);
    if (server.arg("off") == "1") { hw::ledSetUser(false, curC, curB); return json(200, "{\"ok\":true}"); }
    RGB c{(uint8_t)server.arg("r").toInt(),
          (uint8_t)server.arg("g").toInt(),
          (uint8_t)server.arg("b").toInt()};
    uint8_t b = curB;
    if (server.hasArg("brightness")) b = (uint8_t)constrain(server.arg("brightness").toInt(), 0, 31);
    else if (server.hasArg("pct"))   b = (uint8_t)constrain((server.arg("pct").toInt() * 31 + 50) / 100, 0, 31);
    hw::ledSetUser(true, c, b);
    json(200, "{\"ok\":true}");
}
static String ledStateJson() {
    bool on; RGB c; uint8_t b;
    hw::ledGetState(on, c, b);
    char hex[8];
    snprintf(hex, sizeof(hex), "#%02x%02x%02x", c.r, c.g, c.b);
    int pct = (b * 100 + 15) / 31;
    JsonDocument out;
    out["ok"]         = true;
    out["on"]         = on;
    out["r"]          = c.r;
    out["g"]          = c.g;
    out["b"]          = c.b;
    out["hex"]        = hex;
    out["brightness"] = b;
    out["pct"]        = pct;
    String s; serializeJson(out, s);
    return s;
}
static void hLedGet() {
    requireAuth(); if (!isAuthed()) return;
    json(200, ledStateJson());
}
static void hLedSet() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain"))) {
        return jsonErr(400, "invalid JSON");
    }
    bool on; RGB c; uint8_t b;
    hw::ledGetState(on, c, b);
    if (doc["on"].is<bool>()) on = doc["on"].as<bool>();
    else                      on = true;
    if (doc["hex"].is<const char*>()) {
        String h = doc["hex"].as<String>();
        h.trim();
        if (h.startsWith("#")) h = h.substring(1);
        if (h.length() == 6) {
            uint32_t v = strtoul(h.c_str(), nullptr, 16);
            c.r = (v >> 16) & 0xFF;
            c.g = (v >> 8) & 0xFF;
            c.b = v & 0xFF;
        }
    } else {
        if (doc["r"].is<int>()) c.r = (uint8_t)constrain(doc["r"].as<int>(), 0, 255);
        if (doc["g"].is<int>()) c.g = (uint8_t)constrain(doc["g"].as<int>(), 0, 255);
        if (doc["b"].is<int>()) c.b = (uint8_t)constrain(doc["b"].as<int>(), 0, 255);
    }
    if (doc["brightness"].is<int>()) {
        b = (uint8_t)constrain(doc["brightness"].as<int>(), 0, 31);
    } else if (doc["pct"].is<int>()) {
        int pct = constrain(doc["pct"].as<int>(), 0, 100);
        b = (uint8_t)((pct * 31 + 50) / 100);
    }
    hw::ledSetUser(on, c, b);
    json(200, ledStateJson());
}
static uint16_t parseHex565(String h, uint16_t def565) {
    h.trim();
    if (h.startsWith("#")) h = h.substring(1);
    if (h.length() != 6) return def565;
    uint32_t v = strtoul(h.c_str(), nullptr, 16);
    uint8_t r = (v >> 16) & 0xFF, g = (v >> 8) & 0xFF, b = v & 0xFF;
    return ((uint16_t)(r & 0xF8) << 8) | ((uint16_t)(g & 0xFC) << 3) | (b >> 3);
}

static void hDevScreen() {
    requireAuth(); if (!isAuthed()) return;
    String a = server.arg("action");
    String body = server.arg("plain");
    bool handled = false;

    if (a.length()) {
        handled = true;
        if      (a == "on")    hw::screenOn();
        else if (a == "off")   hw::screenOff();
        else if (a == "text") {
            uint16_t fg = parseHex565(server.arg("fg"), 0x07E0);
            uint16_t bg = parseHex565(server.arg("bg"), 0x0000);
            hw::screenOn();
            hw::screenText(server.arg("t"), fg, bg);
        }
        else if (a == "clear") hw::screenClear();
        else if (a == "rotate") {
            int rot = server.arg("rot").toInt();
            hw::setRotation((uint8_t)(rot & 3));
        }
        else if (a == "flip")  hw::flipScreen();
        else if (a == "brightness") {
            cfg.screenBrightness = (uint8_t)constrain(server.arg("v").toInt(), 0, 255);
            configSaveDisplay();
            if (cfg.screenBrightness > 0 && !hw::screenIsOn()) hw::screenOn();
            else hw::applyBrightness();
        }
        else if (a == "img") {
            if (!media::showFile(server.arg("path")))
                return jsonErr(400, media::lastError());
        }
        else if (a == "stop")  media::stop();
        else handled = false;
    } else if (body.length()) {
        // JSON body API used by the Display tab
        String s;
        if (body.indexOf("\"on\":true") >= 0)   { hw::screenOn();  handled = true; }
        if (body.indexOf("\"on\":false") >= 0)  { hw::screenOff(); handled = true; }
        if (body.indexOf("\"clear\":true") >= 0){ hw::screenClear(); handled = true; }
        if (body.indexOf("\"stop\":true") >= 0) { media::stop(); handled = true; }
        if (body.indexOf("\"flip\":true") >= 0) { hw::flipScreen(); handled = true; }
        if (body.indexOf("\"rotate\"") >= 0) {
            long r = extractJsonNum(body, "rotate", -1);
            if (r >= 0) { hw::setRotation((uint8_t)(r & 3)); handled = true; }
        }
        if (body.indexOf("\"brightness\"") >= 0) {
            long br = extractJsonNum(body, "brightness", -1);
            if (br >= 0) {
                cfg.screenBrightness = (uint8_t)constrain((int)br, 0, 255);
                configSaveDisplay();
                if (cfg.screenBrightness > 0 && !hw::screenIsOn()) hw::screenOn();
                else hw::applyBrightness();
                handled = true;
            }
        }
        if (extractJsonStr(body, "text", s)) {
            String fgStr, bgStr;
            extractJsonStr(body, "fg", fgStr);
            extractJsonStr(body, "bg", bgStr);
            uint16_t fg = parseHex565(fgStr, 0x07E0);
            uint16_t bg = parseHex565(bgStr, 0x0000);
            hw::screenOn();
            hw::screenText(s, fg, bg);
            handled = true;
        }
        if (extractJsonStr(body, "img", s) && s.length()) {
            if (!media::showFile(s)) return jsonErr(400, media::lastError());
            handled = true;
        }
    }

    if (!handled)
        return jsonErr(400, "action=on|off|text|clear|rotate|flip|brightness|img|stop");
    json(200, "{\"ok\":true,\"rotation\":" + String(hw::screenRotation()) +
              ",\"width\":" + String(hw::screenWidth()) +
              ",\"height\":" + String(hw::screenHeight()) +
              ",\"brightness\":" + String(cfg.screenBrightness) +
              ",\"screenOn\":" + String(hw::screenIsOn() ? "true" : "false") + "}");
}

// ---- Display Media (PNG / JPG / GIF) API -----------------------------------
static void hMediaList() {
    requireAuth(); if (!isAuthed()) return;
    server.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
    json(200, media::listJson());
}
static void hMediaShow() {
    requireAuth(); if (!isAuthed()) return;
    String path;
    if (!extractJsonStr(server.arg("plain"), "path", path) || !path.length())
        return jsonErr(400, "missing path");
    desktimer::setShowOnScreen(false);
    totp::displayOnScreen(-1);
    physui::releaseScreen();
    if (!media::showFile(path)) return jsonErr(400, media::lastError());
    json(200, "{\"ok\":true,\"current\":\"" + path + "\"}");
}
static void hMediaStop() {
    requireAuth(); if (!isAuthed()) return;
    media::stop();
    json(200, "{\"ok\":true}");
}
static void hMediaDelete() {
    requireAuth(); if (!isAuthed()) return;
    String path = server.arg("path");
    if (!path.length()) return jsonErr(400, "?path=");
    bool ok = media::removeFile(path);
    json(ok ? 200 : 500, String("{\"ok\":") + (ok ? "true" : "false") + "}");
}

// ---- Bluetooth (BLE HID Host -> USB HID Dongle Pass-through) ----------------
static void hBleStatus() {
    requireAuth(); if (!isAuthed()) return;
    server.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
    json(200, blehid::statusJson());
}
static void hBleScan() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain");
    bool showAll = (body.indexOf("\"all\":true") >= 0);
    int secs = (int)extractJsonNum(body, "seconds", 4);
    if (secs < 2) secs = 2;
    if (secs > 10) secs = 10;
    bool ok = blehid::startScan((uint32_t)secs * 1000, showAll);
    json(ok ? 202 : 409, ok ? "{\"ok\":true,\"scanning\":true}" : "{\"ok\":false,\"error\":\"BLE scan or connect already in progress\"}");
}
static void hBleConnect() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), addr, name, kind;
    if (!extractJsonStr(body, "addr", addr) || !addr.length())
        return jsonErr(400, "addr required");
    extractJsonStr(body, "name", name);
    extractJsonStr(body, "kind", kind);
    uint8_t addrType = (uint8_t)extractJsonNum(body, "addrType", 0);
    bool ok = blehid::connect(addr, addrType, name, blehid::parseKind(kind));
    json(ok ? 202 : 409, ok ? "{\"ok\":true,\"connecting\":true}" : "{\"ok\":false,\"error\":\"BLE busy — try again in a moment\"}");
}
static void hBleDisconnect() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), addr;
    if (!extractJsonStr(body, "addr", addr) || !addr.length())
        return jsonErr(400, "addr required");
    blehid::disconnect(addr);
    json(200, "{\"ok\":true}");
}
static void hBleForget() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), addr;
    if (!extractJsonStr(body, "addr", addr) || !addr.length())
        return jsonErr(400, "addr required");
    blehid::forget(addr);
    json(200, "{\"ok\":true}");
}
static void hBleType() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), addr, kind;
    if (!extractJsonStr(body, "addr", addr) || !addr.length())
        return jsonErr(400, "addr required");
    extractJsonStr(body, "kind", kind);
    blehid::setKind(addr, blehid::parseKind(kind));
    json(200, "{\"ok\":true}");
}
static void hBleAuto() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain");
    bool en = (body.indexOf("\"enabled\":false") < 0);
    blehid::setAutoReconnect(en);
    json(200, "{\"ok\":true}");
}

// Chunked base64 media upload (for BLE companion app or REST clients)
// POST /api/media/upload_chunk  {"name":"pic.gif","offset":0,"b64":"..."}
static void hMediaUploadChunk() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain");
    String name, b64;
    if (!extractJsonStr(body, "name", name) || !name.length() ||
        !extractJsonStr(body, "b64", b64)) {
        return jsonErr(400, "name and b64 required");
    }
    int slash = name.lastIndexOf('/');
    if (slash >= 0) name = name.substring(slash + 1);
    int bslash = name.lastIndexOf('\\');
    if (bslash >= 0) name = name.substring(bslash + 1);
    name.trim();
    if (!name.length() || name.indexOf("..") >= 0) return jsonErr(400, "invalid filename");

    String low = name; low.toLowerCase();
    if (!(low.endsWith(".png") || low.endsWith(".jpg") || low.endsWith(".jpeg") || low.endsWith(".gif"))) {
        return jsonErr(400, "unsupported media type (png/jpg/gif only)");
    }

    int offset = (int)extractJsonNum(body, "offset", 0);
    size_t outLen = (b64.length() / 4) * 3 + 3;
    std::vector<uint8_t> bin(outLen);
    size_t actual = 0;
    if (b64.length() > 0) {
        if (mbedtls_base64_decode(bin.data(), outLen, &actual,
                                  (const uint8_t*)b64.c_str(), b64.length()) != 0) {
            return jsonErr(400, "bad base64");
        }
    }
    bin.resize(actual);

    String path = "/media/" + name;
    bool useLfs = !hw::sdMount();
    size_t written = 0;
    if (useLfs) {
        if (!LittleFS.exists("/media")) LittleFS.mkdir("/media");
        File f = LittleFS.open(path, offset == 0 ? FILE_WRITE : FILE_APPEND);
        if (!f) return jsonErr(500, "cannot open LittleFS media file");
        if (actual > 0) written = f.write(bin.data(), actual);
        f.close();
    } else {
        sdLock();
        if (!SD_MMC.exists("/media")) SD_MMC.mkdir("/media");
        File f = SD_MMC.open(path, offset == 0 ? FILE_WRITE : FILE_APPEND);
        if (!f) { sdUnlock(); return jsonErr(500, "cannot open SD media file"); }
        if (actual > 0) written = f.write(bin.data(), actual);
        f.close();
        sdUnlock();
    }
    if (written != actual) return jsonErr(507, "incomplete write (storage full)");
    int total = (int)extractJsonNum(body, "total", 0);
    if (total > 0) {
        int pct = (int)(((uint64_t)(offset + written) * 100ULL) / (uint64_t)total);
        if (pct > 100) pct = 100;
        hw::screenProgress("Uploading Media", name, pct, 0x8E0F);
    }
    String retPath = (useLfs ? "lfs:" : "") + path;
    json(200, "{\"ok\":true,\"path\":\"" + jesc(retPath) + "\",\"written\":" + String(written) + "}");
}

// ---- Cloud OTA Update API (GitHub Pages -> SD -> Flash) --------------------
static void hCloudOtaCheck() {
    requireAuth(); if (!isAuthed()) return;
    server.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
    json(200, cloudota::checkJson());
}
static void hCloudOtaUpdate() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), target = "both";
    extractJsonStr(body, "target", target);
    String err;
    if (!cloudota::startUpdate(target, err)) return jsonErr(400, err);
    json(200, "{\"ok\":true}");
}
static void hCloudOtaStatus() {
    requireAuth(); if (!isAuthed()) return;
    server.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
    json(200, cloudota::statusJson());
}

// ---- Infrared TV Remote API ------------------------------------------------
static void hIrBrands() {
    requireAuth(); if (!isAuthed()) return;
    json(200, ir::brandsJson());
}
static void hIrTv() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), brand, btn;
    if (!extractJsonStr(body, "brand", brand) || !extractJsonStr(body, "button", btn))
        return jsonErr(400, "need brand and button");
    if (!ir::sendTvButton(brand, btn))
        return jsonErr(400, "unknown brand or button");
    json(200, "{\"ok\":true}");
}
static void hIrSend() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), proto, codeStr;
    if (!extractJsonStr(body, "protocol", proto) || !extractJsonStr(body, "code", codeStr))
        return jsonErr(400, "need protocol and code");
    uint64_t code = strtoull(codeStr.c_str(), nullptr, 16);
    uint16_t bits = (uint16_t)constrain(extractJsonNum(body, "bits", 0), 0, 64);
    uint16_t reps = (uint16_t)constrain(extractJsonNum(body, "repeats", 0), 0, 10);
    if (!ir::sendProtocol(proto, code, bits, reps))
        return jsonErr(400, "unsupported protocol");
    json(200, "{\"ok\":true}");
}
static void hIrRaw() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), csv;
    uint16_t khz = (uint16_t)constrain(extractJsonNum(body, "khz", 38), 20, 80);
    if (!extractJsonStr(body, "raw", csv) || !csv.length())
        return jsonErr(400, "need raw comma-separated timings");
    std::vector<uint16_t> timings;
    int p = 0;
    while (p < (int)csv.length() && timings.size() < 512) {
        int sep = csv.indexOf(',', p);
        String tok = (sep < 0) ? csv.substring(p) : csv.substring(p, sep);
        tok.trim();
        if (tok.length()) timings.push_back((uint16_t)constrain(tok.toInt(), 1, 65000));
        if (sep < 0) break;
        p = sep + 1;
    }
    if (timings.empty() || !ir::sendRaw(timings.data(), (uint16_t)timings.size(), khz))
        return jsonErr(400, "invalid raw timings");
    json(200, "{\"ok\":true,\"pulses\":" + String(timings.size()) + "}");
}
static void hIrTbgStart() {
    requireAuth(); if (!isAuthed()) return;
    ir::startTvBGone();
    json(200, "{\"ok\":true}");
}
static void hIrTbgStop() {
    requireAuth(); if (!isAuthed()) return;
    ir::stopTvBGone();
    json(200, "{\"ok\":true}");
}
static void hIrTbgStatus() {
    requireAuth(); if (!isAuthed()) return;
    json(200, "{\"running\":" + String(ir::tvBGoneRunning() ? "true" : "false") +
              ",\"progress\":" + String(ir::tvBGoneProgress()) +
              ",\"total\":" + String(ir::tvBGoneTotal()) + "}");
}
static void hIrSavedList() {
    requireAuth(); if (!isAuthed()) return;
    json(200, ir::savedListJson());
}
static void hIrSavedSave() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain"))) return jsonErr(400, "invalid json");
    String name  = doc["name"]  | "";
    String proto = doc["proto"] | "RAW";
    String code  = doc["code"]  | "";
    uint16_t bits = doc["bits"] | 0;
    String raw   = doc["raw"]   | "";
    uint16_t khz = doc["khz"]   | 38;
    if (!ir::saveCode(name, proto, code, bits, raw, khz))
        return jsonErr(400, "failed to save code");
    json(200, "{\"ok\":true}");
}
static void hIrSavedSend() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain"))) return jsonErr(400, "invalid json");
    String name = doc["name"] | "";
    if (!name.length() || !ir::sendSavedCode(name))
        return jsonErr(400, "failed to send saved code");
    json(200, "{\"ok\":true}");
}
static void hIrSavedDelete() {
    requireAuth(); if (!isAuthed()) return;
    String name = server.arg("name");
    if (!name.length() || !ir::deleteSavedCode(name))
        return jsonErr(404, "not found");
    json(200, "{\"ok\":true}");
}

// ---- Flipper Zero .ir file parser routes -----------------------------------
static void hIrFlipperList() {
    requireAuth(); if (!isAuthed()) return;
    json(200, ir::flipperListJson());
}
static void hIrFlipperSignals() {
    requireAuth(); if (!isAuthed()) return;
    String file = server.arg("file");
    if (!file.length()) return jsonErr(400, "missing ?file=");
    json(200, ir::flipperSignalsJson(file));
}
static void hIrFlipperSend() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain"))) return jsonErr(400, "invalid json");
    String file = doc["file"] | "";
    String sig  = doc["signal"] | "";
    String err;
    if (!ir::flipperSend(file, sig, err)) return jsonErr(400, err.c_str());
    json(200, "{\"ok\":true}");
}
static void hIrFlipperUpload() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain"))) return jsonErr(400, "invalid json");
    String name    = doc["name"] | "";
    String content = doc["content"] | "";
    String err;
    if (!ir::flipperSave(name, content, err)) return jsonErr(400, err.c_str());
    json(200, "{\"ok\":true}");
}
static void hIrFlipperDelete() {
    requireAuth(); if (!isAuthed()) return;
    String file = server.arg("file");
    if (!file.length() || !ir::flipperDelete(file)) return jsonErr(404, "not found");
    json(200, "{\"ok\":true}");
}

// ---- Offline RTC Clock Sync (for Scheduler & TOTP) -------------------------
static void hClockSync() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain"))) return jsonErr(400, "invalid json");
    uint32_t epoch = doc["epoch"] | 0UL;
    if (epoch < 1700000000UL) return jsonErr(400, "invalid epoch");
    scheduler::setClock(epoch);
    json(200, "{\"ok\":true,\"epoch\":" + String(epoch) + "}");
}

// ---- Pocket TOTP Hardware Token routes -------------------------------------
static void hTotpList() {
    requireAuth(); if (!isAuthed()) return;
    json(200, totp::listJson());
}
static void hTotpAdd() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain"))) return jsonErr(400, "invalid json");
    String uri = doc["uri"] | "";
    String err;
    bool ok = false;
    if (uri.length()) {
        ok = totp::addFromUri(uri, err);
    } else {
        ok = totp::addAccount(doc["name"] | "", doc["issuer"] | "",
                              doc["secret"] | "", doc["digits"] | 6,
                              doc["period"] | 30, err);
    }
    if (!ok) return jsonErr(400, err.c_str());
    json(200, "{\"ok\":true}");
}
static void hTotpDelete() {
    requireAuth(); if (!isAuthed()) return;
    int idx = server.arg("idx").toInt();
    if (idx < 0 || !totp::deleteAccount((size_t)idx)) return jsonErr(404, "not found");
    json(200, "{\"ok\":true}");
}
static void hTotpDisplay() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain"))) return jsonErr(400, "invalid json");
    int idx = doc["idx"] | -1;
    if (!totp::displayOnScreen(idx)) return jsonErr(400, "invalid index");
    json(200, "{\"ok\":true}");
}
static void hTotpType() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain"))) return jsonErr(400, "invalid json");
    int idx = doc["idx"] | -1;
    String err;
    if (idx < 0 || !totp::typeCode((size_t)idx, err)) return jsonErr(400, err.c_str());
    json(200, "{\"ok\":true}");
}

// ---- BLE HID Remote (Wireless Keyboard + Mouse + Presentation Clicker) -----
static void hBleRemoteStatus() {
    requireAuth(); if (!isAuthed()) return;
    json(200, bleremote::statusJson());
}
static void hBleRemoteAction() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain"))) return jsonErr(400, "invalid json");
    String act = doc["action"] | "";
    if (!bleremote::sendAction(act)) return jsonErr(400, "no BLE host connected or invalid action");
    json(200, "{\"ok\":true}");
}
static void hBleRemoteText() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain"))) return jsonErr(400, "invalid json");
    String text = doc["text"] | "";
    if (!text.length() || !bleremote::sendText(text)) return jsonErr(400, "no BLE host connected");
    json(200, "{\"ok\":true}");
}
static void hBleRemoteMouse() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain"))) return jsonErr(400, "invalid json");
    uint8_t btns  = (uint8_t)(doc["buttons"] | 0);
    int8_t  dx    = (int8_t)(doc["dx"] | 0);
    int8_t  dy    = (int8_t)(doc["dy"] | 0);
    int8_t  wheel = (int8_t)(doc["wheel"] | 0);
    if (!bleremote::sendMouse(btns, dx, dy, wheel)) return jsonErr(400, "no BLE host connected");
    json(200, "{\"ok\":true}");
}

// ---- BLE Passive Scanner & Proximity Logger --------------------------------
static void hBleScannerStatus() {
    requireAuth(); if (!isAuthed()) return;
    json(200, blescan::statusJson());
}
static void hBleScannerStart() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    deserializeJson(doc, server.arg("plain"));
    uint32_t dur  = doc["duration"] | 6;
    bool     cont = doc["continuous"] | false;
    bool     logS = doc["logToSd"] | true;
    if (!blescan::start(dur, cont, logS)) return jsonErr(409, "scanner busy");
    json(200, "{\"ok\":true}");
}
static void hBleScannerStop() {
    requireAuth(); if (!isAuthed()) return;
    blescan::stop();
    json(200, "{\"ok\":true}");
}
static void hBleScannerClear() {
    requireAuth(); if (!isAuthed()) return;
    blescan::clearDevices();
    json(200, "{\"ok\":true}");
}
static void hBleScannerCsvGet() {
    requireAuth(); if (!isAuthed()) return;
    server.send(200, "text/csv", blescan::readCsvLog());
}
static void hBleScannerCsvDel() {
    requireAuth(); if (!isAuthed()) return;
    blescan::clearCsvLog();
    json(200, "{\"ok\":true}");
}

// ---- Serial-to-WebSocket Bridge --------------------------------------------
static void hSerialStatus() {
    requireAuth(); if (!isAuthed()) return;
    json(200, serialbridge::statusJson(true));
}
static void hSerialStart() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    deserializeJson(doc, server.arg("plain"));
    String   mode  = doc["mode"] | "uart";
    uint32_t baud  = doc["baud"] | 115200;
    int      rxPin = doc["rxPin"] | 44;
    int      txPin = doc["txPin"] | 43;
    String   err;
    if (!serialbridge::start(mode, baud, rxPin, txPin, err)) return jsonErr(400, err.c_str());
    json(200, serialbridge::statusJson(false));
}
static void hSerialStop() {
    requireAuth(); if (!isAuthed()) return;
    serialbridge::stop();
    json(200, "{\"ok\":true}");
}
static void hSerialSend() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain"))) return jsonErr(400, "invalid json");
    String data = doc["data"] | "";
    bool   nl   = doc["newline"] | true;
    if (!serialbridge::send(data, nl)) return jsonErr(400, "serial bridge not active");
    json(200, "{\"ok\":true}");
}
static void hSerialClear() {
    requireAuth(); if (!isAuthed()) return;
    serialbridge::clearBuffer();
    json(200, "{\"ok\":true}");
}

// ---- Built-in Desk Stopwatch / Countdown Timer -----------------------------
static void hTimerStatus() {
    requireAuth(); if (!isAuthed()) return;
    json(200, desktimer::statusJson());
}
static void hTimerStopwatch() {
    requireAuth(); if (!isAuthed()) return;
    physui::setPage(physui::PAGE_OFF);
    desktimer::startStopwatch();
    json(200, desktimer::statusJson());
}
static void hTimerCountdown() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    deserializeJson(doc, server.arg("plain"));
    uint32_t sec = doc["seconds"] | 300UL;
    physui::setPage(physui::PAGE_OFF);
    desktimer::startCountdown(sec);
    json(200, desktimer::statusJson());
}
static void hTimerToggle() {
    requireAuth(); if (!isAuthed()) return;
    desktimer::togglePause();
    json(200, desktimer::statusJson());
}
static void hTimerReset() {
    requireAuth(); if (!isAuthed()) return;
    desktimer::reset();
    json(200, desktimer::statusJson());
}
static void hTimerStopAlarm() {
    requireAuth(); if (!isAuthed()) return;
    desktimer::stopAlarm();
    json(200, desktimer::statusJson());
}

// ---- Multi-page Physical UI ------------------------------------------------
static void hPhysUiGet() {
    requireAuth(); if (!isAuthed()) return;
    json(200, physui::statusJson());
}
static void hPhysUiSet() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    deserializeJson(doc, server.arg("plain"));
    int page = doc["page"] | 0;
    physui::setPage((uint8_t)constrain(page, 0, (int)physui::PAGE_COUNT - 1));
    json(200, physui::statusJson());
}
static void hPhysUiRefresh() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    uint8_t target = physui::PAGE_COUNT;
    if (server.arg("plain").length() && !deserializeJson(doc, server.arg("plain")) && doc["page"].is<int>()) {
        target = (uint8_t)constrain(doc["page"].as<int>(), 0, (int)physui::PAGE_COUNT);
    }
    physui::requestRedraw(target);
    json(200, physui::statusJson());
}

// ---- Notification Sync Overlay (3-10s timed popup) -------------------------
static void hNotifyGet() {
    requireAuth(); if (!isAuthed()) return;
    json(200, notify::statusJson());
}
static void hNotifyPush() {
    requireAuth(); if (!isAuthed()) return;
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain"))) {
        return jsonErr(400, "invalid JSON");
    }
    String app   = doc["app"]   | (doc["source"] | "");
    String title = doc["title"] | "";
    String body  = doc["body"]  | (doc["text"] | (doc["message"] | ""));
    uint32_t dur = doc["durationMs"] | 0U;
    bool led     = doc["led"].is<bool>() ? doc["led"].as<bool>() : true;
    if (!title.length() && !body.length()) {
        return jsonErr(400, "title or body required");
    }
    auto res = notify::push(app, title, body, dur, led);
    JsonDocument out;
    out["ok"]         = res.ok;
    out["id"]         = res.id;
    out["durationMs"] = res.durationMs;
    out["queued"]     = (uint32_t)res.queued;
    String s; serializeJson(out, s);
    json(200, s);
}
static void hNotifyDismiss() {
    requireAuth(); if (!isAuthed()) return;
    bool dismissed = notify::dismiss();
    json(200, String("{\"ok\":true,\"dismissed\":") + (dismissed ? "true" : "false") + "}");
}
static void hNotifyClear() {
    requireAuth(); if (!isAuthed()) return;
    notify::clearAll();
    json(200, "{\"ok\":true}");
}

// ---- Unified Theme System (Web UI + ST7735 Screen UI) ----------------------
static void hThemeGet() {
    requireAuth(); if (!isAuthed()) return;
    json(200, theme::toJson());
}
static void hThemeSet() {
    requireAuth(); if (!isAuthed()) return;
    String err;
    if (!theme::applyJson(server.arg("plain"), err)) return jsonErr(400, err);
    json(200, theme::toJson());
}

// Binary upload: POST /api/filebin?path=/x  body {"b64":"<base64>"}
// Buffered whole (small files) - deterministic, no streaming edge cases.
static void hFileBin() {
    requireAuth(); if (!isAuthed()) return;
    String path = server.arg("path");
    if (!path.length()) return jsonErr(400, "?path=");
    String b64;
    if (!extractJsonStr(server.arg("plain"), "b64", b64)) return jsonErr(400, "bad request");

    // mbedtls base64 decode (needs padding-aware length calc)
    size_t outLen = (b64.length() / 4) * 3 + 3;
    std::vector<uint8_t> bin(outLen);
    size_t actual = 0;
    if (mbedtls_base64_decode(bin.data(), outLen, &actual,
                              (const uint8_t*)b64.c_str(), b64.length()) != 0)
        return jsonErr(400, "bad base64");
    bin.resize(actual);

    sdLock();
    File f = SD_MMC.open(path, FILE_WRITE);
    if (!f) { sdUnlock(); return jsonErr(500, "cannot open for write"); }
    size_t w = f.write(bin.data(), bin.size());
    f.close();
    sdUnlock();
    logLine("web: uploaded " + path + " (" + String(bin.size()) + "B)");
    json(w == bin.size() ? 200 : 500, String("{\"ok\":") + (w==bin.size()) + "}");
}

static void hFileDelete() {
    requireAuth(); if (!isAuthed()) return;
    String path = server.arg("path");
    bool ok = SD_MMC.remove(path) || SD_MMC.rmdir(path);
    json(ok ? 200 : 500, String("{\"ok\":") + (ok ? "true":"false") + "}");
}

// ---- settings ------------------------------------------------------------------
static void hSettings() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), v;
    // Empty fields = "leave unchanged" (UI sends only filled boxes).
    if (extractJsonStr(body, "ssid", v) && v.length())
        strlcpy(cfg.wifiSSID, v.c_str(), sizeof(cfg.wifiSSID));
    if (extractJsonStr(body, "wifiPass", v) && v.length()) strlcpy(cfg.wifiPass, v.c_str(), sizeof(cfg.wifiPass));
    if (body.indexOf("\"wifiHidden\":true") >= 0)   cfg.wifiHidden = true;
    if (body.indexOf("\"wifiHidden\":false") >= 0)  cfg.wifiHidden = false;
    if (extractJsonStr(body, "user", v) && v.length()) strlcpy(cfg.webUser, v.c_str(), sizeof(cfg.webUser));
    if (extractJsonStr(body, "hostname", v) && v.length()) strlcpy(cfg.hostname, v.c_str(), sizeof(cfg.hostname));
    if (extractJsonStr(body, "webPass", v) && v.length()) strlcpy(cfg.webPass, v.c_str(), sizeof(cfg.webPass));
    if (extractJsonStr(body, "encPassword", v) && v.length()) strlcpy(cfg.encPassword, v.c_str(), sizeof(cfg.encPassword));

    // display group - brightness is an UNQUOTED JSON number, so it needs
    // extractJsonNum (extractJsonStr requires quotes and silently failed,
    // leaving brightness stuck at its default).
    cfg.screenBrightness = constrain((int)extractJsonNum(body, "brightness", (long)cfg.screenBrightness), 0, 255);
    uint8_t prevRot = cfg.screenRotation;
    cfg.screenRotation   = (uint8_t)(constrain((int)extractJsonNum(body, "rotation", (long)cfg.screenRotation), 0, 3) & 3);
    if (extractJsonStr(body, "bootBtnScript", v)) {
        v.trim();
        strlcpy(cfg.bootBtnScript, v.c_str(), sizeof(cfg.bootBtnScript));
    }
    // interface flags come as booleans - hand-rolled detection:
    if (body.indexOf("\"screenOnBoot\":true") >= 0)  cfg.screenOnBoot = true;
    if (body.indexOf("\"screenOnBoot\":false") >= 0) cfg.screenOnBoot = false;
    if (body.indexOf("\"ledOnBoot\":true") >= 0)     cfg.ledOnBoot = true;
    if (body.indexOf("\"ledOnBoot\":false") >= 0)    cfg.ledOnBoot = false;
    if (body.indexOf("\"autoDetectOS\":true") >= 0)  cfg.autoDetectOS = true;
    if (body.indexOf("\"autoDetectOS\":false") >= 0) cfg.autoDetectOS = false;
    if (body.indexOf("\"tempOff\":true") >= 0)       cfg.ifaceTempOff = true;      // takes effect after reboot
    if (body.indexOf("\"tempOff\":false") >= 0)      cfg.ifaceTempOff = false;
    if (body.indexOf("\"permOff\":true") >= 0)       cfg.ifaceDisabledPerm = true; // WARNING: irreversible without reflash
    // BUGFIX: the Settings page posts mcpEnabled here, but this handler only
    // processed it in /api/sys - so toggling MCP in Settings did nothing.
    // mcp::setEnabled() persists to NVS and registers /mcp at runtime.
    if (body.indexOf("\"mcpEnabled\":true") >= 0)    mcp::setEnabled(true);
    if (body.indexOf("\"mcpEnabled\":false") >= 0)   mcp::setEnabled(false);
    configSaveAll();
    hw::applyBrightness();   // brightness slider takes effect immediately
    if (cfg.screenRotation != prevRot) hw::applyRotation();

    logLine("web: settings updated");
    json(200, "{\"ok\":true}");
}

// GET current settings so the Settings form reflects saved state.
// Secrets are NOT returned (boxes stay empty = unchanged, matching save).
static void hSettingsGet() {
    requireAuth(); if (!isAuthed()) return;
    String s = "{\"ssid\":\"" + String(cfg.wifiSSID) + "\"" +
        ",\"user\":\"" + String(cfg.webUser) + "\"" +
        ",\"hostname\":\"" + String(cfg.hostname) + "\"" +
        ",\"screenOnBoot\":" + String(cfg.screenOnBoot ? "true" : "false") +
        ",\"ledOnBoot\":" + String(cfg.ledOnBoot ? "true" : "false") +
        ",\"brightness\":" + String(cfg.screenBrightness) +
        ",\"rotation\":" + String(cfg.screenRotation & 3) +
        ",\"bootBtnScript\":\"" + String(cfg.bootBtnScript) + "\"" +
        ",\"autoDetectOS\":" + String(cfg.autoDetectOS ? "true" : "false") +
        ",\"wifiHidden\":" + String(cfg.wifiHidden ? "true" : "false") +
        ",\"staEnabled\":" + String(cfg.staEnabled ? "true" : "false") +
        ",\"staSSID\":\"" + jesc(cfg.staSSID) + "\"" +
        ",\"mcpEnabled\":" + String(mcp::enabled() ? "true" : "false") +
        ",\"mcpToken\":\"" + mcp::token() + "\"" +
        ",\"tempOff\":" + String(cfg.ifaceTempOff ? "true" : "false") +
        ",\"permOff\":" + String(cfg.ifaceDisabledPerm ? "true" : "false") +
        "}";
    server.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
    json(200, s);
}

// ---- static UI -------------------------------------------------------------------
// NOTE: files live under /www inside LittleFS (data/www -> image root keeps
// folder), so browser paths must be mapped to /www/<path>.
static void serveWWW(const char* browserPath) {
    String fsPath = String("/www") + browserPath;
    if (!LittleFS.exists(fsPath)) {
        server.send(500, "text/plain", "UI missing - run 'pio run -t uploadfs'");
        return;
    }
    // No-cache: browsers otherwise heuristically cache app.js/style.css and
    // keep serving a stale UI after uploadfs updates.
    server.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
    server.sendHeader("Pragma", "no-cache");
    // Chunked FS streaming - constant RAM. Buffering app.js (77KB) into a
    // String + the response's own copy exhausted heap and silently produced
    // empty bodies (field bug 192.168.12.209).
    const char* type = String(browserPath).endsWith(".css") ? "text/css" :
                       String(browserPath).endsWith(".js") ? "application/javascript" : "text/html";
    server.sendFSFile(LittleFS, fsPath, type);
}
static void hIndex() {
    if (!isAuthed()) { server.sendHeader("Location", "/login.html"); server.send(302); return; }
    serveWWW("/index.html");
}
static void hLoginHtml() {
    // Nuke stale browser cache entries for this origin (older pages were
    // cached without no-cache headers and could resurrect outdated UI
    // client-side). Clear-Site-Data wipes on receipt - Chrome/FF.
    server.sendHeader("Clear-Site-Data", "\"cache\"");
    serveWWW("/login.html");
}
static void hStatic() {
    String p = server.uri();
    if (p != "/login.html" && p != "/app.js" && p != "/style.css" && p != "/gifopt.js") { server.send(404); return; }
    serveWWW(p.c_str());
}

static void hMcpTokenGet() {
    requireAuth(); if (!isAuthed()) return;
    json(200, "{\"token\":\"" + mcp::token() + "\"}");
}
static void hMcpTokenSet() {
    requireAuth(); if (!isAuthed()) return;
    String body = server.arg("plain"), t;
    extractJsonStr(body, "token", t);
    if (t.length() < 8) return jsonErr(400, "token too short (min 8)");
    mcp::setToken(t);
    logLine("web: MCP token updated");
    json(200, "{\"ok\":true}");
}
void setupRoutes();    // defined below begin(): registers all API routes

static volatile bool s_wsPushOnConnect = false;   // WS connect -> push soon

bool begin() {

    // Mount the internal flash filesystem that holds /www (web UI).
    if (!LittleFS.begin(true)) {           // true = format-on-fail (first boot)
        logLine("web: LittleFS mount FAILED");
        return false;
    }
    if (!LittleFS.exists("/www/index.html"))
        logLine("web: warning - /www/index.html absent, did you run 'pio run -t uploadfs'?");

    if (cfg.ifaceDisabledPerm) {           // permanent kill switch
        logLine("iface disabled permanently (settings)");
        return false;
    }
    if (cfg.ifaceTempOff) {                // temporary off until button press
        logLine("iface temp-disabled; press BOOT to re-enable");
        return false;
    }
    WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t) {
        s_staGotIp = true;
    }, ARDUINO_EVENT_WIFI_STA_GOT_IP);

    bool wantSta = cfg.staEnabled && strlen(cfg.staSSID) > 0;
    WiFi.mode(wantSta ? WIFI_AP_STA : WIFI_AP);
    // Hostname: helps users find the device without knowing the IP; also
    // registers <hostname>.local via mDNS on any network the device joins.
    WiFi.setHostname(cfg.hostname);
    // Channel 6 pinned (not auto): auto parks on ch1, and a strong ch1
    // neighbor AP (e.g. a mesh node) causes heavy interference + flappy
    // client links. Ch6/11 are usually clean; AP+STA note: when the device
    // joins a network as STA, the stack moves AP to the STA's channel
    // (single radio) - that is expected and handled by auto-reconnect.
    WiFi.softAP(cfg.wifiSSID, strlen(cfg.wifiPass) >= 8 ? cfg.wifiPass : "dongle1234",
                6, cfg.wifiHidden ? 1 : 0);
    if (wantSta) {
        WiFi.setSleep(WIFI_PS_NONE);
        WiFi.setAutoReconnect(true);
        s_lastStaRetry = millis();
        if (strlen(cfg.staPass)) WiFi.begin(cfg.staSSID, cfg.staPass);
        else                     WiFi.begin(cfg.staSSID);
        logLine(String("wifi: connecting to LAN \"") + cfg.staSSID + "\" (AP also active)");
    }
    // mDNS on AP-only: the responder must be told about the softAP interface
    // explicitly, otherwise .local never resolves (STA-only default).
    MDNS.begin(cfg.hostname);
    MDNS.setInstanceName(cfg.hostname);
    MDNS.enableWorkstation(ESP_IF_WIFI_AP);   // announce on the AP interface too
    MDNS.addService("http", "tcp", 80);
    logLine(String("mDNS: http://") + cfg.hostname + ".local");

    // Cookie (web auth) + X-MCP-Token (MCP auth): the async server collects
    // ALL headers by default, so no collectHeaders() equivalent is needed.

    // WebSocket endpoint first (claims /ws), then handlers register
    // themselves via server.on(...) below, then notFound -> static UI.
    s_wsQueue = xQueueCreate(WS_QUEUE_LEN, sizeof(String*));
    // SECURITY: /ws streams status + every log line (SSIDs, MACs, IPs,
    // script names) - recon gold for an unauthenticated peer. The handshake
    // handler rejects non-authed upgrades with 401 BEFORE the socket is
    // upgraded (field-tested: connect-event close-after-upgrade was both
    // racy and leaked the 101 response).
    ws.handleHandshake([](AsyncWebServerRequest* req) {
        if (!req || !req->hasHeader("Cookie")) return false;
        const AsyncWebHeader* h = req->getHeader("Cookie");
        if (!h) return false;
        String c = h->value(); int p = c.indexOf("sid=");
        if (p < 0) return false;
        c = c.substring(p + 4); int e = c.indexOf(';');
        if (e >= 0) c = c.substring(0, e); c.trim();
        return sessionActive(c);
    });
    server.raw().addHandler(&ws);
    ws.onEvent([](AsyncWebSocket*, AsyncWebSocketClient* client, AwsEventType type,
                 void* arg, uint8_t*, size_t) {
        if (type == WS_EVT_CONNECT) {
            // Auth was already enforced by the handshake handler below
            // (401 before upgrade). Do NOT build/send status here: this
            // callback runs in the async_tcp task and buildStatusJson
            // touches SD stats, racing logLine's SD writes. Flag it;
            // web::handle() pushes on the next loop pass.
            s_wsPushOnConnect = true;
        }
    });
    setupRoutes();
    server.begin();
    s_running = true;
    logLine(String("web: AP \"") + cfg.wifiSSID + "\" up at " + localIP() + " (async+ws)");
    return true;
}

// Periodic status push while clients are connected. Called from loop() via
// handle() - cheap: one small JSON string only when ws clients exist.
static uint32_t s_lastPush = 0;
void handle() {
    if (!s_running) return;
    ws.cleanupClients();
    if (s_fsRemount) {          // FS image written - remount the web files
        s_fsRemount = false;
        if (!LittleFS.begin(true)) logLine("fsota: LittleFS remount FAILED");
        else logLine("fsota: LittleFS remounted");
    }
    if (s_otaReboot) {          // OTA response flushed - now swap images
        s_otaReboot = false;
        delay(500);
        ESP.restart();
    }
    if (s_staGotIp) {           // LAN WiFi connected
        s_staGotIp = false;
        String connSsid = WiFi.SSID();
        String ipStr    = WiFi.localIP().toString();
        // Ensure the last connected WiFi network is always persisted (NVS + SD)
        // so the dongle keeps reconnecting to it on future boots / drops.
        if (connSsid.length()) {
            String connPass = WiFi.psk();
            if (!cfg.staEnabled || connSsid != cfg.staSSID ||
                (connPass.length() && connPass != cfg.staPass)) {
                strlcpy(cfg.staSSID, connSsid.c_str(), sizeof(cfg.staSSID));
                if (connPass.length()) strlcpy(cfg.staPass, connPass.c_str(), sizeof(cfg.staPass));
                cfg.staEnabled = true;
                configSaveWiFi();
                Preferences p; p.begin("sta", false);
                p.putString("ssid", cfg.staSSID);
                p.putString("pass", cfg.staPass);
                p.end();
            }
        }
        // Automatically disable hotspot once connected to LAN AP unless manually forced on
        s_staLostSince = 0;
        if (s_hotspotOn && !s_hotspotForced) {
            WiFi.softAPdisconnect(true);
            WiFi.mode(WIFI_STA);
            s_hotspotOn = false;
            logLine("wifi: LAN connected - hotspot disabled (re-enable in Web UI or double-press BOOT on Status page)");
        }
        // Auto-sleep boot BLE when connected to an AP (even if no other device connected)
        bleapp::cancelBootAutoBle("connected to AP");
        // AP-connected indicator: 1.5 s solid orange LED + refresh/open IP / Status UI page
        const RGB staOrange = {0xFF, 0x48, 0x00};
        hw::ledNotify(staOrange, 1500);
        if (physui::isActive()) physui::requestRedraw(physui::PAGE_STATUS);
        else physui::setPage(physui::PAGE_STATUS);
        logLine(String("wifi: LAN connected to \"") + connSsid + "\" at http://" +
                ipStr + " (or http://" + cfg.hostname + ".local)");
        configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "time.nist.gov");
        tunnel::loadAndMaybeStart();
        wsPushStatus();
    }
    // Keep retrying the saved WiFi network automatically whenever disconnected
    // (covers router power-cycles, out-of-range recovery, and post-scan drops)
    if (cfg.staEnabled && strlen(cfg.staSSID) > 0 && WiFi.status() != WL_CONNECTED &&
        !evilap::running() && !evilap::karmaProbing() && !wifiattack::busy()) {
        // Fallback watchdog: if hotspot is off and LAN stays offline for >20s,
        // automatically bring the fallback hotspot back up so the dongle is never unreachable.
        if (!s_hotspotOn) {
            if (s_staLostSince == 0) {
                s_staLostSince = millis();
            } else if (millis() - s_staLostSince >= 20000) {
                s_staLostSince  = 0;
                s_hotspotForced = false; // auto-disable again once LAN reconnects
                s_hotspotOn     = true;
                WiFi.mode(WIFI_AP_STA);
                WiFi.softAP(cfg.wifiSSID, strlen(cfg.wifiPass) >= 8 ? cfg.wifiPass : "dongle1234",
                            6, cfg.wifiHidden ? 1 : 0);
                MDNS.enableWorkstation(ESP_IF_WIFI_AP);
                logLine("wifi: LAN offline >20s - fallback hotspot re-enabled");
                physui::requestRedraw(physui::PAGE_STATUS);
                wsPushStatus();
            }
        } else {
            s_staLostSince = 0;
        }
        if (millis() - s_lastStaRetry >= 15000) {
            s_lastStaRetry = millis();
            WiFi.mode(s_hotspotOn ? WIFI_AP_STA : WIFI_STA);
            WiFi.setSleep(WIFI_PS_NONE);
            WiFi.setAutoReconnect(true);
            if (strlen(cfg.staPass)) WiFi.begin(cfg.staSSID, cfg.staPass);
            else                     WiFi.begin(cfg.staSSID);
            logLine(String("wifi: retrying saved LAN \"") + cfg.staSSID + "\"");
        }
    } else if (WiFi.status() == WL_CONNECTED) {
        s_staLostSince = 0;
    }
    if (s_wsPushOnConnect) {
        s_wsPushOnConnect = false;
        if (ws.count()) wsPushStatus();   // safe: wsEvent now queues
    }
    // drain the event queue (loop task = the async server's task)
    if (s_wsQueue) {
        String* j = nullptr;
        while (xQueueReceive(s_wsQueue, &j, 0) == pdTRUE) {
            if (j) {
                if (ws.count()) ws.textAll(*j);
                if (bleapp::isEventSubscribed()) bleapp::pushEvent(*j);
                delete j;
            }
        }
    }
    if ((ws.count() || bleapp::isEventSubscribed()) && millis() - s_lastPush > 2000) {
        s_lastPush = millis();
        wsPushStatus();
    }
}

// EvilAP needs port 80; two servers can't share it. Suspend = close socket,
// resume = re-bind (clients just refresh; WS clients auto-reconnect).
void suspend() { if (s_running) server.stop(); }
void resume()  { if (s_running) server.begin(); }

String localIP() {
    if (!s_hotspotOn && WiFi.status() == WL_CONNECTED) return WiFi.localIP().toString();
    return WiFi.softAPIP().toString();
}

// MCP glue: mcp.cpp needs the shim object to register its route.
WebSrvShim* webServerPtr() { return &server; }

// route table (still inside namespace web)
void setupRoutes() {
    server.on("/api/login", HTTP_POST, hLogin);
    server.on("/api/status", HTTP_GET, hStatus);
    server.on("/api/log", HTTP_GET, hLogGet);
    server.on("/api/logout", HTTP_POST, hLogout);
    server.on("/api/reboot", HTTP_POST, hReboot);
    server.on("/api/reset", HTTP_POST, hFactoryReset);
    server.on("/api/format-sd", HTTP_POST, hFormatSD);
    server.on("/api/scripts", HTTP_GET, hScriptsList);
    server.on("/api/script", HTTP_GET, hScriptGet);
    server.on("/api/script", HTTP_POST, hScriptSave);
    server.on("/api/script", HTTP_DELETE, hScriptDelete);
    server.on("/api/run", HTTP_POST, hRun);
    server.on("/api/stop", HTTP_POST, hStop);
    server.on("/api/autostart", HTTP_GET, hAutostartGet);
    server.on("/api/autostart", HTTP_POST, hAutostartSet);
    server.on("/api/files", HTTP_GET, hFilesList);
    server.on("/api/file", HTTP_GET, hFileGet);
    server.on("/api/file", HTTP_POST, hFileSave);
    server.on("/api/file", HTTP_DELETE, hFileDelete);
    server.on("/api/evilap/start", HTTP_POST, hEvilStart);
    server.on("/api/evilap/stop", HTTP_POST, hEvilStop);
    server.on("/api/evilap/status", HTTP_GET, hEvilStatus);
    server.on("/api/evilap/creds", HTTP_GET, hEvilCreds);
    server.on("/api/evilap/html", HTTP_GET, hEvilHtmlGet);
    server.on("/api/evilap/html", HTTP_POST, hEvilHtmlSet);
    server.on("/api/msc", HTTP_GET, hMscGet);
    server.on("/api/msc", HTTP_POST, hMscSet);
    server.on("/api/scriptmeta", HTTP_GET, hScriptMetaGet);
    server.on("/api/scriptmeta", HTTP_POST, hScriptMetaSet);
    server.on("/api/layouts", HTTP_GET, hLayouts);
    server.on("/api/mcptoken", HTTP_GET, hMcpTokenGet);
    server.on("/api/mcptoken", HTTP_POST, hMcpTokenSet);
    metaIndexMigrate();   // one-time: encrypted .meta sidecars -> plaintext index (loop task, crypto-safe)
    mcp::begin();
    server.on("/api/deauth/start", HTTP_POST, hDeauthStart);
    server.on("/api/deauth/stop", HTTP_POST, hDeauthStop);
    server.on("/api/deauth/status", HTTP_GET, hDeauthStatus);
    server.on("/api/pcap/start", HTTP_POST, hPcapStart);
    server.on("/api/recon/arp", HTTP_POST, hArpSweep);
    server.on("/api/recon/arp", HTTP_GET, hArpSweep);
    server.on("/api/recon/ports", HTTP_POST, hPortScan);
    server.on("/api/karma/start", HTTP_POST, hKarmaStart);
    server.on("/api/karma/stop", HTTP_POST, [](void){
        requireAuth(); if (!isAuthed()) return;
        evilap::karmaStop();
        json(200, "{\"ok\":true}");
    });
    server.on("/api/karma/probes", HTTP_GET, hKarmaProbes);
    server.on("/api/karma/spawn", HTTP_POST, hKarmaSpawn);
    server.on("/api/pcap/hc22000", HTTP_GET, hPcap22000);
    server.on("/api/config/export", HTTP_POST, hConfigExport);
    server.on("/api/config/import", HTTP_POST, hConfigImport);
    server.on("/api/sched", HTTP_GET, hSchedGet);
    server.on("/api/sched", HTTP_POST, hSchedAdd);
    server.on("/api/sched", HTTP_DELETE, hSchedDelete);
    server.on("/api/sched/clear", HTTP_POST, hSchedClear);
    server.on("/api/analyzer/start", HTTP_POST, [](void){
        requireAuth(); if (!isAuthed()) return;
        wifiattack::analyzerStart();
        json(200, "{\"ok\":true,\"warn\":\"management AP down while analyzing\"}");
    });
    server.on("/api/analyzer/stop", HTTP_POST, [](void){
        requireAuth(); if (!isAuthed()) return;
        wifiattack::analyzerStop();
        json(200, "{\"ok\":true}");
    });
    server.on("/api/analyzer/live", HTTP_GET, [](){
        requireAuth(); if (!isAuthed()) return;
        auto st = wifiattack::liveStats();
        auto aps = wifiattack::liveAps();
        String out = String("{\"mgmt\":") + st.mgmt + ",\"data\":" + st.data +
            ",\"ctrl\":" + st.ctrl + ",\"total\":" + st.total +
            ",\"bytes\":" + st.bytes + ",\"channel\":" + st.channel + ",\"aps\":[";
        for (size_t i = 0; i < aps.size(); i++) {
            if (i) out += ",";
            String ssid(aps[i].ssid); ssid.replace("\"","'");
            out += "{\"ssid\":\"" + ssid + "\",\"bssid\":\"" + aps[i].bssid +
                   "\",\"channel\":" + String(aps[i].channel) +
                   ",\"secure\":" + String(aps[i].secure?"true":"false") +
                   ",\"rssi\":" + String(aps[i].rssi) + "}";
        }
        json(200, out + "]}");
    });
    server.on("/api/wifiscan", HTTP_GET, hWifiScan);
    server.on("/api/wifi/status", HTTP_GET, hWifiStatus);
    server.on("/api/wifi/connect", HTTP_POST, hWifiConnect);
    server.on("/api/wifi/disconnect", HTTP_POST, hWifiDisconnect);
    server.on("/api/wifi/hotspot", HTTP_GET, hWifiHotspotGet);
    server.on("/api/wifi/hotspot", HTTP_POST, hWifiHotspotSet);
    server.on("/api/sys", HTTP_GET, hSysGet);
    server.on("/api/sys", HTTP_POST, hSysSet);
    server.on("/api/eula", HTTP_GET, hEulaGet);
    server.on("/api/eula", HTTP_POST, hEulaSet);
    server.on("/api/selfdestruct", HTTP_POST, hSelfDestruct);
    server.on("/api/hid/key", HTTP_POST, hHidKey);
    server.on("/api/hid/mods", HTTP_POST, hHidMods);
    server.on("/api/hid/mouse", HTTP_POST, hHidMouse);
    server.on("/api/spoof", HTTP_GET, hSpoofGet);
    server.on("/api/spoof", HTTP_POST, hSpoofSet);
    server.on("/api/dev/led", HTTP_GET, hDevLed);       // hardware test
    server.on("/api/mkdir", HTTP_POST, hMkdir);
    server.on("/api/filebin", HTTP_POST, hFileBin);   // binary upload (base64)
    server.on("/api/dev/screen", HTTP_GET, hDevScreen);  // hardware test (query args)
    server.on("/api/dev/screen", HTTP_POST, hDevScreen); // Display tab (JSON body)
    // ---- Media (PNG / JPG / GIF) + IR Remote routes ----
    server.on("/api/media", HTTP_GET, hMediaList);
    server.on("/api/media", HTTP_DELETE, hMediaDelete);
    server.on("/api/media/show", HTTP_POST, hMediaShow);
    server.on("/api/media/stop", HTTP_POST, hMediaStop);
    server.on("/api/media/upload_chunk", HTTP_POST, hMediaUploadChunk);
    server.on("/api/ble/status", HTTP_GET, hBleStatus);
    server.on("/api/ble/pairing", HTTP_GET, hBlePairingGet);
    server.on("/api/ble/pairing", HTTP_POST, hBlePairingSet);
    server.on("/api/ble/scan", HTTP_POST, hBleScan);
    server.on("/api/ble/connect", HTTP_POST, hBleConnect);
    server.on("/api/ble/disconnect", HTTP_POST, hBleDisconnect);
    server.on("/api/ble/forget", HTTP_POST, hBleForget);
    server.on("/api/ble/type", HTTP_POST, hBleType);
    server.on("/api/ble/auto", HTTP_POST, hBleAuto);
    server.on("/api/ota/cloud/check", HTTP_GET, hCloudOtaCheck);
    server.on("/api/ota/cloud/update", HTTP_POST, hCloudOtaUpdate);
    server.on("/api/ota/cloud/status", HTTP_GET, hCloudOtaStatus);
    server.on("/api/ir/brands", HTTP_GET, hIrBrands);
    server.on("/api/ir/tv", HTTP_POST, hIrTv);
    server.on("/api/ir/send", HTTP_POST, hIrSend);
    server.on("/api/ir/raw", HTTP_POST, hIrRaw);
    server.on("/api/ir/tvbgone/start", HTTP_POST, hIrTbgStart);
    server.on("/api/ir/tvbgone/stop", HTTP_POST, hIrTbgStop);
    server.on("/api/ir/tvbgone/status", HTTP_GET, hIrTbgStatus);
    server.on("/api/ir/saved", HTTP_GET, hIrSavedList);
    server.on("/api/ir/saved", HTTP_POST, hIrSavedSave);
    server.on("/api/ir/saved", HTTP_DELETE, hIrSavedDelete);
    server.on("/api/ir/saved/send", HTTP_POST, hIrSavedSend);
    // Flipper Zero .ir parser
    server.on("/api/ir/flipper", HTTP_GET, hIrFlipperList);
    server.on("/api/ir/flipper", HTTP_DELETE, hIrFlipperDelete);
    server.on("/api/ir/flipper/signals", HTTP_GET, hIrFlipperSignals);
    server.on("/api/ir/flipper/send", HTTP_POST, hIrFlipperSend);
    server.on("/api/ir/flipper/upload", HTTP_POST, hIrFlipperUpload);
    // Offline RTC Clock Sync
    server.on("/api/clock/sync", HTTP_POST, hClockSync);
    // Pocket TOTP Hardware Token
    server.on("/api/totp", HTTP_GET, hTotpList);
    server.on("/api/totp", HTTP_POST, hTotpAdd);
    server.on("/api/totp", HTTP_DELETE, hTotpDelete);
    server.on("/api/totp/display", HTTP_POST, hTotpDisplay);
    server.on("/api/totp/type", HTTP_POST, hTotpType);
    // BLE HID Remote (wireless keyboard/mouse/clicker)
    server.on("/api/ble/remote/status", HTTP_GET, hBleRemoteStatus);
    server.on("/api/ble/remote/action", HTTP_POST, hBleRemoteAction);
    server.on("/api/ble/remote/text", HTTP_POST, hBleRemoteText);
    server.on("/api/ble/remote/mouse", HTTP_POST, hBleRemoteMouse);
    // BLE Passive Scanner & Proximity Logger
    server.on("/api/ble/scanner/status", HTTP_GET, hBleScannerStatus);
    server.on("/api/ble/scanner/start", HTTP_POST, hBleScannerStart);
    server.on("/api/ble/scanner/stop", HTTP_POST, hBleScannerStop);
    server.on("/api/ble/scanner/clear", HTTP_POST, hBleScannerClear);
    server.on("/api/ble/scanner/csv", HTTP_GET, hBleScannerCsvGet);
    server.on("/api/ble/scanner/csv", HTTP_DELETE, hBleScannerCsvDel);
    // Serial-to-WebSocket Bridge
    server.on("/api/serial/status", HTTP_GET, hSerialStatus);
    server.on("/api/serial/start", HTTP_POST, hSerialStart);
    server.on("/api/serial/stop", HTTP_POST, hSerialStop);
    server.on("/api/serial/send", HTTP_POST, hSerialSend);
    server.on("/api/serial/clear", HTTP_POST, hSerialClear);
    // Built-in Desk Stopwatch / Countdown Timer
    server.on("/api/timer/status", HTTP_GET, hTimerStatus);
    server.on("/api/timer/stopwatch", HTTP_POST, hTimerStopwatch);
    server.on("/api/timer/countdown", HTTP_POST, hTimerCountdown);
    server.on("/api/timer/toggle", HTTP_POST, hTimerToggle);
    server.on("/api/timer/reset", HTTP_POST, hTimerReset);
    server.on("/api/timer/stop_alarm", HTTP_POST, hTimerStopAlarm);
    // Multi-page Physical UI
    server.on("/api/physui", HTTP_GET, hPhysUiGet);
    server.on("/api/physui", HTTP_POST, hPhysUiSet);
    server.on("/api/physui/refresh", HTTP_POST, hPhysUiRefresh);
    server.on("/api/notify", HTTP_GET, hNotifyGet);
    server.on("/api/notify", HTTP_POST, hNotifyPush);
    server.on("/api/notify", HTTP_DELETE, hNotifyClear);
    server.on("/api/notify/dismiss", HTTP_POST, hNotifyDismiss);
    server.on("/api/led", HTTP_GET, hLedGet);
    server.on("/api/led", HTTP_POST, hLedSet);
    server.on("/api/theme", HTTP_GET, hThemeGet);
    server.on("/api/theme", HTTP_POST, hThemeSet);
    server.on("/api/settings", HTTP_POST, hSettings);
    server.on("/api/settings", HTTP_GET, hSettingsGet);   // form loads saved values
    server.on("/login.html", HTTP_GET, hLoginHtml);
    server.on("/", HTTP_GET, hIndex);
    server.on("/index.html", HTTP_GET, hIndex);

    // ---- Streaming media upload (POST /api/media/upload?name=foo.gif) ----
    auto* mediaUp = new AsyncCallbackWebHandler();
    mediaUp->setUri("/api/media/upload"); mediaUp->setMethod(HTTP_POST);
    static File   s_mFile;
    static bool   s_mActive = false;
    static bool   s_mUseLfs = false;
    static String s_mPath;
    static size_t s_mWritten = 0;
    static size_t s_mExpected = 0;
    static int    s_mErrCode = 400;
    static String s_mErrMsg;
    mediaUp->onBody([](AsyncWebServerRequest* r, uint8_t* d, size_t len, size_t index, size_t total) {
        if (index == 0) {
            s_mActive = false; s_mWritten = 0; s_mExpected = total;
            s_mErrCode = 400; s_mErrMsg = "";
            if (!r->hasHeader("Cookie")) {
                s_mErrCode = 401; s_mErrMsg = "Not logged in (missing session cookie)"; return;
            }
            const AsyncWebHeader* h = r->getHeader("Cookie");
            if (!h) {
                s_mErrCode = 401; s_mErrMsg = "Not logged in (missing session cookie)"; return;
            }
            String c = h->value(); int p = c.indexOf("sid=");
            if (p < 0) {
                s_mErrCode = 401; s_mErrMsg = "Not logged in (no session token)"; return;
            }
            String tok = c.substring(p + 4); int e = tok.indexOf(';');
            if (e >= 0) tok = tok.substring(0, e); tok.trim();
            if (!sessionActive(tok)) {
                s_mErrCode = 401; s_mErrMsg = "Session expired — please log in again"; return;
            }
            String nm = r->hasParam("name") ? r->getParam("name")->value() : String("image.png");
            if (!media::isImageFile(nm)) {
                s_mErrCode = 400; s_mErrMsg = "Unsupported file type '" + nm + "' (only PNG, JPG, GIF allowed)"; return;
            }
            if (total == 0) {
                s_mErrCode = 400; s_mErrMsg = "Empty file (0 bytes received)"; return;
            }
            if (total > 2 * 1024 * 1024) {
                s_mErrCode = 413;
                s_mErrMsg = "File too large (" + String((total + 1023) / 1024) + " KB; max 2048 KB)";
                return;
            }
            s_mPath = media::targetPathForUpload(nm, s_mUseLfs);
            if (!s_mUseLfs && msc::active()) {
                s_mErrCode = 409;
                s_mErrMsg = "SD card is busy (USB Mass Storage is enabled)";
                return;
            }
            if (s_mUseLfs) {
                size_t lfsTot = LittleFS.totalBytes(), lfsUsed = LittleFS.usedBytes();
                size_t freeB = (lfsTot > lfsUsed) ? (lfsTot - lfsUsed) : 0;
                if (total > freeB) {
                    s_mErrCode = 507;
                    s_mErrMsg = "Not enough LittleFS space (" + String((total + 1023) / 1024) +
                                " KB needed, " + String(freeB / 1024) + " KB free — insert an SD card)";
                    return;
                }
            } else {
                uint64_t freeB = hw::sdFreeBytes();
                if (freeB > 0 && total > freeB) {
                    s_mErrCode = 507;
                    s_mErrMsg = "Not enough SD card space (" + String((total + 1023) / 1024) +
                                " KB needed, " + String((uint32_t)(freeB / 1024)) + " KB free)";
                    return;
                }
            }
            if (!s_mUseLfs) sdLock();
            s_mFile = s_mUseLfs ? LittleFS.open(s_mPath, FILE_WRITE) : SD_MMC.open(s_mPath, FILE_WRITE);
            if (!s_mFile) {
                if (!s_mUseLfs) sdUnlock();
                s_mErrCode = 500;
                s_mErrMsg = "Failed to create '" + s_mPath + "' on " + (s_mUseLfs ? "LittleFS" : "SD card");
                return;
            }
            s_mActive = true;
        }
        if (s_mActive && s_mFile) {
            s_mWritten += s_mFile.write(d, len);
            if (s_mExpected > 0) {
                int pct = (int)(((uint64_t)s_mWritten * 100ULL) / (uint64_t)s_mExpected);
                if (pct > 100) pct = 100;
                String shortName = s_mPath;
                int sl = shortName.lastIndexOf('/');
                if (sl >= 0) shortName = shortName.substring(sl + 1);
                hw::screenProgress("Uploading Media", shortName, pct, 0x8E0F);
            }
        }
    });
    mediaUp->onRequest([](AsyncWebServerRequest* r) {
        bool ok = s_mActive;
        if (s_mFile) s_mFile.close();
        if (ok && s_mExpected > 0 && s_mWritten < s_mExpected) {
            ok = false;
            if (s_mUseLfs) LittleFS.remove(s_mPath);
            else           SD_MMC.remove(s_mPath);
            s_mErrCode = 507;
            s_mErrMsg = "Incomplete write to " + String(s_mUseLfs ? "LittleFS" : "SD card") +
                        " (" + String(s_mWritten / 1024) + "/" + String((s_mExpected + 1023) / 1024) +
                        " KB — storage full or I/O error)";
        }
        if (s_mActive && !s_mUseLfs) sdUnlock();
        s_mActive = false;
        if (!ok) {
            String msg = s_mErrMsg.length() ? s_mErrMsg : String("Empty upload (no file body received)");
            int code = s_mErrMsg.length() ? s_mErrCode : 400;
            hw::screenProgress("Upload Failed", msg, 0, 0xF800);
            logLine("media: upload rejected (" + String(code) + "): " + msg);
            r->send(code, "application/json", "{\"ok\":false,\"error\":\"" + jesc(msg) + "\"}");
            return;
        }
        String shortName = s_mPath;
        int sl = shortName.lastIndexOf('/');
        if (sl >= 0) shortName = shortName.substring(sl + 1);
        hw::screenProgress("Uploading Media", shortName + " OK", 100, 0x8E0F);
        String retPath = (s_mUseLfs ? "lfs:" : "") + s_mPath;
        logLine("media: uploaded " + retPath + " (" + String(s_mWritten) + "B)");
        r->send(200, "application/json", "{\"ok\":true,\"path\":\"" + retPath + "\",\"size\":" + String(s_mWritten) + "}");
    });
    server.raw().addHandler(mediaUp);
    // ---- OTA firmware update (streaming; bypasses the shim body buffer) ----
    auto* ota = new AsyncCallbackWebHandler();
    ota->setUri("/api/ota"); ota->setMethod(HTTP_POST);
    ota->onBody([](AsyncWebServerRequest* r, uint8_t* d, size_t len, size_t index, size_t total) {
        if (index == 0) {
            logLine("ota: first chunk total=" + String(total) +
                    " free=" + String(ESP.getFreeSketchSpace()));
            // auth on first chunk: raw request, shim context not active here
            if (!r->hasHeader("Cookie")) { logLine("ota: no cookie header"); return; }
            const AsyncWebHeader* h = r->getHeader("Cookie");
            if (!h || !h->value().startsWith("sid=")) { logLine("ota: no sid in cookie"); return; }
            String tok = h->value().substring(4); int e = tok.indexOf(';');
            if (e >= 0) tok = tok.substring(0, e); tok.trim();
            if (!sessionActive(tok)) { logLine("ota: bad session"); return; }
            uint32_t maxSize = ESP.getFreeSketchSpace();
            if (total == 0 || total > maxSize) { logLine("ota: bad size"); return; }
            if (!Update.begin(total)) {
                StreamString err; Update.printError(err);
                logLine("ota: begin FAILED: " + err);
                return;
            }
            s_otaActive = true;
            logLine("ota: begin ok");
        }
        if (s_otaActive) {
            size_t w = Update.write(d, len);
            if (w != len) { logLine("ota: SHORT WRITE " + String(w) + "/" + String(len)); }
            if (total > 0) {
                int pct = (int)(((uint64_t)(index + len) * 100ULL) / (uint64_t)total);
                if (pct > 100) pct = 100;
                static int s_lastOtaPct = -1;
                if (index == 0 || pct != s_lastOtaPct) {
                    s_lastOtaPct = pct;
                    hw::screenProgress("Firmware Update",
                                       String((index + len) / 1024) + "/" + String(total / 1024) + " KB",
                                       pct, 0xFC03);
                }
            }
        }
    });
    ota->onRequest([](AsyncWebServerRequest* r) {
        bool active = s_otaActive;
        s_otaActive = false;
        logLine("ota: end active=" + String(active ? 1 : 0) +
                " hasError=" + String(Update.hasError()));
        if (!active) { r->send(500, "text/plain", "OTA not started (auth?)"); return; }
        if (Update.hasError() || !Update.end(true)) {
            StreamString err; Update.printError(err);
            Update.abort();                       // reset state for the next try
            hw::screenProgress("Update Failed", "Firmware OTA error", 0, 0xF800);
            logLine("ota: FAILED " + err);
            r->send(500, "text/plain", "OTA failed: " + err);
            return;
        }
        hw::screenProgress("Firmware Update", "Rebooting...", 100, 0x8E0F);
        logLine("ota: update applied (" + String(Update.size() / 1024) + "KB) - rebooting");
        r->send(200, "application/json", "{\"ok\":true,\"reboot\":true}");
        s_otaReboot = true;
    });
    server.raw().addHandler(ota);

    // ---- Filesystem OTA: stream littlefs.bin into the SPIFFS partition ----
    // Same trust model as /api/ota (session-gated, first-chunk auth). Writes
    // RAW with esp_partition_write - LittleFS is unmounted for the duration
    // and remounted from handle() after the response goes out.
    auto* fsota = new AsyncCallbackWebHandler();
    fsota->setUri("/api/fsota"); fsota->setMethod(HTTP_POST);
    static const esp_partition_t* s_fsPart = nullptr;
    static size_t s_fsWritten = 0;
    static size_t s_fsTotal = 0;
    static bool s_fsActive = false;
    static uint32_t s_fsErasedUpTo = 0;
    fsota->onBody([](AsyncWebServerRequest* r, uint8_t* d, size_t len, size_t index, size_t total) {
        if (index == 0) {
            logLine("fsota: first chunk total=" + String(total));
            if (!r->hasHeader("Cookie")) { logLine("fsota: no cookie"); return; }
            const AsyncWebHeader* h = r->getHeader("Cookie");
            if (!h || !h->value().startsWith("sid=")) { logLine("fsota: no sid"); return; }
            String tok = h->value().substring(4); int e = tok.indexOf(';');
            if (e >= 0) tok = tok.substring(0, e); tok.trim();
            if (!sessionActive(tok)) { logLine("fsota: bad session"); return; }
            s_fsPart = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                                ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "spiffs");
            if (!s_fsPart) { logLine("fsota: no spiffs partition"); return; }
            if (total == 0 || total > s_fsPart->size) { logLine("fsota: bad size"); return; }
            LittleFS.end();                          // unmount before raw writes
            s_fsErasedUpTo = 0;
            s_fsActive = true; s_fsWritten = 0; s_fsTotal = total;
            logLine("fsota: begin (" + String(total / 1024) + "KB into spiffs)");
        }
        if (!s_fsActive || !s_fsPart) return;
        // LAZY SECTOR ERASE: a whole-partition erase blocks async_tcp for
        // seconds (killed the connection + left the FS unmounted - field
        // bug). Instead erase each 4KB sector just before it's written,
        // keeping every individual block short enough for the stack.
        uint32_t eraseTo = (uint32_t)(((s_fsWritten + len) + 4095) & ~4095UL);
        if (eraseTo > s_fsPart->size) eraseTo = s_fsPart->size;
        if (eraseTo > s_fsErasedUpTo) {
            if (esp_partition_erase_range(s_fsPart, (int)s_fsErasedUpTo,
                                          (int)(eraseTo - s_fsErasedUpTo)) != ESP_OK) {
                logLine("fsota: erase FAILED at " + String(s_fsErasedUpTo));
                s_fsActive = false;
                return;
            }
            s_fsErasedUpTo = eraseTo;
        }
        if (esp_partition_write(s_fsPart, s_fsWritten, d, len) != ESP_OK) {
            logLine("fsota: write FAILED at " + String(s_fsWritten));
            hw::screenProgress("Update Failed", "Web UI write error", 0, 0xF800);
            s_fsActive = false;
            return;
        }
        s_fsWritten += len;
        if (s_fsTotal > 0) {
            int pct = (int)(((uint64_t)s_fsWritten * 100ULL) / (uint64_t)s_fsTotal);
            if (pct > 100) pct = 100;
            static int s_lastFsPct = -1;
            if (index == 0 || pct != s_lastFsPct) {
                s_lastFsPct = pct;
                hw::screenProgress("Web UI Update",
                                   String(s_fsWritten / 1024) + "/" + String(s_fsTotal / 1024) + " KB",
                                   pct, 0xFC03);
            }
        }
    });
    fsota->onRequest([](AsyncWebServerRequest* r) {
        bool active = s_fsActive;
        s_fsActive = false;
        logLine("fsota: end active=" + String(active ? 1 : 0) + " written=" + String(s_fsWritten));
        if (!active) { r->send(500, "text/plain", "FS update not started (auth?)"); return; }
        hw::screenProgress("Web UI Update", "Done!", 100, 0x8E0F);
        s_fsRemount = true;                          // remount from handle()
        r->send(200, "application/json", "{\"ok\":true,\"written\":" + String(s_fsWritten) + "}");
    });
    server.raw().addHandler(fsota);

    server.onNotFound(hStatic);
}

} // namespace web (main: handlers + lifecycle)
