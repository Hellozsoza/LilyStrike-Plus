// ============================================================================
// ir.h - Infrared TV Remote Emulator & TV-B-Gone for LILYGO T-Dongle S3 Plus
// ----------------------------------------------------------------------------
// Hardware: Onboard IR transmitter LED on GPIO7 (PIN_IR_SEND).
// Library : IRremoteESP8266 (official LILYGO T-Dongle-S3-Plus IR driver).
// ============================================================================
#pragma once
#include <Arduino.h>
#include "pins.h"

namespace ir {

// Initialize IR transmitter on PIN_IR_SEND (GPIO7). Safe to call once in setup().
void init();

// Send a standard IR protocol code (NEC, SAMSUNG, SONY, LG, RC5, RC6,
// PANASONIC, JVC, SHARP). bits=0 uses protocol default.
bool sendProtocol(const String& proto, uint64_t code, uint16_t bits = 0, uint16_t repeats = 0);

// Send raw microsecond mark/space timings at `khz` carrier frequency (default 38 kHz).
bool sendRaw(const uint16_t* timings, uint16_t len, uint16_t khz = 38);

// Send a built-in TV remote button for a brand (e.g. "samsung", "power").
bool sendTvButton(const String& brand, const String& button);

// Non-blocking universal TV Power blast (TV-B-Gone across major TV brands).
void startTvBGone();
void stopTvBGone();
bool tvBGoneRunning();
int  tvBGoneProgress();
int  tvBGoneTotal();

// JSON listing of supported brands, buttons, and TV-B-Gone status.
String brandsJson();

// ---- Saved Custom IR Buttons (SD /ir_codes.json or LittleFS fallback) ----
String savedListJson();
bool saveCode(const String& name, const String& proto, const String& codeHex,
              uint16_t bits, const String& rawCsv, uint16_t khz = 38);
bool deleteSavedCode(const String& name);
bool sendSavedCode(const String& name);

// ---- Flipper Zero .ir file parser (/ir/*.ir on Micro-SD) ----
String flipperListJson();
String flipperSignalsJson(const String& filename);
bool flipperSend(const String& filename, const String& signalName, String& errOut);
bool flipperSave(const String& filename, const String& content, String& errOut);
bool flipperDelete(const String& filename);

// ---- Unified IR Macro Executor (used by IR Macro Scheduler) ----
// Formats:
//   IR:TV:<brand>:<button>
//   IR:FLIPPER:<file.ir>:<signal>
//   IR:SAVED:<name>
//   IR:PROTO:<proto>:<hex>[:<bits>]
bool executeAction(const String& spec);

} // namespace ir
