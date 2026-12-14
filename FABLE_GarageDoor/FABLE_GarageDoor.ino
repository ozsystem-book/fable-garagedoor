// =============================================================================
// FABLE_GarageDoor.ino — main sketch
//
//   FABLE GarageDoor
//   Apple HomeKit Garage Door Opener (relay pulse control + position/motor sensor tracking)
//
//   ─────────────────────────────────────────────────────────────────────
//   OZSYSTEM IoT Series
//     #1 FABLE KEY           — iPhone BLE proximity automatic door lock
//     #2 FABLE GateOpener    — HomeKit intercom pulse controller
//     #3 FABLE SubwooferCtrl — HomeKit subwoofer automatic power control
//     #4 FABLE TurntableCtrl — amplifier automation by turntable activity detection
//     #5 FABLE ParkGuard     — parking door collision-avoidance proximity warning
//     #6 FABLE GarageDoor    — HomeKit garage door controller             ← this project
//
//   Author : Woo Hyuk Joon / OZ-Systems
//   License: CC BY-NC 4.0
//   Base   : derived from the FABLE ParkGuard framework (ESPHap → HomeSpan migration)
//   ─────────────────────────────────────────────────────────────────────
//
//   [What it does]
//     Opens/closes/stops the garage door with relay pulses. It tracks the door's real state with
//     position sensors (top/mid/bot) and motor direction sensors (fwd/rvs), and exposes it through
//     Apple Home's GarageDoorOpener profile (current state/target state/obstruction).
//     Movements with the on-site remote or wall button are reflected in the Home app too.
//
//   [HomeKit layout — single GarageDoorOpener service + bridge]
//     GarageDoorOpener
//       CurrentDoorState    Open/Closed/Opening/Closing/Stopped
//       TargetDoorState     Open/Closed (written from the Home app)
//       ObstructionDetected always fixed at 0 (the hardware has no means of detecting it)
//
//   [Changes from the ESPHap original]
//     - framework: ESPHap/wolfSSL → HomeSpan (ESP32 core 3.x compatible)
//     - structure: a single .ino → the ParkGuard module architecture (boot branching/Wi-Fi/CLI/web/log)
//     - false obstruction alarms removed (STOPPED→obstruction=1 → always 0)
//     - position sensor chatter prevention (stable_read) restructured as task-based
//
//   [Boot flow] (inherited from ParkGuard)
//     with credentials STA + HomeSpan, without them AP + Captive Portal
//     ★ door state sensing always runs independently of the network (control only in STA)
//
//   [Build environment]
//     - board: "ESP32S3 Dev Module" (N16R8 recommended)
//     - libraries: HomeSpan v2.1.8+, Adafruit NeoPixel, ESP-Mail-Client (optional)
//     - Partition: 16M Flash / PSRAM: OPI PSRAM / USB CDC On Boot: Enabled
// =============================================================================
#include "HomeSpan.h"
#include "app_config.h"
#include "app_log.h"
#include "door_sense.h"
#include "door_control.h"
#include "hap_garagedoor.h"
#include "serial_cli.h"
#include "boot_button.h"
#include "wifi_config.h"
#include "wifi_portal.h"
#include "led_ctrl.h"
#include "sys_watchdog.h"
#include "log_ring.h"
#include "web_console.h"
#include "mail_notifier.h"
#include "time_provider.h"
#include "perf_probe.h"
#include "gpio_scan.h"

// Boot mode
static WifiManager::Mode g_mode = WifiManager::MODE_UNKNOWN;

// HomeKit service instances
static DevGarageDoor* g_door = nullptr;
static DevVentSwitch* g_vent = nullptr;

// =====================================================================
// LED state update — reflects the door state colour on the on-board WS2812
// =====================================================================
static void refreshLed() {
  switch (DoorSense::state()) {
    case DoorSense::ST_OPEN:
      LedManager::setState(LedManager::STATE_DOOR_OPEN);      // green steady
      break;
    case DoorSense::ST_CLOSED:
      LedManager::setState(LedManager::STATE_DOOR_CLOSED);    // dim red
      break;
    case DoorSense::ST_OPENING:
      LedManager::setState(LedManager::STATE_DOOR_OPENING);   // green breathing
      break;
    case DoorSense::ST_CLOSING:
      LedManager::setState(LedManager::STATE_DOOR_CLOSING);   // red breathing
      break;
    case DoorSense::ST_STOPPED:
    default:
      LedManager::setState(LedManager::STATE_DOOR_STOPPED);   // amber steady
      break;
  }
}

// =====================================================================
// Callback: door state change (called from the DoorSense task)
// =====================================================================
static void onDoorStateChange(DoorSense::State prev, DoorSense::State now) {
  // 1) update the HomeKit current state (when the service exists in STA mode)
  if (g_door) g_door->syncFromSensor(now);

  // 2) on-board LED
  refreshLed();

  LOGI("APP", "Door %s -> %s", DoorSense::stateName(prev), DoorSense::stateName(now));
}

// =====================================================================
// Start door state sensing — independent of Wi-Fi/HomeKit. Called in every boot mode.
//   [Design principle] state sensing is separated from the network and always runs.
//   However, remote 'control' is possible only through HomeKit (STA). Even in AP mode, opening and
//   closing the door with the on-site remote is tracked normally by the LED and internal state.
// =====================================================================
static void startDoorSense() {
  DoorSense::begin();
  DoorSense::onChange(onDoorStateChange);

  // reflect the current state at boot immediately
  if (g_door) g_door->syncFromSensor(DoorSense::state());
  refreshLed();

  LOGI("BOOT", "Door sensing active (network-independent)");
}

// =====================================================================
// STA mode setup — HomeSpan normal operation
// =====================================================================
static void setupStation() {
  LOGI("BOOT", "Starting STA mode with HomeSpan");

  // (the output fail-safe is already done at the very top of setup())

  // [Handling mesh Wi-Fi] scan all channels + sort by RSSI to choose 'the strongest AP'.
  //   setScanMethod alone only scans and may attach to any AP.
  //   setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL) must be given too, to sort by signal strength
  //   and pick the strong AP nearby. (fixes latching onto a weak, distant AP on a mesh)
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  homeSpan.setWifiCredentials(
    WifiManager::ssid().c_str(),
    WifiManager::pass().c_str()
  );
  // [Mesh roaming] HomeSpan's built-in rescan. ※ iTime/pTime are in 'minutes'.
  //   enableWiFiRescan(iTime=1, pTime=60, thresh=9)
  //     iTime=1  : first rescan 1 minute after connecting (moves to a nearby AP once it is back after a mesh reboot)
  //     pTime=60 : rescan every 60 minutes after that (rare in normal times — no disruption to daily operation)
  //     thresh=9 : switch only if at least 9 RSSI stronger than the current AP (prevents ping-pong, raised 5→9)
  //   On a rescan the setSortMethod ordering picks 'the strongest AP'. If the condition is not met,
  //   the current connection is kept as is, so there are no needless dropouts.
  homeSpan.enableWiFiRescan(1, 60, 9);

  homeSpan.setLogLevel(settings.hsLogLevel());
  homeSpan.setSketchVersion(FW_VERSION);
  homeSpan.setPairingCode(settings.setupCode().c_str());

  homeSpan.begin(HK_CATEGORY, HK_DISPLAY_NAME, HK_DISPLAY_NAME);

  // [Super Mini antenna handling] lower the TX power in advance (inherited)
  {
    int32_t txp = settings.txPower();
    if (txp != 0) WiFi.setTxPower((wifi_power_t)txp);
  }

  // -------------------------------------------------------------------
  // accessory registration — bridge + GarageDoorOpener
  // -------------------------------------------------------------------

  // --- #1 bridge (for name inheritance) ---
  new SpanAccessory();
    new Service::AccessoryInformation();
      new Characteristic::Identify();
      new Characteristic::Manufacturer(HK_MANUFACTURER);
      new Characteristic::Model(HK_MODEL);
      new Characteristic::Name(HK_DISPLAY_NAME);
      new Characteristic::SerialNumber(FW_NAME "-BRIDGE");
      new Characteristic::FirmwareRevision(FW_VERSION);

  // --- #2 garage door ---
  new SpanAccessory();
    new Service::AccessoryInformation();
      new Characteristic::Identify();
      new Characteristic::Manufacturer(HK_MANUFACTURER);
      new Characteristic::Model(HK_MODEL);
      new Characteristic::Name(HK_NAME_DOOR);
      new Characteristic::SerialNumber(FW_NAME "-DOOR");
      new Characteristic::FirmwareRevision(FW_VERSION);
    g_door = new DevGarageDoor();

  // --- #3 vent switch ---
  new SpanAccessory();
    new Service::AccessoryInformation();
      new Characteristic::Identify();
      new Characteristic::Manufacturer(HK_MANUFACTURER);
      new Characteristic::Model(HK_MODEL);
      new Characteristic::Name("Ventilation");
      new Characteristic::SerialNumber(FW_NAME "-VENT");
      new Characteristic::FirmwareRevision(FW_VERSION);
    g_vent = new DevVentSwitch();

  // -------------------------------------------------------------------
  // start door sensing — after the HomeKit services are created (the callback refers to them)
  // -------------------------------------------------------------------
  startDoorSense();

  // CLI / button
  Cli::begin();
  BootButton::begin(false);   // short press (manual toggle) disabled — for safety, control only via Home/CLI

  // NTP
  TimeProvider::begin();

  LedManager::setState(LedManager::STATE_STA_CONN);
  LOGI("BOOT", "STA setup complete");
}

// =====================================================================
// AP mode setup — Captive Portal
// =====================================================================
static void setupAccessPoint() {
  LOGI("BOOT", "Starting AP mode (no WiFi credentials)");

  DoorControl::begin();   // (already done at the very top of setup — defensive re-confirmation, harmless)

  if (!WifiManager::startAP()) {
    LOGE("BOOT", "Failed to start AP mode, rebooting in 5s");
    delay(5000);
    ESP.restart();
  }

  CaptivePortal::begin();
  LedManager::setState(LedManager::STATE_AP);
  BootButton::begin(false);

  // door state sensing works in AP mode too (tracks the on-site remote). Only remote control is unavailable.
  startDoorSense();

  // in AP mode there is no HomeSpan, so Serial is used as our CLI input.
  Cli::begin();

  LOGI("BOOT", "AP setup complete. Connect to WiFi '%sXXXXXX' and open any URL.",
       AP_SSID_PREFIX);
  Serial.println();
  Serial.println("[AP mode] serial CLI available — type 'help'. e.g. status / door / wifi");
  Serial.println("          (once STA connects, serial switches to HomeSpan only)");
}

// =====================================================================
// setup
// =====================================================================
void setup() {
  Serial.begin(115200);

  // ── Top priority: fix the GPIO safe state ──────────────────────────
  //   before any other initialisation, right after boot:
  //     - every input pin INPUT_PULLUP (removes the floating period → prevents false detection from noise)
  //     - every control output pin OUTPUT + LOW (fail-safe against relay misoperation)
  //   homeSpan.begin()/the Wi-Fi connection can take several seconds, so the pins are fixed before that.
  DoorSense::initPins();     // input pin pull-ups
  DoorControl::begin();      // output pins OUTPUT + LOW
  GpioScan::begin();         // unused GPIO scanner (find hidden sensors)
  // ────────────────────────────────────────────────────────────────

  delay(200);

  Serial.println();
  Serial.println("==============================================");
  Serial.println("  FABLE GarageDoor");
  Serial.printf ("  v%s  (Build: %s)\r\n", FW_VERSION, FW_BUILD_DATE);
  Serial.println("  Apple HomeKit Garage Door Opener");
  Serial.println("  Relay pulse + position/motor sensing");
  Serial.printf ("  Board  : %s (LED=GPIO%d)\r\n", BOARD_NAME, STATUS_LED_GPIO);
  Serial.println("");
  Serial.println("  Author : Woo Hyuk Joon (OZ-Systems)");
  Serial.println("  License: CC BY-NC 4.0");
  Serial.println("==============================================");

  RingLog::begin();

  settings.begin();
  WifiManager::begin();

  LedManager::begin();
  LedManager::setState(LedManager::STATE_BOOT);

  Watchdog::begin();
  Notifier::begin();

  LOGI("BOOT", "Settings loaded: log=%u led=%u",
       (unsigned)settings.logLevel(), (unsigned)settings.ledBrightness());

  g_mode = WifiManager::resolveBootMode();
  if (g_mode == WifiManager::MODE_STA) setupStation();
  else                                 setupAccessPoint();

  if (g_mode == WifiManager::MODE_STA) {
    Serial.println();
    Serial.println("[Serial is HomeSpan only — s=status, i=info, X=unpair etc.]");
    Serial.println("[status/control/CLI are in the Web Console: http://<device IP>:8080/]");
    Serial.println();
  }
}

// =====================================================================
// STA first-connection timeout — AP fallback (reboot) if the connection fails within 90 s
//   even after a reboot, door state sensing always comes back through startDoorSense().
// =====================================================================
#define STA_FIRST_CONNECT_TIMEOUT_MS  90000UL

void loop() {
  Perf::loopTick();
  Watchdog::poll();
  GpioScan::poll();          // update unused GPIO states (regardless of mode)

  if (g_mode == WifiManager::MODE_STA) {
    homeSpan.poll();
    Watchdog::heartbeatHomeSpan();

    BootButton::poll();

    // periodic polling of the obstruction sensor (actually reflected only when the setting is ON).
    //   obstructionDetected() blocks ~100ms, so it is called only at 500ms intervals.
    {
      static uint32_t s_obstMs = 0;
      if (g_door && (millis() - s_obstMs >= 500)) {
        s_obstMs = millis();
        g_door->pollObstruction();
      }
    }

    // sync the vent switch state (physical 1/3 position ↔ HomeKit switch ON/OFF).
    //   so the switch turns itself OFF when the door is closed or opened with the external remote. Light and frequent.
    {
      static uint32_t s_ventSyncMs = 0;
      if (g_vent && (millis() - s_ventSyncMs >= 500)) {
        s_ventSyncMs = millis();
        g_vent->syncVent();
      }
    }

    // hardware unpair button (inherits the original UNPARING_PIN)
    //   when PIN_UNPAIR is confirmed LOW (pressed) a set number of times in a row, the HomeKit pairing is removed.
    //   the original counted 5 times; the polling here is fast, so a period is used to prevent accidents.
    {
      static uint32_t s_unpairLastMs = 0;
      static uint8_t  s_unpairCnt = 0;
      if (millis() - s_unpairLastMs >= 100) {   // sample every 100ms
        s_unpairLastMs = millis();
        if (digitalRead(PIN_UNPAIR) == LOW) {
          if (++s_unpairCnt >= 20) {            // 100ms × 20 = held for 2 s
            LOGW("APP", "Unpair button held — clearing HomeKit pairing");
            homeSpan.processSerialCommand("X");
            delay(1500);
            ESP.restart();
          }
        } else {
          s_unpairCnt = 0;
        }
      }
    }

    // periodic: LED update (a safety net besides the state-change callback)
    static uint32_t s_lastUiMs = 0;
    if (millis() - s_lastUiMs >= 500) {
      s_lastUiMs = millis();
      refreshLed();
    }

    // WebConsole polling (starts after the Wi-Fi connection)
    static bool s_webStarted = false;
    if (s_webStarted) WebConsole::poll();

    // watch the STA first-connection timeout (inherited)
    static bool     s_everConnected = false;
    static uint32_t s_staBootMs     = millis();
    if (!s_everConnected) {
      if (millis() - s_staBootMs > STA_FIRST_CONNECT_TIMEOUT_MS) {
        LOGE("BOOT", "STA connect timeout, AP fallback");
        WifiManager::setForceApFallback(true);
        delay(1000);
        Watchdog::requestReboot(Watchdog::REASON_WIFI_FAIL);
      }
    }

    // Wi-Fi connection state changes (inherited)
    static bool s_wasConnected = false;
    static uint32_t s_lastCheckMs = 0;
    uint32_t now = millis();
    if (now - s_lastCheckMs >= 500) {
      s_lastCheckMs = now;
      bool connected = (WiFi.status() == WL_CONNECTED);
      if (connected != s_wasConnected) {
        s_wasConnected = connected;
        if (connected) {
          s_everConnected = true;
          Watchdog::setWifiMonitorEnabled(true);   // STA connected → Wi-Fi monitoring ON
          refreshLed();
          LOGI("WIFI", "Connected, IP=%s RSSI=%d",
               WiFi.localIP().toString().c_str(), WiFi.RSSI());
          WiFi.setSleep(false);

          {
            int32_t txp = settings.txPower();
            if (txp != 0) {
              WiFi.setTxPower((wifi_power_t)txp);
              LOGI("WIFI", "TX power set to %d (Super Mini stability)",
                   (int)WiFi.getTxPower());
            }
          }

          if (!s_webStarted) {
            WebConsole::begin();
            s_webStarted = true;
            Notifier::notifyIpAvailable(WiFi.localIP());
            Notifier::notifyBootReasonIfAbnormal();
          }
        } else {
          LedManager::setState(LedManager::STATE_STA_CONN);
          LOGI("WIFI", "Disconnected, reconnecting...");
        }
      }
    }

    // [Mesh roaming] handled by HomeSpan's enableWiFiRescan (see setup).
    //   First rescan 1 minute after connecting, then every 60 minutes; if there is an AP at least
    //   9 RSSI stronger than the current one, it switches automatically. Combined with setSortMethod it picks the strong AP.
    //   (our own loop roaming duplicated this feature and was removed.)
  } else {
    // AP mode — door state sensing continues even while waiting for Wi-Fi setup.
    CaptivePortal::poll();
    BootButton::poll();

    // [AP mode only] serial CLI handling.
    //   in AP mode there is no HomeSpan and Serial is idle, so only then is our CLI
    //   (status/door/open/close/wifi etc.) taken over serial. Diagnosis and control over serial are
    //   possible even before Wi-Fi setup. Once it moves to STA, Serial is HomeSpan only.
    Cli::handleSerial();

    // on-board LED: keep the AP waiting colour, but update to the door colour on a state change
    static DoorSense::State s_apLedState = DoorSense::ST_UNKNOWN;
    DoorSense::State now = DoorSense::state();
    if (now != s_apLedState) {
      s_apLedState = now;
      refreshLed();
    }

    Watchdog::heartbeatHomeSpan();
  }
}
