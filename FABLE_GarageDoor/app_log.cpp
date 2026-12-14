// =============================================================================
// app_log.cpp
//   Output to Serial after level filtering
//   Output to both Serial and RingLog after level filtering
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

// Timestamp format — delegated to TimeProvider
//   before NTP sync: "HH:MM:SS.mmm" (time since boot)
//   after NTP sync:  "YYMMDD-HH:MM:SS.mmm" (Korea time)
// See book Appendix J "NTP time synchronization"
void Logger::formatTimestamp(char* buf, size_t bufsz) {
  TimeProvider::formatTimestamp(buf, bufsz);
}

void Logger::log(LogLevel lvl, const char* tag, const char* fmt, ...) {
  // Level filtering - output only levels lower (more important) than the current setting
  if (lvl == LOG_NONE) return;
  if ((uint8_t)lvl > (uint8_t)settings.logLevel()) return;

  // Timestamp buffer — after NTP sync the format is 19 chars, so 24 bytes leaves room
  char ts[24];
  formatTimestamp(ts, sizeof(ts));

  char body[192];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(body, sizeof(body), fmt, ap);
  va_end(ap);

  // Assemble the final line - send to both Serial and RingLog
  char line[256];
  snprintf(line, sizeof(line), "[%s] [%s] [%s] %s",
           ts, levelStr(lvl), tag ? tag : "-", body);

  Serial.println(line);

  // Also add to the in-memory ring buffer - used by the Web Console Log tab
  RingLog::push(line);
}
