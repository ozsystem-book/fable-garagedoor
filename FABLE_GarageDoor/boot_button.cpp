// =============================================================================
// boot_button.cpp
// =============================================================================
#include "boot_button.h"
#include "app_config.h"
#include "app_log.h"
#include "led_ctrl.h"
#include "sys_watchdog.h"
#include "wifi_config.h"
#include "HomeSpan.h"

static bool g_shortEnabled = false;

// State tracking
static bool     s_pressed       = false;
static uint32_t s_pressedAt     = 0;
static uint32_t s_lastSampleAt  = 0;
static uint32_t s_lastTickAt    = 0;
static uint8_t  s_lastReported  = 0;   // count (s) last shown on Serial

static inline bool readButton() {
  // The BOOT button is active-LOW (GND when pressed)
  return digitalRead(PIN_BOOT_BTN) == LOW;
}

void BootButton::begin(bool enableShortPress) {
  g_shortEnabled = enableShortPress;
  pinMode(PIN_BOOT_BTN, INPUT_PULLUP);
  s_pressed = false;
}

void BootButton::poll() {
  uint32_t now = millis();

  // Debounce - sample every 50 ms
  if (now - s_lastSampleAt < BTN_DEBOUNCE_MS) return;
  s_lastSampleAt = now;

  bool pressedNow = readButton();

  // === Press starts (edge: released → pressed) ===
  if (pressedNow && !s_pressed) {
    s_pressed = true;
    s_pressedAt = now;
    s_lastReported = 0;
    LOGD("BTN", "Pressed");
    return;
  }

  // === Press held ===
  if (pressedNow && s_pressed) {
    uint32_t held = now - s_pressedAt;

    // pressed for over 1 s → LED to BTN_HOLD (visual feedback for a long press)
    if (held >= 1000) {
      LedManager::setState(LedManager::STATE_BTN_HOLD);
    }

    // countdown message every second (until the long-press threshold is reached)
    if (held >= 1000 && now - s_lastTickAt >= 1000) {
      uint8_t sec = (uint8_t)(held / 1000);
      if (sec != s_lastReported) {
        s_lastReported = sec;
        s_lastTickAt = now;
        if (held < BTN_LONG_PRESS_MS) {
          LOGI("BTN", "Held %us (5s=WiFi reset, 10s=factory reset)", (unsigned)sec);
        } else if (held < BTN_FACTORY_PRESS_MS) {
          LOGI("BTN", "Held %us - release now to reset WiFi (or hold to %us for factory)",
               (unsigned)sec, BTN_FACTORY_PRESS_MS / 1000);
        } else {
          LOGI("BTN", "Held %us - factory reset on release", (unsigned)sec);
        }
      }
    }
    return;
  }

  // === Press released (edge: pressed → released) ===
  if (!pressedNow && s_pressed) {
    uint32_t held = now - s_pressedAt;
    s_pressed = false;
    LOGD("BTN", "Released after %ums", (unsigned)held);

    // if BTN_HOLD was being shown, set OFF so it can return to the door-state colour
    // (the next refreshLed() poll overwrites it with the actual door-state colour)
    if (held >= 1000) {
      LedManager::setState(LedManager::STATE_OFF);
    }

    // ===================================================================
    // Decide the action by how long it was pressed
    //
    //   short press (debounce ~ 5 s) : (reserved — currently unused)
    //   5 s or more ( ~ 10 s)        : delete Wi-Fi credentials → re-enter AP mode
    //   10 s or more                 : full factory reset (including pairing)
    //
    // The action is decided when the button is released after passing a threshold (judged on release).
    // The user can watch the countdown LED blinking and choose where to stop.
    // ===================================================================

    // -------------------------------------------------------------------
    // [10 s+] Factory reset: clear every NVS area
    // -------------------------------------------------------------------
    // Deletes all of the following:
    //   - settings    : pulse time, relock time, mail credentials, web password etc.
    //   - Wi-Fi creds : SSID/PW
    //   - HomeSpan    : HomeKit pairing data + HomeSpan's own NVS credentials
    //
    // Behaviour on the next boot:
    //   no credentials → enter AP mode (captive portal) → the user sets up from scratch
    //
    // [NVS flush wait pattern]
    //   When several NVS writes are done in a row and then reboot is called, leave
    //   enough flush time between each step and right before the final reboot.
    //   ESP32 NVS continues asynchronous work such as page rotation even after
    //   Preferences::end(), so calling ESP.restart() after a short delay can corrupt
    //   the NVS area with a partial write, and can even affect adjacent pages
    //   (PHY/RF calibration).
    //
    //   The wait pattern of this flow:
    //     500ms (settings clear) → 500ms (WiFi clear) → 1500ms (HomeSpan X)
    //     → a further 1500ms inside requestReboot → ESP.restart()
    //   About 4 s in total until the reboot. It is a reboot flow, so no usability impact.
    //
    //   See Appendix H "NVS flush guidelines"
    if (held >= BTN_FACTORY_PRESS_MS) {
      LOGI("BTN", "Factory reset triggered (held %us)", (unsigned)(held / 1000));
      // Perform the NVS operations in order - wait for each step to finish completely
      settings.resetToDefaults();
      delay(500);                         // wait for the settings clear to flush
      WifiManager::clearCredentials();    // delete Wi-Fi credentials
      delay(500);                         // wait for the credential deletion to flush
      homeSpan.processSerialCommand("X"); // HomeSpan: delete pairing + credentials (large NVS job)
      delay(1500);                        // wait for HomeSpan's NVS work to finish (big job, so longer)
      Watchdog::requestReboot(Watchdog::REASON_FACTORY);  // restarts after a further 1.5 s wait inside
      return;
    }

    // -------------------------------------------------------------------
    // [5 s~10 s] Wi-Fi reset: delete only the Wi-Fi credentials
    // -------------------------------------------------------------------
    // Pairing data and settings are kept. Rebooting with only the Wi-Fi credentials
    // cleared enters the captive portal, where a new SSID/PW can be entered.
    //
    // Use cases: the router password changed, you moved to a new router, etc. —
    //   when only the Wi-Fi setup needs redoing. HomeKit pairing stays alive, so
    //   once it connects to the same router with the new PW it works at once with no extra steps.
    if (held >= BTN_LONG_PRESS_MS) {
      LOGI("BTN", "WiFi reset triggered (held %us) - rebooting to captive portal", (unsigned)(held / 1000));
      // Delete the Wi-Fi credentials from NVS, then reboot → enter the Captive Portal
      WifiManager::clearCredentials();
      delay(800);                         // NVS flush wait (two removes in one namespace)
      Watchdog::requestReboot(Watchdog::REASON_USER_REBOOT);
      return;
    }

    // -------------------------------------------------------------------
    // [debounce~5 s] short press
    // -------------------------------------------------------------------
    // This controller assigns no action to a short button press (for safety, door control
    // is only via the Home app/CLI). g_shortEnabled always begin()s as false, so this block
    // never runs. It is left as a place for a future diagnostic action.
    if (held >= BTN_DEBOUNCE_MS && g_shortEnabled) {
      LOGI("BTN", "Short press (no-op)");
    }
    return;
  }
}
