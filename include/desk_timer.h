// ============================================================================
// desk_timer.h - Built-in Desk Stopwatch & Countdown Timer with LED Alarm
// ============================================================================
#pragma once
#include <Arduino.h>

namespace desktimer {

enum Mode : uint8_t { MODE_STOPWATCH = 0, MODE_COUNTDOWN = 1 };

void handle();                                   // call from loop() for countdown + LED alarm

void startStopwatch();
void startCountdown(uint32_t durationSec);
void togglePause();                              // start/resume or pause (stops alarm if ringing)
void reset();
void stopAlarm();
void setShowOnScreen(bool on);

Mode     mode();
bool     isRunning();
bool     isAlarmActive();
bool     isShowingOnScreen();
uint32_t elapsedMs();
uint32_t remainingMs();
uint32_t targetMs();
String   formattedTime();                        // e.g. "04:59.3" or "00:25:00"
String   statusJson();

} // namespace desktimer
