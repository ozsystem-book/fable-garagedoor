// =============================================================================
// FABLE_GarageDoor.ino — 메인 스케치
//
//   FABLE GarageDoor
//   Apple HomeKit Garage Door Opener (릴레이 펄스 제어 + 위치/모터 센서 추종)
//
//   ─────────────────────────────────────────────────────────────────────
//   오즈시스템 IoT 시리즈
//     #1 FABLE KEY           — iPhone BLE 근접 자동 도어락
//     #2 FABLE GateOpener    — HomeKit 인터폰 펄스 컨트롤러
//     #3 FABLE SubwooferCtrl — HomeKit 서브우퍼 자동 전원 제어
//     #4 FABLE TurntableCtrl — 턴테이블 동작 감지 앰프 자동화
//     #5 FABLE ParkGuard     — 주차장 도어 충돌 방지 근접 경고
//     #6 FABLE GarageDoor    — HomeKit 차고문 개폐 컨트롤러          ← 본 프로젝트
//
//   Author : 우혁준 / OZ-Systems
//   License: CC BY-NC 4.0
//   Base   : FABLE ParkGuard 프레임워크 파생 (ESPHap → HomeSpan 이관)
//   ─────────────────────────────────────────────────────────────────────
//
//   [무엇을 하나]
//     릴레이 펄스로 차고문을 열고/닫고/정지한다. 위치센서(top/mid/bot)와
//     모터방향센서(fwd/rvs)로 문의 실제 상태를 추종해, Apple Home 의
//     GarageDoorOpener 프로파일(현재상태/목표상태/방해물)에 노출한다.
//     현장 리모컨·벽버튼으로 움직여도 홈 앱에 반영된다.
//
//   [HomeKit 구성 — GarageDoorOpener 단일 서비스 + 브리지]
//     GarageDoorOpener
//       CurrentDoorState    Open/Closed/Opening/Closing/Stopped
//       TargetDoorState     Open/Closed (홈 앱에서 쓰기)
//       ObstructionDetected 항상 0 고정 (하드웨어에 감지 수단 없음)
//
//   [ESPHap 원본 대비 변경]
//     - 프레임워크: ESPHap/wolfSSL → HomeSpan (ESP32 코어 3.x 호환)
//     - 구조: 단일 .ino → ParkGuard 모듈 아키텍처 (부팅분기/WiFi/CLI/웹/로그)
//     - 방해물 오탐 제거 (STOPPED→obstruction=1 → 항상 0)
//     - 위치센서 채터링 방지(stable_read)를 태스크 기반으로 재구성
//
//   [부팅 흐름] (ParkGuard 계승)
//     자격증명 있으면 STA + HomeSpan, 없으면 AP + Captive Portal
//     ★ 도어 상태 감지는 네트워크와 독립적으로 항상 동작 (제어는 STA에서만)
//
//   [빌드 환경]
//     - 보드: "ESP32S3 Dev Module" (N16R8 권장)
//     - 라이브러리: HomeSpan v2.1.8+, Adafruit NeoPixel, ESP-Mail-Client(선택)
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

// 부팅 모드
static WifiManager::Mode g_mode = WifiManager::MODE_UNKNOWN;

// HomeKit 서비스 인스턴스
static DevGarageDoor* g_door = nullptr;
static DevVentSwitch* g_vent = nullptr;

// =====================================================================
// LED 상태 갱신 — 온보드 WS2812에 도어 상태 색을 반영
// =====================================================================
static void refreshLed() {
  switch (DoorSense::state()) {
    case DoorSense::ST_OPEN:
      LedManager::setState(LedManager::STATE_DOOR_OPEN);      // 초록 고정
      break;
    case DoorSense::ST_CLOSED:
      LedManager::setState(LedManager::STATE_DOOR_CLOSED);    // 빨강 최소
      break;
    case DoorSense::ST_OPENING:
      LedManager::setState(LedManager::STATE_DOOR_OPENING);   // 초록 호흡
      break;
    case DoorSense::ST_CLOSING:
      LedManager::setState(LedManager::STATE_DOOR_CLOSING);   // 빨강 호흡
      break;
    case DoorSense::ST_STOPPED:
    default:
      LedManager::setState(LedManager::STATE_DOOR_STOPPED);   // 호박 고정
      break;
  }
}

// =====================================================================
// 콜백: 도어 상태 변화 (DoorSense 태스크에서 호출)
// =====================================================================
static void onDoorStateChange(DoorSense::State prev, DoorSense::State now) {
  // 1) HomeKit 현재 상태 갱신 (STA 모드에서 서비스가 있을 때)
  if (g_door) g_door->syncFromSensor(now);

  // 2) 온보드 LED
  refreshLed();

  LOGI("APP", "Door %s -> %s", DoorSense::stateName(prev), DoorSense::stateName(now));
}

// =====================================================================
// 도어 상태 감지 시작 — WiFi/HomeKit과 독립. 어떤 부팅 모드에서든 호출.
//   [설계 원칙] 상태 감지는 네트워크와 분리되어 항상 동작한다.
//   단, 원격 '제어'는 HomeKit(STA)에서만 가능하다. AP 모드에서도 현장
//   리모컨으로 문을 여닫으면 LED와 내부 상태는 정상 추종한다.
// =====================================================================
static void startDoorSense() {
  DoorSense::begin();
  DoorSense::onChange(onDoorStateChange);

  // 부팅 시점 현재 상태 즉시 반영
  if (g_door) g_door->syncFromSensor(DoorSense::state());
  refreshLed();

  LOGI("BOOT", "Door sensing active (network-independent)");
}

// =====================================================================
// STA 모드 setup — HomeSpan 정상 운영
// =====================================================================
static void setupStation() {
  LOGI("BOOT", "Starting STA mode with HomeSpan");

  // (출력 Fail-Safe 는 setup() 최상단에서 이미 완료)

  // [메시 WiFi 대응] 모든 채널 스캔 + RSSI 정렬로 '가장 강한 AP' 선택.
  //   setScanMethod 만으로는 스캔만 하고 아무 AP나 붙을 수 있다.
  //   setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL) 를 함께 줘야 신호 세기 순으로
  //   정렬해 옆의 강한 AP 를 고른다. (메시에서 멀리 있는 약한 AP 를 무는 문제 해결)
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  homeSpan.setWifiCredentials(
    WifiManager::ssid().c_str(),
    WifiManager::pass().c_str()
  );
  // [메시 로밍] HomeSpan 내장 재스캔. ※ iTime/pTime 단위는 '분'.
  //   enableWiFiRescan(iTime=1, pTime=60, thresh=9)
  //     iTime=1  : 연결 후 1분 뒤 첫 재스캔 (메시 재부팅 후 가까운 AP 살아나면 이동)
  //     pTime=60 : 이후 60분마다 재스캔 (평상시엔 드물게 — 일상 동작 방해 없음)
  //     thresh=9 : 현재 AP보다 9 RSSI 이상 강해야 전환 (핑퐁 방지, 5→9로 상향)
  //   재스캔 시 setSortMethod 정렬로 '가장 강한 AP' 를 고른다. 조건 안 맞으면
  //   현재 연결을 그대로 유지하므로 불필요한 끊김이 없다.
  homeSpan.enableWiFiRescan(1, 60, 9);

  homeSpan.setLogLevel(settings.hsLogLevel());
  homeSpan.setSketchVersion(FW_VERSION);
  homeSpan.setPairingCode(settings.setupCode().c_str());

  homeSpan.begin(HK_CATEGORY, HK_DISPLAY_NAME, HK_DISPLAY_NAME);

  // [Super Mini 안테나 대응] TX 파워 사전 인하 (계승)
  {
    int32_t txp = settings.txPower();
    if (txp != 0) WiFi.setTxPower((wifi_power_t)txp);
  }

  // -------------------------------------------------------------------
  // 액세서리 등록 — 브리지 + GarageDoorOpener
  // -------------------------------------------------------------------

  // --- #1 브리지 (이름 상속용) ---
  new SpanAccessory();
    new Service::AccessoryInformation();
      new Characteristic::Identify();
      new Characteristic::Manufacturer(HK_MANUFACTURER);
      new Characteristic::Model(HK_MODEL);
      new Characteristic::Name(HK_DISPLAY_NAME);
      new Characteristic::SerialNumber(FW_NAME "-BRIDGE");
      new Characteristic::FirmwareRevision(FW_VERSION);

  // --- #2 차고문 ---
  new SpanAccessory();
    new Service::AccessoryInformation();
      new Characteristic::Identify();
      new Characteristic::Manufacturer(HK_MANUFACTURER);
      new Characteristic::Model(HK_MODEL);
      new Characteristic::Name(HK_NAME_DOOR);
      new Characteristic::SerialNumber(FW_NAME "-DOOR");
      new Characteristic::FirmwareRevision(FW_VERSION);
    g_door = new DevGarageDoor();

  // --- #3 환기 스위치 ---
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
  // 도어 감지 시작 — HomeKit 서비스 생성 후 (콜백이 서비스를 참조)
  // -------------------------------------------------------------------
  startDoorSense();

  // CLI / 버튼
  Cli::begin();
  BootButton::begin(false);   // 짧게 누름(수동 토글) 비활성 — 안전상 홈/CLI로만 제어

  // NTP
  TimeProvider::begin();

  LedManager::setState(LedManager::STATE_STA_CONN);
  LOGI("BOOT", "STA setup complete");
}

// =====================================================================
// AP 모드 setup — Captive Portal
// =====================================================================
static void setupAccessPoint() {
  LOGI("BOOT", "Starting AP mode (no WiFi credentials)");

  DoorControl::begin();   // (setup 최상단에서 이미 완료 — 방어적 재확정, 무해)

  if (!WifiManager::startAP()) {
    LOGE("BOOT", "Failed to start AP mode, rebooting in 5s");
    delay(5000);
    ESP.restart();
  }

  CaptivePortal::begin();
  LedManager::setState(LedManager::STATE_AP);
  BootButton::begin(false);

  // 도어 상태 감지는 AP 모드에서도 동작 (현장 리모컨 추종). 원격 제어만 불가.
  startDoorSense();

  // AP 모드에선 HomeSpan 이 없으므로 Serial 을 우리 CLI 입력으로 쓴다.
  Cli::begin();

  LOGI("BOOT", "AP setup complete. Connect to WiFi '%sXXXXXX' and open any URL.",
       AP_SSID_PREFIX);
  Serial.println();
  Serial.println("[AP 모드] 시리얼 CLI 사용 가능 — 'help' 입력. 예: status / door / wifi");
  Serial.println("          (STA 연결되면 시리얼은 HomeSpan 전용으로 전환됩니다)");
}

// =====================================================================
// setup
// =====================================================================
void setup() {
  Serial.begin(115200);

  // ── 최우선: GPIO 안전 상태 확정 ──────────────────────────────────
  //   다른 어떤 초기화보다 먼저, 부팅 직후 곧바로:
  //     - 입력핀 전부 INPUT_PULLUP (부유 구간 제거 → 노이즈 오검출 방지)
  //     - 제어 출력핀 전부 OUTPUT + LOW (릴레이 오동작 방지 Fail-Safe)
  //   homeSpan.begin()/WiFi 연결이 수 초 걸릴 수 있어, 그 전에 핀을 잡는다.
  DoorSense::initPins();     // 입력핀 풀업
  DoorControl::begin();      // 출력핀 OUTPUT + LOW
  GpioScan::begin();         // 미사용 GPIO 스캐너 (숨은 센서 찾기)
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
  Serial.println("  Author : 우혁준 (OZ-Systems)");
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
    Serial.println("[시리얼은 HomeSpan 전용 — s=status, i=info, X=unpair 등]");
    Serial.println("[상태/제어/CLI는 Web Console: http://<디바이스IP>:8080/]");
    Serial.println();
  }
}

// =====================================================================
// STA 첫 연결 타임아웃 — 90초 내 연결 실패 시 AP fallback (재부팅)
//   재부팅해도 도어 상태 감지는 startDoorSense()로 항상 살아난다.
// =====================================================================
#define STA_FIRST_CONNECT_TIMEOUT_MS  90000UL

void loop() {
  Perf::loopTick();
  Watchdog::poll();
  GpioScan::poll();          // 미사용 GPIO 상태 갱신 (모드 무관)

  if (g_mode == WifiManager::MODE_STA) {
    homeSpan.poll();
    Watchdog::heartbeatHomeSpan();

    BootButton::poll();

    // 방해물 센서 주기 폴링 (설정 ON 일 때만 실제 반영).
    //   obstructionDetected()가 ~100ms 블로킹이므로 500ms 간격으로만 부른다.
    {
      static uint32_t s_obstMs = 0;
      if (g_door && (millis() - s_obstMs >= 500)) {
        s_obstMs = millis();
        g_door->pollObstruction();
      }
    }

    // 환기 스위치 상태 동기화 (물리 1/3 위치 ↔ HomeKit 스위치 ON/OFF).
    //   외부 리모컨으로 닫거나 열면 스위치가 스스로 OFF 가 되도록. 가볍게 자주.
    {
      static uint32_t s_ventSyncMs = 0;
      if (g_vent && (millis() - s_ventSyncMs >= 500)) {
        s_ventSyncMs = millis();
        g_vent->syncVent();
      }
    }

    // 하드웨어 페어링 해제 버튼 (원본 UNPARING_PIN 계승)
    //   PIN_UNPAIR 가 LOW(눌림)로 일정 횟수 연속 확인되면 HomeKit 페어링 해제.
    //   원본은 5회 카운트였고, 폴링 주기가 빨라 실수 방지를 위해 주기를 둔다.
    {
      static uint32_t s_unpairLastMs = 0;
      static uint8_t  s_unpairCnt = 0;
      if (millis() - s_unpairLastMs >= 100) {   // 100ms 간격 샘플
        s_unpairLastMs = millis();
        if (digitalRead(PIN_UNPAIR) == LOW) {
          if (++s_unpairCnt >= 20) {            // 100ms × 20 = 2초 유지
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

    // 주기적: LED 갱신 (상태변화 콜백 외 안전망)
    static uint32_t s_lastUiMs = 0;
    if (millis() - s_lastUiMs >= 500) {
      s_lastUiMs = millis();
      refreshLed();
    }

    // WebConsole 폴링 (WiFi 연결 후 시작)
    static bool s_webStarted = false;
    if (s_webStarted) WebConsole::poll();

    // STA 첫 연결 타임아웃 감시 (계승)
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

    // WiFi 연결 상태 변화 (계승)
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
          Watchdog::setWifiMonitorEnabled(true);   // STA 연결됨 → WiFi 감시 ON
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

    // [메시 로밍] HomeSpan 의 enableWiFiRescan(setup 참조)이 담당한다.
    //   연결 후 1분 뒤 첫 재스캔, 이후 60분마다 재스캔하여 현재보다 9 RSSI 이상
    //   강한 AP 가 있으면 자동 전환. setSortMethod 와 결합돼 강한 AP 를 고른다.
    //   (자체 loop 로밍은 이 기능과 중복이라 제거함.)
  } else {
    // AP 모드 — WiFi 설정 대기 중에도 도어 상태 감지는 계속.
    CaptivePortal::poll();
    BootButton::poll();

    // [AP 모드 전용] 시리얼 CLI 처리.
    //   AP 모드엔 HomeSpan 이 없어 Serial 이 놀고 있으므로, 이때만 시리얼로
    //   우리 CLI(status/door/open/close/wifi 등)를 받는다. WiFi 설정 전에도
    //   시리얼로 진단·제어가 가능하다. STA 로 넘어가면 Serial 은 HomeSpan 전용.
    Cli::handleSerial();

    // 온보드 LED: AP 대기색 유지하되 상태 변화 시 도어 색으로 갱신
    static DoorSense::State s_apLedState = DoorSense::ST_UNKNOWN;
    DoorSense::State now = DoorSense::state();
    if (now != s_apLedState) {
      s_apLedState = now;
      refreshLed();
    }

    Watchdog::heartbeatHomeSpan();
  }
}
