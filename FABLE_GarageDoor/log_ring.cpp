// =============================================================================
// log_ring.cpp
// =============================================================================
#include "log_ring.h"

// One line = variable length (actual strlen + 4-byte start seq)
// For simplicity a fixed length is the safe choice. 200B * 256 = 51KB
struct LogEntry {
  uint32_t seq;
  uint32_t ts_ms;
  char     text[LOG_LINE_MAX];
};

static LogEntry s_buf[RING_LOG_SIZE];
static volatile uint32_t s_head    = 0;       // next index to write
static volatile uint32_t s_seqNext = 1;        // next seq to assign (starts at 1)

// Protection against simultaneous pushes from several tasks
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

void RingLog::begin() {
  taskENTER_CRITICAL(&s_mux);
  for (size_t i = 0; i < RING_LOG_SIZE; i++) {
    s_buf[i].seq = 0;
    s_buf[i].ts_ms = 0;
    s_buf[i].text[0] = '\0';
  }
  s_head = 0;
  s_seqNext = 1;
  taskEXIT_CRITICAL(&s_mux);
}

void RingLog::push(const char* line) {
  if (!line) return;

  taskENTER_CRITICAL(&s_mux);
  LogEntry& e = s_buf[s_head];
  e.seq = s_seqNext++;
  e.ts_ms = millis();
  // safe copy + strip newlines
  size_t i = 0;
  for (; i < LOG_LINE_MAX - 1 && line[i]; i++) {
    char c = line[i];
    if (c == '\r' || c == '\n') break;
    e.text[i] = c;
  }
  e.text[i] = '\0';
  s_head = (s_head + 1) % RING_LOG_SIZE;
  taskEXIT_CRITICAL(&s_mux);
}

uint32_t RingLog::currentSeq() {
  return s_seqNext - 1;
}

void RingLog::clear() {
  begin();
}

// Dump, in time order, the entries whose seq is greater than since
size_t RingLog::dumpSince(uint32_t since, Print& dest, size_t maxLines, uint32_t& out_lastSeq) {
  out_lastSeq = since;
  size_t count = 0;

  // walk the whole ring in time order: oldest entry first
  // oldest = the head position (the next slot to overwrite)
  uint32_t startIdx = s_head;
  for (size_t k = 0; k < RING_LOG_SIZE && count < maxLines; k++) {
    uint32_t idx = (startIdx + k) % RING_LOG_SIZE;
    LogEntry& e = s_buf[idx];
    if (e.seq == 0) continue;          // empty slot (just after initialisation)
    if (e.seq <= since) continue;      // already seen

    dest.println(e.text);
    if (e.seq > out_lastSeq) out_lastSeq = e.seq;
    count++;
  }
  return count;
}

// JSON output - polled by the Web Console Log tab
void RingLog::dumpJson(uint32_t since, Print& dest, size_t maxLines) {
  uint32_t lastSeq = since;
  bool first = true;
  size_t count = 0;

  // header first
  dest.print("{\"lines\":[");

  uint32_t startIdx = s_head;
  for (size_t k = 0; k < RING_LOG_SIZE && count < maxLines; k++) {
    uint32_t idx = (startIdx + k) % RING_LOG_SIZE;
    LogEntry& e = s_buf[idx];
    if (e.seq == 0) continue;
    if (e.seq <= since) continue;

    if (!first) dest.print(',');
    first = false;

    // JSON escaping - only " and \ (control characters were already filtered in push)
    dest.printf("{\"s\":%u,\"t\":%u,\"m\":\"", (unsigned)e.seq, (unsigned)e.ts_ms);
    for (size_t i = 0; e.text[i]; i++) {
      char c = e.text[i];
      if (c == '"' || c == '\\') dest.print('\\');
      dest.print(c);
    }
    dest.print("\"}");

    if (e.seq > lastSeq) lastSeq = e.seq;
    count++;
  }

  dest.printf("],\"seq\":%u}", (unsigned)lastSeq);
}
