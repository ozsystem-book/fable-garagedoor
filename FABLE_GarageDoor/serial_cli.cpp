// =============================================================================
// serial_cli.cpp
//   CLI command system (FABLE GarageDoor)
//   - command input is Web Console only (POST /api/cli)
//   - the system commands (net/log/reboot/factory/hap/wifi/wdt/time/mail) are inherited;
//     the sensing/control commands were replaced with ones for the garage door (door state + relay control).
//
//   [Why Serial is not used]
//     homeSpan.poll() occupies Serial, so the CLI is Web Console only.
// =============================================================================
#include "serial_cli.h"
#include "app_config.h"
#include "app_log.h"
#include "door_sense.h"
#include "door_control.h"
#include "gpio_scan.h"
#include "wifi_config.h"
#include "sys_watchdog.h"
#include "mail_notifier.h"
#include "time_provider.h"
#include "led_ctrl.h"
#include "perf_probe.h"
#include "web_console.h"
#include "HomeSpan.h"
#include <WiFi.h>

#define MAX_ARGV  8

// =====================================================================
// Tokenise (inherited)
// =====================================================================
static int tokenize(char* line, const char** argv, int maxArgv) {
  int argc = 0;
  char* p = line;
  while (*p && argc < maxArgv) {
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) break;
    argv[argc++] = p;
    while (*p && *p != ' ' && *p != '\t') p++;
    if (!*p) break;
    *p++ = '\0';
  }
  return argc;
}

// Forward declaration
static int cli_help(int, const char**, Print&);
static int cli_status(int, const char**, Print&);
static int cli_door(int, const char**, Print&);
static int cli_open(int, const char**, Print&);
static int cli_close(int, const char**, Print&);
static int cli_stop(int, const char**, Print&);
static int cli_vent(int, const char**, Print&);
static int cli_gpio(int, const char**, Print&);
static int cli_test(int, const char**, Print&);
static int cli_set(int, const char**, Print&);
static int cli_get(int, const char**, Print&);
static int cli_net(int, const char**, Print&);
static int cli_log(int, const char**, Print&);
static int cli_reboot(int, const char**, Print&);
static int cli_factory(int, const char**, Print&);
static int cli_hap(int, const char**, Print&);
static int cli_wifi(int, const char**, Print&);
static int cli_wdt(int, const char**, Print&);
static int cli_time(int, const char**, Print&);
static int cli_mail(int, const char**, Print&);
static int cli_top(int, const char**, Print&);


// =====================================================================
// Command table
// =====================================================================
static const CliCommand CLI_TABLE[] = {
  {"help",    cli_help,    "Command list or help for one command: help [cmd]"},
  {"status",  cli_status,  "System status summary"},
  {"door",    cli_door,    "Show door state/sensor details"},
  {"open",    cli_open,    "Open the door"},
  {"close",   cli_close,   "Close the door"},
  {"stop",    cli_stop,    "Stop the door (while moving)"},
  {"vent",    cli_vent,    "Vent mode: open 1/3 and stop (only from closed)"},
  {"gpio",    cli_gpio,    "Unused GPIO scan (find hidden sensors): gpio [reset]"},
  {"test",    cli_test,    "Hardware self-test: test <relay|led>"},
  {"set",     cli_set,     "Set a value: set <key> <val>  (see 'get all')"},
  {"get",     cli_get,     "Read a value: get <key|all>"},
  {"log",     cli_log,     "Log level: log <0-5>"},
  {"reboot",  cli_reboot,  "Soft reboot"},
  {"factory", cli_factory, "Factory reset: factory <settings|all>"},
  {"hap",     cli_hap,     "HomeKit pairing: hap <status|unpair>"},
  {"wifi",    cli_wifi,    "WiFi: wifi <status|reset|portal>"},
  {"wdt",     cli_wdt,     "Watchdog: wdt <status|history>"},
  {"time",    cli_time,    "NTP sync state and current time"},
  {"mail",    cli_mail,    "Email: mail <status|enable on/off|test>"},
  {"top",     cli_top,     "Per-task CPU load: top [sampleMs]"},
  {"net",     cli_net,     "LWIP socket/web server state"},
};
static const size_t CLI_TABLE_SIZE = sizeof(CLI_TABLE) / sizeof(CLI_TABLE[0]);

const CliCommand* Cli::table() { return CLI_TABLE; }
size_t Cli::tableSize() { return CLI_TABLE_SIZE; }

// =====================================================================
// Dispatcher (inherited)
// =====================================================================
void Cli::begin() { /* commands enter through parseAndDispatch() from the Web Console */ }

int Cli::dispatch(int argc, const char** argv, Print& out) {
  if (argc == 0) return -1;
  for (size_t i = 0; i < CLI_TABLE_SIZE; ++i) {
    if (strcmp(argv[0], CLI_TABLE[i].cmd) == 0)
      return CLI_TABLE[i].func(argc, argv, out);
  }
  out.printf("Unknown command: %s (try 'help')\r\n", argv[0]);
  return -1;
}

int Cli::parseAndDispatch(const char* line, Print& out) {
  if (!line || !*line) return 0;
  char buf[128];
  strncpy(buf, line, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = '\0';
  const char* argv[MAX_ARGV];
  int argc = tokenize(buf, argv, MAX_ARGV);
  if (argc == 0) return 0;
  return dispatch(argc, argv, out);
}

// Handle CLI commands from serial input (AP mode only — in STA, Serial = HomeSpan).
//   Called only from the AP branch of the main loop. Parses and runs one line (newline) at a
//   time and prints the result to Serial. The line buffer is kept static.
void Cli::handleSerial() {
  static char   buf[160];
  static size_t len = 0;

  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r') continue;               // ignore CR
    if (c == '\n') {                       // line complete → run it
      buf[len] = '\0';
      if (len > 0) {
        Serial.printf("\r\n> %s\r\n", buf);
        parseAndDispatch(buf, Serial);
        Serial.print("\r\n");
      }
      len = 0;
    } else if (len < sizeof(buf) - 1) {
      buf[len++] = c;
    } else {
      // overflow prevention: discard the line if the buffer overflows
      len = 0;
      Serial.println("\r\n[CLI] line too long, discarded");
    }
  }
}

// =====================================================================
// help
// =====================================================================
static int cli_help(int argc, const char** argv, Print& out) {
  if (argc >= 2) {
    for (size_t i = 0; i < CLI_TABLE_SIZE; ++i) {
      if (strcmp(argv[1], CLI_TABLE[i].cmd) == 0) {
        out.printf("%-8s  %s\r\n", CLI_TABLE[i].cmd, CLI_TABLE[i].help);
        return 0;
      }
    }
    out.printf("Unknown command: %s\r\n", argv[1]);
    return -1;
  }
  out.println("Available commands:");
  for (size_t i = 0; i < CLI_TABLE_SIZE; ++i)
    out.printf("  %-8s  %s\r\n", CLI_TABLE[i].cmd, CLI_TABLE[i].help);
  out.println();
  out.println("Door control examples (run from the Web Console):");
  out.println("  open / close / stop  — open/close/stop the door");
  out.println("  door                 — check the position/motor sensors and current state");
  return 0;
}

// =====================================================================
// status
// =====================================================================
static int cli_status(int argc, const char** argv, Print& out) {
  (void)argc; (void)argv;
  out.println("========== GarageDoor status ==========");
  out.printf("  FW        : %s (%s)\r\n", FW_VERSION, FW_BUILD_DATE);
  out.printf("  WiFi      : %s", (WiFi.status() == WL_CONNECTED) ? "connected" : "disconnected");
  if (WiFi.status() == WL_CONNECTED)
    out.printf("  IP=%s RSSI=%d", WiFi.localIP().toString().c_str(), WiFi.RSSI());
  out.println();
  out.printf("  Door state: %s\r\n", DoorSense::stateName(DoorSense::state()));
  out.printf("  Moving    : %s\r\n", DoorSense::isMoving() ? "yes" : "no");
  out.printf("  Position  : top=%d mid=%d bot=%d (LOW=detected)\r\n",
             DoorSense::topSensor(), DoorSense::midSensor(), DoorSense::botSensor());
  out.printf("  Motor     : fwd=%d rvs=%d (LOW=running)\r\n",
             DoorSense::fwdMotor(), DoorSense::rvsMotor());
  out.printf("  Transits  : %u\r\n", (unsigned)DoorSense::transitions());
  out.printf("  Obstacle  : unused (always none)\r\n");
  out.printf("  Heap      : %u bytes free\r\n", (unsigned)ESP.getFreeHeap());
  return 0;
}

// =====================================================================
// door — door sensor/state details
// =====================================================================
static int cli_door(int argc, const char** argv, Print& out) {
  (void)argc; (void)argv;
  DoorSense::printStatus(out);
  return 0;
}

// =====================================================================
// open / close / stop — door control
// =====================================================================
static int cli_open(int argc, const char** argv, Print& out) {
  (void)argc; (void)argv;
  bool acted = DoorControl::driveTo(DoorSense::ST_OPEN);
  out.println(acted ? "OK: open command sent" : "ignored (already open / handled as moving)");
  return 0;
}

static int cli_close(int argc, const char** argv, Print& out) {
  (void)argc; (void)argv;
  bool acted = DoorControl::driveTo(DoorSense::ST_CLOSED);
  out.println(acted ? "OK: close command sent" : "ignored (already closed / handled as moving)");
  return 0;
}

static int cli_stop(int argc, const char** argv, Print& out) {
  (void)argc; (void)argv;
  DoorControl::stop();
  out.println("OK: stop command sent");
  return 0;
}

static int cli_vent(int argc, const char** argv, Print& out) {
  (void)argc; (void)argv;
  bool started = DoorControl::startVentMode();
  if (started) {
    out.println("OK: vent mode started (open 1/3 and stop — check the log for progress)");
    return 0;
  }
  out.println("Refused: the door must be CLOSED and vent mode must not be in progress");
  return -1;
}

static int cli_gpio(int argc, const char** argv, Print& out) {
  if (argc >= 2 && strcasecmp(argv[1], "reset") == 0) {
    GpioScan::resetCounters();
    out.println("OK: GPIO scan counters reset");
    return 0;
  }
  GpioScan::printStatus(out);
  return 0;
}


// =====================================================================
// test — hardware self-test
// =====================================================================
static int cli_test(int argc, const char** argv, Print& out) {
  if (argc < 2) { out.println("Usage: test <relay|led>"); return -1; }
  if (strcmp(argv[1], "relay") == 0) {
    // check the relay wiring: one pulse each on the OPEN pin → CLOSE pin.
    // ⚠️ if a real motor is attached, the door will move. Run it only after checking it is safe.
    out.println("Relay test: OPEN pulse → CLOSE pulse 1 s later");
    out.println("⚠️ With a motor connected the door really moves!");
    DoorControl::driveTo(DoorSense::ST_OPEN);
    delay(1000);
    DoorControl::driveTo(DoorSense::ST_CLOSED);
    out.println("OK (pulses sent)");
    return 0;
  }
  if (strcmp(argv[1], "led") == 0) {
    out.println("On-board LED test: cycling through the door-state colours");
    LedManager::setState(LedManager::STATE_DOOR_OPEN);    delay(1000);
    LedManager::setState(LedManager::STATE_DOOR_CLOSED);  delay(1000);
    LedManager::setState(LedManager::STATE_DOOR_MOVING);  delay(1000);
    LedManager::setState(LedManager::STATE_DOOR_STOPPED); delay(1000);
    LedManager::setState(LedManager::STATE_ERROR);        delay(1000);
    out.println("OK");
    return 0;
  }
  out.printf("Unknown subcommand: %s\r\n", argv[1]);
  return -1;
}

// =====================================================================
// set / get — system settings (sensing keys are warn/stop/full/zero)
// =====================================================================
static int cli_set(int argc, const char** argv, Print& out) {
  if (argc < 3) {
    out.println("Usage: set <key> <value>");
    out.println("  keys: log_level hs_log led_bright gmt_off web_user web_pass setup_code");
    out.println("        tx_power ap_channel  (Super Mini Wi-Fi stabilisation)");
    out.println("        obst_enabled on/off  (obstruction HomeKit link, GPIO42)");
    return -1;
  }
  const char* k = argv[1];
  const char* v = argv[2];

  if (strcmp(k, "log_level") == 0) {
    if (settings.setLogLevel((uint8_t)atoi(v))) { out.println("OK"); return 0; }
    out.println("ERR: range 0~5"); return -1;
  }
  if (strcmp(k, "hs_log") == 0) {
    if (settings.setHsLogLevel((uint8_t)atoi(v))) { out.println("OK"); return 0; }
    out.println("ERR: range 0~2"); return -1;
  }
  if (strcmp(k, "led_bright") == 0) {
    uint8_t b = (uint8_t)atoi(v);
    settings.setLedBrightness(b);
    LedManager::setBrightness(b);
    out.println("OK"); return 0;
  }
  if (strcmp(k, "tx_power") == 0) {
    // Super Mini antenna handling. Snap to a valid value, then apply at once.
    settings.setTxPower(atol(v));
    WiFi.setTxPower((wifi_power_t)settings.txPower());
    out.printf("OK: tx_power=%d (now=%d)\r\n",
               (int)settings.txPower(), (int)WiFi.getTxPower());
    return 0;
  }
  if (strcmp(k, "ap_channel") == 0) {
    if (settings.setApChannel((uint8_t)atoi(v))) {
      out.println("OK: reboot to apply (AP channel)"); return 0;
    }
    out.println("ERR: range 1~13"); return -1;
  }
  if (strcmp(k, "gmt_off") == 0) {
    if (settings.setGmtOffsetSec(atol(v))) { out.println("OK"); return 0; }
    out.println("ERR: range -43200 ~ 50400 (seconds)"); return -1;
  }
  if (strcmp(k, "web_user") == 0) {
    if (settings.setWebUser(String(v))) { out.println("OK"); return 0; }
    out.println("ERR: length 1~32"); return -1;
  }
  if (strcmp(k, "web_pass") == 0) {
    if (settings.setWebPass(String(v))) { out.println("OK"); return 0; }
    out.println("ERR: length 4~64"); return -1;
  }
  if (strcmp(k, "obst_enabled") == 0) {
    bool on = (strcmp(v, "on") == 0 || strcmp(v, "1") == 0 || strcmp(v, "true") == 0);
    bool off = (strcmp(v, "off") == 0 || strcmp(v, "0") == 0 || strcmp(v, "false") == 0);
    if (!on && !off) { out.println("ERR: on|off"); return -1; }
    settings.setObstEnabled(on);
    out.printf("OK: obst_enabled=%s (obstruction HomeKit link %s)\r\n",
               on ? "on" : "off", on ? "applied" : "not applied");
    return 0;
  }
  if (strcmp(k, "setup_code") == 0) {
    if (settings.setSetupCode(String(v))) { out.println("OK: reboot required"); return 0; }
    out.println("ERR: must be exactly 8 digits"); return -1;
  }
  out.printf("Unknown key: %s\r\n", k);
  return -1;
}

static int cli_get(int argc, const char** argv, Print& out) {
  const char* k = (argc >= 2) ? argv[1] : "all";
  bool all = (strcmp(k, "all") == 0);

  if (all || strcmp(k, "log_level") == 0)
    out.printf("log_level  = %u\r\n", (unsigned)settings.logLevel());
  if (all || strcmp(k, "hs_log") == 0)
    out.printf("hs_log     = %u\r\n", (unsigned)settings.hsLogLevel());
  if (all || strcmp(k, "led_bright") == 0)
    out.printf("led_bright = %u\r\n", (unsigned)settings.ledBrightness());
  if (all || strcmp(k, "tx_power") == 0)
    out.printf("tx_power   = %d (0=max; 44 recommended for Super Mini)\r\n", (int)settings.txPower());
  if (all || strcmp(k, "ap_channel") == 0)
    out.printf("ap_channel = %u\r\n", (unsigned)settings.apChannel());
  if (all || strcmp(k, "gmt_off") == 0)
    out.printf("gmt_off    = %ld sec\r\n", (long)settings.gmtOffsetSec());
  if (all || strcmp(k, "web_user") == 0)
    out.printf("web_user   = %s\r\n", settings.webUser().c_str());
  if (all || strcmp(k, "obst_enabled") == 0)
    out.printf("obst_enabled = %s (obstruction GPIO%d, current raw=%s)\r\n",
               settings.obstEnabled() ? "on" : "off",
               PIN_OBSTRUCTION,
               DoorSense::obstRaw() == LOW ? "LOW(detected)" : "HIGH");
  if (all || strcmp(k, "setup_code") == 0)
    out.printf("setup_code = %s\r\n", settings.setupCode().c_str());
  return 0;
}

// =====================================================================
// top (inherited - Perf based, version without sensing references)
// =====================================================================
static int cli_top(int argc, const char** argv, Print& out) {
  uint16_t ms = (argc >= 2) ? (uint16_t)atol(argv[1]) : 1000;
  Perf::printTop(out, ms);
  out.printf("DoorSense: state %s, %u transitions\r\n",
             DoorSense::stateName(DoorSense::state()),
             (unsigned)DoorSense::transitions());
  return 0;
}


// =====================================================================
// Inherited commands (the GarageDoor system commands as they are)
// =====================================================================
static int cli_net(int argc, const char** argv, Print& out) {
  (void)argc; (void)argv;
  WebConsole::printNetStatus(out);
  return 0;
}



static int cli_log(int argc, const char** argv, Print& out) {
  if (argc < 2) {
    out.printf("Current log level: %u\r\n", (unsigned)settings.logLevel());
    out.println("Levels: 0=NONE 1=ERR 2=INFO 3=DEBUG 4=VRB 5=ALL");
    return 0;
  }
  uint8_t lvl = (uint8_t)atoi(argv[1]);
  if (settings.setLogLevel(lvl)) {
    out.printf("OK: log level = %u\r\n", lvl);
    return 0;
  }
  out.println("ERR: range 0~5");
  return -1;
}



static int cli_reboot(int argc, const char** argv, Print& out) {
  out.println("Rebooting in 500ms...");
  out.flush();
  delay(500);
  Watchdog::requestReboot(Watchdog::REASON_USER_REBOOT);
  return 0;  // never reached
}



static int cli_factory(int argc, const char** argv, Print& out) {
  if (argc < 2) {
    out.println("Usage: factory <settings|all>");
    out.println("  settings : reset NVS settings only");
    out.println("  all      : reset settings + HomeKit pairing");
    return -1;
  }
  if (strcmp(argv[1], "settings") == 0) {
    settings.resetToDefaults();
    out.println("OK: settings reset to defaults");
    return 0;
  }
  if (strcmp(argv[1], "all") == 0) {
    // perform the NVS operations step by step - a flush wait is needed between steps
    settings.resetToDefaults();
    delay(500);
    WifiManager::clearCredentials();      // also delete the Wi-Fi credentials → enter AP mode after the reboot
    delay(500);
    homeSpan.processSerialCommand("X");   // HomeSpan: delete pairing + credentials (large NVS job)
    delay(1500);                          // wait for HomeSpan's NVS work to finish
    out.println("OK: full factory reset, rebooting...");
    out.flush();
    Watchdog::requestReboot(Watchdog::REASON_FACTORY);
    return 0;
  }
  out.printf("Unknown subcommand: %s\r\n", argv[1]);
  return -1;
}



static int cli_hap(int argc, const char** argv, Print& out) {
  if (argc < 2 || strcmp(argv[1], "status") == 0) {
    // HomeSpan 'i' command = print info. It only works over serial, so just give guidance
    out.println("Tip: type 'i' directly in HomeSpan CLI prompt for full pairing info");
    out.printf("Setup code: %s\r\n", settings.setupCode().c_str());
    return 0;
  }
  if (strcmp(argv[1], "unpair") == 0) {
    homeSpan.processSerialCommand("X");
    delay(1500);                          // wait for HomeSpan's NVS work to finish (large)
    out.println("OK: all controllers unpaired, rebooting...");
    out.flush();
    ESP.restart();
    return 0;
  }
  out.printf("Unknown subcommand: %s\r\n", argv[1]);
  return -1;
}



static int cli_wifi(int argc, const char** argv, Print& out) {
  const char* sub = (argc >= 2) ? argv[1] : "status";

  if (strcmp(sub, "status") == 0) {
    out.printf("Mode      : %s\r\n",
               WifiManager::currentMode() == WifiManager::MODE_AP ? "AP (captive portal)" :
               WifiManager::currentMode() == WifiManager::MODE_STA ? "STA" : "UNKNOWN");
    out.printf("Has creds : %s\r\n", WifiManager::hasCredentials() ? "yes" : "no");
    if (WifiManager::hasCredentials()) {
      out.printf("SSID      : %s\r\n", WifiManager::ssid().c_str());
    }
    if (WiFi.status() == WL_CONNECTED) {
      out.printf("Connected : %s\r\n", WiFi.SSID().c_str());
      out.printf("IP        : %s\r\n", WiFi.localIP().toString().c_str());
      out.printf("RSSI      : %d dBm\r\n", WiFi.RSSI());
    } else if (WifiManager::currentMode() == WifiManager::MODE_AP) {
      out.printf("AP IP     : %s\r\n", WiFi.softAPIP().toString().c_str());
      out.printf("AP clients: %u\r\n", (unsigned)WiFi.softAPgetStationNum());
    }
    return 0;
  }

  // -------------------------------------------------------------------
  // wifi reset : delete the Wi-Fi credentials, then reboot → enter the captive portal
  // -------------------------------------------------------------------
  // Use it when the router PW changed or you moved to a new router. Pairing data and
  // settings are kept, so it works at once after entering just the new SSID/PW.
  //
  // [NVS flush wait 800ms]
  //   clearCredentials() removes the two SSID/PW keys in our namespace.
  //   800ms is enough for the page rotation of 2 removes in a single namespace to complete.
  if (strcmp(sub, "reset") == 0) {
    out.println("Clearing WiFi credentials and rebooting...");
    out.flush();
    WifiManager::clearCredentials();
    delay(800);                         // NVS flush wait
    ESP.restart();
    return 0;
  }

  // -------------------------------------------------------------------
  // wifi portal : force entry into captive portal mode (for on-site debugging)
  // -------------------------------------------------------------------
  // The behaviour is the same as wifi reset; only the command name differs. The difference in meaning:
  //   - reset : "the router password changed, so I will enter it again"
  //   - portal: "I want to get into the portal right now and adjust the settings"
  // Two aliases are provided to make the user's intent clear.
  if (strcmp(sub, "portal") == 0) {
    // force AP mode - the effect of deleting the credentials temporarily
    out.println("Forcing captive portal mode (credentials cleared)...");
    out.flush();
    WifiManager::clearCredentials();
    delay(800);                         // NVS flush wait
    ESP.restart();
    return 0;
  }

  out.printf("Unknown subcommand: %s\r\n", sub);
  out.println("Usage: wifi <status|reset|portal>");
  return -1;
}



static int cli_wdt(int argc, const char** argv, Print& out) {
  const char* sub = (argc >= 2) ? argv[1] : "status";

  if (strcmp(sub, "status") == 0) {
    Watchdog::printStatus(out);
    return 0;
  }
  if (strcmp(sub, "history") == 0) {
    Watchdog::printHistory(out);
    return 0;
  }
  out.printf("Unknown subcommand: %s\r\n", sub);
  out.println("Usage: wdt <status|history>");
  return -1;
}



static int cli_time(int argc, const char** argv, Print& out) {
  (void)argc; (void)argv;

  int32_t offSec = settings.gmtOffsetSec();
  int offH = (int)(offSec / 3600);
  int offM = (int)((offSec % 3600) / 60);

  out.println("=== Time Status ===");
  out.printf("NTP synced   : %s\r\n", TimeProvider::isSynced() ? "YES" : "NO");
  out.printf("GMT offset   : %+d:%02d (%ld sec)\r\n",
             offH, offM < 0 ? -offM : offM, (long)offSec);

  if (!TimeProvider::isSynced()) {
    out.println("Current time : (not synced yet - showing uptime only)");
    out.printf("Uptime       : %lu sec\r\n", (unsigned long)(millis() / 1000));
    return 0;
  }

  time_t utc = TimeProvider::epochNow();   // epoch (UTC) seconds

  // split UTC (gmtime)
  struct tm gm;
  gmtime_r(&utc, &gm);
  out.printf("UTC time     : %04d-%02d-%02d %02d:%02d:%02d\r\n",
             gm.tm_year + 1900, gm.tm_mon + 1, gm.tm_mday,
             gm.tm_hour, gm.tm_min, gm.tm_sec);

  // local time (based on the applied TZ) - reuses formatTimestamp
  char local[24];
  TimeProvider::formatTimestamp(local, sizeof(local));
  out.printf("Local time   : %s\r\n", local);

  // time since the sync
  uint32_t syncAgo = (millis() - TimeProvider::lastSyncMs()) / 1000;
  out.printf("Last sync    : %lu sec ago\r\n", (unsigned long)syncAgo);

  // verification hint: UTC + offset must == local
  out.println("(Local should equal UTC + GMT offset)");
  return 0;
}



static int cli_mail(int argc, const char** argv, Print& out) {
  const char* sub = (argc >= 2) ? argv[1] : "status";

  if (strcmp(sub, "status") == 0) {
    out.printf("Email notifier:\r\n");
    out.printf("  Enabled       : %s\r\n", settings.mailEnabled() ? "true" : "false");
    out.printf("  From          : %s\r\n",
               settings.mailFrom().length() > 0 ? settings.mailFrom().c_str() : "(not set)");
    out.printf("  Pass set      : %s\r\n", settings.mailPass().length() > 0 ? "yes" : "no");
    out.printf("  To            : %s\r\n",
               settings.mailTo().length() > 0 ? settings.mailTo().c_str() : "(=from)");
    out.printf("  Event mask    : 0x%02X\r\n", settings.mailEventMask());
    out.printf("  Queue depth   : %u\r\n", Notifier::queueDepth());
    out.printf("  Last IP saved : %s\r\n",
               settings.mailLastIp().length() > 0 ? settings.mailLastIp().c_str() : "(none)");
    return 0;
  }
  if (strcmp(sub, "enable") == 0 && argc >= 3) {
    bool b = (strcmp(argv[2], "on") == 0 || strcmp(argv[2], "1") == 0 ||
              strcmp(argv[2], "true") == 0);
    settings.setMailEnabled(b);
    out.printf("OK: mail_enabled = %s\r\n", b ? "true" : "false");
    return 0;
  }
  if (strcmp(sub, "test") == 0) {
    if (!settings.mailEnabled()) {
      out.println("ERR: mail not enabled");
      return -1;
    }
    if (settings.mailFrom().length() == 0 || settings.mailPass().length() == 0) {
      out.println("ERR: missing credentials");
      return -1;
    }
    String body = "CLI test mail - uptime ";
    body += String(millis() / 1000);
    body += " s\r\nFirmware: " FW_VERSION "\r\n";
    bool ok = Notifier::send(Notifier::EVT_TEST,
                              "[FABLE GarageDoor] CLI test mail", body);
    out.printf("%s: queued for delivery\r\n", ok ? "OK" : "FAIL");
    return ok ? 0 : -1;
  }
  out.printf("Unknown subcommand: %s\r\n", sub);
  out.println("Usage: mail <status|enable on/off|test>");
  return -1;
}


