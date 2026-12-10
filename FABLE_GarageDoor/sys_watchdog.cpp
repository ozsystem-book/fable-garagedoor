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
// 임계값 상수
// =====================================================================
#define WDT_LED_TIMEOUT_MS         30000UL   // LED 태스크 정지 임계 (30초)
#define WDT_LOOP_TIMEOUT_MS        30000UL   // 메인 loop 정지 임계 (30초)
#define WDT_HOMESPAN_TIMEOUT_MS    60000UL   // HomeSpan 폴 정지 임계 (60초)
#define WDT_WIFI_TIMEOUT_MS        300000UL  // WiFi 끊김 임계 (5분)
#define WDT_WIFI_MAX_RETRIES       5         // WiFi 재연결 시도 횟수

// HW Task Watchdog 타임아웃 (loopTask가 yield 안 하면 발동)
//   기본 5초 → 여유. 특히 EMailSender::send()가 내부에서 메인 loop을 최대
//   ~42초까지 블록할 수 있다(WiFiClientSecure TLS + SMTP 전체 트랜잭션이
//   Core 1 loopTask까지 굶김). 이 정상 대기를 hang으로 오인해 리셋하지 않도록
//   HW 타임아웃을 넉넉히 잡는다. 진짜 hang은 별도 SW 워치독(LED+HomeSpan 동시
//   정지 감지)이 잡으므로 안전망은 유지된다.
#define HW_WDT_TIMEOUT_SEC         60

// 부팅 사유 ring buffer 크기
// (직전 1건만 유지하는 정책으로 변경되어 history 배열은 더 이상 사용 안 함.
//  아래 RTC 메모리 설계 참조)

// =====================================================================
// [부팅 진단을 NVS가 아닌 RTC 메모리에 저장]
// -----------------------------------------------------------------------------
// 기존 설계는 boot count / reboot history / last reason을 NVS에 기록했는데,
// 이것들은 "부팅마다 값이 바뀌는" 고빈도 write라서 flash 마모의 주범이었다.
// 게다가 이 정보들은 영구 보존이 전혀 필요 없다:
//   - "직전 리셋이 왜 일어났나"는 다음 부팅에서 딱 한 번 보고 버리면 됨
//   - boot count도 "이번 전원 인가 이후 몇 번 재부팅했나" 정도면 충분
//
// RTC_NOINIT_ATTR 변수는 다음 특성을 가진다:
//   - deep sleep / 소프트 리셋 / 워치독 / 브라운아웃(전원 유지) → 값 보존
//   - 완전 정전(power-off) → 값 소실 (초기화 안 됨, 쓰레기값)
//   → magic number로 유효성을 판별하면, 정전 후 첫 부팅을 자연스럽게 구별 가능
//     (그 경우 어차피 esp_reset_reason()이 POWER_ON을 주므로 정보 손실 없음)
//
// 결과: 워치독은 이제 NVS를 전혀 쓰지 않는다. 부팅 시 flash write 0.
// =====================================================================
#define RTC_MAGIC_VALID  0xB007CAFE   // RTC 데이터 유효성 판별용 magic ("BOOT CAFE")

// RTC 메모리 - 리셋 간 보존 (정전 시에만 소실)
RTC_NOINIT_ATTR static uint32_t s_rtcMagic;       // == RTC_MAGIC_VALID 면 유효
RTC_NOINIT_ATTR static uint32_t s_rtcBootCount;   // 전원 인가 이후 누적 부팅 수
RTC_NOINIT_ATTR static uint8_t  s_rtcLastReason;  // 직전 재부팅 사유 (Reason)

// =====================================================================
// 내부 상태
// =====================================================================
// volatile - 다른 태스크에서 갱신 가능. 단일 32bit 쓰기는 atomic
static volatile uint32_t s_lastLedHb       = 0;
static volatile uint32_t s_lastLoopHb      = 0;
static volatile uint32_t s_lastHomeSpanHb  = 0;
static volatile uint32_t s_lastWifiOkHb    = 0;
static volatile bool     s_wifiMonEnabled  = false;   // 기본 비활성 (AP 안전). STA에서 켠다.

// 표시용 캐시 (begin()에서 RTC 값을 읽어와 담아둠)
static Watchdog::Reason s_lastBootReason   = Watchdog::REASON_UNKNOWN;
static uint32_t         s_bootCount        = 0;

// 트리거 상태 추적 (반복 로그 방지)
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

// ESP 하드웨어 reset reason → 우리 Reason 매핑
Watchdog::Reason Watchdog::mapEspResetReason() {
  esp_reset_reason_t r = esp_reset_reason();
  switch (r) {
    case ESP_RST_POWERON:  return REASON_POWER_ON;
    case ESP_RST_SW:       return REASON_USER_REBOOT;   // 우리가 ESP.restart() 호출한 경우
    case ESP_RST_PANIC:    return REASON_PANIC;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:      return REASON_HW_WDT;
    case ESP_RST_BROWNOUT: return REASON_BROWNOUT;
    default:               return REASON_UNKNOWN;
  }
}

// =====================================================================
// 재부팅 사유 기록 → RTC 메모리 (NVS write 없음)
// =====================================================================
// 재부팅 직전에 호출되어 "이번에 왜 재부팅하는가"만 RTC에 남긴다.
// boot count 증가는 여기서 하지 않는다 (begin()이 부팅 1회당 정확히 1번 센다).
// 이렇게 역할을 분리해야 requestReboot→begin 경로에서 이중 카운트가 안 생긴다.
void Watchdog::recordReason(Reason r) {
  if (s_rtcMagic != RTC_MAGIC_VALID) {   // 정전 후 첫 진입 방어
    s_rtcMagic     = RTC_MAGIC_VALID;
    s_rtcBootCount = 0;
  }
  s_rtcLastReason = (uint8_t)r;
}

// =====================================================================
// begin - 부팅 직후 호출
// =====================================================================
void Watchdog::begin() {
  // 이전 부팅 정보 로드 + 이번 부팅 카운트 (RTC 메모리)
  //   magic이 유효하면 직전 부팅에서 남긴 값, 아니면 정전 후 첫 부팅.
  //   boot count는 여기서 부팅 1회당 정확히 1번만 증가시킨다.
  if (s_rtcMagic == RTC_MAGIC_VALID) {
    s_lastBootReason = (Reason)s_rtcLastReason;   // 직전 재부팅 사유 복원
    s_rtcBootCount++;                             // 이번 부팅 카운트
  } else {
    // RTC 무효 = 완전 정전 후 첫 부팅
    s_rtcMagic       = RTC_MAGIC_VALID;
    s_rtcBootCount   = 1;                          // 이번이 1번째 부팅
    s_lastBootReason = REASON_UNKNOWN;
  }
  s_bootCount = s_rtcBootCount;

  // ESP HW reset reason - 이게 우선 정보
  Reason hwReason = mapEspResetReason();

  // 우리가 명시적으로 기록한 사유가 USER_REBOOT 류가 아니라면 HW reason 우선
  // (예: 우리가 SW_WDT_HANG 기록 후 ESP.restart() → ESP는 ESP_RST_SW로 보고)
  Reason finalReason = s_lastBootReason;
  if (hwReason == REASON_PANIC || hwReason == REASON_HW_WDT ||
      hwReason == REASON_BROWNOUT) {
    // HW가 강제로 리셋한 경우 - 우리 SW 기록보다 신뢰
    finalReason = hwReason;
  } else if (s_lastBootReason == REASON_UNKNOWN) {
    finalReason = hwReason;
  }

  // 확정된 이번 부팅 사유를 RTC에 반영 (다음 부팅이 이 값을 읽음)
  //   recordReason은 카운트를 건드리지 않고 사유만 남기므로 이중 카운트 없음
  recordReason(finalReason);
  s_lastBootReason = finalReason;

  // 시리얼에 부팅 정보 출력
  LOGI("WDT", "Boot #%u, last reason: %s",
       (unsigned)s_bootCount, reasonName(finalReason));

  // HW Task Watchdog 활성화 (Arduino-ESP32 v3.x)
  //   코어 3.x 는 부팅 시 TWDT 를 자동 초기화한다. 따라서 esp_task_wdt_init()
  //   을 먼저 부르면 ESP_ERR_INVALID_STATE 와 함께 IDF 가 빨간 'E ... TWDT
  //   already initialized' 로그를 뱉는다(기능엔 무해하나 오해 유발).
  //   → init 을 건너뛰고 바로 reconfigure 로 타임아웃만 설정한다.
  //     혹시 자동 초기화가 비활성인 빌드(CONFIG_ESP_TASK_WDT_INIT=n)를 대비해,
  //     reconfigure 가 실패하면 그때만 init 을 시도한다.
  esp_task_wdt_config_t cfg = {
    .timeout_ms = HW_WDT_TIMEOUT_SEC * 1000,
    .idle_core_mask = 0,
    .trigger_panic = true
  };
  esp_err_t err = esp_task_wdt_reconfigure(&cfg);
  if (err == ESP_ERR_INVALID_STATE) {
    // 아직 초기화 안 된 빌드 — 이때만 init.
    esp_task_wdt_init(&cfg);
  }
  // 현재 태스크(loopTask) 등록
  esp_task_wdt_add(NULL);

  LOGI("WDT", "HW watchdog: %us timeout, SW watchdog: LED=%us LOOP=%us HAP=%us WIFI=%us",
       HW_WDT_TIMEOUT_SEC,
       (unsigned)(WDT_LED_TIMEOUT_MS / 1000),
       (unsigned)(WDT_LOOP_TIMEOUT_MS / 1000),
       (unsigned)(WDT_HOMESPAN_TIMEOUT_MS / 1000),
       (unsigned)(WDT_WIFI_TIMEOUT_MS / 1000));

  // 초기 heartbeat
  uint32_t now = millis();
  s_lastLedHb = now;
  s_lastLoopHb = now;
  s_lastHomeSpanHb = now;
  s_lastWifiOkHb = now;
}

// =====================================================================
// heartbeat - 각 모듈에서 호출
// =====================================================================
void Watchdog::heartbeatLed()       { s_lastLedHb = millis(); }
void Watchdog::heartbeatLoop()      { s_lastLoopHb = millis(); }
void Watchdog::heartbeatHomeSpan()  { s_lastHomeSpanHb = millis(); }
void Watchdog::heartbeatWifiOk()    { s_lastWifiOkHb = millis(); s_wifiRetries = 0; }

void Watchdog::setWifiMonitorEnabled(bool en) {
  s_wifiMonEnabled = en;
  if (en) {
    // 켜는 순간 하트비트를 현재로 리셋해, 켜자마자 '오래 끊김'으로 오판하지 않게.
    s_lastWifiOkHb = millis();
    s_wifiRetries = 0;
    s_wifiWarned = false;
  }
}

// =====================================================================
// poll - 매 메인 loop()에서 호출
// =====================================================================
void Watchdog::poll() {
  // HW 와치독 키킹 - loopTask가 살아있다는 신호
  esp_task_wdt_reset();

  // 이번 호출 자체가 loop heartbeat
  s_lastLoopHb = millis();

  uint32_t now = millis();

  // === 1) LED + Loop 동시 hang 체크 (시스템 전반 hang) ===
  // (Loop는 방금 갱신했으니 항상 OK. 의미 있는 건 LED + HomeSpan 조합)
  bool ledHang      = (now - s_lastLedHb)      > WDT_LED_TIMEOUT_MS;
  bool homeSpanHang = (now - s_lastHomeSpanHb) > WDT_HOMESPAN_TIMEOUT_MS;

  if (ledHang && homeSpanHang) {
    // 둘 다 멈춤 → 진짜 hang. 즉시 재부팅
    LOGE("WDT", "HANG DETECTED: LED stale=%lums HAP stale=%lums - REBOOTING",
         (unsigned long)(now - s_lastLedHb),
         (unsigned long)(now - s_lastHomeSpanHb));
    Serial.flush();
    delay(100);
    requestReboot(REASON_SW_WDT_HANG);
    return;
  }

  // === 2) 단일 지표 hang - 경고만, 재부팅 X ===
  // (한 번만 경고하고 회복 시 재무장)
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

  // === 3) WiFi 끊김 추적 ===
  //
  // [스로틀링 이유]
  //   Watchdog::poll() 은 loop() 마다 불린다 = 초당 수백~수천 회.
  //   WiFi.status() 는 WiFi 드라이버 상태를 조회하므로 이 빈도로 때리면
  //   WiFi 스택에 불필요한 압력을 준다. 이 블록의 타임아웃은 분 단위이므로
  //   500ms 해상도로 충분하다.
  static uint32_t s_wifiChkMs = 0;
  if (now - s_wifiChkMs < 500) return;
  s_wifiChkMs = now;

  // AP 모드 등에서 WiFi 감시가 비활성이면 여기서 종료.
  //   (STA 자격증명이 없어 AP 로 뜬 상태를 '장애'로 오판해 재부팅하는 것을 방지)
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
      // 모든 재시도 실패 → 마지막 수단으로 재부팅
      LOGE("WDT", "WiFi failed after %u retries - REBOOTING", s_wifiRetries);
      Serial.flush();
      delay(100);
      requestReboot(REASON_WIFI_FAIL);
      return;
    }

    // 일정 간격으로 재연결 시도 (30초 간격)
    if (now - s_wifiLastRetryMs > 30000) {
      s_wifiLastRetryMs = now;
      s_wifiRetries++;
      LOGI("WDT", "WiFi reconnect attempt %u/%u", s_wifiRetries, WDT_WIFI_MAX_RETRIES);
      WiFi.disconnect();
      delay(100);
      WiFi.reconnect();
    }
  } else if (wifiDownMs > 30000 && !s_wifiWarned) {
    // 30초 이상 끊김 - 경고만
    s_wifiWarned = true;
    LOGI("WDT", "WiFi disconnected for %us, monitoring",
         (unsigned)(wifiDownMs / 1000));
  }
}

// =====================================================================
// 명시적 재부팅
// =====================================================================
//
// 이 함수는 펌웨어의 모든 명시적 재부팅 경로의 마지막 안전망이다.
// recordReason()으로 사유를 RTC 메모리에 남긴 뒤 ESP.restart()를 호출한다.
//
// [recordReason은 이제 NVS를 쓰지 않는다]
//   부팅 사유/카운트는 RTC_NOINIT 메모리에 저장되므로 flash write가 없고,
//   따라서 recordReason() 자체를 위한 flush 대기는 불필요하다.
//
// [그럼에도 대기가 필요한 이유 — 호출자의 NVS write 보호]
//   이 함수를 부르는 경로 중 일부(factory reset, WiFi 자격증명 저장 등)는
//   직전에 CFG namespace에 NVS write를 수행한다. ESP32 NVS는 4KB 페이지
//   append-only 구조라, Preferences::end() 이후에도 page rotation 같은
//   비동기 작업이 이어질 수 있다. 여기서 곧바로 ESP.restart()를 부르면
//   partial write로 자격증명 페이지가 깨질 수 있고, 최악의 경우 인접한
//   PHY/RF calibration 영역까지 영향받아 다음 부팅 시 RF가 죽을 수 있다.
//
//   [NVS write 후 reboot 안전 가이드라인]
//     단일 put()                    → 200~500ms
//     여러 put() 연속               → 각 사이 100~200ms, 마지막 500~800ms
//     clear() 호출 (페이지 전체 삭제) → 500~1000ms (rotation 유발)
//     HomeSpan 'X' 명령 (대규모)    → 1000~1500ms
//
//   1500ms = 위 가이드라인의 최대값. 어떤 호출 경로에서 와도 안전한 마진.
//   호출자가 자신의 NVS 작업 직후 두는 delay와 합쳐지므로, factory reset
//   같은 무거운 흐름에선 총 3~4초 대기가 보장된다.
//   어차피 재부팅 흐름이라 사용자 경험에 영향 없음.
//
//   부록 H "NVS flush 가이드라인" 참고
void Watchdog::requestReboot(Reason r) {
  recordReason(r);   // RTC 메모리 기록 (flash write 없음)
  LOGI("WDT", "Rebooting: reason=%s (NVS flush wait for caller writes)", reasonName(r));
  Serial.flush();
  // 호출자가 직전에 수행한 NVS write의 비동기 완료 대기 (partial write 방지)
  // 1500ms는 거대한 NVS clear 직후에도 안전한 마진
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
// 진단 출력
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

// 직전 재부팅 사유 1건만 출력 (RTC 메모리 기반, NVS 접근 없음)
//   기존엔 5건 ring buffer를 NVS에 유지했으나, 실제로 필요한 건 "직전에 왜
//   재부팅됐나" 뿐이므로 RTC 값 하나로 충분하다. flash 접근이 사라졌다.
void Watchdog::printHistory(Print& out) {
  if (s_rtcMagic == RTC_MAGIC_VALID) {
    out.printf("Last reboot: %s (boot #%u since power-on)\r\n",
               reasonName(s_lastBootReason), (unsigned)s_bootCount);
  } else {
    out.println("Last reboot: (none - fresh power-on)");
  }
}
