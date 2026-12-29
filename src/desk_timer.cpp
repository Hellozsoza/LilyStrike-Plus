// ============================================================================
// desk_timer.cpp - Built-in Desk Stopwatch & Countdown Timer with APA102 Alarm
// ============================================================================
#include "desk_timer.h"
#include "config.h"
#include "hw.h"
#include "notify.h"
#include "phys_ui.h"
#include <ArduinoJson.h>

namespace desktimer {

namespace {

static Mode     s_mode         = MODE_STOPWATCH;
static bool     s_running      = false;
static bool     s_alarm        = false;
static bool     s_showScreen   = false;
static bool     s_dirty        = false;
static uint32_t s_targetMs     = 5UL * 60UL * 1000UL;  // default 5 min countdown
static uint32_t s_accumMs      = 0;
static uint32_t s_startedAtMs  = 0;
static uint32_t s_lastAlarmMs  = 0;
static uint8_t  s_alarmStep    = 0;
static uint32_t s_lastDrawMs   = 0;
static String   s_lastRendered;

static const RGB kAlarmPalette[] = {
    {0xFF, 0x18, 0x18}, // Red
    {0xFF, 0x68, 0x00}, // Orange
    {0xFF, 0xD8, 0x00}, // Yellow
    {0x00, 0xF0, 0x40}, // Green
    {0x00, 0xE0, 0xC8}, // Teal
    {0x20, 0x80, 0xFF}, // Blue
    {0xB0, 0x20, 0xFF}, // Purple
    {0xFF, 0x20, 0x90}, // Pink
};

static uint32_t currentElapsedMs() {
    if (!s_running) return s_accumMs;
    return s_accumMs + (millis() - s_startedAtMs);
}

static String fmtMs(uint32_t ms) {
    uint32_t totalSec = ms / 1000UL;
    uint32_t tenths   = (ms % 1000UL) / 100UL;
    uint32_t hrs      = totalSec / 3600UL;
    uint32_t mins     = (totalSec % 3600UL) / 60UL;
    uint32_t secs     = totalSec % 60UL;
    char buf[20];
    if (hrs > 0) {
        snprintf(buf, sizeof(buf), "%02lu:%02lu:%02lu", (unsigned long)hrs, (unsigned long)mins, (unsigned long)secs);
    } else {
        snprintf(buf, sizeof(buf), "%02lu:%02lu.%lu", (unsigned long)mins, (unsigned long)secs, (unsigned long)tenths);
    }
    return String(buf);
}

} // anonymous namespace

Mode     mode()              { return s_mode; }
bool     isRunning()         { return s_running; }
bool     isAlarmActive()     { return s_alarm; }
bool     isShowingOnScreen() { return s_showScreen; }
uint32_t targetMs()          { return s_targetMs; }

uint32_t elapsedMs() {
    return currentElapsedMs();
}

uint32_t remainingMs() {
    if (s_mode != MODE_COUNTDOWN) return 0;
    uint32_t el = currentElapsedMs();
    return (el >= s_targetMs) ? 0 : (s_targetMs - el);
}

String formattedTime() {
    if (s_mode == MODE_COUNTDOWN) return fmtMs(remainingMs());
    return fmtMs(elapsedMs());
}

void stopAlarm() {
    if (!s_alarm) return;
    s_alarm = false;
    s_dirty = true;
    hw::ledOff();
    logLine("timer: alarm dismissed");
}

void startStopwatch() {
    stopAlarm();
    s_mode        = MODE_STOPWATCH;
    s_accumMs     = 0;
    s_startedAtMs = millis();
    s_running     = true;
    s_showScreen  = true;
    s_dirty       = true;
    s_lastDrawMs  = 0;
    logLine("timer: stopwatch started");
}

void startCountdown(uint32_t durationSec) {
    stopAlarm();
    if (durationSec < 1) durationSec = 60;
    if (durationSec > 86400UL) durationSec = 86400UL;
    s_mode        = MODE_COUNTDOWN;
    s_targetMs    = durationSec * 1000UL;
    s_accumMs     = 0;
    s_startedAtMs = millis();
    s_running     = true;
    s_showScreen  = true;
    s_dirty       = true;
    s_lastDrawMs  = 0;
    logLine("timer: countdown started (" + String(durationSec) + "s)");
}

void togglePause() {
    if (s_alarm) {
        stopAlarm();
        return;
    }
    if (s_running) {
        s_accumMs = currentElapsedMs();
        s_running = false;
    } else {
        if (s_mode == MODE_COUNTDOWN && s_accumMs >= s_targetMs) {
            s_accumMs = 0; // restart finished countdown
        }
        s_startedAtMs = millis();
        s_running     = true;
    }
    s_dirty      = true;
    s_lastDrawMs = 0;
}

void reset() {
    stopAlarm();
    s_running    = false;
    s_accumMs    = 0;
    s_dirty      = true;
    s_lastDrawMs = 0;
}

void setShowOnScreen(bool on) {
    s_showScreen = on;
    s_dirty      = on;
    s_lastDrawMs = 0;
}

void handle() {
    uint32_t now = millis();

    // Check countdown completion
    if (s_running && s_mode == MODE_COUNTDOWN) {
        if (currentElapsedMs() >= s_targetMs) {
            s_accumMs     = s_targetMs;
            s_running     = false;
            s_alarm       = true;
            s_alarmStep   = 0;
            s_lastAlarmMs = 0;
            s_showScreen  = true;
            s_dirty       = true;
            s_lastDrawMs  = 0;
            logLine("timer: TIME'S UP! Flashing APA102 LED alarm");
        }
    }

    // Flash & cycle APA102 colors while alarm is ringing
    if (s_alarm) {
        if (s_lastAlarmMs == 0 || (now - s_lastAlarmMs) >= 130) {
            s_lastAlarmMs = now;
            if ((s_alarmStep & 1) == 0) {
                const RGB& c = kAlarmPalette[(s_alarmStep >> 1) % (sizeof(kAlarmPalette) / sizeof(kAlarmPalette[0]))];
                hw::ledSet(c);
            } else {
                hw::ledOff();
            }
            s_alarmStep++;
        }
    }

    // Event-driven screen update: push a redraw ONLY when state changed (s_dirty)
    // or when actively running/alarming and the displayed time string actually changed.
    bool onPhysTimer = (physui::currentPage() == physui::PAGE_TIMER);
    if (s_showScreen || onPhysTimer) {
        String curDisp = s_alarm ? String("ALARM") : formattedTime();
        bool timeChanged = (s_running && curDisp != s_lastRendered && (now - s_lastDrawMs) >= 150);
        if (s_dirty || timeChanged) {
            s_dirty        = false;
            s_lastDrawMs   = now;
            s_lastRendered = curDisp;
            if (onPhysTimer) physui::requestRedraw(physui::PAGE_TIMER);
            else if (s_showScreen && !notify::isShowing()) physui::renderStandaloneTimer();
        }
    }
}

String statusJson() {
    JsonDocument doc;
    doc["mode"]        = (s_mode == MODE_COUNTDOWN) ? "countdown" : "stopwatch";
    doc["running"]     = s_running;
    doc["alarm"]       = s_alarm;
    doc["showScreen"]  = s_showScreen;
    doc["elapsedMs"]   = elapsedMs();
    doc["remainingMs"] = remainingMs();
    doc["targetSec"]   = s_targetMs / 1000UL;
    doc["formatted"]   = formattedTime();
    String out;
    serializeJson(doc, out);
    return out;
}

} // namespace desktimer
