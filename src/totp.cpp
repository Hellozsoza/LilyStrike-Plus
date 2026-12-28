// ============================================================================
// totp.cpp - Pocket TOTP Hardware Token (RFC 6238 HMAC-SHA1)
// ============================================================================
#include "totp.h"
#include "config.h"
#include "crypt.h"
#include "ducky.h"
#include "hw.h"
#include "phys_ui.h"
#include "scheduler.h"
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <SD_MMC.h>
#include <mbedtls/md.h>
#include <time.h>
#include <vector>

namespace totp {

namespace {

struct Account {
    String   name;
    String   issuer;
    String   secret;   // Base32 (uppercase, stripped)
    uint8_t  digits = 6;
    uint16_t period = 30;
};

static std::vector<Account> s_accounts;
static bool     s_loaded      = false;
static int      s_displayIdx  = -1;
static uint32_t s_lastDrawSec = 0;

static constexpr const char* TOTP_PATH = "/totp.enc";

static int b32Val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a';
    if (c >= '2' && c <= '7') return 26 + (c - '2');
    return -1;
}

static size_t base32Decode(const String& in, uint8_t* out, size_t maxOut) {
    uint32_t buf = 0;
    int bits = 0;
    size_t len = 0;
    for (size_t i = 0; i < in.length(); i++) {
        char c = in[i];
        if (c == ' ' || c == '-' || c == '=' || c == '\r' || c == '\n') continue;
        int v = b32Val(c);
        if (v < 0) return 0;
        buf = (buf << 5) | (uint32_t)v;
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            if (len < maxOut) out[len++] = (uint8_t)((buf >> bits) & 0xFF);
        }
    }
    return len;
}

static String computeTotp(const Account& acc, uint64_t epoch, uint16_t* remOut = nullptr) {
    uint16_t period = acc.period ? acc.period : 30;
    uint8_t  digits = (acc.digits == 8) ? 8 : 6;
    if (remOut) *remOut = (uint16_t)(period - (epoch % period));

    uint8_t key[64];
    size_t keyLen = base32Decode(acc.secret, key, sizeof(key));
    if (keyLen == 0) return "------";

    uint64_t counter = epoch / period;
    uint8_t msg[8];
    for (int i = 7; i >= 0; i--) {
        msg[i] = (uint8_t)(counter & 0xFF);
        counter >>= 8;
    }

    uint8_t hmac[20];
    const mbedtls_md_info_t* md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA1);
    if (!md || mbedtls_md_hmac(md, key, keyLen, msg, sizeof(msg), hmac) != 0) {
        return "------";
    }

    uint8_t offset = hmac[19] & 0x0F;
    uint32_t bin = ((uint32_t)(hmac[offset]     & 0x7F) << 24)
                 | ((uint32_t)(hmac[offset + 1] & 0xFF) << 16)
                 | ((uint32_t)(hmac[offset + 2] & 0xFF) << 8)
                 | ((uint32_t)(hmac[offset + 3] & 0xFF));

    uint32_t mod = (digits == 8) ? 100000000UL : 1000000UL;
    uint32_t otp = bin % mod;
    char fmt[12];
    snprintf(fmt, sizeof(fmt), (digits == 8) ? "%08lu" : "%06lu", (unsigned long)otp);
    return String(fmt);
}

static bool saveAll() {
    JsonDocument doc;
    JsonArray arr = doc.to<JsonArray>();
    for (const auto& a : s_accounts) {
        JsonObject o = arr.add<JsonObject>();
        o["name"]   = a.name;
        o["issuer"] = a.issuer;
        o["secret"] = a.secret;
        o["digits"] = a.digits;
        o["period"] = a.period;
    }
    String raw;
    serializeJson(doc, raw);

    if (hw::sdMount()) {
        return encryptToFile(TOTP_PATH, raw);
    }
    // LittleFS fallback when SD is not inserted
    File f = LittleFS.open(TOTP_PATH, FILE_WRITE);
    if (!f) return false;
    size_t wr = f.print(raw);
    f.close();
    return wr == raw.length();
}

static void loadAll() {
    if (s_loaded) return;
    s_loaded = true;
    s_accounts.clear();

    String raw;
    bool ok = false;
    if (hw::sdMount()) {
        ok = decryptFromFile(TOTP_PATH, raw);
    }
    if (!ok && LittleFS.exists(TOTP_PATH)) {
        File f = LittleFS.open(TOTP_PATH, FILE_READ);
        if (f) { raw = f.readString(); f.close(); ok = raw.length() > 0; }
    }
    if (!ok || !raw.length()) return;

    JsonDocument doc;
    if (deserializeJson(doc, raw) != DeserializationError::Ok) return;
    JsonArray arr = doc.as<JsonArray>();
    for (JsonObject o : arr) {
        Account a;
        a.name   = o["name"]   | "";
        a.issuer = o["issuer"] | "";
        a.secret = o["secret"] | "";
        a.digits = o["digits"] | 6;
        a.period = o["period"] | 30;
        if (a.name.length() && a.secret.length()) s_accounts.push_back(a);
    }
}

static String urlDecode(const String& s) {
    String out;
    out.reserve(s.length());
    for (size_t i = 0; i < s.length(); i++) {
        if (s[i] == '%' && i + 2 < s.length()) {
            char hex[3] = { s[i + 1], s[i + 2], 0 };
            out += (char)strtol(hex, nullptr, 16);
            i += 2;
        } else if (s[i] == '+') {
            out += ' ';
        } else {
            out += s[i];
        }
    }
    return out;
}

} // anonymous namespace

void init() {
    loadAll();
}

void syncClock(uint32_t epoch) {
    scheduler::setClock(epoch);
    physui::requestRedraw(physui::PAGE_TOTP);
    physui::requestRedraw(physui::PAGE_CLOCK);
}

void handle() {
    // Push redraw to physical UI TOTP page only when the second actually ticks
    if (physui::currentPage() == physui::PAGE_TOTP) {
        time_t now = time(nullptr);
        static uint32_t s_lastPhysSec = 0;
        if (now >= 1700000000 && (uint32_t)now != s_lastPhysSec) {
            s_lastPhysSec = (uint32_t)now;
            physui::requestRedraw(physui::PAGE_TOTP);
        }
    }
    if (s_displayIdx < 0) return;
    loadAll();
    if (s_displayIdx >= (int)s_accounts.size()) {
        s_displayIdx = -1;
        return;
    }
    time_t now = time(nullptr);
    if (now < 1700000000) return;
    if ((uint32_t)now == s_lastDrawSec) return;
    s_lastDrawSec = (uint32_t)now;

    const Account& acc = s_accounts[s_displayIdx];
    uint16_t rem = 30;
    String code = computeTotp(acc, (uint64_t)now, &rem);
    String formatted = (code.length() == 6)
        ? (code.substring(0, 3) + " " + code.substring(3))
        : code;
    uint16_t period = acc.period ? acc.period : 30;
    int pct = (int)((rem * 100) / period);
    uint16_t col = (rem <= 5) ? 0xF800 : 0x8E0F; // red when <=5s left, else Gruvbox teal
    String title = acc.issuer.length() ? (acc.issuer + ": " + acc.name) : acc.name;
    hw::screenProgress(title, formatted + " (" + String(rem) + "s)", pct, col);
}

String listJson() {
    loadAll();
    time_t now = time(nullptr);
    bool timeValid = (now >= 1700000000);

    JsonDocument doc;
    doc["timeValid"]  = timeValid;
    doc["epoch"]      = timeValid ? (uint32_t)now : 0;
    doc["displayIdx"] = s_displayIdx;
    JsonArray arr = doc["accounts"].to<JsonArray>();
    for (size_t i = 0; i < s_accounts.size(); i++) {
        const auto& a = s_accounts[i];
        JsonObject o = arr.add<JsonObject>();
        o["idx"]    = i;
        o["name"]   = a.name;
        o["issuer"] = a.issuer;
        o["digits"] = a.digits;
        o["period"] = a.period;
        if (timeValid) {
            uint16_t rem = 30;
            o["code"]      = computeTotp(a, (uint64_t)now, &rem);
            o["remaining"] = rem;
        } else {
            o["code"]      = "------";
            o["remaining"] = 0;
        }
    }
    String out;
    serializeJson(doc, out);
    return out;
}

bool addAccount(const String& name, const String& issuer, const String& secretB32,
                uint8_t digits, uint16_t period, String& errOut) {
    loadAll();
    String cleanName = name; cleanName.trim();
    String cleanSec  = secretB32; cleanSec.trim(); cleanSec.toUpperCase();
    cleanSec.replace(" ", ""); cleanSec.replace("-", "");
    if (!cleanName.length()) { errOut = "Account name required"; return false; }
    if (!cleanSec.length())  { errOut = "Base32 secret required"; return false; }

    uint8_t test[64];
    if (base32Decode(cleanSec, test, sizeof(test)) == 0) {
        errOut = "Invalid Base32 secret";
        return false;
    }

    Account a;
    a.name   = cleanName;
    a.issuer = issuer; a.issuer.trim();
    a.secret = cleanSec;
    a.digits = (digits == 8) ? 8 : 6;
    a.period = (period >= 10 && period <= 120) ? period : 30;
    s_accounts.push_back(a);
    if (!saveAll()) {
        s_accounts.pop_back();
        errOut = "Failed to save encrypted TOTP store";
        return false;
    }
    logLine("totp: added account " + a.name);
    return true;
}

bool addFromUri(const String& otpauthUri, String& errOut) {
    String u = otpauthUri; u.trim();
    if (!u.startsWith("otpauth://totp/")) {
        errOut = "URI must start with otpauth://totp/";
        return false;
    }
    int qPos = u.indexOf('?');
    if (qPos < 0) { errOut = "Missing query parameters in otpauth URI"; return false; }

    String label = urlDecode(u.substring(15, qPos));
    String query = u.substring(qPos + 1);
    String issuer, name = label;
    int col = label.indexOf(':');
    if (col >= 0) {
        issuer = label.substring(0, col);
        name   = label.substring(col + 1);
    }

    String secret;
    uint8_t digits = 6;
    uint16_t period = 30;
    int pos = 0;
    while (pos < (int)query.length()) {
        int amp = query.indexOf('&', pos);
        if (amp < 0) amp = query.length();
        String pair = query.substring(pos, amp);
        int eq = pair.indexOf('=');
        if (eq > 0) {
            String k = pair.substring(0, eq); k.toLowerCase();
            String v = urlDecode(pair.substring(eq + 1));
            if (k == "secret")      secret = v;
            else if (k == "issuer") issuer = v;
            else if (k == "digits") digits = (uint8_t)v.toInt();
            else if (k == "period") period = (uint16_t)v.toInt();
        }
        pos = amp + 1;
    }
    return addAccount(name, issuer, secret, digits, period, errOut);
}

bool deleteAccount(size_t idx) {
    loadAll();
    if (idx >= s_accounts.size()) return false;
    if (s_displayIdx == (int)idx) s_displayIdx = -1;
    else if (s_displayIdx > (int)idx) s_displayIdx--;
    s_accounts.erase(s_accounts.begin() + idx);
    return saveAll();
}

bool displayOnScreen(int idx) {
    loadAll();
    if (idx < 0) {
        s_displayIdx = -1;
        return true;
    }
    if (idx >= (int)s_accounts.size()) return false;
    s_displayIdx = idx;
    s_lastDrawSec = 0;
    handle();
    return true;
}

bool typeCode(size_t idx, String& errOut) {
    loadAll();
    if (idx >= s_accounts.size()) { errOut = "Invalid account index"; return false; }
    time_t now = time(nullptr);
    if (now < 1700000000) { errOut = "Clock not synced (sync from browser or WiFi NTP first)"; return false; }
    String code = computeTotp(s_accounts[idx], (uint64_t)now);
    if (code.startsWith("-")) { errOut = "Failed to generate code"; return false; }
    for (size_t i = 0; i < code.length(); i++) {
        String ch(code[i]);
        ducky::hidKey(ch, true);
        delay(18);
        ducky::hidKey(ch, false);
        delay(12);
    }
    return true;
}

size_t accountCount() {
    loadAll();
    return s_accounts.size();
}

bool getLiveCode(size_t idx, String& labelOut, String& codeOut, uint16_t& remOut, uint16_t& periodOut) {
    loadAll();
    if (idx >= s_accounts.size()) return false;
    const Account& a = s_accounts[idx];
    labelOut  = a.issuer.length() ? (a.issuer + ":" + a.name) : a.name;
    periodOut = a.period ? a.period : 30;
    time_t now = time(nullptr);
    if (now < 1700000000) {
        codeOut = "SYNC CLK";
        remOut  = 0;
        return true;
    }
    codeOut = computeTotp(a, (uint64_t)now, &remOut);
    return true;
}

} // namespace totp
