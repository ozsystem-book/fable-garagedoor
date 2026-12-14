// =============================================================================
// wifi_config.h
//   Wi-Fi credential persistence + mode switching
//   - load SSID/PW from NVS
//   - with credentials: STA mode (delegated to HomeSpan)
//   - without credentials or on a forced AP request: AP mode + Captive Portal enabled
//
//   [Division of work with HomeSpan]
//     - STA mode: HomeSpan manages Wi-Fi itself (uses homeSpan.setWifiCredentials())
//     - AP mode: WifiManager brings up the AP itself and HomeSpan's begin() is not called
//                → the HomeKit service is inactive while in AP mode
//                → after saving SSID/PW in the Captive Portal, reboot → enter STA mode
//
//   Book mapping:
//     - Ch 11: WifiManager + Captive Portal
// =============================================================================
#pragma once

#include <Arduino.h>
#include <WiFi.h>

class WifiManager {
public:
  enum Mode : uint8_t {
    MODE_UNKNOWN = 0,
    MODE_STA     = 1,   // normal operating mode
    MODE_AP      = 2,   // captive portal mode
  };

  // Load NVS credentials. begin() only loads; it does not start the actual Wi-Fi connection
  static void begin();

  // Whether credentials are currently held (an SSID in NVS)
  static bool hasCredentials();

  // The decided boot mode - used as the branch criterion in setup()
  static Mode resolveBootMode();

  // Save credentials, then reboot (called from the Captive Portal)
  static bool saveCredentialsAndReboot(const String& ssid, const String& pass);

  // Delete credentials (called from factory wifi)
  static void clearCredentials();

  // === AP fallback mechanism ===
  // A flag for forcing entry into AP mode while keeping the credentials, when
  // credentials exist but the connection keeps failing. Cleared automatically once used.
  //   Order: setForceApFallback(true) → ESP.restart() → resolveBootMode() on the next boot
  //          finds the flag → AP mode + the flag is cleared at once
  static bool getForceApFallback();
  static void setForceApFallback(bool v);

  // The captive portal's "retry the existing SSID" button - clear the fallback, then reboot
  static void retryStoredCredentials();

  // Getter
  static const String& ssid() { return _ssid; }
  static const String& pass() { return _pass; }
  static Mode currentMode()  { return _mode; }

  // Start AP mode (called from CaptivePortal)
  static bool startAP();

private:
  static String _ssid;
  static String _pass;
  static Mode   _mode;
};
