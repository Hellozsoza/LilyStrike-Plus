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

// ---- IR Recording (requires optional external 38 kHz IR receiver on Qwiic GPIO44/43) ----
void handle();                                   // poll IR receiver in loop()
bool startRecord(uint8_t pin = PIN_IR_RECV);
void stopRecord();
bool isRecording();
String recordStatusJson();

// ---- Saved Custom / Recorded IR Buttons (SD /ir_codes.json or LittleFS fallback) ----
String savedListJson();
bool saveCode(const String& name, const String& proto, const String& codeHex,
              uint16_t bits, const String& rawCsv, uint16_t khz = 38);
bool deleteSavedCode(const String& name);
bool sendSavedCode(const String& name);

} // namespace ir
