// =============================================================================
// app_log.h
//   Level filtering + unified log format
//   - output to both Serial and RingLog (Web Console Log tab)
//   Format: [HH:MM:SS.mmm] [LVL] [TAG] message
//   Reflects the "9.4 unified log format" item of the design document
//
//   Book mapping:
//     - every chapter (when the LOGI/LOGE macros are quoted)
// =============================================================================
#pragma once

#include <Arduino.h>
#include "app_config.h"

class Logger {
public:
  // printf-style logging. Level filtering is based on settings.logLevel()
  static void log(LogLevel lvl, const char* tag, const char* fmt, ...);

  // convenience macros
  static inline void err  (const char* tag, const char* fmt, ...) __attribute__((format(printf,2,3)));
  static inline void info (const char* tag, const char* fmt, ...) __attribute__((format(printf,2,3)));
  static inline void debug(const char* tag, const char* fmt, ...) __attribute__((format(printf,2,3)));
  static inline void vrb  (const char* tag, const char* fmt, ...) __attribute__((format(printf,2,3)));

private:
  static const char* levelStr(LogLevel lvl);
  static void formatTimestamp(char* buf, size_t bufsz);
};

// Macros - macros are used to support variadic arguments
#define LOGE(tag, fmt, ...) Logger::log(LOG_ERR,   tag, fmt, ##__VA_ARGS__)
#define LOGI(tag, fmt, ...) Logger::log(LOG_INFO,  tag, fmt, ##__VA_ARGS__)
#define LOGD(tag, fmt, ...) Logger::log(LOG_DEBUG, tag, fmt, ##__VA_ARGS__)
#define LOGV(tag, fmt, ...) Logger::log(LOG_VRB,   tag, fmt, ##__VA_ARGS__)
// LOGW (warning): the original LogLevel enum has no separate WARN level, so it is logged at INFO level.
//   Used by the new ParkGuard code (distance_sense/stop_sign) for warnings such as a broken sensor wire.
#define LOGW(tag, fmt, ...) Logger::log(LOG_INFO,  tag, fmt, ##__VA_ARGS__)
