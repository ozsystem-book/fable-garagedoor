// =============================================================================
// web_console.h
//   Web-based control console while running in STA mode
//   - port 8080 (separate from HomeSpan's port 80)
//   - 5-tab SPA: Status / Devices / Control / Log / Settings
//   - automatic dark/light + manual toggle
//
//   [Routes]
//     /                main SPA (HTML)
//     /api/status      system status JSON
//     /api/log?since=N log polling (simple long-poll)
//     /api/control     door control (open/close/stop) / hardware tests
//     /api/cli         run a CLI command
//     /api/config      read/save settings
//     /api/wifi        change Wi-Fi credentials (with reboot)
//     /api/wifi-scan   scan nearby Wi-Fi (5 s, synchronous)
//     /api/devices     list of paired controllers
//     /api/mail-test   send a test mail
//     /api/reset       reboot / resets
//
//   [Dependencies]
//     - WebServer (built into the ESP32 core)
//     → zero external libraries
//
//   Book mapping:
//     - Ch 12: WebConsole 5-tab SPA
// =============================================================================
#pragma once

#include <Arduino.h>

class WebConsole {
public:
  // Start. Call after the STA connection (after homeSpan.begin)
  static void begin();

  // Call on every pass of the main loop()
  static void poll();

  // Number of currently connected clients (= LWIP sockets in use)
  static uint8_t clientCount();

  // === Network resource diagnostics ===
  //   The top cause of "only the web is unreachable / only the web stops refreshing" is socket exhaustion.
  //   HomeSpan (HAP), mDNS, WebServer, NTP and SMTP share the same pool.
  static uint8_t socketsUsed();
  static uint8_t socketsMax();
  static void    printNetStatus(Print& out);
};
