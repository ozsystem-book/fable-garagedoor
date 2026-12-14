// =============================================================================
// sys_watchdog.cpp
// =============================================================================
#include "sys_watchdog.h"
#include "app_config.h"
#include "app_log.h"

#include <esp_system.h>
#include <esp_task_wdt.h>
#include <WiFi.h>

// =====================================================================
// Threshold constants
// =====================================================================
#define WDT_LED_TIMEOUT_MS         30000UL   // LED task stall threshold (30 s)
#define WDT_LOOP_TIMEOUT_MS        30000UL   // main loop stall threshold (30 s)
#define WDT_HOMESPAN_TIMEOUT_MS    60000UL   // HomeSpan poll stall threshold (60 s)
#define WDT_WIFI_TIMEOUT_MS        300000UL  // Wi-Fi down threshold (5 min)
#define WDT_WIFI_MAX_RETRIES       5         // number of Wi-Fi reconnect attempts

// HW Task Watchdog timeout (fires if loopTask does not yield)
//   Default 5 s → more slack. In particular EMailSender::send() can block the main loop internally
//   for up to ~42 s (the whole WiFiClientSecure TLS + SMTP transaction starves even the Core 1
//   loopTask). The HW timeout is set generously so this normal wait is not mistaken for a hang and
//   reset. A real hang is caught by the separate SW watchdog (detects LED+HomeSpan stopping
//   together), so the safety net remains.
#define HW_WDT_TIMEOUT_SEC         60

// Boot-reason ring buffer size
// (the policy changed to keep only the previous one, so the history array is no longer used.
//  See the RTC memory design below)

// =====================================================================
// [Boot diagnostics are stored in RTC memory, not NVS]
// -----------------------------------------------------------------------------
// The earlier design recorded boot count / reboot history / last reason in NVS,
// but these are high-frequency writes "whose value changes on every boot", the main cause of flash wear.
// Moreover this information needs no permanent storage at all:
//   - "why did the last reset happen" only needs to be seen once on the next boot and discarded
//   - for boot count, "how many reboots since this power-on" is enough
//
// RTC_NOINIT_ATTR variables have these properties:
//   - deep sleep / soft reset / watchdog / brownout (power kept) → value kept
//   - complete power loss (power-off) → value lost (not initialised, garbage)
//   → judging validity with a magic number naturally distinguishes the first boot after power loss
//     (in that case esp_reset_reason() gives POWER_ON anyway, so no information is lost)
//
// Result: the watchdog no longer uses NVS at all. Zero flash writes at boot.
// =====================================================================
#define RTC_MAGIC_VALID  0xB007CAFE   // magic for judging RTC data validity ("BOOT CAFE")

// RTC memory - kept across resets (lost only on power loss)
RTC_NOINIT_ATTR static uint32_t s_rtcMagic;       // valid if == RTC_MAGIC_VALID
RTC_NOINIT_ATTR static uint32_t s_rtcBootCount;   // cumulative boots since power-on
RTC_NOINIT_ATTR static uint8_t  s_rtcLastReason;  // previous reboot reason (Reason)

// =====================================================================
// Internal state
// =====================================================================
// volatile - may be updated from another task. A single 32-bit write is atomic
static volatile uint32_t s_lastLedHb       = 0;
static volatile uint32_t s_lastLoopHb      = 0;
static volatile uint32_t s_lastHomeSpanHb  = 0;
static volatile uint32_t s_lastWifiOkHb    = 0;
static volatile bool     s_wifiMonEnabled  = false;   // disabled by default (AP safe). Turned on in STA.

// Display cache (holds the RTC values read in begin())
static Watchdog::Reason s_lastBootReason   = Watchdog::REASON_UNKNOWN;
static uint32_t         s_bootCount        = 0;

// Trigger state tracking (avoids repeated logs)
static bool s_hangWarned     = false;
static bool s_wifiWarned     = false;
static uint8_t s_wifiRetries = 0;
static uint32_t s_wifiLastRetryMs = 0;

const char* Watchdog::reasonName(Reason r) {
  switch (r) {
    case REASON_POWER_ON:    return "POWER_ON";
    case REASON_USER_REBOOT: return "USER_REBOOT";
    case REASON_FACTORY:     return "FACTORY";
    case REASON_HW_WDT:      return "HW_WDT";
    case REASON_SW_WDT_HANG: return "SW_WDT_HANG";
    case REASON_BROWNOUT:    return "BROWNOUT";
    case REASON_PANIC:       return "PANIC";
    case REASON_EXCEPTION:   return "EXCEPTION";
    case REASON_WIFI_FAIL:   return "WIFI_FAIL";
    case REASON_OTA:         return "OTA";
    default:                 return "UNKNOWN";
  }
}

// ESP hardware reset reason → our Reason mapping
Watchdog::Reason Watchdog::mapEspResetReason() {
  esp_reset_reason_t r = esp_reset_reason();
  switch (r) {
    case ESP_RST_POWERON:  return REASON_POWER_ON;
    case ESP_RST_SW:       return REASON_USER_REBOOT;   // when we called ESP.restart()
    case ESP_RST_PANIC:    return REASON_PANIC;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:      return REASON_HW_WDT;
    case ESP_RST_BROWNOUT: return REASON_BROWNOUT;
    default:               return REASON_UNKNOWN;
  }
}

// =====================================================================
// Record the reboot reason → RTC memory (no NVS write)
// =====================================================================
// Called right before a reboot and leaves only "why this reboot happens" in RTC.
// It does not increment boot count (begin() counts exactly once per boot).
// Separating the roles this way avoids a double count on the requestReboot→begin path.
void Watchdog::recordReason(Reason r) {
  if (s_rtcMagic != RTC_MAGIC_VALID) {   // guard for the first entry after power loss
    s_rtcMagic     = RTC_MAGIC_VALID;
    s_rtcBootCount = 0;
  }
  s_rtcLastReason = (uint8_t)r;
}

// =====================================================================
// begin - called right after boot
// =====================================================================
void Watchdog::begin() {
  // Load the previous boot information + count this boot (RTC memory)
  //   if magic is valid, these are the values left by the previous boot; otherwise first boot after power loss.
  //   boot count is incremented here exactly once per boot.
  if (s_rtcMagic == RTC_MAGIC_VALID) {
    s_lastBootReason = (Reason)s_rtcLastReason;   // restore the previous reboot reason
    s_rtcBootCount++;                             // count this boot
  } else {
    // RTC invalid = first boot after complete power loss
    s_rtcMagic       = RTC_MAGIC_VALID;
    s_rtcBootCount   = 1;                          // this is the 1st boot
    s_lastBootReason = REASON_UNKNOWN;
  }
  s_bootCount = s_rtcBootCount;

  // ESP HW reset reason - this is the primary information
  Reason hwReason = mapEspResetReason();

  // If the reason we recorded explicitly is not of the USER_REBOOT kind, the HW reason takes priority
  // (e.g. we record SW_WDT_HANG, then ESP.restart() → the ESP reports ESP_RST_SW)
  Reason finalReason = s_lastBootReason;
  if (hwReason == REASON_PANIC || hwReason == REASON_HW_WDT ||
      hwReason == REASON_BROWNOUT) {
    // HW forced the reset - trust it over our SW record
    finalReason = hwReason;
  } else if (s_lastBootReason == REASON_UNKNOWN) {
    finalReason = hwReason;
  }

  // Reflect the confirmed reason for this boot in RTC (the next boot reads this value)
  //   recordReason leaves only the reason without touching the count, so no double count
  recordReason(finalReason);
  s_lastBootReason = finalReason;

  // Print boot information on Serial
  LOGI("WDT", "Boot #%u, last reason: %s",
       (unsigned)s_bootCount, reasonName(finalReason));

  // Enable the HW Task Watchdog (Arduino-ESP32 v3.x)
  //   Core 3.x initialises the TWDT automatically at boot. So calling esp_task_wdt_init()
  //   first makes IDF print a red 'E ... TWDT already initialized' log together with
  //   ESP_ERR_INVALID_STATE (harmless to the function, but misleading).
  //   → skip init and set only the timeout directly with reconfigure.
  //     In case of a build with automatic initialisation disabled (CONFIG_ESP_TASK_WDT_INIT=n),
  //     init is attempted only if reconfigure fails.
  esp_task_wdt_config_t cfg = {
    .timeout_ms = HW_WDT_TIMEOUT_SEC * 1000,
    .idle_core_mask = 0,
    .trigger_panic = true
  };
  esp_err_t err = esp_task_wdt_reconfigure(&cfg);
  if (err == ESP_ERR_INVALID_STATE) {
    // a build that is not initialised yet — init only in this case.
    esp_task_wdt_init(&cfg);
  }
  // Register the current task (loopTask)
  esp_task_wdt_add(NULL);

  LOGI("WDT", "HW watchdog: %us timeout, SW watchdog: LED=%us LOOP=%us HAP=%us WIFI=%us",
       HW_WDT_TIMEOUT_SEC,
       (unsigned)(WDT_LED_TIMEOUT_MS / 1000),
       (unsigned)(WDT_LOOP_TIMEOUT_MS / 1000),
       (unsigned)(WDT_HOMESPAN_TIMEOUT_MS / 1000),
       (unsigned)(WDT_WIFI_TIMEOUT_MS / 1000));

  // Initial heartbeat
  uint32_t now = millis();
  s_lastLedHb = now;
  s_lastLoopHb = now;
  s_lastHomeSpanHb = now;
  s_lastWifiOkHb = now;
}

// =====================================================================
// heartbeat - called from each module
// =====================================================================
void Watchdog::heartbeatLed()       { s_lastLedHb = millis(); }
void Watchdog::heartbeatLoop()      { s_lastLoopHb = millis(); }
void Watchdog::heartbeatHomeSpan()  { s_lastHomeSpanHb = millis(); }
void Watchdog::heartbeatWifiOk()    { s_lastWifiOkHb = millis(); s_wifiRetries = 0; }

void Watchdog::setWifiMonitorEnabled(bool en) {
  s_wifiMonEnabled = en;
  if (en) {
    // reset the heartbeat to now at the moment it is turned on, so it is not judged 'down for long' right away.
    s_lastWifiOkHb = millis();
    s_wifiRetries = 0;
    s_wifiWarned = false;
  }
}

// =====================================================================
// poll - called on every main loop()
// =====================================================================
void Watchdog::poll() {
  // Kick the HW watchdog - signals that loopTask is alive
  esp_task_wdt_reset();

  // This call itself is the loop heartbeat
  s_lastLoopHb = millis();

  uint32_t now = millis();

  // === 1) LED + Loop hang at the same time (system-wide hang) ===
  // (Loop was just updated, so it is always OK. What matters is the LED + HomeSpan combination)
  bool ledHang      = (now - s_lastLedHb)      > WDT_LED_TIMEOUT_MS;
  bool homeSpanHang = (now - s_lastHomeSpanHb) > WDT_HOMESPAN_TIMEOUT_MS;

  if (ledHang && homeSpanHang) {
    // both stopped → a real hang. Reboot at once
    LOGE("WDT", "HANG DETECTED: LED stale=%lums HAP stale=%lums - REBOOTING",
         (unsigned long)(now - s_lastLedHb),
         (unsigned long)(now - s_lastHomeSpanHb));
    Serial.flush();
    delay(100);
    requestReboot(REASON_SW_WDT_HANG);
    return;
  }

  // === 2) Single-indicator hang - warn only, no reboot ===
  // (warn just once and re-arm on recovery)
  bool anyHang = ledHang || homeSpanHang;
  if (anyHang && !s_hangWarned) {
    s_hangWarned = true;
    LOGE("WDT", "Single subsystem stalled (LED=%lus HAP=%lus) - monitoring",
         (unsigned long)((now - s_lastLedHb) / 1000),
         (unsigned long)((now - s_lastHomeSpanHb) / 1000));
  } else if (!anyHang && s_hangWarned) {
    s_hangWarned = false;
    LOGI("WDT", "Subsystems recovered");
  }

  // === 3) Wi-Fi outage tracking ===
  //
  // [Why throttle]
  //   Watchdog::poll() is called every loop() = hundreds~thousands of times a second.
  //   WiFi.status() queries the Wi-Fi driver state, so hitting it at this rate puts
  //   needless pressure on the Wi-Fi stack. The timeouts of this block are in minutes,
  //   so 500ms resolution is enough.
  static uint32_t s_wifiChkMs = 0;
  if (now - s_wifiChkMs < 500) return;
  s_wifiChkMs = now;

  // if Wi-Fi monitoring is disabled, e.g. in AP mode, stop here.
  //   (prevents a reboot from misjudging the AP state, brought up for lack of STA credentials, as a 'fault')
  if (!s_wifiMonEnabled) return;

  if (WiFi.status() == WL_CONNECTED) {
    heartbeatWifiOk();
    if (s_wifiWarned) {
      s_wifiWarned = false;
      LOGI("WDT", "WiFi recovered");
    }
    return;
  }

  uint32_t wifiDownMs = now - s_lastWifiOkHb;
  if (wifiDownMs > WDT_WIFI_TIMEOUT_MS) {
    if (s_wifiRetries >= WDT_WIFI_MAX_RETRIES) {
      // all retries failed → reboot as a last resort
      LOGE("WDT", "WiFi failed after %u retries - REBOOTING", s_wifiRetries);
      Serial.flush();
      delay(100);
      requestReboot(REASON_WIFI_FAIL);
      return;
    }

    // try to reconnect at intervals (every 30 s)
    if (now - s_wifiLastRetryMs > 30000) {
      s_wifiLastRetryMs = now;
      s_wifiRetries++;
      LOGI("WDT", "WiFi reconnect attempt %u/%u", s_wifiRetries, WDT_WIFI_MAX_RETRIES);
      WiFi.disconnect();
      delay(100);
      WiFi.reconnect();
    }
  } else if (wifiDownMs > 30000 && !s_wifiWarned) {
    // down for 30 s or more - warn only
    s_wifiWarned = true;
    LOGI("WDT", "WiFi disconnected for %us, monitoring",
         (unsigned)(wifiDownMs / 1000));
  }
}

// =====================================================================
// Explicit reboot
// =====================================================================
//
// This function is the final safety net of every explicit reboot path in the firmware.
// It records the reason in RTC memory with recordReason(), then calls ESP.restart().
//
// [recordReason no longer uses NVS]
//   The boot reason/count are stored in RTC_NOINIT memory, so there is no flash write,
//   and therefore no flush wait is needed for recordReason() itself.
//
// [Why a wait is still needed — protecting the caller's NVS writes]
//   Some of the paths that call this function (factory reset, saving Wi-Fi credentials etc.)
//   perform an NVS write to the CFG namespace just before. ESP32 NVS is an append-only
//   structure of 4KB pages, so asynchronous work such as page rotation can continue even
//   after Preferences::end(). Calling ESP.restart() right away here can corrupt the
//   credential page with a partial write, and in the worst case even affect the adjacent
//   PHY/RF calibration area so that RF is dead on the next boot.
//
//   [Safe reboot guidelines after an NVS write]
//     single put()                    → 200~500ms
//     several put() in a row          → 100~200ms between each, 500~800ms at the end
//     clear() call (whole page erase) → 500~1000ms (triggers rotation)
//     HomeSpan 'X' command (large)    → 1000~1500ms
//
//   1500ms = the maximum of the guidelines above. A safe margin whichever path it comes from.
//   It adds to the delay the caller leaves right after its own NVS work, so a heavy
//   flow such as factory reset is guaranteed a total wait of 3~4 s.
//   It is a reboot flow anyway, so no effect on the user experience.
//
//   See Appendix H "NVS flush guidelines"
void Watchdog::requestReboot(Reason r) {
  recordReason(r);   // RTC memory record (no flash write)
  LOGI("WDT", "Rebooting: reason=%s (NVS flush wait for caller writes)", reasonName(r));
  Serial.flush();
  // Wait for the asynchronous completion of the NVS write the caller just did (prevents a partial write)
  // 1500ms is a safe margin even right after a huge NVS clear
  delay(1500);
  ESP.restart();
}

Watchdog::Reason Watchdog::lastBootReason() {
  return s_lastBootReason;
}

uint32_t Watchdog::bootCount() {
  return s_bootCount;
}

// =====================================================================
// Diagnostic output
// =====================================================================
void Watchdog::printStatus(Print& out) {
  uint32_t now = millis();
  out.printf("Watchdog status:\r\n");
  out.printf("  Boot #         : %u\r\n", (unsigned)s_bootCount);
  out.printf("  Last reason    : %s\r\n", reasonName(s_lastBootReason));
  out.printf("  HW WDT timeout : %us\r\n", HW_WDT_TIMEOUT_SEC);
  out.printf("  LED stale      : %lu ms\r\n", (unsigned long)(now - s_lastLedHb));
  out.printf("  Loop stale     : %lu ms\r\n", (unsigned long)(now - s_lastLoopHb));
  out.printf("  HomeSpan stale : %lu ms\r\n", (unsigned long)(now - s_lastHomeSpanHb));
  out.printf("  WiFi stale     : %lu ms (retries=%u)\r\n",
             (unsigned long)(now - s_lastWifiOkHb), s_wifiRetries);
}

// Print only the single previous reboot reason (RTC memory based, no NVS access)
//   Previously a ring buffer of 5 was kept in NVS, but all that is really needed is "why did it
//   just reboot", so one RTC value is enough. The flash access is gone.
void Watchdog::printHistory(Print& out) {
  if (s_rtcMagic == RTC_MAGIC_VALID) {
    out.printf("Last reboot: %s (boot #%u since power-on)\r\n",
               reasonName(s_lastBootReason), (unsigned)s_bootCount);
  } else {
    out.println("Last reboot: (none - fresh power-on)");
  }
}
