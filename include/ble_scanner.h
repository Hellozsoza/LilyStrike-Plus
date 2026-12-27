// ============================================================================
// ble_scanner.h - Passive BLE Advertisement Scanner & Proximity Logger
// ============================================================================
#pragma once
#include <Arduino.h>

namespace blescan {

bool start(uint32_t durationSec = 5, bool continuous = false, bool logToSd = true);
void stop();
bool isRunning();
void clearDevices();
String statusJson();
String readCsvLog(size_t maxBytes = 32768);
bool clearCsvLog();

} // namespace blescan
