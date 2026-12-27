// ============================================================================
// ir.cpp - Infrared TV Remote Emulator & TV-B-Gone (T-Dongle S3 Plus, GPIO7)
// ============================================================================
#include "ir.h"
#include "pins.h"
#include "config.h"
#include "hw.h"
#include <IRremoteESP8266.h>
#include <IRsend.h>
#include <ArduinoJson.h>
#include <SD_MMC.h>
#include <LittleFS.h>
#include <vector>

namespace ir {

static IRsend s_irsend(PIN_IR_SEND);
static bool s_inited = false;
static SemaphoreHandle_t s_irMtx = nullptr;
static bool s_rc5Toggle = false;

static volatile bool s_tbgStop = false;
static volatile bool s_tbgRunning = false;
static volatile int  s_tbgIdx = 0;
static TaskHandle_t  s_tbgTask = nullptr;

static void irLock() {
    if (!s_irMtx) s_irMtx = xSemaphoreCreateMutex();
    xSemaphoreTake(s_irMtx, portMAX_DELAY);
}
static void irUnlock() {
    if (s_irMtx) xSemaphoreGive(s_irMtx);
}

void init() {
    if (s_inited) return;
    s_irsend.begin();
    s_inited = true;
    logLine("ir: transmitter ready on GPIO" + String(PIN_IR_SEND));
}

// ============================================================================
// Protocol dispatch
// ============================================================================
enum class Proto : uint8_t {
    NEC, SAMSUNG, SONY, LG, RC5, RC6, PANASONIC, JVC, SHARP
};

static bool sendInternal(Proto p, uint64_t code, uint16_t bits, uint16_t repeats) {
    if (!s_inited) init();
    irLock();
    switch (p) {
        case Proto::NEC:
            s_irsend.sendNEC(code, bits ? bits : kNECBits, repeats);
            break;
        case Proto::SAMSUNG:
            s_irsend.sendSAMSUNG(code, bits ? bits : kSamsungBits, repeats);
            break;
        case Proto::SONY:
            s_irsend.sendSony(code, bits ? bits : 12, repeats ? repeats : 2);
            break;
        case Proto::LG:
            s_irsend.sendLG(code, bits ? bits : kLgBits, repeats);
            break;
        case Proto::RC5: {
            uint16_t b = bits ? bits : kRC5Bits;
            uint64_t c = code;
            if (s_rc5Toggle) c = s_irsend.toggleRC5(c);
            s_rc5Toggle = !s_rc5Toggle;
            s_irsend.sendRC5(c, b, repeats);
            break;
        }
        case Proto::RC6: {
            uint16_t b = bits ? bits : kRC6Mode0Bits;
            uint64_t c = code;
            if (s_rc5Toggle) c = s_irsend.toggleRC6(c, b);
            s_rc5Toggle = !s_rc5Toggle;
            s_irsend.sendRC6(c, b, repeats);
            break;
        }
        case Proto::PANASONIC:
            s_irsend.sendPanasonic64(code, bits ? bits : kPanasonicBits, repeats);
            break;
        case Proto::JVC:
            s_irsend.sendJVC(code, bits ? bits : kJvcBits, repeats);
            break;
        case Proto::SHARP:
            s_irsend.sendSharpRaw(code, bits ? bits : kSharpBits, repeats ? repeats : 1);
            break;
    }
    irUnlock();
    return true;
}

bool sendProtocol(const String& proto, uint64_t code, uint16_t bits, uint16_t repeats) {
    String up = proto;
    up.trim();
    up.toUpperCase();
    Proto p;
    if      (up == "NEC")       p = Proto::NEC;
    else if (up == "SAMSUNG")   p = Proto::SAMSUNG;
    else if (up == "SONY")      p = Proto::SONY;
    else if (up == "LG")        p = Proto::LG;
    else if (up == "RC5")       p = Proto::RC5;
    else if (up == "RC6")       p = Proto::RC6;
    else if (up == "PANASONIC") p = Proto::PANASONIC;
    else if (up == "JVC")       p = Proto::JVC;
    else if (up == "SHARP")     p = Proto::SHARP;
    else return false;

    bool ok = sendInternal(p, code, bits, repeats);
    char hexBuf[24];
    snprintf(hexBuf, sizeof(hexBuf), "0x%llX", (unsigned long long)code);
    logLine("ir: TX " + up + " " + String(hexBuf) + (bits ? (" (" + String(bits) + "b)") : ""));
    return ok;
}

bool sendRaw(const uint16_t* timings, uint16_t len, uint16_t khz) {
    if (!timings || len == 0 || len > 512) return false;
    if (!s_inited) init();
    if (khz < 20 || khz > 80) khz = 38;
    irLock();
    s_irsend.sendRaw(timings, len, khz);
    irUnlock();
    logLine("ir: TX RAW (" + String(len) + " pulses @ " + String(khz) + "kHz)");
    return true;
}

// ============================================================================
// Built-in TV Remote Button Database
// ============================================================================
struct TvCode {
    const char* button;
    Proto       proto;
    uint64_t    code;
    uint16_t    bits;
    uint16_t    repeats;
};

struct TvBrand {
    const char*   id;
    const char*   label;
    const TvCode* codes;
    size_t        count;
};

static const TvCode kSamsung[] = {
    {"power",  Proto::SAMSUNG, 0xE0E040BFULL, 32, 0},
    {"mute",   Proto::SAMSUNG, 0xE0E0F00FULL, 32, 0},
    {"vol_up", Proto::SAMSUNG, 0xE0E0E01FULL, 32, 0},
    {"vol_dn", Proto::SAMSUNG, 0xE0E0D02FULL, 32, 0},
    {"ch_up",  Proto::SAMSUNG, 0xE0E048B7ULL, 32, 0},
    {"ch_dn",  Proto::SAMSUNG, 0xE0E008F7ULL, 32, 0},
    {"source", Proto::SAMSUNG, 0xE0E0807FULL, 32, 0},
    {"menu",   Proto::SAMSUNG, 0xE0E058A7ULL, 32, 0},
    {"home",   Proto::SAMSUNG, 0xE0E09E61ULL, 32, 0},
    {"back",   Proto::SAMSUNG, 0xE0E01AE5ULL, 32, 0},
    {"up",     Proto::SAMSUNG, 0xE0E006F9ULL, 32, 0},
    {"down",   Proto::SAMSUNG, 0xE0E08679ULL, 32, 0},
    {"left",   Proto::SAMSUNG, 0xE0E0A659ULL, 32, 0},
    {"right",  Proto::SAMSUNG, 0xE0E046B9ULL, 32, 0},
    {"ok",     Proto::SAMSUNG, 0xE0E016E9ULL, 32, 0},
    {"0",      Proto::SAMSUNG, 0xE0E08877ULL, 32, 0},
    {"1",      Proto::SAMSUNG, 0xE0E020DFULL, 32, 0},
    {"2",      Proto::SAMSUNG, 0xE0E0A05FULL, 32, 0},
    {"3",      Proto::SAMSUNG, 0xE0E0609FULL, 32, 0},
    {"4",      Proto::SAMSUNG, 0xE0E010EFULL, 32, 0},
    {"5",      Proto::SAMSUNG, 0xE0E0906FULL, 32, 0},
    {"6",      Proto::SAMSUNG, 0xE0E050AFULL, 32, 0},
    {"7",      Proto::SAMSUNG, 0xE0E030CFULL, 32, 0},
    {"8",      Proto::SAMSUNG, 0xE0E0B04FULL, 32, 0},
    {"9",      Proto::SAMSUNG, 0xE0E0708FULL, 32, 0},
};

static const TvCode kLG[] = {
    {"power",  Proto::NEC, 0x20DF10EFULL, 32, 0},
    {"mute",   Proto::NEC, 0x20DF906FULL, 32, 0},
    {"vol_up", Proto::NEC, 0x20DF40BFULL, 32, 0},
    {"vol_dn", Proto::NEC, 0x20DFC03FULL, 32, 0},
    {"ch_up",  Proto::NEC, 0x20DF00FFULL, 32, 0},
    {"ch_dn",  Proto::NEC, 0x20DF807FULL, 32, 0},
    {"source", Proto::NEC, 0x20DFD02FULL, 32, 0},
    {"menu",   Proto::NEC, 0x20DFC23DULL, 32, 0},
    {"home",   Proto::NEC, 0x20DF3EC1ULL, 32, 0},
    {"back",   Proto::NEC, 0x20DF14EBULL, 32, 0},
    {"up",     Proto::NEC, 0x20DF02FDULL, 32, 0},
    {"down",   Proto::NEC, 0x20DF827DULL, 32, 0},
    {"left",   Proto::NEC, 0x20DFE01FULL, 32, 0},
    {"right",  Proto::NEC, 0x20DF609FULL, 32, 0},
    {"ok",     Proto::NEC, 0x20DF22DDULL, 32, 0},
    {"0",      Proto::NEC, 0x20DF08F7ULL, 32, 0},
    {"1",      Proto::NEC, 0x20DF8877ULL, 32, 0},
    {"2",      Proto::NEC, 0x20DF48B7ULL, 32, 0},
    {"3",      Proto::NEC, 0x20DFC837ULL, 32, 0},
    {"4",      Proto::NEC, 0x20DF28D7ULL, 32, 0},
    {"5",      Proto::NEC, 0x20DFA857ULL, 32, 0},
    {"6",      Proto::NEC, 0x20DF6897ULL, 32, 0},
    {"7",      Proto::NEC, 0x20DFE817ULL, 32, 0},
    {"8",      Proto::NEC, 0x20DF18E7ULL, 32, 0},
    {"9",      Proto::NEC, 0x20DF9867ULL, 32, 0},
};

static const TvCode kSony[] = {
    {"power",  Proto::SONY, 0xA90ULL,  12, 2},
    {"mute",   Proto::SONY, 0x290ULL,  12, 2},
    {"vol_up", Proto::SONY, 0x490ULL,  12, 2},
    {"vol_dn", Proto::SONY, 0xC90ULL,  12, 2},
    {"ch_up",  Proto::SONY, 0x090ULL,  12, 2},
    {"ch_dn",  Proto::SONY, 0x890ULL,  12, 2},
    {"source", Proto::SONY, 0xA50ULL,  12, 2},
    {"menu",   Proto::SONY, 0x070ULL,  12, 2},
    {"home",   Proto::SONY, 0x070ULL,  12, 2},
    {"back",   Proto::SONY, 0x62E9ULL, 15, 2},
    {"up",     Proto::SONY, 0x2F0ULL,  12, 2},
    {"down",   Proto::SONY, 0xAF0ULL,  12, 2},
    {"left",   Proto::SONY, 0x2D0ULL,  12, 2},
    {"right",  Proto::SONY, 0xCD0ULL,  12, 2},
    {"ok",     Proto::SONY, 0xA70ULL,  12, 2},
    {"0",      Proto::SONY, 0x910ULL,  12, 2},
    {"1",      Proto::SONY, 0x010ULL,  12, 2},
    {"2",      Proto::SONY, 0x810ULL,  12, 2},
    {"3",      Proto::SONY, 0x410ULL,  12, 2},
    {"4",      Proto::SONY, 0xC10ULL,  12, 2},
    {"5",      Proto::SONY, 0x210ULL,  12, 2},
    {"6",      Proto::SONY, 0xA10ULL,  12, 2},
    {"7",      Proto::SONY, 0x610ULL,  12, 2},
    {"8",      Proto::SONY, 0xE10ULL,  12, 2},
    {"9",      Proto::SONY, 0x110ULL,  12, 2},
};

static const TvCode kPanasonic[] = {
    {"power",  Proto::PANASONIC, 0x40040100BCBDULL, 48, 0},
    {"mute",   Proto::PANASONIC, 0x400401004C4DULL, 48, 0},
    {"vol_up", Proto::PANASONIC, 0x400401000405ULL, 48, 0},
    {"vol_dn", Proto::PANASONIC, 0x400401008485ULL, 48, 0},
    {"ch_up",  Proto::PANASONIC, 0x400401002C2DULL, 48, 0},
    {"ch_dn",  Proto::PANASONIC, 0x40040100ACADULL, 48, 0},
    {"source", Proto::PANASONIC, 0x40040100A0A1ULL, 48, 0},
    {"menu",   Proto::PANASONIC, 0x400401004A4BULL, 48, 0},
    {"home",   Proto::PANASONIC, 0x40040100D6D7ULL, 48, 0},
    {"back",   Proto::PANASONIC, 0x400401002B2AULL, 48, 0},
    {"up",     Proto::PANASONIC, 0x400401005253ULL, 48, 0},
    {"down",   Proto::PANASONIC, 0x40040100D2D3ULL, 48, 0},
    {"left",   Proto::PANASONIC, 0x400401007273ULL, 48, 0},
    {"right",  Proto::PANASONIC, 0x40040100F2F3ULL, 48, 0},
    {"ok",     Proto::PANASONIC, 0x400401009293ULL, 48, 0},
    {"0",      Proto::PANASONIC, 0x400401009899ULL, 48, 0},
    {"1",      Proto::PANASONIC, 0x400401000809ULL, 48, 0},
    {"2",      Proto::PANASONIC, 0x400401008889ULL, 48, 0},
    {"3",      Proto::PANASONIC, 0x400401004849ULL, 48, 0},
    {"4",      Proto::PANASONIC, 0x40040100C8C9ULL, 48, 0},
    {"5",      Proto::PANASONIC, 0x400401002829ULL, 48, 0},
    {"6",      Proto::PANASONIC, 0x40040100A8A9ULL, 48, 0},
    {"7",      Proto::PANASONIC, 0x400401006869ULL, 48, 0},
    {"8",      Proto::PANASONIC, 0x40040100E8E9ULL, 48, 0},
    {"9",      Proto::PANASONIC, 0x400401001819ULL, 48, 0},
};

static const TvCode kPhilips[] = {
    {"power",  Proto::RC5, 0x0CULL, 12, 0},
    {"mute",   Proto::RC5, 0x0DULL, 12, 0},
    {"vol_up", Proto::RC5, 0x10ULL, 12, 0},
    {"vol_dn", Proto::RC5, 0x11ULL, 12, 0},
    {"ch_up",  Proto::RC5, 0x20ULL, 12, 0},
    {"ch_dn",  Proto::RC5, 0x21ULL, 12, 0},
    {"source", Proto::RC5, 0x38ULL, 12, 0},
    {"menu",   Proto::RC5, 0x3BULL, 12, 0},
    {"home",   Proto::RC5, 0x3BULL, 12, 0},
    {"back",   Proto::RC5, 0x22ULL, 12, 0},
    {"up",     Proto::RC5, 0x10ULL, 12, 0},
    {"down",   Proto::RC5, 0x11ULL, 12, 0},
    {"left",   Proto::RC5, 0x15ULL, 12, 0},
    {"right",  Proto::RC5, 0x16ULL, 12, 0},
    {"ok",     Proto::RC5, 0x35ULL, 12, 0},
    {"0",      Proto::RC5, 0x00ULL, 12, 0},
    {"1",      Proto::RC5, 0x01ULL, 12, 0},
    {"2",      Proto::RC5, 0x02ULL, 12, 0},
    {"3",      Proto::RC5, 0x03ULL, 12, 0},
    {"4",      Proto::RC5, 0x04ULL, 12, 0},
    {"5",      Proto::RC5, 0x05ULL, 12, 0},
    {"6",      Proto::RC5, 0x06ULL, 12, 0},
    {"7",      Proto::RC5, 0x07ULL, 12, 0},
    {"8",      Proto::RC5, 0x08ULL, 12, 0},
    {"9",      Proto::RC5, 0x09ULL, 12, 0},
};

static const TvCode kTclRoku[] = {
    {"power",  Proto::NEC, 0x57E3E817ULL, 32, 0},
    {"mute",   Proto::NEC, 0x57E304FBULL, 32, 0},
    {"vol_up", Proto::NEC, 0x57E3F00FULL, 32, 0},
    {"vol_dn", Proto::NEC, 0x57E308F7ULL, 32, 0},
    {"ch_up",  Proto::NEC, 0x57E3D22DULL, 32, 0},
    {"ch_dn",  Proto::NEC, 0x57E352ADULL, 32, 0},
    {"source", Proto::NEC, 0x57E30EF1ULL, 32, 0},
    {"menu",   Proto::NEC, 0x57E38679ULL, 32, 0},
    {"home",   Proto::NEC, 0x57E3C03FULL, 32, 0},
    {"back",   Proto::NEC, 0x57E36699ULL, 32, 0},
    {"up",     Proto::NEC, 0x57E39867ULL, 32, 0},
    {"down",   Proto::NEC, 0x57E3CC33ULL, 32, 0},
    {"left",   Proto::NEC, 0x57E37887ULL, 32, 0},
    {"right",  Proto::NEC, 0x57E3B44BULL, 32, 0},
    {"ok",     Proto::NEC, 0x57E354ABULL, 32, 0},
};

static const TvCode kHisense[] = {
    {"power",  Proto::NEC, 0x00FDB04FULL, 32, 0},
    {"mute",   Proto::NEC, 0x00FD708FULL, 32, 0},
    {"vol_up", Proto::NEC, 0x00FD22DDULL, 32, 0},
    {"vol_dn", Proto::NEC, 0x00FDC23DULL, 32, 0},
    {"ch_up",  Proto::NEC, 0x00FD52ADULL, 32, 0},
    {"ch_dn",  Proto::NEC, 0x00FDD22DULL, 32, 0},
    {"source", Proto::NEC, 0x00FDE01FULL, 32, 0},
    {"menu",   Proto::NEC, 0x00FD629DULL, 32, 0},
    {"home",   Proto::NEC, 0x00FD02FDULL, 32, 0},
    {"back",   Proto::NEC, 0x00FD9A65ULL, 32, 0},
    {"up",     Proto::NEC, 0x00FD50AFULL, 32, 0},
    {"down",   Proto::NEC, 0x00FD10EFULL, 32, 0},
    {"left",   Proto::NEC, 0x00FD30CFULL, 32, 0},
    {"right",  Proto::NEC, 0x00FD708FULL, 32, 0},
    {"ok",     Proto::NEC, 0x00FDB24DULL, 32, 0},
};

static const TvCode kToshiba[] = {
    {"power",  Proto::NEC, 0x02FD48B7ULL, 32, 0},
    {"mute",   Proto::NEC, 0x02FD08F7ULL, 32, 0},
    {"vol_up", Proto::NEC, 0x02FD58A7ULL, 32, 0},
    {"vol_dn", Proto::NEC, 0x02FD7887ULL, 32, 0},
    {"ch_up",  Proto::NEC, 0x02FDD827ULL, 32, 0},
    {"ch_dn",  Proto::NEC, 0x02FDF807ULL, 32, 0},
    {"source", Proto::NEC, 0x02FDF00FULL, 32, 0},
    {"menu",   Proto::NEC, 0x02FDDA25ULL, 32, 0},
    {"back",   Proto::NEC, 0x02FD1AE5ULL, 32, 0},
    {"up",     Proto::NEC, 0x02FD7C83ULL, 32, 0},
    {"down",   Proto::NEC, 0x02FDFC03ULL, 32, 0},
    {"left",   Proto::NEC, 0x02FDFA05ULL, 32, 0},
    {"right",  Proto::NEC, 0x02FDDA25ULL, 32, 0},
    {"ok",     Proto::NEC, 0x02FD847BULL, 32, 0},
};

static const TvCode kVizio[] = {
    {"power",  Proto::NEC, 0x20DF10EFULL, 32, 0},
    {"mute",   Proto::NEC, 0x20DF906FULL, 32, 0},
    {"vol_up", Proto::NEC, 0x20DF40BFULL, 32, 0},
    {"vol_dn", Proto::NEC, 0x20DFC03FULL, 32, 0},
    {"ch_up",  Proto::NEC, 0x20DF00FFULL, 32, 0},
    {"ch_dn",  Proto::NEC, 0x20DF807FULL, 32, 0},
    {"source", Proto::NEC, 0x20DFF40BULL, 32, 0},
    {"menu",   Proto::NEC, 0x20DFD22DULL, 32, 0},
    {"home",   Proto::NEC, 0x20DF3EC1ULL, 32, 0},
    {"back",   Proto::NEC, 0x20DF52ADULL, 32, 0},
    {"up",     Proto::NEC, 0x20DF02FDULL, 32, 0},
    {"down",   Proto::NEC, 0x20DF827DULL, 32, 0},
    {"left",   Proto::NEC, 0x20DFE01FULL, 32, 0},
    {"right",  Proto::NEC, 0x20DF609FULL, 32, 0},
    {"ok",     Proto::NEC, 0x20DF22DDULL, 32, 0},
};

static const TvCode kSharp[] = {
    {"power",  Proto::SHARP, 0x41A2ULL, 15, 1},
    {"mute",   Proto::SHARP, 0x43A2ULL, 15, 1},
    {"vol_up", Proto::SHARP, 0x40A2ULL, 15, 1},
    {"vol_dn", Proto::SHARP, 0x42A2ULL, 15, 1},
    {"ch_up",  Proto::SHARP, 0x4082ULL, 15, 1},
    {"ch_dn",  Proto::SHARP, 0x4282ULL, 15, 1},
    {"source", Proto::SHARP, 0x4322ULL, 15, 1},
    {"menu",   Proto::SHARP, 0x43E2ULL, 15, 1},
};

static const TvBrand kBrands[] = {
    {"samsung",   "Samsung",   kSamsung,   sizeof(kSamsung)   / sizeof(TvCode)},
    {"lg",        "LG",        kLG,        sizeof(kLG)        / sizeof(TvCode)},
    {"sony",      "Sony",      kSony,      sizeof(kSony)      / sizeof(TvCode)},
    {"panasonic", "Panasonic", kPanasonic, sizeof(kPanasonic) / sizeof(TvCode)},
    {"philips",   "Philips",   kPhilips,   sizeof(kPhilips)   / sizeof(TvCode)},
    {"tcl",       "TCL / Roku",kTclRoku,   sizeof(kTclRoku)   / sizeof(TvCode)},
    {"hisense",   "Hisense",   kHisense,   sizeof(kHisense)   / sizeof(TvCode)},
    {"toshiba",   "Toshiba",   kToshiba,   sizeof(kToshiba)   / sizeof(TvCode)},
    {"vizio",     "Vizio",     kVizio,     sizeof(kVizio)     / sizeof(TvCode)},
    {"sharp",     "Sharp",     kSharp,     sizeof(kSharp)     / sizeof(TvCode)},
};
static const size_t kBrandCount = sizeof(kBrands) / sizeof(TvBrand);

bool sendTvButton(const String& brand, const String& button) {
    String b = brand; b.trim(); b.toLowerCase();
    String k = button; k.trim(); k.toLowerCase();
    k.replace("-", "_"); k.replace(" ", "_");
    // Convenient aliases
    if (k == "vol+" || k == "volume_up")       k = "vol_up";
    else if (k == "vol-" || k == "volume_down" || k == "vol_down") k = "vol_dn";
    else if (k == "ch+" || k == "channel_up")  k = "ch_up";
    else if (k == "ch-" || k == "channel_down" || k == "ch_down")  k = "ch_dn";
    else if (k == "enter" || k == "select")    k = "ok";
    else if (k == "input" || k == "hdmi")      k = "source";
    else if (b == "roku")                      b = "tcl";

    for (size_t i = 0; i < kBrandCount; i++) {
        if (b == kBrands[i].id) {
            for (size_t j = 0; j < kBrands[i].count; j++) {
                if (k == kBrands[i].codes[j].button) {
                    const TvCode& tc = kBrands[i].codes[j];
                    sendInternal(tc.proto, tc.code, tc.bits, tc.repeats);
                    logLine("ir: TV " + String(kBrands[i].label) + " -> " + k);
                    return true;
                }
            }
            return false;
        }
    }
    return false;
}

// ============================================================================
// TV-B-Gone (Universal TV Power Off Blast)
// ============================================================================
struct PowerCode {
    const char* name;
    Proto       proto;
    uint64_t    code;
    uint16_t    bits;
    uint16_t    repeats;
};

static const PowerCode kTvBGone[] = {
    {"Samsung",       Proto::SAMSUNG,   0xE0E040BFULL, 32, 0},
    {"Samsung Off",   Proto::SAMSUNG,   0xE0E019E6ULL, 32, 0},
    {"LG / Vizio",    Proto::NEC,       0x20DF10EFULL, 32, 0},
    {"LG Alt",        Proto::LG,        0x20DF10EFULL, 28, 0},
    {"Sony 12b",      Proto::SONY,      0xA90ULL,      12, 2},
    {"Sony Off",      Proto::SONY,      0xF50ULL,      12, 2},
    {"Panasonic",     Proto::PANASONIC, 0x40040100BCBDULL, 48, 0},
    {"Philips RC5",   Proto::RC5,       0x0CULL,       12, 0},
    {"Philips RC6",   Proto::RC6,       0x0000CULL,    20, 0},
    {"TCL / Roku",    Proto::NEC,       0x57E3E817ULL, 32, 0},
    {"TCL Alt",       Proto::NEC,       0x57E317E8ULL, 32, 0},
    {"Hisense",       Proto::NEC,       0x00FDB04FULL, 32, 0},
    {"Hisense Alt",   Proto::NEC,       0x00BF00FFULL, 32, 0},
    {"Toshiba",       Proto::NEC,       0x02FD48B7ULL, 32, 0},
    {"Sharp",         Proto::SHARP,     0x41A2ULL,     15, 1},
    {"JVC",           Proto::JVC,       0xC5E8ULL,     16, 1},
    {"Vizio Alt",     Proto::NEC,       0x04FB08F7ULL, 32, 0},
    {"Insignia",      Proto::NEC,       0x61A0F00FULL, 32, 0},
    {"Hitachi",       Proto::NEC,       0x50AF17E8ULL, 32, 0},
    {"Sanyo",         Proto::NEC,       0x1CE348B7ULL, 32, 0},
    {"Pioneer",       Proto::NEC,       0xA55A38C7ULL, 32, 0},
    {"Vestel/EU RC5", Proto::RC5,       0x0CULL,       12, 0},
    {"RCA / Proscan", Proto::NEC,       0x00FF00FFULL, 32, 0},
    {"Grundig",       Proto::NEC,       0x807F02FDULL, 32, 0},
};
static const int kTvBGoneCount = (int)(sizeof(kTvBGone) / sizeof(PowerCode));

static void tvBGoneTaskFn(void*) {
    logLine("ir: TV-B-Gone started (" + String(kTvBGoneCount) + " power codes)");
    for (int i = 0; i < kTvBGoneCount && !s_tbgStop; i++) {
        s_tbgIdx = i + 1;
        const PowerCode& pc = kTvBGone[i];
        sendInternal(pc.proto, pc.code, pc.bits, pc.repeats);
        for (int w = 0; w < 22 && !s_tbgStop; w++) delay(10);   // ~220ms spacing
    }
    logLine(s_tbgStop ? "ir: TV-B-Gone aborted" : "ir: TV-B-Gone finished");
    s_tbgRunning = false;
    s_tbgTask = nullptr;
    vTaskDelete(nullptr);
}

void startTvBGone() {
    if (s_tbgRunning) return;
    if (!s_inited) init();
    s_tbgStop = false;
    s_tbgIdx = 0;
    s_tbgRunning = true;
    if (xTaskCreatePinnedToCore(tvBGoneTaskFn, "tvbgone", 4096, nullptr, 1, &s_tbgTask, 0) != pdPASS) {
        s_tbgRunning = false;
        s_tbgTask = nullptr;
    }
}

void stopTvBGone() {
    if (!s_tbgRunning) return;
    s_tbgStop = true;
}

bool tvBGoneRunning()  { return s_tbgRunning; }
int  tvBGoneProgress() { return s_tbgIdx; }
int  tvBGoneTotal()    { return kTvBGoneCount; }

String brandsJson() {
    String out = "{\"pin\":" + String(PIN_IR_SEND) + ",\"tvbgone\":{\"running\":" +
        String(s_tbgRunning ? "true" : "false") + ",\"progress\":" + String(s_tbgIdx) +
        ",\"total\":" + String(kTvBGoneCount) + "},\"brands\":[";
    for (size_t i = 0; i < kBrandCount; i++) {
        if (i) out += ",";
        out += "{\"id\":\"" + String(kBrands[i].id) +
               "\",\"label\":\"" + String(kBrands[i].label) + "\",\"buttons\":[";
        for (size_t j = 0; j < kBrands[i].count; j++) {
            if (j) out += ",";
            out += "\"" + String(kBrands[i].codes[j].button) + "\"";
        }
        out += "]}";
    }
    out += "]}";
    return out;
}

// ============================================================================
// Saved Custom IR Buttons (/ir_codes.json on SD or LittleFS)
// ============================================================================
static const char* kIrCodesPath = "/ir_codes.json";

static fs::FS& irStoreFs() {
    if (hw::sdMount()) return SD_MMC;
    return LittleFS;
}

static void loadSavedDoc(JsonDocument& doc) {
    fs::FS& fs = irStoreFs();
    if (!fs.exists(kIrCodesPath)) {
        doc.to<JsonArray>();
        return;
    }
    File f = fs.open(kIrCodesPath, FILE_READ);
    if (!f) { doc.to<JsonArray>(); return; }
    DeserializationError err = deserializeJson(doc, f);
    f.close();
    if (err || !doc.is<JsonArray>()) doc.to<JsonArray>();
}

static bool writeSavedDoc(const JsonDocument& doc) {
    fs::FS& fs = irStoreFs();
    File f = fs.open(kIrCodesPath, FILE_WRITE);
    if (!f) return false;
    bool ok = (serializeJson(doc, f) > 0);
    f.close();
    return ok;
}

String savedListJson() {
    JsonDocument doc;
    loadSavedDoc(doc);
    String out;
    serializeJson(doc, out);
    return out;
}

bool saveCode(const String& name, const String& proto, const String& codeHex,
              uint16_t bits, const String& rawCsv, uint16_t khz) {
    String clean = name;
    clean.trim();
    if (!clean.length() || clean.length() > 40) return false;
    if (!rawCsv.length() && !codeHex.length()) return false;

    JsonDocument doc;
    loadSavedDoc(doc);
    JsonArray arr = doc.as<JsonArray>();

    // Update existing entry with same name if present
    for (JsonObject obj : arr) {
        if (String(obj["name"] | "") == clean) {
            obj["proto"] = proto;
            obj["code"]  = codeHex;
            obj["bits"]  = bits;
            obj["raw"]   = rawCsv;
            obj["khz"]   = khz ? khz : 38;
            return writeSavedDoc(doc);
        }
    }
    if (arr.size() >= 64) return false;
    JsonObject obj = arr.add<JsonObject>();
    obj["name"]  = clean;
    obj["proto"] = proto;
    obj["code"]  = codeHex;
    obj["bits"]  = bits;
    obj["raw"]   = rawCsv;
    obj["khz"]   = khz ? khz : 38;
    return writeSavedDoc(doc);
}

bool deleteSavedCode(const String& name) {
    JsonDocument doc;
    loadSavedDoc(doc);
    JsonArray arr = doc.as<JsonArray>();
    for (size_t i = 0; i < arr.size(); i++) {
        if (String(arr[i]["name"] | "") == name) {
            arr.remove(i);
            return writeSavedDoc(doc);
        }
    }
    return false;
}

bool sendSavedCode(const String& name) {
    JsonDocument doc;
    loadSavedDoc(doc);
    JsonArray arr = doc.as<JsonArray>();
    for (JsonObject obj : arr) {
        if (String(obj["name"] | "") != name) continue;
        String proto   = obj["proto"] | "";
        String codeHex = obj["code"]  | "";
        uint16_t bits  = obj["bits"]  | 0;
        String rawCsv  = obj["raw"]   | "";
        uint16_t khz   = obj["khz"]   | 38;

        String pUp = proto; pUp.toUpperCase();
        if (pUp.length() && pUp != "UNKNOWN" && pUp != "RAW" && codeHex.length()) {
            uint64_t val = strtoull(codeHex.c_str(), nullptr, 0);
            if (sendProtocol(pUp, val, bits)) return true;
        }
        if (rawCsv.length()) {
            static uint16_t rawBuf[256];
            uint16_t n = 0;
            int start = 0;
            while (start < (int)rawCsv.length() && n < 256) {
                int comma = rawCsv.indexOf(',', start);
                String tok = (comma < 0) ? rawCsv.substring(start) : rawCsv.substring(start, comma);
                tok.trim();
                if (tok.length()) rawBuf[n++] = (uint16_t)tok.toInt();
                if (comma < 0) break;
                start = comma + 1;
            }
            if (n > 0) return sendRaw(rawBuf, n, khz ? khz : 38);
        }
        return false;
    }
    return false;
}

// ============================================================================
// Flipper Zero .ir file parser (/ir/*.ir on Micro-SD)
// Supports both `type: parsed` (NEC/NECext/Samsung32/RC5/RC6/SIRC/Kaseikyo)
// and `type: raw` (frequency + microsecond mark/space data).
// ============================================================================
static constexpr const char* FLIPPER_DIR = "/ir";

static String cleanIrFile(const String& fn) {
    String s = fn;
    s.trim();
    s.replace("..", "");
    s.replace("/", "");
    s.replace("\\", "");
    if (!s.endsWith(".ir") && !s.endsWith(".IR")) s += ".ir";
    return s;
}

static uint8_t revByte(uint8_t b) {
    b = (uint8_t)(((b & 0xF0) >> 4) | ((b & 0x0F) << 4));
    b = (uint8_t)(((b & 0xCC) >> 2) | ((b & 0x33) << 2));
    b = (uint8_t)(((b & 0xAA) >> 1) | ((b & 0x55) << 1));
    return b;
}

static void parseFlipperBytes(const String& hexStr, uint8_t out[4]) {
    out[0] = out[1] = out[2] = out[3] = 0;
    int idx = 0, pos = 0, len = hexStr.length();
    while (pos < len && idx < 4) {
        while (pos < len && (hexStr[pos] == ' ' || hexStr[pos] == '\t')) pos++;
        if (pos >= len) break;
        int end = pos;
        while (end < len && hexStr[end] != ' ' && hexStr[end] != '\t') end++;
        String tok = hexStr.substring(pos, end);
        out[idx++] = (uint8_t)strtoul(tok.c_str(), nullptr, 16);
        pos = end;
    }
}

static bool sendFlipperParsed(const String& proto, const String& addrStr, const String& cmdStr, String& errOut) {
    uint8_t a[4], c[4];
    parseFlipperBytes(addrStr, a);
    parseFlipperBytes(cmdStr, c);

    String p = proto; p.trim(); p.toUpperCase();
    if (p == "NEC") {
        // Flipper stores NEC address/command LSB-first; IRremoteESP8266 sendNEC expects MSB-first
        uint32_t code = ((uint32_t)revByte(a[0]) << 24)
                      | ((uint32_t)revByte((uint8_t)~a[0]) << 16)
                      | ((uint32_t)revByte(c[0]) << 8)
                      | ((uint32_t)revByte((uint8_t)~c[0]));
        return sendProtocol("NEC", code, 32);
    }
    if (p == "NECEXT") {
        uint32_t code = ((uint32_t)revByte(a[0]) << 24)
                      | ((uint32_t)revByte(a[1]) << 16)
                      | ((uint32_t)revByte(c[0]) << 8)
                      | ((uint32_t)revByte(c[1]));
        return sendProtocol("NEC", code, 32);
    }
    if (p == "SAMSUNG32") {
        uint32_t code = ((uint32_t)revByte(a[0]) << 24)
                      | ((uint32_t)revByte(a[0]) << 16)
                      | ((uint32_t)revByte(c[0]) << 8)
                      | ((uint32_t)revByte((uint8_t)~c[0]));
        return sendProtocol("SAMSUNG", code, 32);
    }
    if (p == "SIRC" || p == "SIRC15" || p == "SIRC20") {
        uint16_t bits = (p == "SIRC20") ? 20 : ((p == "SIRC15") ? 15 : 12);
        // Sony SIRC: 7-bit command (LSB first) + 5/8/13-bit address (LSB first)
        uint32_t addr = (uint32_t)a[0] | ((uint32_t)a[1] << 8);
        uint32_t raw  = ((uint32_t)(c[0] & 0x7F)) | (addr << 7);
        // Reverse `bits` bits for IRremoteESP8266 sendSony (MSB-first input)
        uint64_t code = 0;
        for (uint16_t i = 0; i < bits; i++) {
            code = (code << 1) | ((raw >> i) & 1U);
        }
        return sendProtocol("SONY", code, bits, 2);
    }
    if (p == "RC5" || p == "RC5X") {
        uint16_t addr = a[0] & 0x1F;
        uint16_t cmd  = c[0] & 0x3F;
        uint64_t code = (1ULL << 11) | ((uint64_t)addr << 6) | cmd;
        if (p == "RC5X" && (c[0] & 0x40)) code &= ~(1ULL << 11);
        return sendProtocol("RC5", code, 12);
    }
    if (p == "RC6") {
        uint32_t code = ((uint32_t)a[0] << 8) | c[0];
        return sendProtocol("RC6", code, 20);
    }
    if (p == "KASEIKYO") {
        uint64_t code = ((uint64_t)a[0] << 40) | ((uint64_t)a[1] << 32)
                      | ((uint64_t)a[2] << 24) | ((uint64_t)c[0] << 16)
                      | ((uint64_t)c[1] << 8)  | (uint64_t)c[2];
        return sendProtocol("PANASONIC", code, 48);
    }
    errOut = "Unsupported Flipper IR protocol: " + proto;
    return false;
}

String flipperListJson() {
    JsonDocument doc;
    JsonArray arr = doc.to<JsonArray>();
    if (hw::sdMount()) {
        if (!SD_MMC.exists(FLIPPER_DIR)) SD_MMC.mkdir(FLIPPER_DIR);
        File dir = SD_MMC.open(FLIPPER_DIR);
        if (dir && dir.isDirectory()) {
            File f = dir.openNextFile();
            while (f) {
                if (!f.isDirectory()) {
                    String fn = String(f.name());
                    int sl = fn.lastIndexOf('/');
                    if (sl >= 0) fn = fn.substring(sl + 1);
                    String lo = fn; lo.toLowerCase();
                    if (lo.endsWith(".ir")) {
                        JsonObject o = arr.add<JsonObject>();
                        o["name"] = fn;
                        o["size"] = (uint32_t)f.size();
                    }
                }
                f.close();
                f = dir.openNextFile();
            }
            dir.close();
        }
    }
    String out;
    serializeJson(doc, out);
    return out;
}

String flipperSignalsJson(const String& filename) {
    JsonDocument doc;
    JsonArray arr = doc.to<JsonArray>();
    if (!hw::sdMount()) {
        String out; serializeJson(doc, out); return out;
    }
    String path = String(FLIPPER_DIR) + "/" + cleanIrFile(filename);
    File f = SD_MMC.open(path.c_str(), FILE_READ);
    if (!f) {
        String out; serializeJson(doc, out); return out;
    }

    String curName, curType, curProto, curAddr, curCmd;
    uint32_t curFreq = 38000;
    auto flushSig = [&]() {
        if (!curName.length()) return;
        JsonObject o = arr.add<JsonObject>();
        o["name"]  = curName;
        o["type"]  = curType.length() ? curType : "unknown";
        if (curProto.length()) o["protocol"] = curProto;
        if (curAddr.length())  o["address"]  = curAddr;
        if (curCmd.length())   o["command"]  = curCmd;
        if (curType == "raw")  o["frequency"] = curFreq;
        curName = ""; curType = ""; curProto = ""; curAddr = ""; curCmd = ""; curFreq = 38000;
    };

    while (f.available() && arr.size() < 200) {
        String line = f.readStringUntil('\n');
        line.trim();
        if (!line.length() || line.startsWith("#")) continue;
        int colon = line.indexOf(':');
        if (colon < 0) continue;
        String k = line.substring(0, colon); k.trim();
        String v = line.substring(colon + 1); v.trim();
        if (k == "name") {
            flushSig();
            curName = v;
        } else if (k == "type") {
            curType = v;
        } else if (k == "protocol") {
            curProto = v;
        } else if (k == "address") {
            curAddr = v;
        } else if (k == "command") {
            curCmd = v;
        } else if (k == "frequency") {
            curFreq = (uint32_t)v.toInt();
        }
    }
    flushSig();
    f.close();

    String out;
    serializeJson(doc, out);
    return out;
}

bool flipperSend(const String& filename, const String& signalName, String& errOut) {
    if (!hw::sdMount()) { errOut = "Micro-SD card not mounted"; return false; }
    String path = String(FLIPPER_DIR) + "/" + cleanIrFile(filename);
    File f = SD_MMC.open(path.c_str(), FILE_READ);
    if (!f) { errOut = "Cannot open " + path; return false; }

    bool inTarget = false;
    String curType, curProto, curAddr, curCmd, curData;
    uint32_t curFreq = 38000;

    while (f.available()) {
        String line = f.readStringUntil('\n');
        line.trim();
        if (!line.length() || line.startsWith("#")) continue;
        int colon = line.indexOf(':');
        if (colon < 0) continue;
        String k = line.substring(0, colon); k.trim();
        String v = line.substring(colon + 1); v.trim();

        if (k == "name") {
            if (inTarget) break; // finished target block
            if (v.equalsIgnoreCase(signalName)) {
                inTarget = true;
                curType = ""; curProto = ""; curAddr = ""; curCmd = ""; curData = ""; curFreq = 38000;
            }
        } else if (inTarget) {
            if      (k == "type")      curType  = v;
            else if (k == "protocol")  curProto = v;
            else if (k == "address")   curAddr  = v;
            else if (k == "command")   curCmd   = v;
            else if (k == "frequency") curFreq  = (uint32_t)v.toInt();
            else if (k == "data")      curData  = v;
        }
    }
    f.close();

    if (!inTarget) {
        errOut = "Signal '" + signalName + "' not found in " + filename;
        return false;
    }

    if (curType.equalsIgnoreCase("parsed")) {
        return sendFlipperParsed(curProto, curAddr, curCmd, errOut);
    }
    if (curType.equalsIgnoreCase("raw")) {
        std::vector<uint16_t> timings;
        timings.reserve(128);
        int pos = 0, len = curData.length();
        while (pos < len && timings.size() < 1024) {
            while (pos < len && (curData[pos] == ' ' || curData[pos] == '\t')) pos++;
            if (pos >= len) break;
            int end = pos;
            while (end < len && curData[end] != ' ' && curData[end] != '\t') end++;
            long val = curData.substring(pos, end).toInt();
            if (val > 0 && val <= 65535) timings.push_back((uint16_t)val);
            pos = end;
        }
        if (timings.empty()) { errOut = "Empty raw IR data"; return false; }
        uint16_t khz = (curFreq >= 10000 && curFreq <= 100000) ? (uint16_t)(curFreq / 1000) : 38;
        return sendRaw(timings.data(), (uint16_t)timings.size(), khz);
    }

    errOut = "Unknown Flipper signal type: " + curType;
    return false;
}

bool flipperSave(const String& filename, const String& content, String& errOut) {
    if (!hw::sdMount()) { errOut = "Micro-SD card not mounted"; return false; }
    if (!SD_MMC.exists(FLIPPER_DIR)) SD_MMC.mkdir(FLIPPER_DIR);
    String path = String(FLIPPER_DIR) + "/" + cleanIrFile(filename);
    File f = SD_MMC.open(path.c_str(), FILE_WRITE);
    if (!f) { errOut = "Cannot write " + path; return false; }
    size_t wr = f.write((const uint8_t*)content.c_str(), content.length());
    f.close();
    if (wr != content.length()) { errOut = "Incomplete SD write"; return false; }
    logLine("ir: saved Flipper file " + path + " (" + String(wr) + " B)");
    return true;
}

bool flipperDelete(const String& filename) {
    if (!hw::sdMount()) return false;
    String path = String(FLIPPER_DIR) + "/" + cleanIrFile(filename);
    return SD_MMC.remove(path.c_str());
}

bool executeAction(const String& spec) {
    if (!spec.startsWith("IR:")) return false;
    String body = spec.substring(3);
    int c1 = body.indexOf(':');
    if (c1 < 0) return false;
    String kind = body.substring(0, c1);
    String rest = body.substring(c1 + 1);

    if (kind.equalsIgnoreCase("TV")) {
        int c2 = rest.indexOf(':');
        if (c2 < 0) return false;
        return sendTvButton(rest.substring(0, c2), rest.substring(c2 + 1));
    }
    if (kind.equalsIgnoreCase("FLIPPER")) {
        int c2 = rest.indexOf(':');
        if (c2 < 0) return false;
        String err;
        bool ok = flipperSend(rest.substring(0, c2), rest.substring(c2 + 1), err);
        if (!ok) logLine("ir macro flipper err: " + err);
        return ok;
    }
    if (kind.equalsIgnoreCase("SAVED")) {
        return sendSavedCode(rest);
    }
    if (kind.equalsIgnoreCase("PROTO")) {
        int c2 = rest.indexOf(':');
        if (c2 < 0) return false;
        String proto = rest.substring(0, c2);
        String rem   = rest.substring(c2 + 1);
        int c3 = rem.indexOf(':');
        String hexStr = (c3 < 0) ? rem : rem.substring(0, c3);
        uint16_t bits = (c3 < 0) ? 0   : (uint16_t)rem.substring(c3 + 1).toInt();
        return sendProtocol(proto, strtoull(hexStr.c_str(), nullptr, 0), bits);
    }
    return false;
}

} // namespace ir
