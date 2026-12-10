// =============================================================================
// app_log.h
//   레벨 필터링 + 통일된 로그 포맷
//   - 시리얼 + RingLog (Web Console 로그 탭) 양쪽으로 출력
//   포맷: [HH:MM:SS.mmm] [LVL] [TAG] message
//   기획서 9.4 로그 포맷 통일 항목 반영
//
//   책 매핑:
//     - 전 챕터 (LOGI/LOGE 매크로 인용 시)
// =============================================================================
#pragma once

#include <Arduino.h>
#include "app_config.h"

class Logger {
public:
  // printf-style 로그. 레벨 필터링은 settings.logLevel() 기반
  static void log(LogLevel lvl, const char* tag, const char* fmt, ...);

  // 편의 매크로
  static inline void err  (const char* tag, const char* fmt, ...) __attribute__((format(printf,2,3)));
  static inline void info (const char* tag, const char* fmt, ...) __attribute__((format(printf,2,3)));
  static inline void debug(const char* tag, const char* fmt, ...) __attribute__((format(printf,2,3)));
  static inline void vrb  (const char* tag, const char* fmt, ...) __attribute__((format(printf,2,3)));

private:
  static const char* levelStr(LogLevel lvl);
  static void formatTimestamp(char* buf, size_t bufsz);
};

// 매크로 - 가변인자 지원 위해 매크로 사용
#define LOGE(tag, fmt, ...) Logger::log(LOG_ERR,   tag, fmt, ##__VA_ARGS__)
#define LOGI(tag, fmt, ...) Logger::log(LOG_INFO,  tag, fmt, ##__VA_ARGS__)
#define LOGD(tag, fmt, ...) Logger::log(LOG_DEBUG, tag, fmt, ##__VA_ARGS__)
#define LOGV(tag, fmt, ...) Logger::log(LOG_VRB,   tag, fmt, ##__VA_ARGS__)
// LOGW(경고): 원본 LogLevel enum에는 별도 WARN 레벨이 없어 INFO 레벨로 기록한다.
//   ParkGuard 신규 코드(distance_sense/stop_sign)에서 센서 단선 등 경고에 사용.
#define LOGW(tag, fmt, ...) Logger::log(LOG_INFO,  tag, fmt, ##__VA_ARGS__)
