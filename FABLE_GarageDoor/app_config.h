// =============================================================================
// app_config.h
//   Global settings of the FABLE GarageDoor firmware
//   - pin map, door timing defaults, NVS key namespaces
//   - values changeable at run time are persisted to NVS by the Settings class (app_config.cpp)
//   - values fixed at build time are #defines
//
//   [Project]
//     An Apple HomeKit garage door controller. It opens/closes/stops the door with relay pulses,
//     tracks the door's real state with position sensors (top/mid/bot) + motor direction sensors
//     (fwd/rvs), and exposes it through the HomeKit GarageDoorOpener profile (CurrentDoorState/
//     TargetDoorState/ObstructionDetected).
//
//   [Changes from the ParkGuard framework]
//     Sensing       XKC-KL800 / distance / UART2   →  position/motor sensors / direct GPIO read
//     Output        STOP-sign 3-colour LED         →  relay pulse (open/close/stop)
//     HomeKit       Contact+Event+Humidity         →  GarageDoorOpener (single service)
//     State         FAR / NEAR / STOP              →  OPEN/CLOSED/OPENING/CLOSING/STOPPED
//
//   [Inherited (from the ESPHap original EspHap_GarageDoor)]
//     the relay/dedicated-pin control sequence, the position/motor sensor judgement logic, chatter prevention.
//     Only the framework was moved from ESPHap → HomeSpan.
// =============================================================================
#pragma once

#include <Arduino.h>

// =====================================================================
// Firmware metadata
// =====================================================================
#define FW_NAME        "GarageDoor"
#define FW_VERSION     "1.0.0"
#define FW_BUILD_DATE  __DATE__ " " __TIME__

// =====================================================================
// ★ Board selection ★  — set exactly one to 1 for the board you use.
//   The pin number and colour order of the on-board WS2812 RGB LED differ per board.
//     BOARD_DEVKITC   : ESP32-S3-DevKitC   LED=GPIO48, colour order GRB
//     BOARD_LOLIN_S3  : LOLIN S3 / S3 Pro  LED=GPIO38, colour order GRB(*)
//   (*) check the LOLIN colour order on real hardware and adjust LED_COLOR_ORDER if needed.
// =====================================================================
#define BOARD_DEVKITC   1    // ← current development board (ESP32-S3-DevKitC)
#define BOARD_LOLIN_S3  0    // ← final target (LOLIN S3 Pro)

#if (BOARD_DEVKITC + BOARD_LOLIN_S3) != 1
  #error "app_config.h: exactly one of BOARD_DEVKITC / BOARD_LOLIN_S3 must be 1."
#endif

#if BOARD_DEVKITC
  #define STATUS_LED_GPIO    48          // DevKitC on-board RGB LED
  #define LED_COLOR_ORDER    NEO_GRB     // DevKitC colour order
  #define BOARD_NAME         "ESP32-S3-DevKitC"
#elif BOARD_LOLIN_S3
  #define STATUS_LED_GPIO    38          // LOLIN S3 Pro on-board RGB LED
  #define LED_COLOR_ORDER    NEO_GRB     // adjust if needed after checking on real hardware
  #define BOARD_NAME         "LOLIN S3 Pro"
#endif

// =====================================================================
// HomeKit accessory information
// =====================================================================
#define HK_DISPLAY_NAME    "GarageDoor"         // mDNS host (ASCII only)
#define HK_NAME_DOOR       "GarageDoor"         // name shown in the Home app (GarageDoorOpener)
#define HK_MANUFACTURER    "OZ-Systems"
#define HK_MODEL           "ESP32S3-GarageDoor-v1"
#define HK_CATEGORY        Category::GarageDoorOpeners   // category shown in the Home app

// HomeKit Setup Code (8 digits, no hyphens)
//   simple patterns (repeated/sequential) are rejected by HomeSpan, so changing it via the CLI is recommended for a real installation
#define HK_DEFAULT_SETUP_CODE  "46637726"

// =====================================================================
// GPIO pin map (ESP32-S3) — inherited from the original EspHap_GarageDoor config.h
// =====================================================================
//
// [Control outputs]
//   RELAY_PIN      : shared trigger relay. 200ms pulse together with a dedicated pin.
//   OPEN_DEDICATE  : open-only line (active-HIGH pulse)
//   CLOSE_DEDICATE : close-only line (active-HIGH pulse)
//   STOP is handled by pressing OPEN_DEDICATE once (inherits the original click_stop_door).
#define PIN_RELAY          15   // shared relay trigger (active-HIGH)
#define PIN_OPEN_DEDICATE  8    // open only (active-HIGH)
#define PIN_CLOSE_DEDICATE 18   // close only (active-HIGH)

// [Door position sensors] — proximity/limit at the top/middle/bottom of the frame (INPUT_PULLUP, LOW=detected)
#define PIN_DOOR_TOP       9    // top position sensor
#define PIN_DOOR_MID       10   // middle position sensor
#define PIN_DOOR_BOT       11   // bottom position sensor

// [Motor direction sensors] — motor drive direction signals (INPUT_PULLUP, LOW=running)
#define PIN_MOTOR_FWD      12   // forward (closing) drive detection
#define PIN_MOTOR_RVS      13   // reverse (opening) drive detection

// [Operating mode selection] — inherited from the original OPMODE
//   The original switched the sensing method at run time with this pin:
//     HIGH (open/default) = position sensor + motor sensor method (adopted by this firmware)
//     LOW                 = OPEN/CLOSE_SENSOR output method (not adopted)
//   This firmware supports only the position+motor method, so the pin is held with INPUT_PULLUP to
//   guarantee HIGH; if it is pulled LOW, only a warning is logged (operation stays position+motor).
#define PIN_OPMODE         7    // INPUT_PULLUP, HIGH=position+motor mode

// [HomeKit unpair button] — inherited from the original UNPARING_PIN
//   a long press resets the HomeSpan pairing/credentials. (INPUT_PULLUP, LOW=pressed)
#define PIN_UNPAIR         6

// [Obstruction detection sensor] — GPIO42 (INPUT_PULLUP, LOW=obstruction detected)
//   physical sensor input. Normally HIGH, LOW when an object is detected.
//   The HomeKit ObstructionDetected link applies only when the setting (obst_enabled) is ON.
//   Default OFF (not applied) — reports no obstruction (0) as before.
#define PIN_OBSTRUCTION    42

// [Reserved — the original OPEN/CLOSE_SENSOR_PIN]
//   pins dedicated to the original's OPMODE=LOW sensing method. This firmware (position+motor
//   method) does not use them. They are only reserved so they are not taken until reassigned.
#define PIN_RSVD_OPEN_SNS  16   // (unused — the original OPEN_SENSOR_PIN)
#define PIN_RSVD_CLOSE_SNS 17   // (unused — the original CLOSE_SENSOR_PIN)

// [On-board status LED / button]
//   The LED pin (STATUS_LED_GPIO) and colour order (LED_COLOR_ORDER) are decided automatically
//   for the board in the ★board selection★ block at the top of the file.
//     DevKitC=GPIO48, LOLIN S3 Pro=GPIO38.
//   It used to rely on the LED_BUILTIN/RGB_BUILTIN macros, but their values differ per board
//   and the LED did not light up, so it was changed to explicit per-board fixed values.
#define PIN_STATUS_LED     STATUS_LED_GPIO
#define PIN_BOOT_BTN       0    // BOOT button - multi-function

// [Do not use]
//   GPIO19/20  built-in USB D-/D+
//   GPIO26~32  built-in SPI flash
//   GPIO33~37  taken by the OPI PSRAM of the N16R8
//   GPIO43/44  UART0 (serial console)
//   GPIO3/45/46 strapping pins

// =====================================================================
// Door control parameters
// =====================================================================
//
// [Sensor polarity]
//   Position sensors: INPUT_PULLUP, LOW when detecting.
//     fully open/closed is confirmed when top/mid/bot are all in a particular combination.
//   Motor sensors: INPUT_PULLUP, LOW while running (H→L drive starts, L→H stops).
// Running level of the motor direction sensors (inherited from the original: running = LOW)
//   ⚠️ the position sensors (top/mid/bot) do not use this macro. They are judged
//      directly as LOW/HIGH in classifyStopped():
//        all 3 LOW = fully open, all 3 HIGH = fully closed.
#define DOOR_SENSOR_ACTIVE   LOW      // motor sensor running level

// [Relay pulse]
#define RELAY_PULSE_MS       200      // trigger pulse width (inherited from the original)

// [Vent mode]
//   A mode that opens the door only up to 1/3 (bottom sensor) and stops. Run manually from the web console.
//   After the OPEN pulse it polls for bottom LOW and, as soon as it is detected, stops the door with
//   a CLOSE pulse (opposite button while moving = stop). Below are the watch timeout/poll interval.
#define VENT_POLL_MS         20       // bottom sensor watch poll interval
#define VENT_TIMEOUT_MS      15000    // give up if 1/3 is not reached within this time (log only)
#define VENT_SETTLE_MS       600      // wait for the final state to settle after the CLOSE pulse

// ---------------------------------------------------------------------
// [Chatter prevention — continuous debounced reads]  (for noisy environments)
//   For both position and motor sensors, a value is confirmed only when it is the same N times
//   in a row "at every judgement", not just at the edge instant. If the value wavers the counter
//   resets and it retries, so spikes shorter than the hold time (contact bounce, back-EMF when the
//   motor stops etc.) are filtered out automatically.
//
//   hold time = STABLE_SAMPLES × STABLE_INTERVAL
//     position sensors : 40 × 5ms = 200ms
//     motor sensors    : 20 × 10ms = 200ms  (also used for edge detection, matches the poll period)
// ---------------------------------------------------------------------

// Position sensors (top/mid/bot) — 200ms debounce
#define POS_STABLE_SAMPLES   40       // confirm holding for 40 × 5ms = 200ms
#define POS_STABLE_INTERVAL  5        // sample interval (ms)

// Motor direction sensors (fwd/rvs) — 200ms debounce (continuous method)
//   a reverse-current spike at stop shorter than 200ms is ignored.
#define MOTOR_STABLE_SAMPLES 20       // confirm holding for 20 × 10ms = 200ms
#define MOTOR_STABLE_INTERVAL 10      // sample interval (ms)

// [Reverse-direction masking right after a stop]
//   For this time right after one motor stops (ACTIVE→INACTIVE), a new ACTIVE on the
//   opposite-direction sensor is ignored. This prevents the reverse current induced at the moment
//   of stopping from triggering the opposite channel and being mistaken for "immediate reverse drive".
#define MOTOR_REVERSE_MASK_MS  400    // window ignoring the opposite direction after a stop

// [Door travel timeout — for reference/diagnosis]
//   Completion is judged by the physical sensors, so it is not essential, but a warning is
//   logged if a movement exceeds this time. (inherits the original DOOR_OPEN/CLOSE_MAX_WAIT_SEC)
#define DOOR_OPEN_MAX_WAIT_SEC   20
#define DOOR_CLOSE_MAX_WAIT_SEC  26

// [Sensor task polling]
#define DOOR_POLL_MS         10       // motor/position sensor polling interval

// [Obstruction detection]
//   A physical sensor (LOW=detected) is connected to GPIO42. The HomeKit ObstructionDetected link is
//   switched on and off with the run-time setting obst_enabled. Default OFF (always reports 0).
//   With the setting ON, pin 42 is debounced and ObstructionDetected=1 is reported when detected.
#define OBST_SENSOR_ACTIVE   LOW       // detection level (LOW=obstruction present)
#define OBST_STABLE_SAMPLES  10        // 10 × 10ms = 100ms debounce
#define OBST_STABLE_INTERVAL 10        // sample interval (ms)
#define OBST_DEFAULT_ENABLED false     // default: HomeKit link OFF

// =====================================================================
// Button timing (inherited)
// =====================================================================
#define BTN_DEBOUNCE_MS      50
#define BTN_LONG_PRESS_MS    5000     // 5 s = reset Wi-Fi credentials
#define BTN_FACTORY_PRESS_MS 10000    // 10 s = factory reset

// =====================================================================
// Time zone / log (inherited)
// =====================================================================
#define DEFAULT_GMT_OFFSET_SEC  32400   // KST (UTC+9)

enum LogLevel : uint8_t {
  LOG_NONE  = 0,
  LOG_ERR   = 1,
  LOG_INFO  = 2,
  LOG_DEBUG = 3,
  LOG_VRB   = 4,
  LOG_ALL   = 5
};
#define DEFAULT_LOG_LEVEL  LOG_INFO
#define RING_LOG_SIZE      256

// =====================================================================
// Trigger source (log format)
// =====================================================================
enum TriggerSource : uint8_t {
  SRC_HOMEKIT    = 0,
  SRC_WEB        = 1,
  SRC_CLI        = 2,
  SRC_BUTTON     = 3,
  SRC_AUTO       = 4,
  SRC_AUTOMATION = 5,
  SRC_UNKNOWN    = 6
};
const char* triggerSourceName(TriggerSource s);

// =====================================================================
// NVS keys
// =====================================================================
//   The NVS namespace is separated from the previous project ('gd_cfg') so that old settings
//   are not misread.
#define NVS_NS_CFG   "gd_cfg"

// System common (inherited)
#define NVS_KEY_GMT_OFFSET     "gmt_off_sec"
#define NVS_KEY_LOG_LEVEL      "log_level"
#define NVS_KEY_HS_LOG_LEVEL   "hs_log_level"
#define NVS_KEY_WEB_USER       "web_user"
#define NVS_KEY_WEB_PASS       "web_pass"
#define NVS_KEY_WIFI_SSID      "wifi_ssid"
#define NVS_KEY_WIFI_PASS      "wifi_pass"
#define NVS_KEY_AP_FALLBACK    "ap_fallback"
#define NVS_KEY_LED_BRIGHT     "led_bright"
#define NVS_KEY_OBST_ENABLED   "obst_en"
#define NVS_KEY_SETUP_CODE     "setup_code"
#define NVS_KEY_TX_POWER       "tx_power"
#define NVS_KEY_AP_CHANNEL     "ap_channel"

// Mail (inherited)
#define NVS_KEY_MAIL_ENABLED   "mail_en"
#define NVS_KEY_MAIL_FROM      "mail_from"
#define NVS_KEY_MAIL_PASS      "mail_pass"
#define NVS_KEY_MAIL_TO        "mail_to"
#define NVS_KEY_MAIL_EVT_MASK  "mail_evt_msk"

// =====================================================================
// LED / AP (inherited)
// =====================================================================
#define DEFAULT_LED_BRIGHTNESS  80

// =====================================================================
// Wi-Fi TX power / channel (handling the Super Mini antenna issue) — inherited
// =====================================================================
#define DEFAULT_TX_POWER     0      // 0 = keep the chip default (max power). On boards with weak
                                    // antennas such as the Super Mini, if reflected power is a problem,
                                    // lower it to 44 (11dBm) etc. 0 recommended for normal boards such as DevKitC.

// [Wi-Fi roaming — mesh environments]
//   Roaming is handled by HomeSpan's enableWiFiRescan (FABLE_GarageDoor.ino setup).
//   Choosing a strong AP at the initial connection is done by setScanMethod+setSortMethod in setupStation,
//   and periodic rescans/switching after connecting by enableWiFiRescan(1,60,9).
//   (the old ROAM_* constants for our own loop roaming were duplicates and were removed.)
#define DEFAULT_AP_CHANNEL   1      // 1~13 (1/6/11 recommended)

#define AP_SSID_PREFIX       "GarageDoor-"      // 6 MAC digits appended automatically
#define AP_PASSWORD          ""                 // empty string = open AP
#define AP_IP_ADDR           "192.168.4.1"
#define AP_TIMEOUT_MS        (10UL * 60UL * 1000UL)  // reboot after 10 min of inactivity

// =====================================================================
// Settings class - manages NVS-persisted settings (system common only)
//   Door timing/sensor parameters are fixed as build-time #defines (same as the original).
// =====================================================================
class Settings {
public:
  void begin();
  void resetToDefaults();

  // getters
  int32_t  gmtOffsetSec() const { return _gmtOffsetSec; }
  LogLevel logLevel()     const { return _logLevel; }
  uint8_t  hsLogLevel()   const { return _hsLogLevel; }
  uint8_t  ledBrightness()const { return _ledBright; }
  bool     obstEnabled()  const { return _obstEnabled; }
  int32_t  txPower()      const { return _txPower; }
  uint8_t  apChannel()    const { return _apChannel; }
  const String& webUser() const { return _webUser; }
  const String& webPass() const { return _webPass; }
  const String& setupCode() const { return _setupCode; }
  bool     mailEnabled()  const { return _mailEnabled; }
  const String& mailFrom()const { return _mailFrom; }
  const String& mailPass()const { return _mailPass; }
  const String& mailTo()  const { return _mailTo; }
  uint8_t  mailEventMask()const { return _mailEvtMask; }
  const String& mailLastIp() const { return _mailLastIp; }

  // setters (change-detecting write)
  bool setGmtOffsetSec(int32_t v);
  bool setLogLevel(uint8_t v);
  bool setHsLogLevel(uint8_t v);
  bool setLedBrightness(uint8_t v);
  bool setObstEnabled(bool v);
  bool setTxPower(int32_t v);        // wifi_power_t integer value (snapped to a valid value)
  bool setApChannel(uint8_t v);      // 1~13 (applied after reboot)
  bool setWebUser(const String& v);
  bool setWebPass(const String& v);
  bool setSetupCode(const String& v);
  bool setMailEnabled(bool v);
  bool setMailFrom(const String& v);
  bool setMailPass(const String& v);
  bool setMailTo(const String& v);
  bool setMailEventMask(uint8_t v);
  bool setMailLastIp(const String& v);

private:
  int32_t  _gmtOffsetSec = DEFAULT_GMT_OFFSET_SEC;
  LogLevel _logLevel     = DEFAULT_LOG_LEVEL;
  uint8_t  _hsLogLevel   = 0;
  uint8_t  _ledBright    = DEFAULT_LED_BRIGHTNESS;
  bool     _obstEnabled  = OBST_DEFAULT_ENABLED;
  int32_t  _txPower      = DEFAULT_TX_POWER;
  uint8_t  _apChannel    = DEFAULT_AP_CHANNEL;
  String   _webUser      = "admin";
  String   _webPass      = "change-me";
  String   _setupCode    = HK_DEFAULT_SETUP_CODE;
  bool     _mailEnabled  = false;
  String   _mailFrom     = "";
  String   _mailPass     = "";
  String   _mailTo       = "";
  uint8_t  _mailEvtMask  = 0xFF;
  String   _mailLastIp   = "";
};

extern Settings settings;
