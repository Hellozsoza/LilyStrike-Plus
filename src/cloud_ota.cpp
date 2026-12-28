// ============================================================================
// cloud_ota.cpp - One-click Cloud OTA updater (GitHub Pages -> SD -> Flash)
// ----------------------------------------------------------------------------
// Pulls manifest.json, littlefs.bin, and firmware.bin directly from
// https://hellozsoza.github.io/LilyStrike-Plus/flasher/, stages downloads to
// the Micro-SD card with full SHA-256 verification, then flashes the LittleFS
// web UI partition and/or the inactive OTA app slot cleanly.
// ============================================================================
#include "cloud_ota.h"
#include "hw.h"
#include "config.h"
#include "crypt.h"
#include "phys_ui.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <SD_MMC.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <Update.h>
#include <ArduinoJson.h>
#include <esp_partition.h>
#include <esp_ota_ops.h>
#include <esp_app_desc.h>
#include <esp_heap_caps.h>
#include <mbedtls/sha256.h>
#include <mbedtls/platform.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace cloudota {

namespace {

static constexpr const char* MANIFEST_HOST = "hellozsoza.github.io";
static constexpr const char* BASE_URL      = "https://hellozsoza.github.io/LilyStrike-Plus/flasher/";
static constexpr const char* TMP_FS_PATH   = "/ota_littlefs.bin";
static constexpr const char* TMP_FW_PATH   = "/ota_firmware.bin";

static bool s_mbedtlsAllocInit = false;
static constexpr size_t DRAM_RESERVE_BYTES = 24 * 1024; // keep headroom for WiFi/BLE/DMA

static void* dramOverflowCalloc(size_t n, size_t size) {
    if (n != 0 && size > SIZE_MAX / n) return nullptr;
    size_t total = n * size;
    void* p = nullptr;

    // Try fast internal DRAM first when enough headroom remains
    size_t freeDram = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (freeDram > total + DRAM_RESERVE_BYTES) {
        p = heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    // Overflow into PSRAM if internal DRAM was tight or allocation failed
    if (!p && psramFound()) {
        p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    // Final fallback to internal DRAM (e.g. non-PSRAM boards)
    if (!p) {
        p = heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    return p;
}

static void dramOverflowFree(void* ptr) {
    heap_caps_free(ptr);
}

static void ensureTlsPsramAllocator() {
    if (!s_mbedtlsAllocInit) {
        mbedtls_platform_set_calloc_free(dramOverflowCalloc, dramOverflowFree);
        s_mbedtlsAllocInit = true;
    }
}

static SemaphoreHandle_t s_mtx = nullptr;
static volatile bool s_running = false;
static bool   s_done      = false;
static bool   s_rebooting = false;
static int    s_progress  = 0;
static String s_stage     = "Idle";
static String s_error     = "";
static CheckSummary s_lastCheck;

static void ensureMutex() {
    if (!s_mtx) s_mtx = xSemaphoreCreateMutex();
}
static void lock()   { ensureMutex(); xSemaphoreTake(s_mtx, portMAX_DELAY); }
static void unlock() { if (s_mtx) xSemaphoreGive(s_mtx); }

static void setState(const String& stage, int prog, const String& err = "",
                     bool done = false, bool rebooting = false) {
    lock();
    s_stage     = stage;
    s_progress  = prog;
    s_error     = err;
    s_done      = done;
    s_rebooting = rebooting;
    unlock();

    // Mirror update progress on the built-in TFT (percentage + progress bar)
    if (err.length()) {
        hw::screenProgress("Update Failed", err, prog, 0xF800);
    } else if (rebooting) {
        hw::screenProgress("Cloud Update", "Rebooting...", 100, 0x8E0F);
    } else if (done) {
        hw::screenProgress("Cloud Update", stage, 100, 0x8E0F);
    } else {
        hw::screenProgress("Cloud Update", stage, prog, 0xFC03);
    }
}

struct ManifestInfo {
    bool   ok = false;
    String version;
    String fwSha;
    String fsSha;
    String appSha;    // esp_app_desc_t.app_elf_sha256 embedded in firmware.bin
    String webuiHash; // content hash embedded in /www/build_id.txt inside littlefs.bin
    String error;
};

static ManifestInfo fetchManifest() {
    ManifestInfo m;
    ensureTlsPsramAllocator();

    IPAddress resolvedIp;
    if (!WiFi.hostByName(MANIFEST_HOST, resolvedIp)) {
        m.error = "DNS lookup failed for " + String(MANIFEST_HOST) +
                  " (DNS " + WiFi.dnsIP().toString() + ")";
        return m;
    }

    WiFiClientSecure client;
    client.setInsecure();
    client.setHandshakeTimeout(15);
    HTTPClient http;
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    http.setConnectTimeout(15000);
    http.setTimeout(15000);
    http.useHTTP10(true);
    // Add cache-buster query so CDN/proxies always return fresh manifest.json
    String url = String(BASE_URL) + "manifest.json?t=" + String(millis());
    if (!http.begin(client, url)) {
        m.error = "HTTPS init failed";
        return m;
    }
    int code = http.GET();
    if (code != 200) {
        char tlsBuf[96] = {0};
        int tlsErr = client.lastError(tlsBuf, sizeof(tlsBuf) - 1);
        String detail = "Manifest HTTP " + String(code);
        if (code < 0) detail += " (" + http.errorToString(code) + ")";
        if (tlsErr != 0) {
            detail += " | TLS " + String(tlsErr);
            if (tlsBuf[0]) detail += ": " + String(tlsBuf);
        }
        detail += " [heap=" + String(ESP.getFreeHeap() / 1024) + "KB]";
        m.error = detail;
        http.end();
        return m;
    }
    String body = http.getString();
    http.end();

    JsonDocument doc;
    if (deserializeJson(doc, body) != DeserializationError::Ok) {
        m.error = "Invalid manifest.json";
        return m;
    }
    m.version   = doc["version"] | "";
    m.appSha    = doc["appSha256"] | "";
    m.webuiHash = doc["webuiHash"] | "";
    JsonArray parts = doc["builds"][0]["parts"];
    for (JsonObject p : parts) {
        String path = p["path"] | "";
        String sha  = p["sha256"] | "";
        if (path == "firmware.bin") m.fwSha = sha;
        else if (path == "littlefs.bin") m.fsSha = sha;
    }
    if (!m.fwSha.length() || !m.fsSha.length()) {
        m.error = "Manifest missing firmware/littlefs hashes";
        return m;
    }
    m.ok = true;
    return m;
}

struct CheckTaskCtx {
    ManifestInfo      result;
    SemaphoreHandle_t doneSem;
};

static void fetchManifestWorker(void* arg) {
    auto* ctx = (CheckTaskCtx*)arg;
    ctx->result = fetchManifest();
    xSemaphoreGive(ctx->doneSem);
    vTaskDelete(nullptr);
}

static ManifestInfo fetchManifestSafe() {
    auto* ctx = new CheckTaskCtx();
    ctx->doneSem = xSemaphoreCreateBinary();
    BaseType_t ok = pdFAIL;
    if (ctx->doneSem) {
        ok = xTaskCreatePinnedToCore(fetchManifestWorker, "ota_chk", 8192, ctx, 1, nullptr, 0);
        if (ok != pdPASS && psramFound()) {
            // ota_chk only does HTTPS/JSON (no SPI flash writes), so a PSRAM stack is safe
            ok = xTaskCreatePinnedToCoreWithCaps(
                fetchManifestWorker, "ota_chk", 8192, ctx, 1, nullptr, 0,
                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        }
    }
    if (ok != pdPASS) {
        if (ctx->doneSem) vSemaphoreDelete(ctx->doneSem);
        delete ctx;
        return fetchManifest();
    }
    ManifestInfo out;
    if (xSemaphoreTake(ctx->doneSem, pdMS_TO_TICKS(22000)) == pdTRUE) {
        out = ctx->result;
        vSemaphoreDelete(ctx->doneSem);
        delete ctx;
    } else {
        out.error = "Manifest check timed out";
        // Do not delete ctx while worker could still touch it; leak only on hard timeout
    }
    return out;
}

static String shaToHex(const uint8_t digest[32]) {
    static const char HEXC[] = "0123456789abcdef";
    char out[65];
    for (int i = 0; i < 32; i++) {
        out[i * 2]     = HEXC[digest[i] >> 4];
        out[i * 2 + 1] = HEXC[digest[i] & 0x0F];
    }
    out[64] = '\0';
    return String(out);
}

static bool downloadToSd(const String& filename, const char* sdPath,
                         const String& expectedSha, const String& label,
                         String& errOut) {
    setState("Downloading " + label + "...", 0);
    if (SD_MMC.exists(sdPath)) SD_MMC.remove(sdPath);
    ensureTlsPsramAllocator();

    WiFiClientSecure client;
    client.setInsecure();
    client.setHandshakeTimeout(15);
    HTTPClient http;
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    http.setConnectTimeout(15000);
    http.setTimeout(25000);
    http.useHTTP10(true);
    String url = String(BASE_URL) + filename + "?t=" + String(millis());
    if (!http.begin(client, url)) {
        errOut = "HTTPS begin failed for " + filename;
        return false;
    }
    int code = http.GET();
    if (code != 200) {
        char tlsBuf[96] = {0};
        int tlsErr = client.lastError(tlsBuf, sizeof(tlsBuf) - 1);
        errOut = filename + " HTTP " + String(code);
        if (code < 0) errOut += " (" + http.errorToString(code) + ")";
        if (tlsErr != 0) {
            errOut += " | TLS " + String(tlsErr);
            if (tlsBuf[0]) errOut += ": " + String(tlsBuf);
        }
        http.end();
        return false;
    }
    int total = http.getSize();
    if (total <= 0) {
        errOut = "Invalid Content-Length for " + filename;
        http.end();
        return false;
    }

    File f = SD_MMC.open(sdPath, FILE_WRITE);
    if (!f) {
        errOut = "Cannot open " + String(sdPath) + " on SD card";
        http.end();
        return false;
    }

    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);

    WiFiClient* stream = http.getStreamPtr();
    constexpr size_t BUF_SZ = 4096;
    uint8_t* buf = (uint8_t*)malloc(BUF_SZ);
    if (!buf) {
        errOut = "Out of memory allocating download buffer";
        f.close();
        SD_MMC.remove(sdPath);
        mbedtls_sha256_free(&sha);
        http.end();
        return false;
    }
    int downloaded = 0;
    int lastPct = -1;
    uint32_t lastData = millis();
    int eofRetries = 0;

    while (downloaded < total) {
        int remaining = total - downloaded;
        int toRead = remaining > (int)BUF_SZ ? (int)BUF_SZ : remaining;
        // Call read() directly on NetworkClientSecure: available() can return 0
        // even when encrypted TLS record bytes are waiting on the socket.
        int got = stream->read(buf, (size_t)toRead);
        if (got > 0) {
            eofRetries = 0;
            size_t wr = f.write(buf, (size_t)got);
            if (wr != (size_t)got) {
                errOut = "SD write error (card full?)";
                free(buf);
                f.close();
                SD_MMC.remove(sdPath);
                mbedtls_sha256_free(&sha);
                http.end();
                return false;
            }
            mbedtls_sha256_update(&sha, buf, (size_t)got);
            downloaded += got;
            lastData = millis();
            int pct = (int)((int64_t)downloaded * 100 / total);
            if (pct != lastPct) {
                lastPct = pct;
                setState("Downloading " + label + " (" + String(downloaded / 1024) + " / " +
                         String(total / 1024) + " KB)", pct);
            }
        } else {
            if (!http.connected() && !stream->available()) {
                if (++eofRetries > 20) break;
            }
            if (millis() - lastData > 25000) {
                errOut = "Download timed out for " + filename;
                free(buf);
                f.close();
                SD_MMC.remove(sdPath);
                mbedtls_sha256_free(&sha);
                http.end();
                return false;
            }
            delay(5);
        }
    }

    free(buf);
    f.flush();
    f.close();
    http.end();

    uint8_t digest[32];
    mbedtls_sha256_finish(&sha, digest);
    mbedtls_sha256_free(&sha);

    if (downloaded != total) {
        SD_MMC.remove(sdPath);
        errOut = "Incomplete download for " + filename + " (" + String(downloaded) + "/" + String(total) + ")";
        return false;
    }

    String actualSha = shaToHex(digest);
    if (expectedSha.length() && !actualSha.equalsIgnoreCase(expectedSha)) {
        SD_MMC.remove(sdPath);
        errOut = "SHA-256 mismatch for " + filename;
        return false;
    }

    logLine("cloudota: downloaded & verified " + filename + " (" + String(total / 1024) + " KB)");
    return true;
}

static bool flashLittleFsFromSd(const char* sdPath, String& errOut) {
    setState("Flashing Web UI...", 0);
    const esp_partition_t* part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "spiffs");
    if (!part) {
        errOut = "LittleFS partition not found";
        return false;
    }
    File f = SD_MMC.open(sdPath, FILE_READ);
    if (!f) {
        errOut = "Cannot open staged LittleFS image";
        return false;
    }
    size_t total = f.size();
    if (total == 0 || total > part->size) {
        f.close();
        errOut = "Staged LittleFS image size invalid";
        return false;
    }

    LittleFS.end();
    constexpr size_t BUF_SZ = 4096;
    uint8_t* buf = (uint8_t*)malloc(BUF_SZ);
    if (!buf) {
        f.close();
        LittleFS.begin(true);
        errOut = "Out of memory allocating Web UI flash buffer";
        return false;
    }
    size_t written = 0;
    uint32_t erasedUpTo = 0;
    int lastPct = -1;

    while (written < total) {
        size_t toRead = (total - written > BUF_SZ) ? BUF_SZ : (total - written);
        size_t got = f.read(buf, toRead);
        if (got == 0) {
            free(buf);
            f.close();
            LittleFS.begin(true);
            errOut = "SD read failed while flashing Web UI";
            return false;
        }
        uint32_t eraseTo = (uint32_t)(((written + got) + 4095) & ~4095UL);
        if (eraseTo > part->size) eraseTo = part->size;
        if (eraseTo > erasedUpTo) {
            if (esp_partition_erase_range(part, (int)erasedUpTo, (int)(eraseTo - erasedUpTo)) != ESP_OK) {
                free(buf);
                f.close();
                LittleFS.begin(true);
                errOut = "Flash erase failed for Web UI";
                return false;
            }
            erasedUpTo = eraseTo;
        }
        if (esp_partition_write(part, written, buf, got) != ESP_OK) {
            free(buf);
            f.close();
            LittleFS.begin(true);
            errOut = "Flash write failed for Web UI";
            return false;
        }
        written += got;
        int pct = (int)((int64_t)written * 100 / total);
        if (pct != lastPct) {
            lastPct = pct;
            setState("Flashing Web UI (" + String(pct) + "%)", pct);
        }
        delay(1);
    }

    free(buf);
    f.close();
    LittleFS.begin(true);
    SD_MMC.remove(sdPath);
    logLine("cloudota: LittleFS flashed (" + String(written / 1024) + " KB)");
    return true;
}

static bool flashFirmwareFromSd(const char* sdPath, String& errOut) {
    setState("Flashing Firmware...", 0);
    File f = SD_MMC.open(sdPath, FILE_READ);
    if (!f) {
        errOut = "Cannot open staged firmware image";
        return false;
    }
    size_t total = f.size();
    if (total == 0) {
        f.close();
        errOut = "Staged firmware image is empty";
        return false;
    }
    if (!Update.begin(total, U_FLASH)) {
        f.close();
        errOut = "Update.begin failed: " + String(Update.errorString());
        return false;
    }

    constexpr size_t BUF_SZ = 4096;
    uint8_t* buf = (uint8_t*)malloc(BUF_SZ);
    if (!buf) {
        Update.abort();
        f.close();
        errOut = "Out of memory allocating Firmware flash buffer";
        return false;
    }
    size_t written = 0;
    int lastPct = -1;
    while (written < total) {
        size_t toRead = (total - written > BUF_SZ) ? BUF_SZ : (total - written);
        size_t got = f.read(buf, toRead);
        if (got == 0) {
            free(buf);
            Update.abort();
            f.close();
            errOut = "SD read failed while flashing Firmware";
            return false;
        }
        if (Update.write(buf, got) != got) {
            free(buf);
            Update.abort();
            f.close();
            errOut = "Update.write failed: " + String(Update.errorString());
            return false;
        }
        written += got;
        int pct = (int)((int64_t)written * 100 / total);
        if (pct != lastPct) {
            lastPct = pct;
            setState("Flashing Firmware (" + String(pct) + "%)", pct);
        }
        delay(1);
    }
    free(buf);
    f.close();

    if (!Update.end(true)) {
        errOut = "Update.end failed: " + String(Update.errorString());
        return false;
    }
    SD_MMC.remove(sdPath);
    logLine("cloudota: firmware flashed (" + String(written / 1024) + " KB)");
    return true;
}

static bool psramStagingAvailable() {
    return psramFound() &&
           heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) >= (3800UL * 1024UL);
}

static bool downloadToPsram(const String& filename, const String& expectedSha,
                            const String& label, uint8_t*& outBuf, size_t& outSize,
                            String& errOut) {
    outBuf = nullptr;
    outSize = 0;
    setState("Downloading " + label + " (PSRAM)...", 0);
    ensureTlsPsramAllocator();

    WiFiClientSecure client;
    client.setInsecure();
    client.setHandshakeTimeout(15);
    HTTPClient http;
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    http.setConnectTimeout(15000);
    http.setTimeout(25000);
    http.useHTTP10(true);
    String url = String(BASE_URL) + filename + "?t=" + String(millis());
    if (!http.begin(client, url)) {
        errOut = "HTTPS begin failed for " + filename;
        return false;
    }
    int code = http.GET();
    if (code != 200) {
        char tlsBuf[96] = {0};
        int tlsErr = client.lastError(tlsBuf, sizeof(tlsBuf) - 1);
        errOut = filename + " HTTP " + String(code);
        if (code < 0) errOut += " (" + http.errorToString(code) + ")";
        if (tlsErr != 0) {
            errOut += " | TLS " + String(tlsErr);
            if (tlsBuf[0]) errOut += ": " + String(tlsBuf);
        }
        http.end();
        return false;
    }
    int total = http.getSize();
    if (total <= 0) {
        errOut = "Invalid Content-Length for " + filename;
        http.end();
        return false;
    }

    uint8_t* psBuf = (uint8_t*)heap_caps_malloc((size_t)total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!psBuf) {
        errOut = "Not enough PSRAM for " + filename + " (" + String(total / 1024) + " KB)";
        http.end();
        return false;
    }

    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);

    WiFiClient* stream = http.getStreamPtr();
    int downloaded = 0;
    int lastPct = -1;
    uint32_t lastData = millis();
    int eofRetries = 0;

    while (downloaded < total) {
        int remaining = total - downloaded;
        int toRead = remaining > 4096 ? 4096 : remaining;
        int got = stream->read(psBuf + downloaded, (size_t)toRead);
        if (got > 0) {
            eofRetries = 0;
            mbedtls_sha256_update(&sha, psBuf + downloaded, (size_t)got);
            downloaded += got;
            lastData = millis();
            int pct = (int)((int64_t)downloaded * 100 / total);
            if (pct != lastPct) {
                lastPct = pct;
                setState("Downloading " + label + " (" + String(downloaded / 1024) + " / " +
                         String(total / 1024) + " KB)", pct);
            }
        } else {
            if (!http.connected() && !stream->available()) {
                if (++eofRetries > 20) break;
            }
            if (millis() - lastData > 25000) {
                errOut = "Download timed out for " + filename;
                heap_caps_free(psBuf);
                mbedtls_sha256_free(&sha);
                http.end();
                return false;
            }
            delay(5);
        }
    }

    http.end();

    uint8_t digest[32];
    mbedtls_sha256_finish(&sha, digest);
    mbedtls_sha256_free(&sha);

    if (downloaded != total) {
        heap_caps_free(psBuf);
        errOut = "Incomplete download for " + filename + " (" + String(downloaded) + "/" + String(total) + ")";
        return false;
    }

    String actualSha = shaToHex(digest);
    if (expectedSha.length() && !actualSha.equalsIgnoreCase(expectedSha)) {
        heap_caps_free(psBuf);
        errOut = "SHA-256 mismatch for " + filename;
        return false;
    }

    outBuf = psBuf;
    outSize = (size_t)total;
    logLine("cloudota: downloaded & verified " + filename + " in PSRAM (" + String(total / 1024) + " KB)");
    return true;
}

static bool flashLittleFsFromMem(const uint8_t* data, size_t total, String& errOut) {
    setState("Flashing Web UI...", 0);
    const esp_partition_t* part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "spiffs");
    if (!part) {
        errOut = "LittleFS partition not found";
        return false;
    }
    if (total == 0 || total > part->size) {
        errOut = "Staged LittleFS image size invalid";
        return false;
    }

    // Use a 4 KB internal DRAM bounce buffer so SPI flash writes never read PSRAM while cache is disabled
    constexpr size_t BUF_SZ = 4096;
    uint8_t* dramBuf = (uint8_t*)heap_caps_malloc(BUF_SZ, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!dramBuf) dramBuf = (uint8_t*)malloc(BUF_SZ);
    if (!dramBuf) {
        errOut = "Out of memory allocating flash bounce buffer";
        return false;
    }

    LittleFS.end();
    size_t written = 0;
    uint32_t erasedUpTo = 0;
    int lastPct = -1;

    while (written < total) {
        size_t chunk = (total - written > BUF_SZ) ? BUF_SZ : (total - written);
        memcpy(dramBuf, data + written, chunk);

        uint32_t eraseTo = (uint32_t)(((written + chunk) + 4095) & ~4095UL);
        if (eraseTo > part->size) eraseTo = part->size;
        if (eraseTo > erasedUpTo) {
            if (esp_partition_erase_range(part, (int)erasedUpTo, (int)(eraseTo - erasedUpTo)) != ESP_OK) {
                free(dramBuf);
                LittleFS.begin(true);
                errOut = "Flash erase failed for Web UI";
                return false;
            }
            erasedUpTo = eraseTo;
        }
        if (esp_partition_write(part, written, dramBuf, chunk) != ESP_OK) {
            free(dramBuf);
            LittleFS.begin(true);
            errOut = "Flash write failed for Web UI";
            return false;
        }
        written += chunk;
        int pct = (int)((int64_t)written * 100 / total);
        if (pct != lastPct) {
            lastPct = pct;
            setState("Flashing Web UI (" + String(pct) + "%)", pct);
        }
        delay(1);
    }

    free(dramBuf);
    LittleFS.begin(true);
    logLine("cloudota: LittleFS flashed from PSRAM (" + String(written / 1024) + " KB)");
    return true;
}

static bool flashFirmwareFromMem(const uint8_t* data, size_t total, String& errOut) {
    setState("Flashing Firmware...", 0);
    if (total == 0) {
        errOut = "Staged firmware image is empty";
        return false;
    }
    if (!Update.begin(total, U_FLASH)) {
        errOut = "Update.begin failed: " + String(Update.errorString());
        return false;
    }

    constexpr size_t BUF_SZ = 4096;
    uint8_t* dramBuf = (uint8_t*)heap_caps_malloc(BUF_SZ, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!dramBuf) dramBuf = (uint8_t*)malloc(BUF_SZ);
    if (!dramBuf) {
        Update.abort();
        errOut = "Out of memory allocating flash bounce buffer";
        return false;
    }

    size_t written = 0;
    int lastPct = -1;
    while (written < total) {
        size_t chunk = (total - written > BUF_SZ) ? BUF_SZ : (total - written);
        memcpy(dramBuf, data + written, chunk);
        if (Update.write(dramBuf, chunk) != chunk) {
            free(dramBuf);
            Update.abort();
            errOut = "Update.write failed: " + String(Update.errorString());
            return false;
        }
        written += chunk;
        int pct = (int)((int64_t)written * 100 / total);
        if (pct != lastPct) {
            lastPct = pct;
            setState("Flashing Firmware (" + String(pct) + "%)", pct);
        }
        delay(1);
    }
    free(dramBuf);

    if (!Update.end(true)) {
        errOut = "Update.end failed: " + String(Update.errorString());
        return false;
    }
    logLine("cloudota: firmware flashed from PSRAM (" + String(written / 1024) + " KB)");
    return true;
}

struct TaskArgs {
    String target;
};

static void updateTask(void* arg) {
    TaskArgs* ta = (TaskArgs*)arg;
    String target = ta->target;
    delete ta;

    bool doFs = (target == "both" || target == "webui");
    bool doFw = (target == "both" || target == "firmware");

    setState("Fetching latest manifest...", 0);
    ManifestInfo m = fetchManifest();
    if (!m.ok) {
        logLine("cloudota: " + m.error);
        setState("Failed", 0, m.error);
        s_running = false;
        vTaskDelete(nullptr);
        return;
    }

    String err;
    Preferences p;
    bool usePsram = psramStagingAvailable();

    if (usePsram) {
        // Stage and flash sequentially in PSRAM (peak ~3.6 MB, no SD card required)
        if (doFs) {
            uint8_t* fsBuf = nullptr; size_t fsSize = 0;
            if (!downloadToPsram("littlefs.bin", m.fsSha, "Web UI", fsBuf, fsSize, err)) {
                logLine("cloudota: " + err);
                setState("Failed", 0, err);
                s_running = false;
                vTaskDelete(nullptr);
                return;
            }
            bool ok = flashLittleFsFromMem(fsBuf, fsSize, err);
            heap_caps_free(fsBuf);
            if (!ok) {
                logLine("cloudota: " + err);
                setState("Failed", 0, err);
                s_running = false;
                vTaskDelete(nullptr);
                return;
            }
            p.begin("cloudota", false);
            p.putString("fsSha", m.fsSha);
            p.end();
        }
        if (doFw) {
            uint8_t* fwBuf = nullptr; size_t fwSize = 0;
            if (!downloadToPsram("firmware.bin", m.fwSha, "Firmware", fwBuf, fwSize, err)) {
                logLine("cloudota: " + err);
                setState("Failed", 0, err);
                s_running = false;
                vTaskDelete(nullptr);
                return;
            }
            bool ok = flashFirmwareFromMem(fwBuf, fwSize, err);
            heap_caps_free(fwBuf);
            if (!ok) {
                logLine("cloudota: " + err);
                setState("Failed", 0, err);
                s_running = false;
                vTaskDelete(nullptr);
                return;
            }
            p.begin("cloudota", false);
            p.putString("fwSha", m.fwSha);
            p.end();
            setState("Update complete — rebooting...", 100, "", true, true);
            s_running = false;
            delay(1800);
            ESP.restart();
        } else {
            setState("Web UI updated!", 100, "", true, false);
            s_running = false;
        }
        vTaskDelete(nullptr);
        return;
    }

    // Fallback: stage on Micro-SD card (for boards without PSRAM)
    if (doFs) {
        if (!downloadToSd("littlefs.bin", TMP_FS_PATH, m.fsSha, "Web UI", err)) {
            logLine("cloudota: " + err);
            setState("Failed", 0, err);
            s_running = false;
            vTaskDelete(nullptr);
            return;
        }
    }
    if (doFw) {
        if (!downloadToSd("firmware.bin", TMP_FW_PATH, m.fwSha, "Firmware", err)) {
            if (doFs && SD_MMC.exists(TMP_FS_PATH)) SD_MMC.remove(TMP_FS_PATH);
            logLine("cloudota: " + err);
            setState("Failed", 0, err);
            s_running = false;
            vTaskDelete(nullptr);
            return;
        }
    }

    if (doFs) {
        if (!flashLittleFsFromSd(TMP_FS_PATH, err)) {
            if (doFw && SD_MMC.exists(TMP_FW_PATH)) SD_MMC.remove(TMP_FW_PATH);
            logLine("cloudota: " + err);
            setState("Failed", 0, err);
            s_running = false;
            vTaskDelete(nullptr);
            return;
        }
        p.begin("cloudota", false);
        p.putString("fsSha", m.fsSha);
        p.end();
    }

    if (doFw) {
        if (!flashFirmwareFromSd(TMP_FW_PATH, err)) {
            logLine("cloudota: " + err);
            setState("Failed", 0, err);
            s_running = false;
            vTaskDelete(nullptr);
            return;
        }
        p.begin("cloudota", false);
        p.putString("fwSha", m.fwSha);
        p.end();
        setState("Update complete — rebooting...", 100, "", true, true);
        s_running = false;
        delay(1800);
        ESP.restart();
    } else {
        setState("Web UI updated!", 100, "", true, false);
        s_running = false;
    }

    vTaskDelete(nullptr);
}

} // anonymous namespace

void initTlsAllocator() {
    ensureTlsPsramAllocator();
}

static String runningAppSha256() {
    const esp_app_desc_t* desc = esp_app_get_description();
    if (!desc) return "";
    return shaToHex(desc->app_elf_sha256);
}

static String installedWebUiHash() {
    if (!LittleFS.exists("/www/build_id.txt")) return "";
    File f = LittleFS.open("/www/build_id.txt", "r");
    if (!f) return "";
    String s = f.readString();
    f.close();
    s.trim();
    return s;
}

String checkJson() {
    JsonDocument doc;
    if (WiFi.status() != WL_CONNECTED) {
        doc["ok"] = false;
        doc["error"] = "Connect to a WiFi network with internet access first";
        String out; serializeJson(doc, out); return out;
    }

    ManifestInfo m = fetchManifestSafe();
    if (!m.ok) {
        doc["ok"] = false;
        doc["error"] = m.error;
        String out; serializeJson(doc, out); return out;
    }

    Preferences p;
    p.begin("cloudota", true);
    String nvsFw = p.getString("fwSha", "");
    String nvsFs = p.getString("fsSha", "");
    p.end();

    String runAppSha  = runningAppSha256();
    String instUiHash = installedWebUiHash();

    // Compare actual embedded running firmware ELF SHA-256 against manifest appSha256
    // (works regardless of whether firmware was flashed manually, via Web Flasher, or via Cloud OTA).
    bool fwChanged = true;
    if (m.appSha.length() && runAppSha.length()) {
        fwChanged = !runAppSha.equalsIgnoreCase(m.appSha);
    } else {
        fwChanged = !nvsFw.equalsIgnoreCase(m.fwSha);
    }

    // Compare actual installed /www/build_id.txt against manifest webuiHash
    // (falls back to NVS fsSha only on older LittleFS images without build_id.txt).
    bool fsChanged = true;
    if (m.webuiHash.length() && instUiHash.length()) {
        fsChanged = !instUiHash.equalsIgnoreCase(m.webuiHash);
    } else if (nvsFs.length()) {
        fsChanged = !nvsFs.equalsIgnoreCase(m.fsSha);
    }

    doc["ok"]              = true;
    doc["version"]         = m.version;
    doc["fwSha"]           = m.fwSha.substring(0, 12);
    doc["fsSha"]           = m.fsSha.substring(0, 12);
    doc["installedFwSha"]  = runAppSha.length() ? runAppSha.substring(0, 12) : (nvsFw.length() ? nvsFw.substring(0, 12) : "");
    doc["installedFsSha"]  = instUiHash.length() ? instUiHash.substring(0, 12) : (nvsFs.length() ? nvsFs.substring(0, 12) : "");
    doc["fwChanged"]       = fwChanged;
    doc["fsChanged"]       = fsChanged;
    doc["updateAvailable"] = (fwChanged || fsChanged);
    doc["sdReady"]         = (psramStagingAvailable() || hw::sdMount());
    doc["psramStaging"]    = psramStagingAvailable();

    lock();
    s_lastCheck.checked         = true;
    s_lastCheck.checking        = false;
    s_lastCheck.ok              = true;
    s_lastCheck.updateAvailable = (fwChanged || fsChanged);
    s_lastCheck.fwChanged       = fwChanged;
    s_lastCheck.fsChanged       = fsChanged;
    s_lastCheck.version         = m.version;
    s_lastCheck.error           = "";
    unlock();
    physui::requestRedraw(physui::PAGE_OTA);

    String out;
    serializeJson(doc, out);
    return out;
}

static void checkTask(void*) {
    if (WiFi.status() != WL_CONNECTED) {
        lock();
        s_lastCheck.checked         = true;
        s_lastCheck.checking        = false;
        s_lastCheck.ok              = false;
        s_lastCheck.updateAvailable = false;
        s_lastCheck.error           = "WiFi offline";
        unlock();
        physui::requestRedraw(physui::PAGE_OTA);
        vTaskDelete(nullptr);
        return;
    }

    ManifestInfo m = fetchManifestSafe();
    if (!m.ok) {
        lock();
        s_lastCheck.checked         = true;
        s_lastCheck.checking        = false;
        s_lastCheck.ok              = false;
        s_lastCheck.updateAvailable = false;
        s_lastCheck.error           = m.error.length() ? m.error : "Manifest fetch failed";
        unlock();
        physui::requestRedraw(physui::PAGE_OTA);
        vTaskDelete(nullptr);
        return;
    }

    Preferences p;
    p.begin("cloudota", true);
    String nvsFw = p.getString("fwSha", "");
    String nvsFs = p.getString("fsSha", "");
    p.end();

    String runAppSha  = runningAppSha256();
    String instUiHash = installedWebUiHash();

    bool fwChanged = true;
    if (m.appSha.length() && runAppSha.length()) {
        fwChanged = !runAppSha.equalsIgnoreCase(m.appSha);
    } else {
        fwChanged = !nvsFw.equalsIgnoreCase(m.fwSha);
    }

    bool fsChanged = true;
    if (m.webuiHash.length() && instUiHash.length()) {
        fsChanged = !instUiHash.equalsIgnoreCase(m.webuiHash);
    } else if (nvsFs.length()) {
        fsChanged = !nvsFs.equalsIgnoreCase(m.fsSha);
    }

    lock();
    s_lastCheck.checked         = true;
    s_lastCheck.checking        = false;
    s_lastCheck.ok              = true;
    s_lastCheck.fwChanged       = fwChanged;
    s_lastCheck.fsChanged       = fsChanged;
    s_lastCheck.updateAvailable = (fwChanged || fsChanged);
    s_lastCheck.version         = m.version;
    s_lastCheck.error           = "";
    unlock();

    physui::requestRedraw(physui::PAGE_OTA);
    vTaskDelete(nullptr);
}

bool startCheckAsync() {
    if (s_running) return false;
    lock();
    if (s_lastCheck.checking) { unlock(); return false; }
    s_lastCheck.checking = true;
    s_lastCheck.error    = "";
    unlock();
    physui::requestRedraw(physui::PAGE_OTA);

    // Task stack MUST stay in internal DRAM because checkTask accesses NVS/LittleFS
    // (SPI flash ops disable PSRAM cache); TLS/HTTP heap buffers overflow to PSRAM.
    BaseType_t ok = xTaskCreatePinnedToCore(checkTask, "ota_chk", 8192, nullptr, 1, nullptr, 0);
    if (ok != pdPASS) {
        ok = xTaskCreatePinnedToCore(checkTask, "ota_chk", 6144, nullptr, 1, nullptr, 0);
    }
    if (ok != pdPASS) {
        lock();
        s_lastCheck.checking = false;
        s_lastCheck.checked  = true;
        s_lastCheck.ok       = false;
        s_lastCheck.error    = "Out of memory";
        unlock();
        physui::requestRedraw(physui::PAGE_OTA);
        return false;
    }
    return true;
}

CheckSummary lastCheck() {
    lock();
    CheckSummary copy = s_lastCheck;
    unlock();
    return copy;
}

bool startUpdate(const String& target, String& errOut) {
    if (s_running) {
        errOut = "Cloud update already in progress";
        return false;
    }
    if (WiFi.status() != WL_CONNECTED) {
        errOut = "Connect to a WiFi network with internet access first";
        return false;
    }
    if (!psramStagingAvailable() && !hw::sdMount()) {
        errOut = "PSRAM or Micro-SD card required to stage cloud update safely";
        return false;
    }
    String t = target;
    t.toLowerCase();
    if (t != "both" && t != "firmware" && t != "webui") t = "both";

    s_running = true;
    physui::releaseScreen();
    setState("Starting cloud update...", 0);
    auto* args = new TaskArgs{t};
    BaseType_t ok = xTaskCreatePinnedToCore(updateTask, "cloud_ota", 8192, args, 1, nullptr, 0);
    if (ok != pdPASS) {
        ok = xTaskCreatePinnedToCore(updateTask, "cloud_ota", 6144, args, 1, nullptr, 0);
    }
    if (ok != pdPASS) {
        delete args;
        s_running = false;
        size_t freeDram = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        size_t maxBlk   = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        errOut = "Failed to start update task (DRAM free=" + String(freeDram / 1024) +
                 "KB, maxBlk=" + String(maxBlk / 1024) + "KB)";
        return false;
    }
    return true;
}

String statusJson() {
    JsonDocument doc;
    lock();
    doc["running"]   = (bool)s_running;
    doc["done"]      = s_done;
    doc["rebooting"] = s_rebooting;
    doc["stage"]     = s_stage;
    doc["progress"]  = s_progress;
    doc["error"]     = s_error;
    unlock();
    String out;
    serializeJson(doc, out);
    return out;
}

bool isRunning() { return (bool)s_running; }

} // namespace cloudota
