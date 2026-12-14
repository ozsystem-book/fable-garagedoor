// =============================================================================
// wifi_config.cpp — WifiManager implementation
// -----------------------------------------------------------------------------
// Purpose
//   - a simple persistent store that reads and writes the Wi-Fi credentials (SSID/PW) and
//     the AP fallback flag in our NVS namespace. The actual STA connection is handled by
//     HomeSpan, and AP mode is handled directly by startAP().
//
// Key design decisions
//   1) Use an NVS space separate from HomeSpan
//      HomeSpan also stores credentials in NVS itself, but in this firmware
//      WifiManager is the primary source of truth, and on every boot the values read
//      from WifiManager are passed to homeSpan.setWifiCredentials(). Storing twice is
//      a little inefficient, but it simplifies the code paths that handle credentials
//      in the captive portal/CLI.
//
//   2) Read the MAC directly from efuse (see startAP)
//      WiFi.macAddress() depends on the Wi-Fi stack's initialisation state and has a
//      regression bug where it returns 0 right after a flash clear or in AP-only mode.
//      esp_read_mac(mac, ESP_MAC_WIFI_STA) always returns the correct value regardless
//      of the NVS/PHY state, so it is safer.
//
//   3) Credential diagnostic log
//      On every boot, print the length/first-last/checksum of the SSID and PASS read from NVS.
//      Without ever exposing the password in plain text, this allows the following diagnoses:
//        - does every boot give the same sum → NVS consistency OK
//        - is len the expected value → no error in the input/save stage
//        - is there a space/control character at the first or last position → input contamination detected
// =============================================================================
#include "wifi_config.h"
#include "app_config.h"
#include "app_log.h"
#include <Preferences.h>
#include <esp_mac.h>          // esp_read_mac() / ESP_MAC_WIFI_STA

String WifiManager::_ssid;
String WifiManager::_pass;
WifiManager::Mode WifiManager::_mode = MODE_UNKNOWN;

// Load SSID/PW from NVS - load only, the connection is not started
//
// Prints a rich diagnostic log for debugging the next boot flow:
//   - check whether the credentials changed in a "worked yesterday, suddenly fails" scenario
//   - track whether the NVS area was damaged after a flash clear / firmware re-upload
//   - detect space/special-character contamination at the captive portal input stage
void WifiManager::begin() {
  Preferences p;
  if (p.begin(NVS_NS_CFG, true)) {
    _ssid = p.getString(NVS_KEY_WIFI_SSID, "");
    _pass = p.getString(NVS_KEY_WIFI_PASS, "");
    p.end();
  }

  // SSID diagnosis - wrapped in quotes to make leading/trailing spaces/control characters visible
  //   e.g. spaces/special characters should show as they are, like "WOO&YOON 5.1"
  //   a trailing \r, \n or space causes connection failure (the router requires an exact match)
  //   if len differs from the displayed length, there are non-ASCII characters or an encoding problem
  LOGI("WIFI", "Loaded SSID: \"%s\" (len=%u)",
       _ssid.length() ? _ssid.c_str() : "",
       (unsigned)_ssid.length());

  // Password diagnosis — never expose plain text; print only the following 4 pieces of metadata
  //
  //   [len]
  //     - 0: no password stored → AP mode (captive portal) will be entered
  //     - abnormal length: truncated when saved to NVS, or mishandled at the input stage
  //     - differs from the expected length: input with spaces, broken characters, truncation etc.
  //
  //   [first/last character]
  //     - a first/last character that is a space (0x20) or a control character (<0x20, 0x7F) means contaminated input
  //     - common when the displayed password string was copied with surrounding spaces
  //
  //   [sum]
  //     - a simple sum of all bytes. Plain text cannot be recovered, but identity can be compared
  //     - the same sum on every boot means NVS persists normally
  //     - if the sum right after saving differs from the sum after boot, NVS damage or a partial write
  //     - the flow can be verified by comparing with the sum at save time in the portal or web console
  //
  // Security note: the password cannot be traced back from the sum alone. Simple metadata.
  if (_pass.length() == 0) {
    LOGI("WIFI", "Loaded PASS: (empty - no password set)");
  } else {
    uint32_t sum = 0;
    for (size_t i = 0; i < _pass.length(); i++) sum += (uint8_t)_pass[i];
    LOGI("WIFI", "Loaded PASS: len=%u first='%c'(0x%02X) last='%c'(0x%02X) sum=0x%X",
         (unsigned)_pass.length(),
         _pass[0], (uint8_t)_pass[0],
         _pass[_pass.length() - 1], (uint8_t)_pass[_pass.length() - 1],
         sum);
  }
}

bool WifiManager::hasCredentials() {
  return _ssid.length() > 0;
}

WifiManager::Mode WifiManager::resolveBootMode() {
  // Priority 1: forced AP fallback flag (STA failed on the previous boot)
  if (getForceApFallback()) {
    LOGI("WIFI", "AP fallback flag set (previous STA failed) - forcing AP mode");
    // one-shot flag - cleared at once
    setForceApFallback(false);
    _mode = MODE_AP;
    return _mode;
  }

  // Priority 2: whether credentials are held
  _mode = hasCredentials() ? MODE_STA : MODE_AP;
  LOGI("WIFI", "Boot mode = %s", _mode == MODE_STA ? "STA" : "AP (no credentials)");
  return _mode;
}

bool WifiManager::getForceApFallback() {
  Preferences p;
  if (!p.begin(NVS_NS_CFG, true)) return false;
  bool v = p.getBool(NVS_KEY_AP_FALLBACK, false);
  p.end();
  return v;
}

void WifiManager::setForceApFallback(bool v) {
  Preferences p;
  if (!p.begin(NVS_NS_CFG, false)) return;
  if (v) {
    p.putBool(NVS_KEY_AP_FALLBACK, true);
  } else {
    p.remove(NVS_KEY_AP_FALLBACK);
  }
  p.end();
}

// Clear the AP fallback flag and reboot → retry STA mode on the next boot
//
// Use case: the "retry with the existing settings" button in the AP-mode captive portal.
//   Leaving the current credentials alone and turning off only the fallback flag makes
//   resolveBootMode() choose STA on the next boot and try again.
void WifiManager::retryStoredCredentials() {
  setForceApFallback(false);              // causes an NVS write
  LOGI("WIFI", "Retrying stored credentials, rebooting in 1s (NVS flush)...");
  delay(1000);                            // wait for setForceApFallback's NVS flush
  ESP.restart();
}

// Save new credentials and reboot at once
//
// Use case: the [Save] button after entering SSID/PW in the captive portal.
//
// [NVS flush protection]
//   After two putString calls in a row + p.end(), asynchronous work such as page
//   rotation can continue. Calling ESP.restart() after a short delay risks the credentials
//   being half-saved by a partial write, and in the worst case adjacent NVS pages
//   (PHY calibration etc.) are affected too so that RF itself does not work after the
//   reboot.
//   A 2 s wait is the safest margin. For the user 2 s is no problem (it is a one-time
//   input followed by a reboot, so they are waiting for the board to reboot anyway).
bool WifiManager::saveCredentialsAndReboot(const String& ssid, const String& pass) {
  if (ssid.length() == 0) return false;

  Preferences p;
  if (!p.begin(NVS_NS_CFG, false)) return false;
  p.putString(NVS_KEY_WIFI_SSID, ssid);
  p.putString(NVS_KEY_WIFI_PASS, pass);
  p.end();

  LOGI("WIFI", "Credentials saved (ssid=%s), rebooting in 2s (NVS flush)...", ssid.c_str());
  // NVS flush wait - asynchronous work may remain even after 2 putString + end()
  // restarting too soon risks breaking the credentials with a partial write
  delay(2000);
  // the watchdog reason is mapped automatically to USER_REBOOT (ESP_RST_SW) on the next boot
  ESP.restart();
  return true;  // never reached
}

// Delete only the credentials from NVS (no reboot)
//
// Deliberately separated so that the caller manages the reboot flow itself.
// (in a flow such as factory reset, after calling this function the settings are also
//  cleared and the HomeSpan X command run before a single reboot, so this function must
//  not call reboot itself)
//
// [Caller's responsibility]
//   This function performs NVS writes, so calling reboot immediately afterwards can
//   break NVS with a partial write.
//   The caller must leave a sufficient delay() after this function before rebooting.
//   Note: for about 2 remove() calls in a single NVS namespace, 800ms~1 s is appropriate.
void WifiManager::clearCredentials() {
  Preferences p;
  if (p.begin(NVS_NS_CFG, false)) {
    p.remove(NVS_KEY_WIFI_SSID);
    p.remove(NVS_KEY_WIFI_PASS);
    p.end();
  }
  _ssid = "";
  _pass = "";
  LOGI("WIFI", "Credentials cleared");
  // Note: this function only performs the NVS writes; the reboot is the caller's responsibility
  //       the caller must call reboot after a sufficient delay() following this function
}

// Start AP mode — the SSID is GarageDoor-XXXXXX (last 6 MAC digits)
//
// =====================================================================
// [Important] Choice of how to read the MAC — read efuse directly
// =====================================================================
//
// Simple intuition: one line of WiFi.macAddress(mac) should be enough.
// But with the move to ESP32 Arduino core 3.x the following regression was introduced:
//
//   Symptom: calling WiFi.macAddress(mac) right after enabling WiFi.mode(WIFI_AP) alone
//            returns an all-zero MAC → SSID = "GarageDoor-000000"
//
//   Cause: in the core 2.x days, esp_read_mac() was called as an automatic fallback when
//          Wi-Fi was not initialised. 3.x removed that fallback.
//          In AP-only mode the STA interface is not started, so the STA MAC cache is 0.
//
//   Trigger: the first boot after a flash clear, because the PHY/MAC cache in the
//            nvs.net80211 namespace of NVS was erased too.
//            (on ordinary boots it runs on the cached value, so the trap stays hidden)
//
// Fix: esp_read_mac(mac, ESP_MAC_WIFI_STA), which reads efuse directly
//      This API always returns the factory MAC in efuse regardless of the Wi-Fi
//      stack's initialisation state. Safe even right after a flash clear/factory reset.
//
// 3-stage fallback:
//   1) esp_read_mac(WIFI_STA): the normal case, returns the STA MAC
//   2) esp_efuse_mac_get_default(): base MAC if WIFI_STA fails
//   3) hard-coded DEADBE: if both fail (almost never), at least avoid 0
//
// This function is called very early in the boot flow, so keep it as simple and robust as possible.
bool WifiManager::startAP() {
  // 1) MAC first (efuse can always be read, even before Wi-Fi is initialised)
  uint8_t mac[6] = {0};
  esp_err_t err = esp_read_mac(mac, ESP_MAC_WIFI_STA);
  if (err != ESP_OK) {
    LOGE("WIFI", "esp_read_mac(WIFI_STA) failed (err=%d), fallback to efuse base", err);
    err = esp_efuse_mac_get_default(mac);
    if (err != ESP_OK) {
      LOGE("WIFI", "esp_efuse_mac_get_default also failed (err=%d)", err);
      // last fallback — showing 'DEADBE' is better than the SSID becoming '000000'
      // (even if the user cannot tell which board it is, it is more of a debugging clue than 0)
      mac[3] = 0xDE; mac[4] = 0xAD; mac[5] = 0xBE;
    }
  }

  // SSID format: AP_SSID_PREFIX + MAC[3..5] in hex
  //   e.g. "GarageDoor-" + mac[3]=0x08, mac[4]=0x42, mac[5]=0x54 → "GarageDoor-084254"
  //   the first 3 MAC bytes (OUI) are the board maker, so they distinguish little. The last 3 bytes are device-specific.
  char apSsid[32];
  snprintf(apSsid, sizeof(apSsid), "%s%02X%02X%02X",
           AP_SSID_PREFIX, mac[3], mac[4], mac[5]);

  // 2) Enable AP mode
  //   Why the MAC is read first: reading the MAC after enabling WIFI_AP alone hits the
  //   regression bug described above. Reading efuse directly avoids it, but the MAC is
  //   still secured first and the mode changed afterwards, to reduce the dependency.
  WiFi.mode(WIFI_AP);

  // [Super Mini antenna handling] the channel is given as the 3rd softAP argument.
  //   change it to avoid a channel that GPIO output noise overlaps (1/6/11 recommended).
  uint8_t ch = settings.apChannel();
  if (ch < 1 || ch > 13) ch = DEFAULT_AP_CHANNEL;

  bool ok;
  if (strlen(AP_PASSWORD) == 0) {
    ok = WiFi.softAP(apSsid, nullptr, ch);       // open AP (setup convenience first)
  } else {
    ok = WiFi.softAP(apSsid, AP_PASSWORD, ch);
  }
  if (!ok) {
    LOGE("WIFI", "softAP() failed");
    return false;
  }

  // ⚠️ Do not call WiFi.setSleep(false) in AP mode.
  //   setSleep() is an STA power-management API; calling it in AP mode disturbs the internal
  //   power policy/mode, breaks the AP beacon and the SSID disappears completely.
  //   (modem-sleep optimisation is applied only at STA connection time.)

  // [Super Mini antenna handling] TX power is valid only after the AP starts.
  //   Lowering it reduces reflected power↓ and is actually more stable. 0 keeps the chip default (maximum).
  int32_t txp = settings.txPower();
  if (txp != 0) {
    WiFi.setTxPower((wifi_power_t)txp);
  }

  // uses the default IP 192.168.4.1
  IPAddress apIP = WiFi.softAPIP();
  LOGI("WIFI", "AP started: SSID='%s' IP=%s ch=%u txpwr=%d",
       apSsid, apIP.toString().c_str(), ch, (int)WiFi.getTxPower());
  _mode = MODE_AP;
  return true;
}
