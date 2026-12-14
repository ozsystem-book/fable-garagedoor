// =============================================================================
// app_config.cpp
//   NVS persistence implementation of the Settings class
//   - uses Preferences (NVS), change-detecting write (skip if the value is the same → minimal page wear)
//   - returns false on a failed value check, with NVS unchanged
// =============================================================================
#include "app_config.h"
#include <Preferences.h>
#include <stdlib.h>   // labs()

// Global instance
Settings settings;

// Trigger source → string (used in the log format)
const char* triggerSourceName(TriggerSource s) {
  switch (s) {
    case SRC_HOMEKIT:    return "HOMEKIT";
    case SRC_WEB:        return "WEB";
    case SRC_CLI:        return "CLI";
    case SRC_BUTTON:     return "BUTTON";
    case SRC_AUTO:       return "AUTO";
    case SRC_AUTOMATION: return "AUTOMATION";
    default:             return "UNKNOWN";
  }
}

// =====================================================================
// Load
// =====================================================================
// Load values from NVS. If a key is absent, keep the default and do not store it in NVS
// (it is first written to NVS at the first set() → minimal wear)
void Settings::begin() {
  Preferences p;
  if (p.begin(NVS_NS_CFG, true)) {          // read-only
    _gmtOffsetSec = p.getInt   (NVS_KEY_GMT_OFFSET,   DEFAULT_GMT_OFFSET_SEC);
    _logLevel     = (LogLevel)p.getUChar(NVS_KEY_LOG_LEVEL, DEFAULT_LOG_LEVEL);
    _hsLogLevel   = p.getUChar (NVS_KEY_HS_LOG_LEVEL, 0);
    _ledBright    = p.getUChar (NVS_KEY_LED_BRIGHT,   DEFAULT_LED_BRIGHTNESS);
    _obstEnabled  = p.getBool  (NVS_KEY_OBST_ENABLED, OBST_DEFAULT_ENABLED);
    _txPower      = p.getLong  (NVS_KEY_TX_POWER,     DEFAULT_TX_POWER);   // may be negative → getLong
    _apChannel    = p.getUChar (NVS_KEY_AP_CHANNEL,   DEFAULT_AP_CHANNEL);
    _webUser      = p.getString(NVS_KEY_WEB_USER,     "admin");
    _webPass      = p.getString(NVS_KEY_WEB_PASS,     "change-me");
    _setupCode    = p.getString(NVS_KEY_SETUP_CODE,   HK_DEFAULT_SETUP_CODE);
    _mailEnabled  = p.getBool  (NVS_KEY_MAIL_ENABLED, false);
    _mailFrom     = p.getString(NVS_KEY_MAIL_FROM,    "");
    _mailPass     = p.getString(NVS_KEY_MAIL_PASS,    "");
    _mailTo       = p.getString(NVS_KEY_MAIL_TO,      "");
    _mailEvtMask  = p.getUChar (NVS_KEY_MAIL_EVT_MASK, 0xFF);
    p.end();
  }
  // mail_last_ip is not stored in NVS (RAM only).
  //   it is only for IP change detection within the boot session, so persistence is unnecessary,
  //   and writing it on every boot was a cause of flash wear, so it was removed.
  _mailLastIp = "";
}

// =====================================================================
// Restore defaults
// =====================================================================
void Settings::resetToDefaults() {
  _gmtOffsetSec = DEFAULT_GMT_OFFSET_SEC;
  _logLevel     = DEFAULT_LOG_LEVEL;
  _hsLogLevel   = 0;
  _ledBright    = DEFAULT_LED_BRIGHTNESS;
  _obstEnabled  = OBST_DEFAULT_ENABLED;
  _txPower      = DEFAULT_TX_POWER;
  _apChannel    = DEFAULT_AP_CHANNEL;
  _webUser      = "admin";
  _webPass      = "change-me";
  _setupCode    = HK_DEFAULT_SETUP_CODE;
  _mailEnabled  = false;
  _mailFrom     = "";
  _mailPass     = "";
  _mailTo       = "";
  _mailEvtMask  = 0xFF;
  _mailLastIp   = "";

  Preferences p;
  p.begin(NVS_NS_CFG, false);
  p.clear();                    // delete the whole namespace (including the Wi-Fi credentials)
  p.end();
}

// =====================================================================
// Setters - change-detecting write
// =====================================================================
#define NVS_PUT(fn, key, val)                 \
  do {                                        \
    Preferences p;                            \
    p.begin(NVS_NS_CFG, false);               \
    p.fn(key, val);                           \
    p.end();                                  \
  } while (0)

bool Settings::setGmtOffsetSec(int32_t v) {
  if (v < -43200 || v > 50400) return false;      // -12h ~ +14h
  if (_gmtOffsetSec == v) return true;
  _gmtOffsetSec = v;
  NVS_PUT(putInt, NVS_KEY_GMT_OFFSET, v);
  return true;
}

bool Settings::setLogLevel(uint8_t v) {
  if (v > LOG_ALL) return false;
  if (_logLevel == (LogLevel)v) return true;
  _logLevel = (LogLevel)v;
  NVS_PUT(putUChar, NVS_KEY_LOG_LEVEL, v);
  return true;
}

bool Settings::setHsLogLevel(uint8_t v) {
  if (v > 2) return false;                        // HomeSpan log level 0~2
  if (_hsLogLevel == v) return true;
  _hsLogLevel = v;
  NVS_PUT(putUChar, NVS_KEY_HS_LOG_LEVEL, v);
  return true;
}

bool Settings::setLedBrightness(uint8_t v) {
  if (_ledBright == v) return true;
  _ledBright = v;
  NVS_PUT(putUChar, NVS_KEY_LED_BRIGHT, v);
  return true;
}

bool Settings::setObstEnabled(bool v) {
  if (_obstEnabled == v) return true;
  _obstEnabled = v;
  NVS_PUT(putBool, NVS_KEY_OBST_ENABLED, v);
  return true;
}

// TX power: snap an arbitrary integer to the nearest valid wifi_power_t value.
//   0 = keep the chip default (maximum).
static int32_t snapTxPower(long p) {
  static const int valid[] = {-4, 8, 20, 28, 34, 44, 52, 60, 68, 74, 76, 78};
  if (p == 0) return 0;
  long best = valid[0], bd = labs(p - valid[0]);
  for (unsigned i = 1; i < sizeof(valid) / sizeof(valid[0]); i++) {
    long d = labs(p - valid[i]);
    if (d < bd) { bd = d; best = valid[i]; }
  }
  return (int32_t)best;
}

bool Settings::setTxPower(int32_t v) {
  int32_t snapped = snapTxPower(v);
  if (_txPower == snapped) return true;
  _txPower = snapped;
  NVS_PUT(putLong, NVS_KEY_TX_POWER, snapped);   // may be negative → putLong
  return true;
}

bool Settings::setApChannel(uint8_t v) {
  if (v < 1 || v > 13) return false;
  if (_apChannel == v) return true;
  _apChannel = v;
  NVS_PUT(putUChar, NVS_KEY_AP_CHANNEL, v);
  return true;
}

bool Settings::setWebUser(const String& v) {
  if (v.length() == 0 || v.length() > 32) return false;
  if (_webUser == v) return true;
  _webUser = v;
  NVS_PUT(putString, NVS_KEY_WEB_USER, v);
  return true;
}

bool Settings::setWebPass(const String& v) {
  if (v.length() < 4 || v.length() > 64) return false;
  if (_webPass == v) return true;
  _webPass = v;
  NVS_PUT(putString, NVS_KEY_WEB_PASS, v);
  return true;
}

bool Settings::setSetupCode(const String& v) {
  // only 8 digits allowed
  if (v.length() != 8) return false;
  for (size_t i = 0; i < 8; i++)
    if (!isdigit((int)v[i])) return false;
  if (_setupCode == v) return true;
  _setupCode = v;
  NVS_PUT(putString, NVS_KEY_SETUP_CODE, v);
  return true;
}

bool Settings::setMailEnabled(bool v) {
  if (_mailEnabled == v) return true;
  _mailEnabled = v;
  NVS_PUT(putBool, NVS_KEY_MAIL_ENABLED, v);
  return true;
}

bool Settings::setMailFrom(const String& v) {
  if (v.length() > 64) return false;
  if (_mailFrom == v) return true;
  _mailFrom = v;
  NVS_PUT(putString, NVS_KEY_MAIL_FROM, v);
  return true;
}

bool Settings::setMailPass(const String& v) {
  if (v.length() > 64) return false;
  if (_mailPass == v) return true;
  _mailPass = v;
  NVS_PUT(putString, NVS_KEY_MAIL_PASS, v);
  return true;
}

bool Settings::setMailTo(const String& v) {
  if (v.length() > 64) return false;
  if (_mailTo == v) return true;
  _mailTo = v;
  NVS_PUT(putString, NVS_KEY_MAIL_TO, v);
  return true;
}

bool Settings::setMailEventMask(uint8_t v) {
  if (_mailEvtMask == v) return true;
  _mailEvtMask = v;
  NVS_PUT(putUChar, NVS_KEY_MAIL_EVT_MASK, v);
  return true;
}

// RAM only - no NVS write
bool Settings::setMailLastIp(const String& v) {
  _mailLastIp = v;
  return true;
}
