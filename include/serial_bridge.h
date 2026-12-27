// ============================================================================
// serial_bridge.h - Transparent UART / USB-CDC Serial-to-WebSocket Bridge
// ============================================================================
#pragma once
#include <Arduino.h>

namespace serialbridge {

bool start(const String& mode, uint32_t baud, int rxPin, int txPin, String& errOut);
void stop();
bool isActive();
void handle();                                   // call from loop()
bool send(const String& data, bool addNewline);
void clearBuffer();
String statusJson(bool includeBuffer = true);

} // namespace serialbridge
