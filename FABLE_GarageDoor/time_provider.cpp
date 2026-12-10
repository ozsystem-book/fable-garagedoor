// =============================================================================
// time_provider.cpp — NTP 동기화 + 시간 포맷
// =============================================================================
#include "time_provider.h"
#include "app_config.h"
#include "app_log.h"
#include <WiFi.h>
#include <time.h>
#include <esp_sntp.h>          // sntp_set_sync_interval 등

// =====================================================================
// 상수
// =====================================================================
// 주 NTP 서버 + 보조 (한국 NTP 서버 우선)
//   주의: Arduino 번들 lwIP은 NTP 서버를 1개만 사용하고 2·3번째는 무시한다.
//   따라서 SERVER_1이 실질적으로 유일한 서버다 (SERVER_2는 문서상 fallback).
#define NTP_SERVER_1   "kr.pool.ntp.org"
#define NTP_SERVER_2   "time.google.com"

// 표준시 오프셋은 Settings(gmtOffsetSec)에서 읽는다. 아래 헬퍼가 POSIX TZ
// 문자열을 offset으로부터 동적으로 생성한다 (예: +9h → "UTC-9", +5:30 → "UTC-5:30").
//   POSIX TZ는 부호가 반대다: UTC+9는 "UTC-9"로 쓴다 (로컬=UTC-오프셋 관점).

// SNTP 자동 polling 간격 (24시간)
//   ESP-IDF의 lwIP SNTP 클라이언트는 configTime() 호출 시 백그라운드 polling을
//   자동으로 시작한다. 기본값은 빌드마다 다르지만 보통 1시간 또는 더 짧음
//   (Arduino-ESP32 일부 빌드에서 8분 관찰).
//
//   본 프로젝트는 가정용 IoT 디바이스이므로 굳이 자주 동기화할 필요 없다.
//   24시간 주기면 일반적인 RTC drift(일 단위 수 초)를 보정하기에 충분하고,
//   공용 NTP 서버에 부담도 덜 준다.
//
//   sntp_set_sync_interval()은 RFC 4330 최소값 15초로 제한.
//   24시간 = 86400000 ms. uint32_t 범위 내(최대 약 49일).
#define SYNC_INTERVAL_MS  (24UL * 60UL * 60UL * 1000UL)

// 첫 동기화 재시도 정책
//   - 5초 간격으로 6회 재시도 = 총 30초
//   - 모두 실패 시 esp_sntp_stop()으로 ESP-IDF 자동 polling 중단 (고집 안 부림)
//   - 그 후 RETRY_AFTER_FAIL_MS(6시간) 후 재시도
//
//   "고집 부리지 않는" 정책 — WiFi는 살아있는데 NTP 서버만 막힌 환경에서
//   ESP-IDF 기본 동작(30초~1분 간격 무한 polling)을 회피.
#define INITIAL_RETRY_INTERVAL_MS   5000UL              // 5초
#define INITIAL_RETRY_COUNT         6                    // 총 6회 = 30초
#define RETRY_AFTER_FAIL_MS         (6UL * 60UL * 60UL * 1000UL)  // 6시간

// =====================================================================
// 내부 상태
// =====================================================================
static bool     s_synced = false;
static uint32_t s_lastSyncMs = 0;       // 마지막 NTP 응답 수신 시점 (millis)

// 동기화 task — 첫 시도 + 실패 시 6시간 후 재시도 루프
static TaskHandle_t s_taskHandle = nullptr;

// =====================================================================
// offset(초) → POSIX TZ 문자열 생성 (각괄호 형식)
// -----------------------------------------------------------------------------
// [왜 각괄호 형식인가]
//   "UTC-9" 같은 단순 형식은 ESP32 newlib에서 제대로 파싱되지 않는 경우가 있다.
//   존 이름 "UTC" 뒤의 부호·숫자가 이름의 연장인지 offset인지 파서가 혼동하여,
//   offset이 0으로 처리되고 시각이 UTC로 남는 버그가 실측되었다.
//
//   POSIX.1-2001 확장인 각괄호 형식 <name>offset 은 이름 경계를 명확히 하여
//   이 문제를 없앤다. 예: 한국(+9) → "<+09>-9", 인도(+5:30) → "<+0530>-5:30".
//
// [부호 규약 — 두 부호가 반대]
//   - 각괄호 안 표시 이름: 직관적 부호 (동쪽 = +). 사람이 읽기 좋게.
//   - 각괄호 뒤 offset 필드: POSIX 규약 (동쪽 = -). "로컬+offset=UTC" 정의.
//   즉 한국은 이름 "+09", offset "-9" 로 부호가 서로 반대다.
// =====================================================================
static void buildPosixTz(int32_t offsetSec, char* out, size_t n) {
  // 표시 이름 (직관적 부호)
  char nSign = (offsetSec < 0) ? '-' : '+';
  int32_t na = (offsetSec < 0) ? -offsetSec : offsetSec;
  int nHH = na / 3600, nMM = (na % 3600) / 60;

  // offset 필드 (POSIX 반전 부호)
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

// TZ 문자열을 setenv+tzset으로 즉시 적용 (이미 SNTP가 돌고 있을 때 사용)
static void applyPosixTz(int32_t offsetSec) {
  char tz[24];
  buildPosixTz(offsetSec, tz, sizeof(tz));
  setenv("TZ", tz, 1);
  tzset();
  LOGI("TIME", "Timezone applied: offset=%lds TZ=%s", (long)offsetSec, tz);
}

void TimeProvider::applyTimezone() {
  // TZ 환경변수를 갱신 (configTzTime/localtime 계열이 쓰는 값).
  //   참고: 로그/시각 표시(formatTimestamp)는 TZ에 의존하지 않고 offset을
  //   직접 더해 계산하므로, 웹에서 offset을 바꾸면 이 호출 없이도 다음 로그부터
  //   자동 반영된다. 그래도 TZ 환경변수 일관성을 위해 함께 갱신해 둔다.
  applyPosixTz(settings.gmtOffsetSec());
}

// =====================================================================
// SNTP 동기화 콜백
//   ESP-IDF SNTP가 NTP 응답을 받을 때마다 호출.
//   첫 호출 + 24시간마다 자동 호출됨.
// =====================================================================
static void onSntpSync(struct timeval* tv) {
  bool firstSync = !s_synced;
  s_synced = true;
  s_lastSyncMs = millis();

  // TZ에 의존하지 않고 UTC epoch + offset으로 로컬 시각 계산 (formatTimestamp와 동일 원리).
  //   ESP-IDF SNTP 재동기화가 TZ 환경변수를 잃어도 항상 올바른 로컬 시각을 찍는다.
  time_t localSec = tv->tv_sec + settings.gmtOffsetSec();
  struct tm timeinfo;
  gmtime_r(&localSec, &timeinfo);

  // 첫 동기화는 INFO, 이후 주기적 재동기화(24h)는 DEBUG로 낮춰 로그 스팸 방지.
  //   ESP-IDF SNTP가 초기 동기화 시 콜백을 연속 여러 번 호출하는 경우가 있어
  //   firstSync 구분 없이 매번 INFO로 찍으면 동일 시각 로그가 중복 출력된다.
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
// 한 번의 SNTP 시작 + 30초 동안 응답 대기
//
// 반환:
//   true  - 동기화 성공 (s_synced = true)
//   false - 30초 내 응답 없음. 호출자가 esp_sntp_stop() 후 재시도 결정
//
// SNTP는 한 번 init 후 같은 설정 유지. 재시도 시엔 esp_sntp_stop() 호출 후
// 다시 시작하지 말고 그냥 대기만 더 하면 됨 (ESP-IDF가 백그라운드 polling).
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
// 동기화 task — 첫 시도 + 실패 시 6시간 대기 후 재시도 루프
// =====================================================================
static void syncTask(void* arg) {
  // 첫 동기화 — WiFi 연결될 때까지 대기
  for (;;) {
    if (WiFi.status() == WL_CONNECTED) break;
    vTaskDelay(pdMS_TO_TICKS(1000));
  }

  // SNTP 동기화 콜백 등록 (configTime 전에 등록해야 첫 응답도 받음)
  sntp_set_time_sync_notification_cb(onSntpSync);

  // 동기화 간격 설정 (24시간) — configTime이 sntp_init을 호출할 때 적용됨
  sntp_set_sync_interval(SYNC_INTERVAL_MS);

  // 영구 루프 — 동기화 시도 + 실패 시 6시간 대기 후 재시도
  for (;;) {
    LOGI("TIME", "Starting NTP sync (server=%s, retry=%us×%u)",
         NTP_SERVER_1,
         (unsigned)(INITIAL_RETRY_INTERVAL_MS / 1000),
         (unsigned)INITIAL_RETRY_COUNT);

    // (1) 타임존을 먼저 명시적으로 설정 (offset 기반 동적 생성 - 유지)
    char tz[24];
    buildPosixTz(settings.gmtOffsetSec(), tz, sizeof(tz));
    LOGI("TIME", "SNTP init: TZ=%s server=%s", tz, NTP_SERVER_1);

    // (2) SNTP 시작 — 이전 검증된 방식과 동일한 검증된 방식.
    //   configTime()이 내부적으로 sntp_init()을 호출해 자동 polling을 시작한다.
    //   저수준 esp_sntp_* 직접 제어는 재동기화 콜백이 폭주하는 문제가 있어
    //   Arduino 표준 래퍼 configTime으로 되돌린다(검증됨).
    configTime(0, 0, NTP_SERVER_1, NTP_SERVER_2);

    // TZ 적용 (configTime이 TZ를 건드릴 수 있으므로 이후에 다시 설정)
    setenv("TZ", tz, 1);
    tzset();

    // 30초 동안 응답 대기 (5초 간격 × 6회)
    uint32_t timeoutMs = INITIAL_RETRY_INTERVAL_MS * INITIAL_RETRY_COUNT;
    if (waitForFirstSync(timeoutMs)) {
      // 성공 — ESP-IDF SNTP가 24시간 주기로 자동 재동기화
      LOGI("TIME", "NTP sync established. Auto-resync every %uh.",
           (unsigned)(SYNC_INTERVAL_MS / 3600000UL));

      // 우리 task 종료 — 콜백만으로 충분 (24시간 polling은 ESP-IDF 처리)
      s_taskHandle = nullptr;
      vTaskDelete(NULL);
      return;
    }

    // 실패 — ESP-IDF 자동 polling을 끄고 6시간 후 재시도
    //   고집 부리지 않는 정책: WiFi는 살아있는데 NTP만 막힌 환경에서
    //   ESP-IDF 기본 동작(30초~1분 간격 무한 polling)을 회피
    //
    // [API 명명 주의]
    //   ESP32 Arduino core 3.x (ESP-IDF v5.1 기반)에서 SNTP 함수 일부가
    //   esp_sntp_* 접두사로 변경됨. sntp_stop은 더 이상 제공되지 않으므로
    //   esp_sntp_stop을 사용해야 함.
    LOGE("TIME", "NTP sync failed after %us. Stopping SNTP, retry in %uh.",
         (unsigned)(timeoutMs / 1000),
         (unsigned)(RETRY_AFTER_FAIL_MS / 3600000UL));
    esp_sntp_stop();

    // 6시간 대기. WiFi 끊기든 말든 그냥 잔다.
    //   재시도 시 다시 WiFi 상태 확인.
    vTaskDelay(pdMS_TO_TICKS(RETRY_AFTER_FAIL_MS));

    // WiFi 다시 확인 (6시간 동안 끊겼을 수도)
    while (WiFi.status() != WL_CONNECTED) {
      LOGI("TIME", "WiFi disconnected, waiting before NTP retry...");
      vTaskDelay(pdMS_TO_TICKS(60000));   // 1분 간격으로 WiFi 복구 확인
    }
    // WiFi 복구되면 루프 처음으로 돌아가서 SNTP 다시 시작
  }
}

// =====================================================================
// Public API
// =====================================================================
void TimeProvider::begin() {
  if (s_taskHandle) return;   // 이미 시작됨

  // 동기화 task — WiFi 대기 → SNTP 시작 → 30초 응답 대기
  //   성공: task 종료 (24시간 polling은 ESP-IDF가 자동 처리)
  //   실패: esp_sntp_stop() + 6시간 대기 후 재시도 (영구 루프)
  //
  //   스택 4KB: configTime + DNS resolution + sntp 클라이언트에 충분
  //   우선순위 1: 메인 loop과 동등 (백그라운드 작업)
  //   Core 0: WiFi 스택과 같은 코어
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
// 로그용 타임스탬프 포맷
//   - synced=true:  "YYMMDD-HH:MM:SS.mmm"  (19자)
//   - synced=false: "HH:MM:SS.mmm"          (12자, 부팅 후 경과시간)
// =====================================================================
void TimeProvider::formatTimestamp(char* buf, size_t bufsz) {
  if (s_synced) {
    // NTP 동기화됨 — 로컬 시각 표시
    //
    // [TZ 환경변수에 의존하지 않는다]
    //   localtime_r()은 TZ 환경변수에 의존하는데, ESP-IDF SNTP 재동기화가
    //   TZ를 잃어버리면 UTC로 돌아가는 문제가 있었다. 그래서 여기서는
    //   TZ에 의존하지 않고, UTC epoch에 offset(초)을 직접 더한 뒤 gmtime_r로
    //   분해한다. gmtime_r은 TZ와 무관하게 항상 UTC 기준으로 동작하므로,
    //   "UTC + offset"을 gmtime_r에 넣으면 TZ 상태와 상관없이 정확한 로컬
    //   시각이 나온다. (표시 전용 경로라 이 방식이 가장 견고하다.)
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    time_t localSec = tv.tv_sec + settings.gmtOffsetSec();
    struct tm timeinfo;
    gmtime_r(&localSec, &timeinfo);

    // YY = 연도 끝 두 자리 (2026 → 26)
    snprintf(buf, bufsz, "%02d%02d%02d-%02d:%02d:%02d.%03ld",
             timeinfo.tm_year % 100,        // YY
             timeinfo.tm_mon + 1,            // MM
             timeinfo.tm_mday,               // DD
             timeinfo.tm_hour,
             timeinfo.tm_min,
             timeinfo.tm_sec,
             (long)(tv.tv_usec / 1000));     // mmm
  } else {
    // 동기화 전 — 기존 millis() 경과시간 형식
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
