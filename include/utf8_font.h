#pragma once
#include <Arduino.h>
#include <Adafruit_GFX.h>

namespace utf8font {

// Draw UTF-8 text (full Hungarian/Latin Unicode + full-color Noto emojis)
// auto-sized and centered inside the full tft->width() x tft->height() area.
// Caller must hold hw::tftLock().
void drawCenteredText(Adafruit_GFX* tft, const String& text,
                      uint16_t fg565, uint16_t bg565);

} // namespace utf8font
