// =============================================================================
// app_log.cpp
//   레벨 필터링 후 시리얼로 출력
//   레벨 필터링 후 시리얼 + RingLog 양쪽으로 출력
// =============================================================================
#include "app_log.h"
#include "app_config.h"
#include "log_ring.h"
#include "time_provider.h"
#include <stdarg.h>

const char* Logger::levelStr(LogLevel lvl) {
  switch (lvl) {
    case LOG_ERR:   return "ERR";
    case LOG_INFO:  return "INF";
    case LOG_DEBUG: return "DBG";
    case LOG_VRB:   return "VRB";
    default:        return "???";
  }
}

// 타임스탬프 포맷 — TimeProvider에 위임
//   NTP 동기화 전: "HH:MM:SS.mmm" (부팅 후 경과시간)
//   NTP 동기화 후: "YYMMDD-HH:MM:SS.mmm" (한국 시간)
// 책 부록 J "NTP 시간 동기화" 참조
void Logger::formatTimestamp(char* buf, size_t bufsz) {
  TimeProvider::formatTimestamp(buf, bufsz);
}

void Logger::log(LogLevel lvl, const char* tag, const char* fmt, ...) {
  // 레벨 필터링 - 현재 설정 레벨보다 낮은(더 중요한) 것만 출력
  if (lvl == LOG_NONE) return;
  if ((uint8_t)lvl > (uint8_t)settings.logLevel()) return;

  // 타임스탬프 버퍼 — NTP 동기화 후 형식이 19자라 24바이트로 여유
  char ts[24];
  formatTimestamp(ts, sizeof(ts));

  char body[192];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(body, sizeof(body), fmt, ap);
  va_end(ap);

  // 최종 라인 조립 - 시리얼과 RingLog 양쪽으로 발송
  char line[256];
  snprintf(line, sizeof(line), "[%s] [%s] [%s] %s",
           ts, levelStr(lvl), tag ? tag : "-", body);

  Serial.println(line);

  // 메모리 ring buffer에도 추가 - Web Console 로그 탭에서 사용
  RingLog::push(line);
}
