// =============================================================================
// log_ring.h
//   In-memory circular log buffer - keeps the last N lines, source for the Web Console Log tab
//
//   [Design]
//     - fixed-size ring buffer (RING_LOG_SIZE lines = 256)
//     - each line is at most LOG_LINE_MAX long (200 chars)
//     - monotonically increasing sequence numbers → the client polls with since=N
//     - Logger::log() calls RingLog::push() on every call
//
//   [Concurrency]
//     - the LED task / main loop / HomeSpan can all call Logger → a mutex is needed
//     - protected briefly by a single portMUX critical section
//     - reads are read-only, so the sequence is captured atomically and then the index is computed
//
//   [Memory]
//     - 256 * 200 = 51KB static. With 8MB of PSRAM this is no burden
//     - still, to save space only the actual length of each line is used
//
//   Book mapping:
//     - Ch 12.2: source of the Web Console Log tab
// =============================================================================
#pragma once

#include <Arduino.h>
#include "app_config.h"

#define LOG_LINE_MAX  200

class RingLog {
public:
  static void begin();

  // Add one line. Over-long lines are truncated. Newlines are removed automatically.
  static void push(const char* line);

  // Sequence accumulated so far (the value right after the last push)
  static uint32_t currentSeq();

  // Write the new logs after since into dest as text.
  // Adds \n at the end of each line. At most maxLines at a time.
  // Return value: number of lines newly output
  // out_lastSeq: seq of the last line output (the since value for the next poll)
  static size_t dumpSince(uint32_t since, Print& dest, size_t maxLines, uint32_t& out_lastSeq);

  // Dump as JSON - for the Web /api/log response
  // {"seq":N,"lines":[{"s":seq,"t":"timestr","msg":"..."}]}
  static void dumpJson(uint32_t since, Print& dest, size_t maxLines);

  // Clear everything (the Web Log tab "Clear" button)
  static void clear();
};
