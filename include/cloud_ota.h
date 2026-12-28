#pragma once
#include <Arduino.h>

namespace cloudota {

// Register internal-DRAM-first, PSRAM-overflow allocator for mbedTLS.
void initTlsAllocator();

// Fetch manifest.json from GitHub Pages and compare against installed hashes.
// Returns JSON string for GET /api/ota/cloud/check.
String checkJson();

// Start asynchronous Cloud OTA update (downloads to SD card, verifies SHA-256,
// then flashes LittleFS and/or Firmware). target: "both" | "firmware" | "webui".
bool startUpdate(const String& target, String& errOut);

// Current async update status JSON for GET /api/ota/cloud/status.
String statusJson();

// True while a cloud update task is active.
bool isRunning();

// Asynchronous manifest check for the on-device physical UI (non-blocking).
struct CheckSummary {
    bool   checked         = false;
    bool   checking        = false;
    bool   ok              = false;
    bool   updateAvailable = false;
    bool   fwChanged       = false;
    bool   fsChanged       = false;
    String version;
    String error;
};

bool         startCheckAsync();
CheckSummary lastCheck();

} // namespace cloudota
