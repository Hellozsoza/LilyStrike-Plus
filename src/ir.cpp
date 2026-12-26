// ============================================================================
// ir.cpp - Infrared TV Remote Emulator & TV-B-Gone (T-Dongle S3 Plus, GPIO7)
// ============================================================================
#include "ir.h"
#include "pins.h"
#include "config.h"
#include "hw.h"
#include <IRremoteESP8266.h>
#include <IRsend.h>
#include <IRrecv.h>
#include <IRutils.h>
#include <ArduinoJson.h>
#include <SD_MMC.h>
#include <LittleFS.h>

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
// IR Recording (external 38 kHz IR receiver on Qwiic GPIO44 / GPIO43)
// ============================================================================
static IRrecv* s_irrecv = nullptr;
static decode_results s_res;
static bool s_recording = false;
static uint8_t s_recvPin = PIN_IR_RECV;

struct CapturedIr {
    bool     valid = false;
    uint32_t seq   = 0;
    String   proto;
    String   codeHex;
    uint16_t bits  = 0;
    String   rawCsv;
    uint16_t rawCount = 0;
    uint16_t khz   = 38;
};
static CapturedIr s_cap;

static bool isValidRecvPin(uint8_t pin) {
    // Allow Qwiic pins (44, 43) and optional spare I2C/PDM pins (10, 11, 8, 9)
    return pin == 44 || pin == 43 || pin == 10 || pin == 11 || pin == 8 || pin == 9;
}

bool startRecord(uint8_t pin) {
    if (!isValidRecvPin(pin)) pin = PIN_IR_RECV;
    irLock();
    if (s_irrecv && s_recvPin != pin) {
        s_irrecv->disableIRIn();
        delete s_irrecv;
        s_irrecv = nullptr;
    }
    s_recvPin = pin;
    if (!s_irrecv) {
        s_irrecv = new IRrecv(s_recvPin, 512, 50, true);
    }
    s_irrecv->enableIRIn();
    s_irrecv->resume();
    s_recording = true;
    irUnlock();
    logLine("ir: recording started on GPIO" + String(s_recvPin));
    return true;
}

void stopRecord() {
    irLock();
    s_recording = false;
    if (s_irrecv) s_irrecv->disableIRIn();
    irUnlock();
    logLine("ir: recording stopped");
}

bool isRecording() { return s_recording; }

void handle() {
    if (!s_recording || !s_irrecv) return;
    if (!s_irrecv->decode(&s_res)) return;

    if (!s_res.repeat && s_res.rawlen > 4) {
        irLock();
        s_cap.valid = true;
        s_cap.seq++;
        s_cap.proto = typeToString(s_res.decode_type);
        s_cap.codeHex = "0x" + uint64ToString(s_res.value, 16);
        s_cap.bits = s_res.bits;
        s_cap.khz = 38;

        uint16_t rawLen = getCorrectedRawLength(&s_res);
        uint16_t* rawArr = resultToRawArray(&s_res);
        s_cap.rawCsv = "";
        s_cap.rawCount = 0;
        if (rawArr) {
            uint16_t limit = rawLen > 256 ? 256 : rawLen;
            s_cap.rawCsv.reserve(limit * 6);
            for (uint16_t i = 0; i < limit; i++) {
                if (i) s_cap.rawCsv += ",";
                s_cap.rawCsv += String(rawArr[i]);
            }
            s_cap.rawCount = limit;
            delete[] rawArr;
        }
        String logMsg = "ir: captured " + s_cap.proto + " " + s_cap.codeHex +
                        " (" + String(s_cap.bits) + "b, " + String(s_cap.rawCount) + " raw)";
        irUnlock();
        logLine(logMsg);
    }
    s_irrecv->resume();
}

String recordStatusJson() {
    JsonDocument doc;
    irLock();
    doc["recording"]  = s_recording;
    doc["pin"]        = s_recvPin;
    doc["hasCapture"] = s_cap.valid;
    doc["seq"]        = s_cap.seq;
    if (s_cap.valid) {
        doc["proto"]    = s_cap.proto;
        doc["code"]     = s_cap.codeHex;
        doc["bits"]     = s_cap.bits;
        doc["raw"]      = s_cap.rawCsv;
        doc["rawCount"] = s_cap.rawCount;
        doc["khz"]      = s_cap.khz;
    }
    irUnlock();
    String out;
    serializeJson(doc, out);
    return out;
}

// ============================================================================
// Saved Custom / Recorded IR Buttons (/ir_codes.json on SD or LittleFS)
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

} // namespace ir
