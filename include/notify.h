// ============================================================================
// notify.h - On-device Notification Sync & Timed Popup Overlay (3-10s)
// ----------------------------------------------------------------------------
// Receives notifications over REST API (/api/notify) or BLE Companion RPC,
// pops them up over whatever UI is currently displayed for 3-10 seconds based
// on text length, and cleanly restores the previous display afterward.
// ============================================================================
#pragma once
#include <Arduino.h>

namespace notify {

struct PushResult {
    bool     ok         = false;
    uint32_t id         = 0;
    uint32_t durationMs = 0;
    size_t   queued     = 0;
};

// Enqueue a notification from any task (thread-safe; rendering runs in handle()).
// durationMs == 0 auto-calculates 3000..10000 ms from (title + body) length.
PushResult push(const String& app, const String& title, const String& body,
                uint32_t durationMs = 0, bool blinkLed = true);

// Non-blocking periodic pump (call from loop()).
void handle();

// True while a notification popup is currently displayed on screen.
bool isShowing();

// Dismiss active notification popup immediately (e.g. BOOT button or API).
// Returns true if a popup was active and dismissed.
bool dismiss();

// Clear notification history and dismiss any active/queued popups.
void clearAll();

// JSON status + recent history for GET /api/notify.
String statusJson();

} // namespace notify
