// =============================================================================
// sys_watchdog.h
//   Diagnostic SW watchdog - reboots only when truly hung
//
//   [Philosophy]
//     No periodic reboots. Minimise the Home app's "No Response" flicker.
//     Revive only when it has certainly stopped.
//
//   [Monitored indicators]
//     - LED task heartbeat (a separate task, so independent of a main-loop stall)
//     - main loop heartbeat
//     - HomeSpan poll heartbeat
//     - Wi-Fi connection state
//
//   [Reboot policy]
//     - LED + loop both stalled for 30 s or more → reboot at once (certain hang)
//     - Wi-Fi down 5 min + 5 failed reconnects → restart only Wi-Fi (avoid a reboot)
//     - only a single indicator abnormal → just log it and keep monitoring
//
//   [Boot-reason tracking]
//     - the reason is recorded in NVS on every reboot (ring buffer of the last 5)
//     - the ESP's own reset_reason is logged too
//     - viewed with CLI "wdt history"
//
//   Book mapping:
//     - Ch 15: Watchdog — reason-tracking ring buffer
// =============================================================================
#pragma once

#include <Arduino.h>

class Watchdog {
public:
  // Reboot reason codes
  enum Reason : uint8_t {
    REASON_UNKNOWN     = 0,
    REASON_POWER_ON    = 1,
    REASON_USER_REBOOT = 2,   // explicit reboot from CLI/Web
    REASON_FACTORY     = 3,   // right after a factory reset
    REASON_HW_WDT      = 4,   // ESP built-in hardware watchdog triggered
    REASON_SW_WDT_HANG = 5,   // we detected a hang and rebooted
    REASON_BROWNOUT    = 6,   // power dip
    REASON_PANIC       = 7,   // kernel panic
    REASON_EXCEPTION   = 8,   // exception (null pointer etc.)
    REASON_WIFI_FAIL   = 9,   // permanent Wi-Fi failure (no reconnect)
    REASON_OTA         = 10,  // (reserved) reboot after OTA
  };

  // Call right after boot - load the previous boot reason + map the ESP reset reason
  static void begin();

  // Call on every loop() - monitoring + heartbeat update
  static void poll();

  // Heartbeat signals from each module
  // (almost zero call cost, updates a single atomic variable)
  static void heartbeatLed();         // from the LED task
  static void heartbeatLoop();        // from the main loop
  static void heartbeatHomeSpan();    // right after homeSpan.poll()
  static void heartbeatWifiOk();      // when the Wi-Fi connection is confirmed

  // Enable/disable Wi-Fi monitoring. It must be disabled in AP mode (no STA credentials);
  // otherwise "STA not connected" is misjudged as a fault and it keeps reconnecting/rebooting.
  static void setWifiMonitorEnabled(bool en);

  // Explicit reboot (record the reason, then ESP.restart)
  static void requestReboot(Reason r);

  // Used by the CLI - print the reboot history
  static void printHistory(Print& out);

  // Print the current state (called by the status command)
  static void printStatus(Print& out);

  // Last boot reason
  static Reason lastBootReason();
  static const char* reasonName(Reason r);

  // Cumulative boot count since power-on (RTC memory based, reset on power loss)
  static uint32_t bootCount();

private:
  static void recordReason(Reason r);
  static Reason mapEspResetReason();
};
