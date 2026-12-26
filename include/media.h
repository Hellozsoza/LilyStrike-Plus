// ============================================================================
// media.h - PNG, JPG, and animated GIF display engine for ST7735 (160x80)
// ----------------------------------------------------------------------------
// Supports files stored on Micro-SD (/media/ or any SD path) and falls back
// to LittleFS (/media/) when no SD card is inserted (prefixed with "lfs:" or
// automatically searched in /media/).
// Uses PSRAM when available (T-Dongle S3 Plus has 8MB OPI PSRAM).
// ============================================================================
#pragma once
#include <Arduino.h>

namespace media {

// Ensure /media directories exist on SD (if mounted) and LittleFS.
void init();

// Display a PNG, JPG, or GIF file on the built-in ST7735 screen.
// Automatically turns on the screen, adapts to current rotation (160x80 or 80x160),
// and starts a background playback task for animated GIFs.
bool showFile(const String& path);

// Stop any running animated GIF task (does not clear currentPath so rotation
// can re-render if needed).
void stop();

// Stop playback AND clear currentPath (called on screenClear / screenText).
void clearCurrent();

// Called by hw::applyRotation() to re-render the current image/GIF in the new orientation.
void onRotationChanged();

// Playback state queries.
bool isPlaying();
String currentPath();
String lastError();

// True if filename ends with .png, .jpg, .jpeg, or .gif (case-insensitive).
bool isImageFile(const String& name);

// JSON listing of stored media files + current playback & screen state.
String listJson();

// Remove a media file (supports SD paths and "lfs:/media/..." paths).
bool removeFile(const String& path);

// Sanitize a filename and return target path on SD (or "lfs:/media/..." if no SD).
String targetPathForUpload(const String& rawName, bool& useLittleFS);

} // namespace media
