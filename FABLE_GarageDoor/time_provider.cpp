// =============================================================================
// time_provider.cpp — NTP synchronisation + time format
// =============================================================================
#include "time_provider.h"
#include "app_config.h"
#include "app_log.h"
#include <WiFi.h>
#include <time.h>
#include <esp_sntp.h>          // sntp_set_sync_interval etc.

// =====================================================================
// Constants
// =====================================================================
// Primary NTP server + secondary (Korean NTP servers first)
//   Note: the lwIP bundled with Arduino uses only one NTP server and ignores the 2nd and 3rd.
//   So SERVER_1 is effectively the only server (SERVER_2 is a fallback on paper).
#define NTP_SERVER_1   "kr.pool.ntp.org"
#define NTP_SERVER_2   "time.google.com"

// The time-zone offset is read from Settings (gmtOffsetSec). The helper below builds the
// POSIX TZ string dynamically from the offset (e.g. +9h → "UTC-9", +5:30 → "UTC-5:30").
//   POSIX TZ has the opposite sign: UTC+9 is written "UTC-9" (local = UTC - offset view).

// SNTP automatic polling interval (24 hours)
//   ESP-IDF's lwIP SNTP client starts background polling automatically when
//   configTime() is called. The default differs per build but is usually 1 hour or shorter
//   (8 minutes observed in some Arduino-ESP32 builds).
//
//   This project is a home IoT device, so there is no need to sync often.
//   A 24-hour period is enough to correct typical RTC drift (a few seconds a day),
//   and it puts less load on public NTP servers.
//
//   sntp_set_sync_interval() is limited to the RFC 4330 minimum of 15 s.
//   24 hours = 86400000 ms. Within uint32_t range (max about 49 days).
#define SYNC_INTERVAL_MS  (24UL * 60UL * 60UL * 1000UL)

// First-sync retry policy
//   - 6 retries 5 s apart = 30 s in total
//   - if all fail, stop ESP-IDF's automatic polling with esp_sntp_stop() (do not insist)
//   - then retry after RETRY_AFTER_FAIL_MS (6 hours)
//
//   A "do not insist" policy — avoids ESP-IDF's default behaviour (endless polling every
//   30 s~1 min) in an environment where Wi-Fi is alive but only the NTP server is blocked.
#define INITIAL_RETRY_INTERVAL_MS   5000UL              // 5 s
#define INITIAL_RETRY_COUNT         6                    // 6 in total = 30 s
#define RETRY_AFTER_FAIL_MS         (6UL * 60UL * 60UL * 1000UL)  // 6 hours

// =====================================================================
// Internal state
// =====================================================================
static bool     s_synced = false;
static uint32_t s_lastSyncMs = 0;       // time the last NTP reply was received (millis)

// Sync task — first attempt + retry loop 6 hours later on failure
static TaskHandle_t s_taskHandle = nullptr;

// =====================================================================
// offset (s) → build a POSIX TZ string (angle-bracket form)
// -----------------------------------------------------------------------------
// [Why the angle-bracket form]
//   A simple form such as "UTC-9" is sometimes not parsed correctly by the ESP32 newlib.
//   The parser confuses whether the sign and digits after the zone name "UTC" extend the
//   name or are the offset; a bug was measured where the offset became 0 and time stayed UTC.
//
//   The angle-bracket form <name>offset, a POSIX.1-2001 extension, makes the name boundary
//   clear and removes the problem. E.g. Korea (+9) → "<+09>-9", India (+5:30) → "<+0530>-5:30".
//
// [Sign convention — the two signs are opposite]
//   - the display name inside the brackets: intuitive sign (east = +). Easy for people to read.
//   - the offset field after the brackets: POSIX convention (east = -). Defined as "local+offset=UTC".
//   So Korea has name "+09" and offset "-9", with opposite signs.
// =====================================================================
static void buildPosixTz(int32_t offsetSec, char* out, size_t n) {
  // display name (intuitive sign)
  char nSign = (offsetSec < 0) ? '-' : '+';
  int32_t na = (offsetSec < 0) ? -offsetSec : offsetSec;
  int nHH = na / 3600, nMM = (na % 3600) / 60;

  // offset field (POSIX inverted sign)
  int32_t v = -offsetSec;
  char oSign = (v < 0) ? '-' : '+';
  int32_t oa = (v < 0) ? -v : v;
  int oHH = oa / 3600, oMM = (oa % 3600) / 60;

  char nameBuf[12], offBuf[12];
  if (nMM == 0) snprintf(nameBuf, sizeof(nameBuf), "<%c%02d>", nSign, nHH);
  else          snprintf(nameBuf, sizeof(nameBuf), "<%c%02d%02d>", nSign, nHH, nMM);
  if (oMM == 0) snprintf(offBuf, sizeof(offBuf), "%c%d", oSign, oHH);
  else          snprintf(offBuf, sizeof(offBuf), "%c%d:%02d", oSign, oHH, oMM);

  snprintf(out, n, "%s%s", nameBuf, offBuf);
}

// Apply a TZ string at once with setenv+tzset (used when SNTP is already running)
static void applyPosixTz(int32_t offsetSec) {
  char tz[24];
  buildPosixTz(offsetSec, tz, sizeof(tz));
  setenv("TZ", tz, 1);
  tzset();
  LOGI("TIME", "Timezone applied: offset=%lds TZ=%s", (long)offsetSec, tz);
}

void TimeProvider::applyTimezone() {
  // Update the TZ environment variable (the value used by configTzTime/localtime and friends).
  //   Note: log/time display (formatTimestamp) does not depend on TZ but adds the offset
  //   directly, so when the offset is changed on the web it takes effect from the next log
  //   even without this call. TZ is still updated for consistency of the environment variable.
  applyPosixTz(settings.gmtOffsetSec());
}

// =====================================================================
// SNTP sync callback
//   Called each time ESP-IDF SNTP receives an NTP reply.
//   Called on the first reply + automatically every 24 hours.
// =====================================================================
static void onSntpSync(struct timeval* tv) {
  bool firstSync = !s_synced;
  s_synced = true;
  s_lastSyncMs = millis();

  // Compute local time from the UTC epoch + offset without depending on TZ (same principle as formatTimestamp).
  //   Always prints the correct local time even if an ESP-IDF SNTP re-sync loses the TZ environment variable.
  time_t localSec = tv->tv_sec + settings.gmtOffsetSec();
  struct tm timeinfo;
  gmtime_r(&localSec, &timeinfo);

  // The first sync is INFO; later periodic re-syncs (24h) are lowered to DEBUG to avoid log spam.
  //   ESP-IDF SNTP sometimes calls the callback several times in a row on the initial sync, so
  //   logging INFO every time without telling firstSync apart prints duplicate same-time logs.
  if (firstSync) {
    LOGI("TIME", "NTP sync: %04d-%02d-%02d %02d:%02d:%02d (local)",
         timeinfo.tm_year + 1900, timeinfo.tm_mon + 1, timeinfo.tm_mday,
         timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);
  } else {
    LOGD("TIME", "NTP resync: %04d-%02d-%02d %02d:%02d:%02d (local)",
         timeinfo.tm_year + 1900, timeinfo.tm_mon + 1, timeinfo.tm_mday,
         timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);
  }
}

// =====================================================================
// One SNTP start + wait 30 s for a reply
//
// Returns:
//   true  - sync succeeded (s_synced = true)
//   false - no reply within 30 s. The caller decides on esp_sntp_stop() and retrying
//
// SNTP keeps the same settings once initialised. On a retry, do not call esp_sntp_stop()
// and restart; just wait longer (ESP-IDF polls in the background).
// =====================================================================
static bool waitForFirstSync(uint32_t timeoutMs) {
  uint32_t startMs = millis();
  while (millis() - startMs < timeoutMs) {
    if (s_synced) return true;
    vTaskDelay(pdMS_TO_TICKS(INITIAL_RETRY_INTERVAL_MS));
    LOGD("TIME", "Waiting for NTP response... (%us elapsed)",
         (unsigned)((millis() - startMs) / 1000));
  }
  return s_synced;
}

// =====================================================================
// Sync task — first attempt + retry loop after a 6-hour wait on failure
// =====================================================================
static void syncTask(void* arg) {
  // First sync — wait until Wi-Fi connects
  for (;;) {
    if (WiFi.status() == WL_CONNECTED) break;
    vTaskDelay(pdMS_TO_TICKS(1000));
  }

  // Register the SNTP sync callback (must be registered before configTime to catch the first reply too)
  sntp_set_time_sync_notification_cb(onSntpSync);

  // Set the sync interval (24 hours) — applied when configTime calls sntp_init
  sntp_set_sync_interval(SYNC_INTERVAL_MS);

  // Endless loop — sync attempt + retry after a 6-hour wait on failure
  for (;;) {
    LOGI("TIME", "Starting NTP sync (server=%s, retry=%us×%u)",
         NTP_SERVER_1,
         (unsigned)(INITIAL_RETRY_INTERVAL_MS / 1000),
         (unsigned)INITIAL_RETRY_COUNT);

    // (1) set the time zone explicitly first (built dynamically from the offset - kept)
    char tz[24];
    buildPosixTz(settings.gmtOffsetSec(), tz, sizeof(tz));
    LOGI("TIME", "SNTP init: TZ=%s server=%s", tz, NTP_SERVER_1);

    // (2) start SNTP — the same proven method as before.
    //   configTime() calls sntp_init() internally and starts automatic polling.
    //   Direct low-level esp_sntp_* control had a problem with runaway re-sync callbacks,
    //   so it goes back to the standard Arduino wrapper configTime (proven).
    configTime(0, 0, NTP_SERVER_1, NTP_SERVER_2);

    // apply TZ (set again afterwards, since configTime may touch TZ)
    setenv("TZ", tz, 1);
    tzset();

    // wait 30 s for a reply (5 s interval × 6)
    uint32_t timeoutMs = INITIAL_RETRY_INTERVAL_MS * INITIAL_RETRY_COUNT;
    if (waitForFirstSync(timeoutMs)) {
      // success — ESP-IDF SNTP re-syncs automatically every 24 hours
      LOGI("TIME", "NTP sync established. Auto-resync every %uh.",
           (unsigned)(SYNC_INTERVAL_MS / 3600000UL));

      // end our task — the callback alone is enough (24-hour polling is handled by ESP-IDF)
      s_taskHandle = nullptr;
      vTaskDelete(NULL);
      return;
    }

    // failure — turn off ESP-IDF's automatic polling and retry after 6 hours
    //   a "do not insist" policy: avoids ESP-IDF's default behaviour (endless polling
    //   every 30 s~1 min) where Wi-Fi is alive but only NTP is blocked
    //
    // [API naming caution]
    //   In ESP32 Arduino core 3.x (based on ESP-IDF v5.1) some SNTP functions were
    //   renamed with the esp_sntp_* prefix. sntp_stop is no longer provided, so
    //   esp_sntp_stop must be used.
    LOGE("TIME", "NTP sync failed after %us. Stopping SNTP, retry in %uh.",
         (unsigned)(timeoutMs / 1000),
         (unsigned)(RETRY_AFTER_FAIL_MS / 3600000UL));
    esp_sntp_stop();

    // Wait 6 hours. Just sleep whether Wi-Fi drops or not.
    //   Check the Wi-Fi state again on the retry.
    vTaskDelay(pdMS_TO_TICKS(RETRY_AFTER_FAIL_MS));

    // check Wi-Fi again (it may have dropped during the 6 hours)
    while (WiFi.status() != WL_CONNECTED) {
      LOGI("TIME", "WiFi disconnected, waiting before NTP retry...");
      vTaskDelay(pdMS_TO_TICKS(60000));   // check for Wi-Fi recovery every minute
    }
    // once Wi-Fi recovers, go back to the top of the loop and start SNTP again
  }
}

// =====================================================================
// Public API
// =====================================================================
void TimeProvider::begin() {
  if (s_taskHandle) return;   // already started

  // Sync task — wait for Wi-Fi → start SNTP → wait 30 s for a reply
  //   success: the task ends (24-hour polling is handled automatically by ESP-IDF)
  //   failure: esp_sntp_stop() + retry after a 6-hour wait (endless loop)
  //
  //   4KB stack: enough for configTime + DNS resolution + the sntp client
  //   priority 1: equal to the main loop (background work)
  //   Core 0: the same core as the Wi-Fi stack
  BaseType_t ok = xTaskCreatePinnedToCore(
    syncTask, "TimeSync",
    4096, nullptr,
    1, &s_taskHandle,
    0
  );
  if (ok != pdPASS) {
    LOGE("TIME", "Failed to create sync task");
    s_taskHandle = nullptr;
  } else {
    LOGI("TIME", "TimeProvider initializing");
  }
}

bool TimeProvider::isSynced() {
  return s_synced;
}

uint32_t TimeProvider::lastSyncMs() {
  return s_lastSyncMs;
}

time_t TimeProvider::epochNow() {
  if (!s_synced) return 0;
  return time(nullptr);
}

// =====================================================================
// Timestamp format for logs
//   - synced=true:  "YYMMDD-HH:MM:SS.mmm"  (19 chars)
//   - synced=false: "HH:MM:SS.mmm"          (12 chars, time since boot)
// =====================================================================
void TimeProvider::formatTimestamp(char* buf, size_t bufsz) {
  if (s_synced) {
    // NTP synced — show local time
    //
    // [Does not depend on the TZ environment variable]
    //   localtime_r() depends on the TZ environment variable, and there was a problem where
    //   an ESP-IDF SNTP re-sync lost TZ and fell back to UTC. So here it does not depend on
    //   TZ: it adds the offset (s) directly to the UTC epoch and splits it with gmtime_r.
    //   gmtime_r always works on UTC regardless of TZ, so feeding "UTC + offset" to
    //   gmtime_r gives the correct local time whatever the TZ state.
    //   (It is a display-only path, so this approach is the most robust.)
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    time_t localSec = tv.tv_sec + settings.gmtOffsetSec();
    struct tm timeinfo;
    gmtime_r(&localSec, &timeinfo);

    // YY = last two digits of the year (2026 → 26)
    snprintf(buf, bufsz, "%02d%02d%02d-%02d:%02d:%02d.%03ld",
             timeinfo.tm_year % 100,        // YY
             timeinfo.tm_mon + 1,            // MM
             timeinfo.tm_mday,               // DD
             timeinfo.tm_hour,
             timeinfo.tm_min,
             timeinfo.tm_sec,
             (long)(tv.tv_usec / 1000));     // mmm
  } else {
    // before sync — the existing millis() elapsed-time format
    uint32_t ms = millis();
    uint32_t s  = ms / 1000;
    uint32_t m  = s / 60;
    uint32_t h  = m / 60;
    snprintf(buf, bufsz, "%02u:%02u:%02u.%03u",
             (unsigned)(h % 100),
             (unsigned)(m % 60),
             (unsigned)(s % 60),
             (unsigned)(ms % 1000));
  }
}
