// ============================================================================
// ble_hid.h - BLE HID Host -> USB HID Pass-through Bridge (Bluetooth Dongle)
// ----------------------------------------------------------------------------
// Connects to BLE keyboards, BLE mice, and BLE game controllers (HOGP 0x1812)
// using NimBLE Central mode and forwards their HID input reports live to the
// host PC over USB HID (Keyboard + Mouse + Gamepad).
// ============================================================================
#pragma once
#include <Arduino.h>

namespace blehid {

enum DeviceKind : uint8_t {
    KIND_AUTO     = 0,
    KIND_KEYBOARD = 1,
    KIND_MOUSE    = 2,
    KIND_GAMEPAD  = 3
};

// Load saved paired devices from SD/LittleFS. Starts NimBLE + auto-reconnect
// automatically if at least one saved device exists; otherwise NimBLE stays
// idle until first scan/connect from the Web UI.
void init();

// Ensure shared NimBLE stack is initialized (safe to call from ble_app too).
void ensureInitialized();
// Called when NimBLE is deinitialized to enter BLE sleep.
void markDeinitialized();

// Periodic housekeeping (auto-reconnect saved devices when disconnected).
// Call from loop(). Non-blocking.
void handle();

// Start an asynchronous BLE scan (default 4 seconds).
bool startScan(uint32_t durationMs = 4000, bool showAll = false);

// Queue a connection & pairing to a BLE device (runs on background BLE task).
bool connect(const String& addr, uint8_t addrType, const String& name, DeviceKind kind = KIND_AUTO);

// Disconnect a currently connected BLE device.
bool disconnect(const String& addr);

// Disconnect, remove from saved devices list, and delete NimBLE bond.
bool forget(const String& addr);

// Update a saved/connected device's pass-through kind (auto/keyboard/mouse/gamepad).
bool setKind(const String& addr, DeviceKind kind);

// Enable/disable automatic reconnection to saved BLE devices.
void setAutoReconnect(bool enabled);

// State queries & name-or-MAC helpers (used by DuckyScript)
bool isScanning();
bool isConnecting();
int  connectedCount();
bool isConnected(const String& addrOrName);
bool connectByQuery(const String& addrOrName, DeviceKind kind = KIND_AUTO);
bool disconnectByQuery(const String& addrOrName);
bool disconnectAll();
bool forgetByQuery(const String& addrOrName);
bool setKindByQuery(const String& addrOrName, DeviceKind kind);

// JSON status for GET /api/ble/status
String statusJson();

// Helpers for converting DeviceKind <-> string
const char* kindName(DeviceKind k);
DeviceKind  parseKind(const String& s);

} // namespace blehid
