// ============================================================================
// hw.cpp - T-Dongle-S3 hardware bring-up and drivers
// ----------------------------------------------------------------------------
// LED  : APA102 driven by bit-banged SPI frames on DI/CI pins (avoids the
//        FastLED dependency for a single pixel).
// TFT  : Adafruit_ST7735 initR(GREEN) at 160x80. Backlight PWM via ledc.
// SD   : SD_MMC in 4-bit mode (board wires D0..D3). Mount failure is not
//        fatal - the web UI still works, SD features degrade gracefully.
// BTN  : BOOT GPIO0, active LOW, simple debounce.
// ============================================================================
#include "hw.h"
#include "desk_timer.h"
#include "media.h"
#include "phys_ui.h"
#include "theme.h"
#include "totp.h"
#include "utf8_font.h"
#include "crypt.h"
#include "pins.h"
#include "config.h"
#include <SPI.h>
#include <APA102.h>
#include <vector>

namespace hw {

Adafruit_ST7735* tft = nullptr;
static bool sdOK = false;
static volatile bool btnFlag = false;
static volatile bool btnWaitActive = false;
static volatile uint32_t btnConsumedUntil = 0;
static bool s_screenOn = false;
static SemaphoreHandle_t s_tftMtx = nullptr;
static String s_lastText;
static uint16_t s_lastFg = 0x07E0;
static uint16_t s_lastBg = 0x0000;
static bool s_showingText = false;

void tftLock() {
    if (!s_tftMtx) s_tftMtx = xSemaphoreCreateRecursiveMutex();
    xSemaphoreTakeRecursive(s_tftMtx, portMAX_DELAY);
}
void tftUnlock() {
    if (s_tftMtx) xSemaphoreGiveRecursive(s_tftMtx);
}

// Pololu APA102 software-SPI on the SDK pin map (DI=40, CI=39).
static APA102<LED_DI_PIN, LED_CI_PIN> apaStrip;
static const uint16_t APA_COUNT = 1;
static rgb_color apaBuf[APA_COUNT];
static const uint8_t APA_BRIGHT_DEFAULT = 10; // 0-31; this LED is blinding at max

// User-controlled steady LED state (restored after temporary status flashes)
static bool    s_userLedOn     = false;
static RGB     s_userLedColor  = {0x80, 0x00, 0xC0};
static uint8_t s_userLedBright = APA_BRIGHT_DEFAULT; // 0..31

// Extra clock pulses with data LOW after a frame - required for the global
// brightness register to actually latch on some APA102 batches. Without
// these the LED ignores dark frames at boot and keeps showing garbage.
static void apaLatch() {
    pinMode(LED_DI_PIN, OUTPUT); digitalWrite(LED_DI_PIN, LOW);
    pinMode(LED_CI_PIN, OUTPUT);
    for (int i = 0; i < 36; i++) {
        digitalWrite(LED_CI_PIN, HIGH);
        digitalWrite(LED_CI_PIN, LOW);
    }
}

static uint32_t s_ledNotifyUntil = 0;

static void ledWriteRaw(const RGB& c, uint8_t bright31) {
    if (bright31 > 31) bright31 = 31;
    apaBuf[0] = rgb_color(c.r, c.g, c.b);
    apaStrip.write(apaBuf, APA_COUNT, bright31);
    apaLatch();
}

void ledSet(const RGB& c) {
    s_ledNotifyUntil = 0;
    ledWriteRaw(c, s_userLedBright > 0 ? s_userLedBright : APA_BRIGHT_DEFAULT);
}
void ledOff() {
    s_ledNotifyUntil = 0;
    RGB z = {0, 0, 0};
    ledWriteRaw(z, 0);   // brightness 0 = fully dark
}
void ledSetUser(bool on, const RGB& c, uint8_t brightness31) {
    if (brightness31 > 31) brightness31 = 31;
    s_userLedOn     = on;
    s_userLedColor  = c;
    s_userLedBright = brightness31;
    s_ledNotifyUntil = 0;
    if (on && brightness31 > 0) ledWriteRaw(c, brightness31);
    else { RGB z = {0, 0, 0}; ledWriteRaw(z, 0); }
}
void ledGetState(bool& on, RGB& c, uint8_t& brightness31) {
    on           = s_userLedOn;
    c            = s_userLedColor;
    brightness31 = s_userLedBright;
}
void ledRestoreUser() {
    s_ledNotifyUntil = 0;
    if (s_userLedOn && s_userLedBright > 0) {
        ledWriteRaw(s_userLedColor, s_userLedBright);
    } else if (cfg.ledOnBoot) {
        RGB p = {0x80, 0x00, 0xC0};
        ledWriteRaw(p, s_userLedBright > 0 ? s_userLedBright : APA_BRIGHT_DEFAULT);
    } else {
        RGB z = {0, 0, 0};
        ledWriteRaw(z, 0);
    }
}
void ledNotify(const RGB& c, uint32_t durationMs) {
    ledWriteRaw(c, s_userLedBright > 0 ? s_userLedBright : APA_BRIGHT_DEFAULT);
    uint32_t until = millis() + durationMs;
    s_ledNotifyUntil = until ? until : 1;
}
void ledTick() {
    if (s_ledNotifyUntil && (int32_t)(millis() - s_ledNotifyUntil) >= 0) {
        ledRestoreUser();
    }
}

static bool backlightPWM = false;   // true once ledc attached

// ---------------------------------------------------------------------------
bool initAll() {
    // Kill backlight FIRST - a floating BCKL pin lights the panel showing
    // un-initialized display RAM ("multi-color static").
    // IMPORTANT: this panel's backlight is INVERTED - HIGH = off!
    pinMode(PIN_NUM_BCKL, OUTPUT);
    digitalWrite(PIN_NUM_BCKL, HIGH);

    pinMode(LED_DI_PIN, OUTPUT); digitalWrite(LED_DI_PIN, LOW);
    pinMode(LED_CI_PIN, OUTPUT); digitalWrite(LED_CI_PIN, LOW);
    ledOff();   // send explicit "all dark" frame so LED can't latch random boot noise

    // Button: BOOT pin has external pullup on board; enable ours anyway.
    pinMode(PIN_BTN_BOOT, INPUT_PULLUP);

    // --- TFT (hardware SPI on its dedicated pins) ---
    SPI.begin(PIN_NUM_CLK, PIN_NUM_MISO, PIN_NUM_MOSI, PIN_NUM_CS);
    tft = new Adafruit_ST7735(&SPI, PIN_NUM_CS, PIN_NUM_DC, PIN_NUM_RST);
    // Always init + clear GRAM at boot even if screen stays "off", otherwise
    // whatever garbage is in RAM shows when backlight comes on later.
    // INITR_MINI160x80_PLUGIN = colstart 26 / rowstart 1 - the offsets this
    // exact panel needs (confirmed against the panel's
    // config: offset_x=26, offset_y=1). BLACKTAB writes off-screen => static.
    tft->initR(INITR_MINI160x80_PLUGIN);
    tft->setRotation(cfg.screenRotation & 3);  // persisted orientation (default 3)
    tft->fillScreen(ST77XX_BLACK);
    if (cfg.screenOnBoot) screenOn(); else screenOff();

    // --- SD (4-bit SD_MMC) ---
    SD_MMC.setPins(SD_CLK_PIN, SD_CMD_PIN,
                   SD_D0_PIN, SD_D1_PIN, SD_D2_PIN, SD_D3_PIN);
    // May already be mounted (msc token-check mounts early) - don't fail on it.
    if (SD_MMC.cardType() != CARD_NONE) {
        sdOK = true;
    } else {
        // HARD-TIMEOUT MOUNT: a corrupt FAT card can hang SD_MMC.begin()
        // inside the SDMMC driver forever, which boot-looped the whole
        // device (field bug). Mount runs in a throwaway task; if it hasn't
        // finished in 6s we kill it and boot WITHOUT the card - the device
        // stays reachable and the card can be fixed on a PC.
        struct SdMountCtx { volatile bool done; bool ok; };
        static SdMountCtx ctx; ctx = SdMountCtx{false, false};
        if (xTaskCreatePinnedToCore([](void* p) {
                auto* m = (SdMountCtx*)p;
                m->ok = SD_MMC.begin("/sdcard", true);   // mode1bit=false => 4-bit
                m->done = true;
                vTaskDelete(nullptr);
            }, "sdmount", 6144, &ctx, 1, nullptr, 0) == pdPASS) {
            uint32_t t0 = millis();
            while (!ctx.done && millis() - t0 < 6000) delay(10);
            if (!ctx.done) {
                // ABANDON, do NOT kill: a mount stuck inside the SDMMC driver
                // leaves DMA/IRQ state dirty if deleted mid-transaction (field:
                // crash-loop at AsyncTCP bring-up with a corrupt card). The
                // hung task just parks forever on its 6KB stack; cardType()
                // stays NONE so every later SD op fails fast and harmlessly.
                logLine("SD mount TIMEOUT - booting without card");
                sdOK = false;
            } else sdOK = ctx.ok;
        }
    }
    if (!sdOK) logLine("SD mount FAILED");
    else {
        if (!SD_MMC.exists("/scripts")) SD_MMC.mkdir("/scripts");
        if (!SD_MMC.exists("/logs"))    SD_MMC.mkdir("/logs");
        if (!SD_MMC.exists("/media"))   SD_MMC.mkdir("/media");
    }
    return sdOK;
}

// ---------------------------------------------------------------------------
void screenOn() {
    if (!backlightPWM) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
        ledcAttach(PIN_NUM_BCKL, 5000, 8);
#else
        ledcSetup(0, 5000, 8); ledcAttachPin(PIN_NUM_BCKL, 0);
#endif
        backlightPWM = true;
    }
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    // NOTE: this panel's backlight is INVERTED (early LovyanGFX
    // config sets cfg.invert=true). Duty 255 = off, 0 = full blast.
    ledcWrite(PIN_NUM_BCKL, 255 - cfg.screenBrightness);
#else
    ledcWrite(0, 255 - cfg.screenBrightness);
#endif
    s_screenOn = true;
    // Note: do not wipe GRAM here if media or text is already drawn; just ensure text color
    if (tft) {
        tftLock();
        tft->setTextColor(s_lastFg, s_lastBg);
        tftUnlock();
    }
}
bool screenIsOn() { return s_screenOn; }
// Push cfg.screenBrightness to the PWM without touching anything else.
void applyBrightness() {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    // Inverted backlight (see screenOn): higher setting = lower duty.
    if (backlightPWM) ledcWrite(PIN_NUM_BCKL, 255 - cfg.screenBrightness);
#else
    if (backlightPWM) ledcWrite(0, 255 - cfg.screenBrightness);
#endif
}
uint8_t screenRotation() { return cfg.screenRotation & 3; }
uint16_t screenWidth()  { return tft ? tft->width()  : TFT_WIDTH_PX; }
uint16_t screenHeight() { return tft ? tft->height() : TFT_HEIGHT_PX; }

void applyRotation() {
    if (!tft) return;
    bool hadMedia = media::currentPath().length() > 0;
    if (hadMedia) media::stop();
    tftLock();
    tft->setRotation(cfg.screenRotation & 3);
    tft->fillScreen(ST77XX_BLACK);
    tftUnlock();
    if (hadMedia) {
        media::onRotationChanged();
    } else if (s_showingText && s_lastText.length()) {
        screenText(s_lastText, s_lastFg, s_lastBg);
    }
}

void setRotation(uint8_t rot) {
    cfg.screenRotation = rot & 3;
    configSaveDisplay();
    applyRotation();
    logLine("hw: screen rotation set to " + String(cfg.screenRotation));
}

void flipScreen() {
    setRotation((cfg.screenRotation + 2) & 3);
}

void screenOff() {
    media::stop();
    desktimer::setShowOnScreen(false);
    totp::displayOnScreen(-1);
    physui::releaseScreen();
    // After ledcAttach() the pin is PWM-owned: digitalWrite is ignored.
    // Must zero/detach the LEDC channel or "off" silently does nothing.
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    if (backlightPWM) { ledcWrite(PIN_NUM_BCKL, 0); ledcDetach(PIN_NUM_BCKL); backlightPWM = false; }
#endif
    // Inverted backlight: HIGH = off (LOW would be full brightness!).
    pinMode(PIN_NUM_BCKL, OUTPUT); digitalWrite(PIN_NUM_BCKL, HIGH);
    backlightPWM = false;   // pin released from PWM - digitalWrite works again
    s_screenOn = false;
}

static bool   s_progActive = false;
static String s_progTitle;
static String s_progSub;
static int    s_progPct = -1;
static uint16_t s_progColor = 0;

void screenClear() {
    media::clearCurrent();
    desktimer::setShowOnScreen(false);
    totp::displayOnScreen(-1);
    physui::releaseScreen();
    s_showingText = false;
    s_lastText = "";
    s_progActive = false;
    if (tft) {
        tftLock();
        tft->fillScreen(ST77XX_BLACK);
        tftUnlock();
    }
}

bool screenHasLastText() {
    return s_showingText && s_lastText.length() > 0;
}

void screenRestoreLastText() {
    if (s_showingText && s_lastText.length()) {
        screenText(s_lastText, s_lastFg, s_lastBg);
    }
}

void screenText(const String& t, uint16_t fg565, uint16_t bg565) {
    media::clearCurrent();
    desktimer::setShowOnScreen(false);
    totp::displayOnScreen(-1);
    physui::releaseScreen();
    s_lastText = t;
    s_lastFg = fg565;
    s_lastBg = bg565;
    s_showingText = true;
    s_progActive = false;
    if (!tft) return;
    tftLock();
    utf8font::drawCenteredText(tft, t, fg565, bg565);
    tftUnlock();
}

void screenProgress(const String& title, const String& subtitle, int pct, uint16_t barColor565) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    if (!tft) return;
    media::clearCurrent();
    s_showingText = false;
    if (!screenIsOn()) screenOn();

    bool fullRedraw = (!s_progActive || s_progTitle != title);
    if (!fullRedraw && pct == s_progPct && subtitle == s_progSub && barColor565 == s_progColor) {
        return; // nothing changed, skip SPI traffic
    }

    const auto& tc   = theme::screenColors();
    const uint16_t BG      = tc.bg;
    const uint16_t FG      = tc.text;
    const uint16_t MUTED   = tc.muted;
    const uint16_t TRACK   = tc.panel;
    const uint16_t BORDER  = tc.muted;
    const uint16_t FILL    = (pct >= 100) ? tc.accent2 : barColor565;

    tftLock();
    int16_t W = tft->width();
    int16_t H = tft->height();
    int16_t pad = 8;
    int16_t barX = pad;
    int16_t barW = W - pad * 2;
    int16_t barH = (H >= 120) ? 18 : 14;
    int16_t barY = (H >= 120) ? (H / 2 + 4) : 44;

    tft->setTextWrap(false);

    if (fullRedraw) {
        tft->fillScreen(BG);
        // Title at top
        String tStr = title;
        int maxTitleChars = (W - pad * 2) / 6;
        if ((int)tStr.length() > maxTitleChars) tStr = tStr.substring(0, maxTitleChars);
        tft->setTextSize(1);
        tft->setTextColor(FG, BG);
        int16_t tx = (W - (int16_t)tStr.length() * 6) / 2;
        if (tx < 2) tx = 2;
        tft->setCursor(tx, (H >= 120) ? 14 : 6);
        tft->print(tStr);

        // Progress bar frame
        tft->drawRoundRect(barX, barY, barW, barH, 3, BORDER);
        tft->fillRect(barX + 2, barY + 2, barW - 4, barH - 4, TRACK);
    }

    // Percentage (large, centered above the bar)
    if (fullRedraw || pct != s_progPct || barColor565 != s_progColor) {
        String pStr = String(pct) + "%";
        int16_t pctY = (H >= 120) ? (barY - 26) : 20;
        tft->fillRect(0, pctY, W, 18, BG);
        tft->setTextSize(2);
        tft->setTextColor(FILL, BG);
        int16_t px = (W - (int16_t)pStr.length() * 12) / 2;
        if (px < 2) px = 2;
        tft->setCursor(px, pctY);
        tft->print(pStr);

        // Bar inner fill
        int16_t innerW = barW - 4;
        int16_t fillW  = (innerW * pct) / 100;
        if (fillW > 0) {
            tft->fillRect(barX + 2, barY + 2, fillW, barH - 4, FILL);
        }
        if (fillW < innerW) {
            tft->fillRect(barX + 2 + fillW, barY + 2, innerW - fillW, barH - 4, TRACK);
        }
    }

    // Subtitle below the bar
    if (fullRedraw || subtitle != s_progSub) {
        int16_t subY = barY + barH + ((H >= 120) ? 10 : 6);
        tft->fillRect(0, subY, W, 12, BG);
        String sStr = subtitle;
        int maxSubChars = (W - 8) / 6;
        if ((int)sStr.length() > maxSubChars) sStr = sStr.substring(0, maxSubChars);
        tft->setTextSize(1);
        tft->setTextColor(MUTED, BG);
        int16_t sx = (W - (int16_t)sStr.length() * 6) / 2;
        if (sx < 2) sx = 2;
        tft->setCursor(sx, subY);
        tft->print(sStr);
    }

    tftUnlock();

    s_progActive = true;
    s_progTitle  = title;
    s_progSub    = subtitle;
    s_progPct    = pct;
    s_progColor  = barColor565;
}

// ---------------------------------------------------------------------------
// IRAM ISR just latches a flag; debounce handled in buttonPressed().
static void IRAM_ATTR btnISR() { btnFlag = true; }

bool buttonPressed() {
    if (!btnFlag) return false;
    btnFlag = false;
    delay(30);                                  // crude debounce
    return digitalRead(PIN_BTN_BOOT) == LOW;
}

bool buttonWaiting() { return btnWaitActive; }

bool buttonConsumedRecently() {
    uint32_t until = btnConsumedUntil;
    return until != 0 && (int32_t)(millis() - until) < 0;
}

bool buttonWait(uint32_t timeoutMs) {
    btnFlag = false;                            // discard stale press before wait
    btnWaitActive = true;
    uint32_t t0 = millis();
    bool pressed = false;
    while (millis() - t0 < timeoutMs) {
        if (buttonPressed()) { pressed = true; break; }
        delay(10);
    }
    if (pressed) btnConsumedUntil = millis() + 450;
    btnWaitActive = false;
    return pressed;
}

// Wipe all user files/dirs on the SD card (recursive delete).
// NOTE(step1): this is a logical wipe, not a low-level FAT re-format -
// sufficient for "wipe current card"; raw mkfs can be added later.
static void wipeDir(File dir) {
    File f;
    while ((f = dir.openNextFile())) {
        if (f.isDirectory()) { wipeDir(f); f.close(); continue; }
        String p = f.path();
        f.close();
        SD_MMC.remove(p);
    }
}
bool sdWipe() {
    if (!sdOK) return false;
    File root = SD_MMC.open("/");
    if (!root) return false;
    wipeDir(root);
    root.close();
    // recreate standard folders
    if (!SD_MMC.exists("/scripts")) SD_MMC.mkdir("/scripts");
    if (!SD_MMC.exists("/logs"))    SD_MMC.mkdir("/logs");
    return true;
}

// ---------------------------------------------------------------------------
bool sdMount() { return sdOK; }
// SD_MMC.totalBytes()/usedBytes() overflow 32-bit math on cards >4GB
// (8GB card reported as 3580MB - the size mod 4GB). esp_vfs_fat_info()
// returns proper uint64 values.
#include "esp_vfs_fat.h"
uint64_t sdTotalBytes() {
    if (!sdOK) return 0;
    uint64_t total = 0, freeB = 0;
    esp_vfs_fat_info("/sdcard", &total, &freeB);
    return total;
}
uint64_t sdFreeBytes() {
    if (!sdOK) return 0;
    uint64_t total = 0, freeB = 0;
    esp_vfs_fat_info("/sdcard", &total, &freeB);
    return freeB;
}
uint64_t sdUsedBytes()  { return sdTotalBytes() - sdFreeBytes(); }

} // namespace hw
