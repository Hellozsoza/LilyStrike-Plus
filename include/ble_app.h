// ============================================================================
// ble_app.h - BLE Companion App GATT Server (Full WebUI API over BLE)
// ----------------------------------------------------------------------------
// Exposes the entire LilyStrike-Plus WebUI REST API + real-time WebSocket
// events + low-latency binary HID Live Control over NimBLE GATT Peripheral
// mode, running concurrently with ble_hid (NimBLE Central HOGP dongle mode).
//
// See docs/BLE_APP_PROTOCOL.md for UUIDs, framing, and mobile client guide.
// ============================================================================
#pragma once
#include <Arduino.h>

namespace bleapp {

// Prepare BLE companion state (BLE stays asleep until Pairing Mode is enabled).
void init();

// Enable or disable BLE Pairing Mode (wakes NimBLE & advertises when true;
// stops advertising and puts BLE back to sleep when idle & false).
void setPairingMode(bool on);
void cancelBootAutoBle(const char* reason);
bool isPairingMode();
bool isAwake();

// Non-blocking periodic housekeeping (call from loop()).
void handle();

// True when a phone companion app is currently connected over BLE.
bool isConnected();

// True when the connected phone has subscribed to the Live Events (EVT) stream.
bool isEventSubscribed();

// Number of connected BLE companion clients (0 or 1).
int clientCount();

// Push a real-time JSON event (same format as WebSocket /ws: {"e":...,"d":...})
// to the connected phone if subscribed. Thread-safe and non-blocking.
void pushEvent(const String& json);

} // namespace bleapp
