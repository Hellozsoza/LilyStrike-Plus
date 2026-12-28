// ============================================================================
// totp.h - Pocket TOTP Hardware Token (RFC 6238, Encrypted Storage + TFT + HID)
// ============================================================================
#pragma once
#include <Arduino.h>

namespace totp {

void init();
void handle();                                   // call from loop() for live TFT refresh

String listJson();                               // accounts + live 6-digit codes + remaining sec
bool addAccount(const String& name, const String& issuer, const String& secretB32,
                uint8_t digits, uint16_t period, String& errOut);
bool addFromUri(const String& otpauthUri, String& errOut);
bool deleteAccount(size_t idx);

bool displayOnScreen(int idx);                   // idx < 0 stops live screen display
bool typeCode(size_t idx, String& errOut);       // types live 6-digit code via USB HID
void syncClock(uint32_t epoch);                  // set RTC epoch from browser (offline support)
size_t accountCount();
bool getLiveCode(size_t idx, String& labelOut, String& codeOut, uint16_t& remOut, uint16_t& periodOut);

} // namespace totp
