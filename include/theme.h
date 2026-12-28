// ============================================================================
// theme.h - Unified Theme System (Built-in Presets + Custom Theme Builder)
// ----------------------------------------------------------------------------
// Drives both the 160x80 ST7735 screen UI and the Web UI, persisted in NVS
// and mirrored to SD /config.json so themes survive reboots & reflashes.
// ============================================================================
#pragma once
#include <Arduino.h>

namespace theme {

struct Palette {
    uint32_t bg;
    uint32_t panel;
    uint32_t text;
    uint32_t muted;
    uint32_t accent;
    uint32_t accent2;
    uint32_t ok;
    uint32_t warn;
    uint32_t err;
};

struct Palette565 {
    uint16_t bg;
    uint16_t panel;
    uint16_t text;
    uint16_t muted;
    uint16_t accent;
    uint16_t accent2;
    uint16_t ok;
    uint16_t warn;
    uint16_t err;
};

struct Config {
    char    preset[24];       // Web UI preset ("gruvbox-dark", ..., "custom")
    char    screenPreset[24]; // Screen UI preset (matches preset when sync=true)
    bool    sync;             // Keep Web UI and Screen UI in sync
    Palette custom;           // User-built custom theme palette
};

uint16_t rgb888to565(uint32_t rgb);
bool     parseHexColor(const char* hex, uint32_t& out);
String   formatHexColor(uint32_t rgb);

// Load from NVS (called from setup() after configLoad).
void init();

// Accessors
const Config&    getConfig();
Palette          resolvePreset(const char* name);
Palette          activeWebPalette();
Palette          activeScreenPalette();
const Palette565& screenColors();

// Update & persist (NVS + SD /config.json). Returns true on success.
bool applyJson(const String& body, String& errOut);
String toJson();

// Helpers for configSaveToSD / configLoadFromSD
void exportToJsonObject(void* jsonObjPtr);
void importFromJsonObject(const void* jsonObjPtr);

} // namespace theme
