// =============================================================================
// serial_cli.cpp
//   CLI 명령 시스템 (FABLE GarageDoor)
//   - 명령 입력은 Web Console 전용 (POST /api/cli)
//   - 시스템 명령(net/log/reboot/factory/hap/wifi/wdt/time/mail)은 계승,
//     감지/제어 명령을 차고문(도어 상태 + 릴레이 제어)용으로 교체했다.
//
//   [Serial을 쓰지 않는 이유]
//     homeSpan.poll()이 Serial을 점유하므로, CLI는 Web Console 전용.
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
// 토큰화 (계승)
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

// 전방 선언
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
// 명령 테이블
// =====================================================================
static const CliCommand CLI_TABLE[] = {
  {"help",    cli_help,    "명령 목록 또는 특정 명령 도움말: help [cmd]"},
  {"status",  cli_status,  "시스템 상태 요약"},
  {"door",    cli_door,    "도어 상태/센서 상세 표시"},
  {"open",    cli_open,    "도어 열기"},
  {"close",   cli_close,   "도어 닫기"},
  {"stop",    cli_stop,    "도어 정지 (이동 중)"},
  {"vent",    cli_vent,    "환기 모드: 1/3 열고 정지 (닫힘 상태에서만)"},
  {"gpio",    cli_gpio,    "미사용 GPIO 스캔 (숨은 센서 찾기): gpio [reset]"},
  {"test",    cli_test,    "하드웨어 셀프테스트: test <relay|led>"},
  {"set",     cli_set,     "값 설정: set <key> <val>  ('get all' 참조)"},
  {"get",     cli_get,     "값 조회: get <key|all>"},
  {"log",     cli_log,     "로그 레벨: log <0-5>"},
  {"reboot",  cli_reboot,  "소프트 재부팅"},
  {"factory", cli_factory, "공장 초기화: factory <settings|all>"},
  {"hap",     cli_hap,     "HomeKit 페어링: hap <status|unpair>"},
  {"wifi",    cli_wifi,    "WiFi: wifi <status|reset|portal>"},
  {"wdt",     cli_wdt,     "와치독: wdt <status|history>"},
  {"time",    cli_time,    "NTP 동기화 상태와 현재 시각"},
  {"mail",    cli_mail,    "이메일: mail <status|enable on/off|test>"},
  {"top",     cli_top,     "태스크별 CPU 부하: top [sampleMs]"},
  {"net",     cli_net,     "LWIP 소켓/웹서버 상태"},
};
static const size_t CLI_TABLE_SIZE = sizeof(CLI_TABLE) / sizeof(CLI_TABLE[0]);

const CliCommand* Cli::table() { return CLI_TABLE; }
size_t Cli::tableSize() { return CLI_TABLE_SIZE; }

// =====================================================================
// 디스패처 (계승)
// =====================================================================
void Cli::begin() { /* 명령은 Web Console에서 parseAndDispatch()로 진입 */ }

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

// 시리얼 입력으로 CLI 명령 처리 (AP 모드 전용 — STA 에선 Serial=HomeSpan).
//   메인 loop 의 AP 분기에서만 호출된다. 한 줄(개행) 단위로 파싱해 실행하고
//   결과를 Serial 로 출력한다. 라인 버퍼는 정적으로 유지.
void Cli::handleSerial() {
  static char   buf[160];
  static size_t len = 0;

  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r') continue;               // CR 무시
    if (c == '\n') {                       // 라인 완성 → 실행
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
      // 오버플로 방지: 버퍼 넘치면 라인 폐기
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
  out.println("사용 가능한 명령:");
  for (size_t i = 0; i < CLI_TABLE_SIZE; ++i)
    out.printf("  %-8s  %s\r\n", CLI_TABLE[i].cmd, CLI_TABLE[i].help);
  out.println();
  out.println("도어 제어 예시 (Web Console에서 실행):");
  out.println("  open / close / stop  — 도어 열기/닫기/정지");
  out.println("  door                 — 위치·모터 센서 및 현재 상태 확인");
  return 0;
}

// =====================================================================
// status
// =====================================================================
static int cli_status(int argc, const char** argv, Print& out) {
  (void)argc; (void)argv;
  out.println("========== GarageDoor 상태 ==========");
  out.printf("  FW        : %s (%s)\r\n", FW_VERSION, FW_BUILD_DATE);
  out.printf("  WiFi      : %s", (WiFi.status() == WL_CONNECTED) ? "연결됨" : "끊김");
  if (WiFi.status() == WL_CONNECTED)
    out.printf("  IP=%s RSSI=%d", WiFi.localIP().toString().c_str(), WiFi.RSSI());
  out.println();
  out.printf("  도어 상태 : %s\r\n", DoorSense::stateName(DoorSense::state()));
  out.printf("  이동 중   : %s\r\n", DoorSense::isMoving() ? "예" : "아니오");
  out.printf("  위치센서  : top=%d mid=%d bot=%d (LOW=감지)\r\n",
             DoorSense::topSensor(), DoorSense::midSensor(), DoorSense::botSensor());
  out.printf("  모터센서  : fwd=%d rvs=%d (LOW=구동중)\r\n",
             DoorSense::fwdMotor(), DoorSense::rvsMotor());
  out.printf("  전환 횟수 : %u\r\n", (unsigned)DoorSense::transitions());
  out.printf("  방해물    : 미사용(항상 없음)\r\n");
  out.printf("  힙        : %u bytes free\r\n", (unsigned)ESP.getFreeHeap());
  return 0;
}

// =====================================================================
// door — 도어 센서/상태 상세
// =====================================================================
static int cli_door(int argc, const char** argv, Print& out) {
  (void)argc; (void)argv;
  DoorSense::printStatus(out);
  return 0;
}

// =====================================================================
// open / close / stop — 도어 제어
// =====================================================================
static int cli_open(int argc, const char** argv, Print& out) {
  (void)argc; (void)argv;
  bool acted = DoorControl::driveTo(DoorSense::ST_OPEN);
  out.println(acted ? "OK: 열기 명령 전송" : "무시됨 (이미 열림/이동중 처리)");
  return 0;
}

static int cli_close(int argc, const char** argv, Print& out) {
  (void)argc; (void)argv;
  bool acted = DoorControl::driveTo(DoorSense::ST_CLOSED);
  out.println(acted ? "OK: 닫기 명령 전송" : "무시됨 (이미 닫힘/이동중 처리)");
  return 0;
}

static int cli_stop(int argc, const char** argv, Print& out) {
  (void)argc; (void)argv;
  DoorControl::stop();
  out.println("OK: 정지 명령 전송");
  return 0;
}

static int cli_vent(int argc, const char** argv, Print& out) {
  (void)argc; (void)argv;
  bool started = DoorControl::startVentMode();
  if (started) {
    out.println("OK: 환기 모드 시작 (1/3 열고 정지 — 진행은 로그 확인)");
    return 0;
  }
  out.println("거부됨: 문이 닫힘(CLOSED) 상태여야 하고, 진행 중이 아니어야 함");
  return -1;
}

static int cli_gpio(int argc, const char** argv, Print& out) {
  if (argc >= 2 && strcasecmp(argv[1], "reset") == 0) {
    GpioScan::resetCounters();
    out.println("OK: GPIO 스캔 카운터 초기화");
    return 0;
  }
  GpioScan::printStatus(out);
  return 0;
}


// =====================================================================
// test — 하드웨어 셀프테스트
// =====================================================================
static int cli_test(int argc, const char** argv, Print& out) {
  if (argc < 2) { out.println("Usage: test <relay|led>"); return -1; }
  if (strcmp(argv[1], "relay") == 0) {
    // 릴레이 배선 확인: OPEN 전용핀 → CLOSE 전용핀 각 1회 펄스.
    // ⚠️ 실제 모터가 물려 있으면 도어가 움직입니다. 안전 확인 후 실행하세요.
    out.println("릴레이 테스트: OPEN 펄스 → 1초 후 CLOSE 펄스");
    out.println("⚠️ 모터 연결 시 도어가 실제로 움직입니다!");
    DoorControl::driveTo(DoorSense::ST_OPEN);
    delay(1000);
    DoorControl::driveTo(DoorSense::ST_CLOSED);
    out.println("OK (펄스 전송 완료)");
    return 0;
  }
  if (strcmp(argv[1], "led") == 0) {
    out.println("온보드 LED 테스트: 도어 상태별 색 순환");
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
// set / get — 시스템 설정 (감지 키는 warn/stop/full/zero)
// =====================================================================
static int cli_set(int argc, const char** argv, Print& out) {
  if (argc < 3) {
    out.println("Usage: set <key> <value>");
    out.println("  keys: log_level hs_log led_bright gmt_off web_user web_pass setup_code");
    out.println("        tx_power ap_channel  (Super Mini WiFi 안정화)");
    out.println("        obst_enabled on/off  (방해물 HomeKit 연동, GPIO42)");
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
    // Super Mini 안테나 대응. 유효값으로 스냅 후 즉시 적용.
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
    out.printf("OK: obst_enabled=%s (방해물 HomeKit 연동 %s)\r\n",
               on ? "on" : "off", on ? "적용" : "미적용");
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
    out.printf("tx_power   = %d (0=max; Super Mini 44 권장)\r\n", (int)settings.txPower());
  if (all || strcmp(k, "ap_channel") == 0)
    out.printf("ap_channel = %u\r\n", (unsigned)settings.apChannel());
  if (all || strcmp(k, "gmt_off") == 0)
    out.printf("gmt_off    = %ld sec\r\n", (long)settings.gmtOffsetSec());
  if (all || strcmp(k, "web_user") == 0)
    out.printf("web_user   = %s\r\n", settings.webUser().c_str());
  if (all || strcmp(k, "obst_enabled") == 0)
    out.printf("obst_enabled = %s (방해물 GPIO%d, 현재 raw=%s)\r\n",
               settings.obstEnabled() ? "on" : "off",
               PIN_OBSTRUCTION,
               DoorSense::obstRaw() == LOW ? "LOW(감지)" : "HIGH");
  if (all || strcmp(k, "setup_code") == 0)
    out.printf("setup_code = %s\r\n", settings.setupCode().c_str());
  return 0;
}

// =====================================================================
// top (계승 - Perf 기반, 감지참조 제거 버전)
// =====================================================================
static int cli_top(int argc, const char** argv, Print& out) {
  uint16_t ms = (argc >= 2) ? (uint16_t)atol(argv[1]) : 1000;
  Perf::printTop(out, ms);
  out.printf("DoorSense: 상태 %s, 전환 %u회\r\n",
             DoorSense::stateName(DoorSense::state()),
             (unsigned)DoorSense::transitions());
  return 0;
}


// =====================================================================
// 계승 명령 (GarageDoor 시스템 명령 그대로)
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
    // NVS 작업을 단계별로 수행 - 각 단계 사이에 flush 대기 필요
    settings.resetToDefaults();
    delay(500);
    WifiManager::clearCredentials();      // WiFi 자격증명도 삭제 → 재부팅 시 AP 모드 진입
    delay(500);
    homeSpan.processSerialCommand("X");   // HomeSpan: 페어링 + 자격증명 삭제 (대규모 NVS)
    delay(1500);                          // HomeSpan NVS 작업 완료 대기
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
    // HomeSpan 'i' 명령 = info 출력. 시리얼로만 가능하므로 안내만
    out.println("Tip: type 'i' directly in HomeSpan CLI prompt for full pairing info");
    out.printf("Setup code: %s\r\n", settings.setupCode().c_str());
    return 0;
  }
  if (strcmp(argv[1], "unpair") == 0) {
    homeSpan.processSerialCommand("X");
    delay(1500);                          // HomeSpan NVS 작업 완료 대기 (대규모)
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
  // wifi reset : WiFi 자격증명 삭제 후 재부팅 → captive portal 진입
  // -------------------------------------------------------------------
  // 라우터 PW가 변경되었거나 새 라우터로 이사한 경우 사용. 페어링 정보와
  // settings는 보존되므로 새 SSID/PW만 입력하면 즉시 정상 동작.
  //
  // [NVS flush 대기 800ms]
  //   clearCredentials()는 우리 namespace에서 SSID/PW 두 키를 remove.
  //   단일 namespace의 remove × 2 작업의 page rotation 완료에 800ms 충분.
  if (strcmp(sub, "reset") == 0) {
    out.println("Clearing WiFi credentials and rebooting...");
    out.flush();
    WifiManager::clearCredentials();
    delay(800);                         // NVS flush 대기
    ESP.restart();
    return 0;
  }

  // -------------------------------------------------------------------
  // wifi portal : 강제로 captive portal 모드 진입 (현장 디버깅용)
  // -------------------------------------------------------------------
  // 동작은 wifi reset과 동일. 명령 이름만 다름. 의미적 차이는:
  //   - reset : "라우터 비밀번호가 바뀌었으니 다시 입력하겠다"
  //   - portal: "지금 즉시 portal에 접속해서 설정을 만지고 싶다"
  // 사용자 의도를 명확히 하기 위해 두 가지 alias 제공.
  if (strcmp(sub, "portal") == 0) {
    // 강제로 AP 모드 진입 - 자격증명 임시 삭제 효과
    out.println("Forcing captive portal mode (credentials cleared)...");
    out.flush();
    WifiManager::clearCredentials();
    delay(800);                         // NVS flush 대기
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

  time_t utc = TimeProvider::epochNow();   // epoch(UTC) 초

  // UTC 분해 (gmtime)
  struct tm gm;
  gmtime_r(&utc, &gm);
  out.printf("UTC time     : %04d-%02d-%02d %02d:%02d:%02d\r\n",
             gm.tm_year + 1900, gm.tm_mon + 1, gm.tm_mday,
             gm.tm_hour, gm.tm_min, gm.tm_sec);

  // 로컬 시각 (적용된 TZ 기반) - formatTimestamp 재사용
  char local[24];
  TimeProvider::formatTimestamp(local, sizeof(local));
  out.printf("Local time   : %s\r\n", local);

  // 동기화 후 경과
  uint32_t syncAgo = (millis() - TimeProvider::lastSyncMs()) / 1000;
  out.printf("Last sync    : %lu sec ago\r\n", (unsigned long)syncAgo);

  // 검증 힌트: UTC + offset == local 이어야 함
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
    String body = "CLI 테스트 메일 - uptime ";
    body += String(millis() / 1000);
    body += "초\r\n펌웨어: " FW_VERSION "\r\n";
    bool ok = Notifier::send(Notifier::EVT_TEST,
                              "[FABLE GarageDoor] CLI 테스트 메일", body);
    out.printf("%s: queued for delivery\r\n", ok ? "OK" : "FAIL");
    return ok ? 0 : -1;
  }
  out.printf("Unknown subcommand: %s\r\n", sub);
  out.println("Usage: mail <status|enable on/off|test>");
  return -1;
}


