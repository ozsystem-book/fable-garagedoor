// =============================================================================
// wifi_portal.h
//   Wi-Fi setup captive portal running in AP mode
//   - Wi-Fi scan → show list → select → enter PW → save → reboot
//   - DNS hijacking: answers every domain with 192.168.4.1
//     → iOS/Android captive detection opens the page automatically
//   - single-page SPA, automatic dark/light
//
//   [Dependencies]
//     - WebServer (built into ESP32)
//     - DNSServer (built into ESP32)
//     → zero external libraries
//
//   [Routes]
//     /                 main page (HTML)
//     /api/scan         JSON: Wi-Fi scan results
//     /api/save         POST: save SSID/PW, then reboot
//     /generate_204     Android captive detection → redirect to /
//     /hotspot-detect   iOS captive detection → redirect to /
//     /*                redirect to / instead of 404
//
//   Book mapping:
//     - Ch 11: WifiManager + Captive Portal
// =============================================================================
#pragma once

#include <Arduino.h>

class CaptivePortal {
public:
  // Call after AP mode starts. Starts WebServer + DNSServer
  static void begin();

  // Call on every pass of the main loop() - handles DNS/HTTP requests
  static void poll();

  // Time elapsed since the AP started (for the reboot timer)
  static uint32_t uptimeMs();
};
