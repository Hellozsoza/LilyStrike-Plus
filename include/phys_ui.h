// ============================================================================
// phys_ui.h - Multi-page ST7735 Physical UI controlled via BOOT button
// ============================================================================
#pragma once
#include <Arduino.h>

namespace physui {

enum Page : uint8_t {
    PAGE_OFF    = 0,
    PAGE_STATUS = 1,
    PAGE_TOTP   = 2,
    PAGE_BLE    = 3,
    PAGE_MEM    = 4,
    PAGE_CLOCK  = 5,
    PAGE_TIMER  = 6,
    PAGE_OTA    = 7,
    PAGE_COUNT  = 8
};

void handle();                      // call from loop() (event-driven: only redraws when requested)
void setPage(uint8_t page);         // 0 = OFF, 1..6 = pages
void releaseScreen();               // stop owning screen without toggling backlight
void requestRedraw(uint8_t page = PAGE_COUNT); // programs call this when their state changes
uint8_t currentPage();
bool isActive();
void renderStandaloneTimer();       // themed stopwatch/countdown screen (no %)

// BOOT button gesture hooks called from main.cpp
// Returns true if physical UI handled the gesture (false -> fall back to bootBtnScript)
bool onShortPress();
void onDoublePress();
void onLongPress();

String statusJson();

} // namespace physui
