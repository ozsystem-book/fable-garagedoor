// =============================================================================
// time_provider.h — NTP-based real time + time-format provider
// -----------------------------------------------------------------------------
// Purpose
//   - after Wi-Fi connects, synchronise Korea time from an NTP server and show real time in the logs
//   - before sync (just after boot, before Wi-Fi connects) fall back to millis() elapsed time
//   - formatTimestamp in app_log.cpp delegates to this module
//
// Synchronisation flow
//   1) just after boot: synced=false, logs are "00:01:23.456" (millis elapsed)
//   2) begin() called after Wi-Fi connects: request time from the NTP server
//   3) reply received (usually 1~3 s): switch to synced=true
//   4) logs from then on: "260509-14:23:45.123" (YYMMDD-HH:MM:SS.mmm)
//
// The time-zone offset is read from Settings (gmtOffsetSec) and applied. Default KST (UTC+9).
// When changed in the settings, applyTimezone() applies it at once without a reboot.
// =============================================================================
#pragma once

#include <Arduino.h>

class TimeProvider {
public:
  // Call after entering STA mode. Requests time synchronisation from the NTP server.
  // Asynchronous — returns immediately; the actual sync happens in the background.
  static void begin();

  // Re-read the time-zone offset from Settings and apply it at once (no reboot needed).
  //   Call right after gmtOffsetSec is changed from the web/CLI and later time displays reflect it at once.
  static void applyTimezone();

  // Current sync state
  static bool isSynced();

  // Time of the last sync (millis). 0 before sync.
  static uint32_t lastSyncMs();

  // Timestamp format for logs.
  //   - synced=true:  "YYMMDD-HH:MM:SS.mmm"  (19 chars)
  //   - synced=false: "HH:MM:SS.mmm"          (12 chars, time since boot)
  // bufsz of at least 20 recommended (including the null terminator).
  static void formatTimestamp(char* buf, size_t bufsz);

  // Returns plain epoch seconds. 0 before sync.
  static time_t epochNow();
};
