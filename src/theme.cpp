// ============================================================================
// theme.cpp - Unified Theme System (Built-in Presets + Custom Theme Builder)
// ============================================================================
#include "theme.h"
#include "config.h"
#include "phys_ui.h"
#include <ArduinoJson.h>
#include <Preferences.h>

namespace theme {

namespace {

struct NamedPreset {
    const char* id;
    Palette     pal;
};

static const NamedPreset kPresets[] = {
    { "gruvbox-dark", {
        0x282828, 0x3c3836, 0xebdbb2, 0xa89984,
        0xfe8019, 0x8ec07c, 0xb8bb26, 0xfabd2f, 0xfb4934
    }},
    { "gruvbox-light", {
        0xfbf1c7, 0xebdbb2, 0x3c3836, 0x7c6f64,
        0xd65d0e, 0x427b58, 0x79740e, 0xb57614, 0xcc241d
    }},
    { "catppuccin", {
        0x1e1e2e, 0x313244, 0xcdd6f4, 0xa6adc8,
        0xcba6f7, 0x89dceb, 0xa6e3a1, 0xf9e2af, 0xf38ba8
    }},
    { "nord", {
        0x2e3440, 0x3b4252, 0xeceff4, 0x81a1c1,
        0x88c0d0, 0x8fbcbb, 0xa3be8c, 0xebcb8b, 0xbf616a
    }},
    { "dracula", {
        0x282a36, 0x44475a, 0xf8f8f2, 0x6272a4,
        0xbd93f9, 0x8be9fd, 0x50fa7b, 0xf1fa8c, 0xff5555
    }},
    { "tokyo-night", {
        0x1a1b26, 0x24283b, 0xc0caf5, 0x565f89,
        0x7aa2f7, 0x7dcfff, 0x9ece6a, 0xe0af68, 0xf7768e
    }},
    { "cyberpunk", {
        0x0d0221, 0x1a0b38, 0xf4f0ff, 0x8b7aa8,
        0xff2a85, 0x00f0ff, 0x39ff14, 0xffe600, 0xff3131
    }},
    { "matrix", {
        0x050a05, 0x0d1b0d, 0xc8ffc8, 0x4f8a4f,
        0x00ff41, 0x39ff14, 0x00e676, 0xb2ff59, 0xff5252
    }},
    { "solarized-dark", {
        0x002b36, 0x073642, 0xeee8d5, 0x839496,
        0xcb4b16, 0x2aa198, 0x859900, 0xb58900, 0xdc322f
    }},
};

static Config     s_cfg;
static Palette565 s_scr565;
static const char* kNvsNs = "theme";

static void rebuildScreen565() {
    Palette p = activeScreenPalette();
    s_scr565.bg      = rgb888to565(p.bg);
    s_scr565.panel   = rgb888to565(p.panel);
    s_scr565.text    = rgb888to565(p.text);
    s_scr565.muted   = rgb888to565(p.muted);
    s_scr565.accent  = rgb888to565(p.accent);
    s_scr565.accent2 = rgb888to565(p.accent2);
    s_scr565.ok      = rgb888to565(p.ok);
    s_scr565.warn    = rgb888to565(p.warn);
    s_scr565.err     = rgb888to565(p.err);
}

static void applyDefaults() {
    strlcpy(s_cfg.preset,       "gruvbox-dark", sizeof(s_cfg.preset));
    strlcpy(s_cfg.screenPreset, "gruvbox-dark", sizeof(s_cfg.screenPreset));
    s_cfg.sync   = true;
    s_cfg.custom = kPresets[0].pal;
}

static void saveToNvs() {
    Preferences p;
    p.begin(kNvsNs, false);
    p.putString("preset",  s_cfg.preset);
    p.putString("spreset", s_cfg.screenPreset);
    p.putBool("sync",      s_cfg.sync);
    p.putUInt("c_bg",      s_cfg.custom.bg);
    p.putUInt("c_pnl",     s_cfg.custom.panel);
    p.putUInt("c_txt",     s_cfg.custom.text);
    p.putUInt("c_mut",     s_cfg.custom.muted);
    p.putUInt("c_acc",     s_cfg.custom.accent);
    p.putUInt("c_acc2",    s_cfg.custom.accent2);
    p.putUInt("c_ok",      s_cfg.custom.ok);
    p.putUInt("c_wrn",     s_cfg.custom.warn);
    p.putUInt("c_err",     s_cfg.custom.err);
    p.end();
}

static void writePaletteJson(JsonObject obj, const Palette& pal) {
    obj["bg"]      = formatHexColor(pal.bg);
    obj["panel"]   = formatHexColor(pal.panel);
    obj["text"]    = formatHexColor(pal.text);
    obj["muted"]   = formatHexColor(pal.muted);
    obj["accent"]  = formatHexColor(pal.accent);
    obj["accent2"] = formatHexColor(pal.accent2);
    obj["ok"]      = formatHexColor(pal.ok);
    obj["warn"]    = formatHexColor(pal.warn);
    obj["err"]     = formatHexColor(pal.err);
}

static void readPaletteJson(JsonObjectConst obj, Palette& pal) {
    auto rd = [&](const char* k, uint32_t& dst) {
        if (obj[k].is<const char*>()) {
            uint32_t v = 0;
            if (parseHexColor(obj[k].as<const char*>(), v)) dst = v;
        }
    };
    rd("bg",      pal.bg);
    rd("panel",   pal.panel);
    rd("text",    pal.text);
    rd("muted",   pal.muted);
    rd("accent",  pal.accent);
    rd("accent2", pal.accent2);
    rd("ok",      pal.ok);
    rd("warn",    pal.warn);
    rd("err",     pal.err);
}

} // anonymous namespace

uint16_t rgb888to565(uint32_t rgb) {
    uint8_t r = (rgb >> 16) & 0xFF;
    uint8_t g = (rgb >> 8)  & 0xFF;
    uint8_t b =  rgb        & 0xFF;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

bool parseHexColor(const char* hex, uint32_t& out) {
    if (!hex) return false;
    if (hex[0] == '#') hex++;
    if (strlen(hex) != 6) return false;
    char* end = nullptr;
    unsigned long v = strtoul(hex, &end, 16);
    if (!end || *end != '\0') return false;
    out = (uint32_t)(v & 0xFFFFFFUL);
    return true;
}

String formatHexColor(uint32_t rgb) {
    char buf[8];
    snprintf(buf, sizeof(buf), "#%06lx", (unsigned long)(rgb & 0xFFFFFFUL));
    return String(buf);
}

void init() {
    applyDefaults();
    Preferences p;
    p.begin(kNvsNs, true);
    p.getString("preset",  s_cfg.preset,       sizeof(s_cfg.preset));
    p.getString("spreset", s_cfg.screenPreset, sizeof(s_cfg.screenPreset));
    s_cfg.sync           = p.getBool("sync",   s_cfg.sync);
    s_cfg.custom.bg      = p.getUInt("c_bg",   s_cfg.custom.bg);
    s_cfg.custom.panel   = p.getUInt("c_pnl",  s_cfg.custom.panel);
    s_cfg.custom.text    = p.getUInt("c_txt",  s_cfg.custom.text);
    s_cfg.custom.muted   = p.getUInt("c_mut",  s_cfg.custom.muted);
    s_cfg.custom.accent  = p.getUInt("c_acc",  s_cfg.custom.accent);
    s_cfg.custom.accent2 = p.getUInt("c_acc2", s_cfg.custom.accent2);
    s_cfg.custom.ok      = p.getUInt("c_ok",   s_cfg.custom.ok);
    s_cfg.custom.warn    = p.getUInt("c_wrn",  s_cfg.custom.warn);
    s_cfg.custom.err     = p.getUInt("c_err",  s_cfg.custom.err);
    p.end();
    rebuildScreen565();
}

const Config& getConfig() { return s_cfg; }

Palette resolvePreset(const char* name) {
    if (!name || !name[0]) return kPresets[0].pal;
    if (strcmp(name, "custom") == 0) return s_cfg.custom;
    if (strcmp(name, "dark") == 0)   return kPresets[0].pal;
    if (strcmp(name, "light") == 0)  return kPresets[1].pal;
    for (const auto& pr : kPresets) {
        if (strcmp(pr.id, name) == 0) return pr.pal;
    }
    return kPresets[0].pal;
}

Palette activeWebPalette() {
    return resolvePreset(s_cfg.preset);
}

Palette activeScreenPalette() {
    return resolvePreset(s_cfg.sync ? s_cfg.preset : s_cfg.screenPreset);
}

const Palette565& screenColors() {
    return s_scr565;
}

bool applyJson(const String& body, String& errOut) {
    JsonDocument doc;
    if (deserializeJson(doc, body) || !doc.is<JsonObject>()) {
        errOut = "invalid JSON";
        return false;
    }
    if (doc["sync"].is<bool>()) {
        s_cfg.sync = doc["sync"].as<bool>();
    }
    if (doc["preset"].is<const char*>()) {
        const char* pr = doc["preset"].as<const char*>();
        if (pr && pr[0]) {
            strlcpy(s_cfg.preset, pr, sizeof(s_cfg.preset));
            if (s_cfg.sync) strlcpy(s_cfg.screenPreset, pr, sizeof(s_cfg.screenPreset));
        }
    }
    if (doc["screenPreset"].is<const char*>()) {
        const char* sp = doc["screenPreset"].as<const char*>();
        if (sp && sp[0]) strlcpy(s_cfg.screenPreset, sp, sizeof(s_cfg.screenPreset));
    }
    if (doc["custom"].is<JsonObjectConst>()) {
        readPaletteJson(doc["custom"].as<JsonObjectConst>(), s_cfg.custom);
    }
    rebuildScreen565();
    saveToNvs();
    configSaveToSD();
    if (physui::isActive()) {
        physui::setPage(physui::currentPage()); // immediate redraw with new colors
    }
    logLine(String("theme: updated (web=") + s_cfg.preset + ", screen=" +
            (s_cfg.sync ? s_cfg.preset : s_cfg.screenPreset) + ")");
    return true;
}

String toJson() {
    JsonDocument doc;
    doc["preset"]       = s_cfg.preset;
    doc["screenPreset"] = s_cfg.sync ? s_cfg.preset : s_cfg.screenPreset;
    doc["sync"]         = s_cfg.sync;
    writePaletteJson(doc["custom"].to<JsonObject>(), s_cfg.custom);
    writePaletteJson(doc["web"].to<JsonObject>(), activeWebPalette());
    writePaletteJson(doc["screen"].to<JsonObject>(), activeScreenPalette());
    String out;
    serializeJson(doc, out);
    return out;
}

void exportToJsonObject(void* jsonObjPtr) {
    if (!jsonObjPtr) return;
    JsonObject& root = *reinterpret_cast<JsonObject*>(jsonObjPtr);
    JsonObject t = root["theme"].to<JsonObject>();
    t["preset"]       = s_cfg.preset;
    t["screenPreset"] = s_cfg.screenPreset;
    t["sync"]         = s_cfg.sync;
    writePaletteJson(t["custom"].to<JsonObject>(), s_cfg.custom);
}

void importFromJsonObject(const void* jsonObjPtr) {
    if (!jsonObjPtr) return;
    const JsonObjectConst& root = *reinterpret_cast<const JsonObjectConst*>(jsonObjPtr);
    if (!root["theme"].is<JsonObjectConst>()) return;
    JsonObjectConst t = root["theme"].as<JsonObjectConst>();
    if (t["sync"].is<bool>()) s_cfg.sync = t["sync"].as<bool>();
    if (t["preset"].is<const char*>())
        strlcpy(s_cfg.preset, t["preset"].as<const char*>(), sizeof(s_cfg.preset));
    if (t["screenPreset"].is<const char*>())
        strlcpy(s_cfg.screenPreset, t["screenPreset"].as<const char*>(), sizeof(s_cfg.screenPreset));
    if (t["custom"].is<JsonObjectConst>())
        readPaletteJson(t["custom"].as<JsonObjectConst>(), s_cfg.custom);
    rebuildScreen565();
    saveToNvs();
}

} // namespace theme
