// ============================================================================
// ble_remote.h - BLE HID Peripheral (Wireless Keyboard + Mouse + Clicker)
// ============================================================================
#pragma once
#include <Arduino.h>

class NimBLEServer;

namespace bleremote {

void attachToServer(NimBLEServer* server);   // called when BLE server wakes
void detach();                               // called before NimBLEDevice::deinit()
bool isReady();
bool isConnected();
String statusJson();

bool sendText(const String& text);
bool sendKey(uint8_t mod, uint8_t hidUsage);
bool sendConsumer(uint16_t usage);
bool sendMouse(uint8_t buttons, int8_t dx, int8_t dy, int8_t wheel);
bool sendAction(const String& action);       // presentation clicker & media actions

} // namespace bleremote
