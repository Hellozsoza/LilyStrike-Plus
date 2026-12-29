// ============================================================================
// hw.h - Hardware abstraction: SD, TFT, APA102 LED, BOOT button
// ============================================================================
#pragma once
#include "pins.h"
#include <Arduino.h>
#include <SD_MMC.h>
#include <Adafruit_ST7735.h>

struct RGB { uint8_t r, g, b; };

namespace hw {

// Bring up SD (4-bit SD_MMC), TFT, LED, button. Safe to call once in setup().
bool initAll();

// ---- LED (APA102) ---------------------------------------------------------
// Uses the Pololu APA102 library - proven reliable on this
// exact board, so pin mapping + timing are proven. (My hand-rolled bit-bang
// produced no visible frame updates on this hardware.)
void ledSet(const RGB& c);          // set + show
void ledOff();
void ledSetUser(bool on, const RGB& c, uint8_t brightness31); // user color + 0..31 brightness
void ledGetState(bool& on, RGB& c, uint8_t& brightness31);
void ledRestoreUser();              // restore user steady LED after temporary blink
void ledNotify(const RGB& c, uint32_t durationMs);  // non-blocking timed LED flash
void ledTick();                     // call from loop() to expire timed LED flash

// ---- Screen ---------------------------------------------------------------
void screenOn();                    // backlight on
void screenOff();                   // works even after PWM was attached
bool screenIsOn();
void applyBrightness();             // push cfg.screenBrightness live
void applyRotation();               // push cfg.screenRotation live + re-render
void setRotation(uint8_t rot);      // set 0..3, save to NVS, apply live
void flipScreen();                  // rotate 180 degrees (3<->1, 0<->2)
uint8_t screenRotation();
uint16_t screenWidth();
uint16_t screenHeight();
void screenClear();                 // fill black
void screenText(const String& t, uint16_t fg565 = 0x07E0, uint16_t bg565 = 0x0000);
bool screenHasLastText();
void screenRestoreLastText();
// Flicker-free Gruvbox progress bar + percentage (0..100) for OTA & uploads.
void screenProgress(const String& title, const String& subtitle, int pct, uint16_t barColor565 = 0xFC03);
void tftLock();
void tftUnlock();
extern Adafruit_ST7735* tft;        // raw access for future steps

// ---- Button ---------------------------------------------------------------
// Call periodically from loop(); returns true on a fresh press.
bool buttonPressed();
// Blocking wait with timeout (ms). Returns false if timed out. Used by
// WAIT_BUTTON custom command (step 2) and temp-UI re-enable.
bool buttonWait(uint32_t timeoutMs);
// True while a script's WAIT_BUTTON is actively waiting for the BOOT button.
bool buttonWaiting();
// True briefly after WAIT_BUTTON consumes a press so loop() won't double-fire.
bool buttonConsumedRecently();

// ---- SD helpers -----------------------------------------------------------
bool sdMount();                     // true if /sd is usable
uint64_t sdUsedBytes();
uint64_t sdFreeBytes();
uint64_t sdTotalBytes();
bool sdWipe();          // delete everything on SD, recreate folder structure
} // namespace hw
