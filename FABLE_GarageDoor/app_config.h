// =============================================================================
// app_config.h
//   FABLE GarageDoor 펌웨어 전역 설정
//   - 핀맵, 도어 타이밍 기본값, NVS 키 네임스페이스
//   - 런타임 변경 가능한 값은 Settings 클래스에서 NVS로 영속화 (app_config.cpp)
//   - 빌드타임 고정값은 #define
//
//   [프로젝트]
//     Apple HomeKit 차고문 개폐 컨트롤러. 릴레이 펄스로 문을 열고/닫고/정지하며,
//     위치센서(top/mid/bot) + 모터방향센서(fwd/rvs)로 문의 실제 상태를 추종해
//     HomeKit GarageDoorOpener 프로파일(CurrentDoorState/TargetDoorState/
//     ObstructionDetected)에 노출한다.
//
//   [ParkGuard 프레임워크로부터의 변경]
//     감지 백엔드   XKC-KL800 / 거리 / UART2   →  위치·모터 센서 / GPIO 직독
//     출력          STOP 사인 3색 LED          →  릴레이 펄스(열기/닫기/정지)
//     HomeKit       Contact+Event+Humidity     →  GarageDoorOpener (단일 서비스)
//     상태          FAR / NEAR / STOP          →  OPEN/CLOSED/OPENING/CLOSING/STOPPED
//
//   [계승(ESPHap 원본 EspHap_GarageDoor)]
//     릴레이/전용핀 제어 시퀀스, 위치·모터 센서 판정 로직, 채터링 방지.
//     프레임워크만 ESPHap → HomeSpan 으로 이관.
// =============================================================================
#pragma once

#include <Arduino.h>

// =====================================================================
// 펌웨어 메타
// =====================================================================
#define FW_NAME        "GarageDoor"
#define FW_VERSION     "1.0.0"
#define FW_BUILD_DATE  __DATE__ " " __TIME__

// =====================================================================
// ★ 보드 선택 ★  — 사용하는 보드에 맞춰 하나만 1 로 둔다.
//   보드마다 온보드 WS2812 RGB LED 의 핀 번호와 색 순서가 다르다.
//     BOARD_DEVKITC   : ESP32-S3-DevKitC   LED=GPIO48, 색순서 GRB
//     BOARD_LOLIN_S3  : LOLIN S3 / S3 Pro  LED=GPIO38, 색순서 GRB(*)
//   (*) LOLIN 색순서는 실기 확인 후 필요시 LED_COLOR_ORDER 를 조정.
// =====================================================================
#define BOARD_DEVKITC   1    // ← 현재 개발 보드 (ESP32-S3-DevKitC)
#define BOARD_LOLIN_S3  0    // ← 최종 타겟 (LOLIN S3 Pro)

#if (BOARD_DEVKITC + BOARD_LOLIN_S3) != 1
  #error "app_config.h: BOARD_DEVKITC / BOARD_LOLIN_S3 중 정확히 하나만 1 이어야 합니다."
#endif

#if BOARD_DEVKITC
  #define STATUS_LED_GPIO    48          // DevKitC 온보드 RGB LED
  #define LED_COLOR_ORDER    NEO_GRB     // DevKitC 색 순서
  #define BOARD_NAME         "ESP32-S3-DevKitC"
#elif BOARD_LOLIN_S3
  #define STATUS_LED_GPIO    38          // LOLIN S3 Pro 온보드 RGB LED
  #define LED_COLOR_ORDER    NEO_GRB     // 실기 확인 후 필요시 조정
  #define BOARD_NAME         "LOLIN S3 Pro"
#endif

// =====================================================================
// HomeKit 액세서리 정보
// =====================================================================
#define HK_DISPLAY_NAME    "GarageDoor"         // mDNS 호스트 (ASCII only)
#define HK_NAME_DOOR       "GarageDoor"         // 홈 앱 표시 이름 (GarageDoorOpener)
#define HK_MANUFACTURER    "OZ-Systems"
#define HK_MODEL           "ESP32S3-GarageDoor-v1"
#define HK_CATEGORY        Category::GarageDoorOpeners   // 홈 앱 표시 카테고리

// HomeKit Setup Code (8자리 숫자, 하이픈 없음)
//   단순 패턴(반복/순차)은 HomeSpan이 거부하므로 실설치 시 CLI로 변경 권장
#define HK_DEFAULT_SETUP_CODE  "46637726"

// =====================================================================
// GPIO 핀맵 (ESP32-S3) — 원본 EspHap_GarageDoor config.h 계승
// =====================================================================
//
// [제어 출력]
//   RELAY_PIN      : 공용 트리거 릴레이. 전용핀과 함께 200ms 펄스.
//   OPEN_DEDICATE  : 열기 전용 라인 (Active-HIGH 펄스)
//   CLOSE_DEDICATE : 닫기 전용 라인 (Active-HIGH 펄스)
//   정지(STOP)는 OPEN_DEDICATE 를 한 번 눌러 처리(원본 click_stop_door 계승).
#define PIN_RELAY          15   // 공용 릴레이 트리거 (Active-HIGH)
#define PIN_OPEN_DEDICATE  8    // 열기 전용 (Active-HIGH)
#define PIN_CLOSE_DEDICATE 18   // 닫기 전용 (Active-HIGH)

// [도어 위치 센서] — 문틀 상/중/하 근접/리밋 (INPUT_PULLUP, LOW=감지)
#define PIN_DOOR_TOP       9    // 상단 위치 센서
#define PIN_DOOR_MID       10   // 중단 위치 센서
#define PIN_DOOR_BOT       11   // 하단 위치 센서

// [모터 방향 센서] — 모터 구동 방향 신호 (INPUT_PULLUP, LOW=구동중)
#define PIN_MOTOR_FWD      12   // 정방향(닫힘) 구동 감지
#define PIN_MOTOR_RVS      13   // 역방향(열림) 구동 감지

// [운영 모드 선택] — 원본 OPMODE 계승
//   원본은 이 핀으로 감지 방식을 런타임 전환했다:
//     HIGH(개방/기본) = 위치센서+모터센서 방식 (본 펌웨어가 채택)
//     LOW             = OPEN/CLOSE_SENSOR 출력 방식 (미채택)
//   본 펌웨어는 위치+모터 방식만 지원하므로 INPUT_PULLUP 으로 잡아 HIGH 를
//   보장하고, LOW 로 눌린 경우 로그 경고만 남긴다(동작은 위치+모터 유지).
#define PIN_OPMODE         7    // INPUT_PULLUP, HIGH=위치+모터 모드

// [HomeKit 페어링 해제 버튼] — 원본 UNPARING_PIN 계승
//   길게 누르면 HomeSpan 페어링/자격증명 초기화. (INPUT_PULLUP, LOW=눌림)
#define PIN_UNPAIR         6

// [방해물 감지 센서] — GPIO42 (INPUT_PULLUP, LOW=방해물 감지)
//   물리 센서 입력. 평소 HIGH, 물체 감지 시 LOW.
//   HomeKit ObstructionDetected 연동은 설정(obst_enabled)이 ON 일 때만 적용.
//   기본은 OFF(미적용) — 기존처럼 방해물 없음(0)으로 보고.
#define PIN_OBSTRUCTION    42

// [예약 — 원본 OPEN/CLOSE_SENSOR_PIN]
//   원본의 OPMODE=LOW 감지 방식 전용 핀. 본 펌웨어(위치+모터 방식)에서는
//   사용하지 않는다. 다른 용도로 재배치하기 전까지 점유하지 않도록 예약만 한다.
#define PIN_RSVD_OPEN_SNS  16   // (미사용 — 원본 OPEN_SENSOR_PIN)
#define PIN_RSVD_CLOSE_SNS 17   // (미사용 — 원본 CLOSE_SENSOR_PIN)

// [온보드 상태 LED / 버튼]
//   LED 핀(STATUS_LED_GPIO)과 색순서(LED_COLOR_ORDER)는 파일 상단의
//   ★보드 선택★ 블록에서 보드에 맞춰 자동 결정된다.
//     DevKitC=GPIO48, LOLIN S3 Pro=GPIO38.
//   과거 LED_BUILTIN/RGB_BUILTIN 매크로에 의존했다가 보드마다 값이 달라
//   LED 가 안 켜지던 문제가 있어, 보드별 명시 고정 방식으로 바꿨다.
#define PIN_STATUS_LED     STATUS_LED_GPIO
#define PIN_BOOT_BTN       0    // BOOT 버튼 - 멀티펑션

// [사용 금지]
//   GPIO19/20  내장 USB D-/D+
//   GPIO26~32  내장 SPI 플래시
//   GPIO33~37  N16R8 의 OPI PSRAM 이 점유
//   GPIO43/44  UART0 (시리얼 콘솔)
//   GPIO3/45/46 스트래핑 핀

// =====================================================================
// 도어 제어 파라미터
// =====================================================================
//
// [센서 극성]
//   위치센서: INPUT_PULLUP, 감지 시 LOW.
//     top/mid/bot 가 모두 특정 조합일 때 완전 개방/폐쇄를 확정한다.
//   모터센서: INPUT_PULLUP, 구동 중 LOW (H→L 구동 시작, L→H 정지).
// 모터 방향 센서 구동중 레벨 (원본 계승: 구동 중 = LOW)
//   ⚠️ 위치센서(top/mid/bot)는 이 매크로를 쓰지 않는다. 위치센서는
//      classifyStopped()에서 직접 LOW/HIGH 로 판정한다:
//        3개 모두 LOW = 완전 개방, 3개 모두 HIGH = 완전 폐쇄.
#define DOOR_SENSOR_ACTIVE   LOW      // 모터센서 구동중 레벨

// [릴레이 펄스]
#define RELAY_PULSE_MS       200      // 트리거 펄스 폭 (원본 계승)

// [환기 모드]
//   문을 1/3(bottom 센서)까지만 열고 멈추는 모드. 웹 콘솔에서 수동 실행.
//   OPEN 펄스 후 bottom LOW 를 폴링으로 감시하다가, 감지 즉시 CLOSE 펄스로
//   정지시킨다(이동 중 반대버튼=정지). 아래는 감시 타임아웃/폴 간격.
#define VENT_POLL_MS         20       // bottom 센서 감시 폴 간격
#define VENT_TIMEOUT_MS      15000    // 이 시간 내 1/3 도달 못하면 포기(로그만)
#define VENT_SETTLE_MS       600      // CLOSE 펄스 후 최종 상태 확정 대기

// ---------------------------------------------------------------------
// [채터링 방지 — 상시 안정화 읽기]  (노이즈 많은 환경 대응)
//   위치센서와 모터센서 모두, 엣지 순간만이 아니라 "매 판정마다" N회 연속
//   동일 값이어야 확정한다. 값이 흔들리면 카운터를 리셋하고 재시도하므로,
//   유지시간 미만의 스파이크(접점 바운싱, 모터 정지 시 역기전력 등)는
//   자동으로 걸러진다.
//
//   유지시간 = STABLE_SAMPLES × STABLE_INTERVAL
//     위치센서 : 40 × 5ms = 200ms
//     모터센서 : 20 × 10ms = 200ms  (엣지 검출 겸용, 폴 주기와 정합)
// ---------------------------------------------------------------------

// 위치 센서 (top/mid/bot) — 200ms 안정화
#define POS_STABLE_SAMPLES   40       // 40 × 5ms = 200ms 유지 확인
#define POS_STABLE_INTERVAL  5        // 샘플 간격 (ms)

// 모터 방향 센서 (fwd/rvs) — 200ms 안정화 (상시 방식)
//   정지 시점 역방향 전류 스파이크가 200ms 미만이면 무시된다.
#define MOTOR_STABLE_SAMPLES 20       // 20 × 10ms = 200ms 유지 확인
#define MOTOR_STABLE_INTERVAL 10      // 샘플 간격 (ms)

// [정지 직후 반대방향 마스킹]
//   한쪽 모터가 정지(ACTIVE→INACTIVE)한 직후 이 시간 동안은 반대방향
//   센서의 새 ACTIVE 를 무시한다. 정지 순간 유도되는 역전류가 반대 채널을
//   순간 트리거해 "즉시 반대방향 구동"으로 오인하는 것을 막는다.
#define MOTOR_REVERSE_MASK_MS  400    // 정지 후 반대방향 무시 구간

// [도어 이동 타임아웃 — 참고/진단용]
//   물리 센서로 완결을 판정하므로 필수는 아니나, 이동이 이 시간을 넘기면
//   경고 로그를 남긴다. (원본 DOOR_OPEN/CLOSE_MAX_WAIT_SEC 계승)
#define DOOR_OPEN_MAX_WAIT_SEC   20
#define DOOR_CLOSE_MAX_WAIT_SEC  26

// [센서 태스크 폴링]
#define DOOR_POLL_MS         10       // 모터/위치 센서 폴링 간격

// [방해물(Obstruction) 감지]
//   GPIO42 에 물리 센서(LOW=감지)를 연결. HomeKit ObstructionDetected 연동은
//   런타임 설정 obst_enabled 로 켜고 끈다. 기본 OFF(항상 0 보고).
//   설정 ON 이면 42번 핀을 디바운스해서 감지 시 ObstructionDetected=1 보고.
#define OBST_SENSOR_ACTIVE   LOW       // 감지 레벨 (LOW=방해물 있음)
#define OBST_STABLE_SAMPLES  10        // 10 × 10ms = 100ms 안정화
#define OBST_STABLE_INTERVAL 10        // 샘플 간격 (ms)
#define OBST_DEFAULT_ENABLED false     // 기본값: HomeKit 연동 OFF

// =====================================================================
// 버튼 타이밍 (계승)
// =====================================================================
#define BTN_DEBOUNCE_MS      50
#define BTN_LONG_PRESS_MS    5000     // 5초 = WiFi 자격증명 초기화
#define BTN_FACTORY_PRESS_MS 10000    // 10초 = 공장 초기화

// =====================================================================
// 시간대 / 로그 (계승)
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
// 트리거 출처 (로그 포맷)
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
// NVS 키
// =====================================================================
//   이전 프로젝트와 NVS 네임스페이스를 분리('gd_cfg')해 구 설정값이
//   오독되지 않게 한다.
#define NVS_NS_CFG   "gd_cfg"

// 시스템 공통 (계승)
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

// 메일 (계승)
#define NVS_KEY_MAIL_ENABLED   "mail_en"
#define NVS_KEY_MAIL_FROM      "mail_from"
#define NVS_KEY_MAIL_PASS      "mail_pass"
#define NVS_KEY_MAIL_TO        "mail_to"
#define NVS_KEY_MAIL_EVT_MASK  "mail_evt_msk"

// =====================================================================
// LED / AP (계승)
// =====================================================================
#define DEFAULT_LED_BRIGHTNESS  80

// =====================================================================
// WiFi TX 파워 / 채널 (Super Mini 안테나 이슈 대응) — 계승
// =====================================================================
#define DEFAULT_TX_POWER     0      // 0 = 칩 기본(최대 파워) 유지. Super Mini 등
                                    // 안테나 약한 보드에서 반사전력이 문제면 44(11dBm)
                                    // 등으로 낮춘다. DevKitC 등 정상 보드는 0 권장.

// [WiFi 로밍 — 메시 환경]
//   로밍은 HomeSpan 의 enableWiFiRescan(FABLE_GarageDoor.ino setup) 이 담당한다.
//   초기 연결 시 강한 AP 선택은 setupStation 의 setScanMethod+setSortMethod 가,
//   연결 후 주기적 재스캔/전환은 enableWiFiRescan(1,60,9) 가 처리한다.
//   (예전의 자체 loop 로밍 상수 ROAM_* 는 중복이라 제거됨.)
#define DEFAULT_AP_CHANNEL   1      // 1~13 (권장 1/6/11)

#define AP_SSID_PREFIX       "GarageDoor-"      // 뒤에 MAC 6자리 자동 추가
#define AP_PASSWORD          ""                 // 빈 문자열 = 오픈 AP
#define AP_IP_ADDR           "192.168.4.1"
#define AP_TIMEOUT_MS        (10UL * 60UL * 1000UL)  // 10분 무활동 시 재부팅

// =====================================================================
// Settings 클래스 - NVS 영속 설정값 관리 (시스템 공통만)
//   도어 타이밍/센서 파라미터는 빌드타임 #define 로 고정한다(원본과 동일).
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

  // setters (변경 감지 write)
  bool setGmtOffsetSec(int32_t v);
  bool setLogLevel(uint8_t v);
  bool setHsLogLevel(uint8_t v);
  bool setLedBrightness(uint8_t v);
  bool setObstEnabled(bool v);
  bool setTxPower(int32_t v);        // wifi_power_t 정수값 (유효값으로 스냅)
  bool setApChannel(uint8_t v);      // 1~13 (재부팅 후 적용)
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
