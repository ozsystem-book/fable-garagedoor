// =============================================================================
// perf_probe.cpp
// =============================================================================
#include "perf_probe.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <esp_heap_caps.h>

// =====================================================================
// loop() measurement
// =====================================================================
static volatile uint32_t s_loopCnt    = 0;   // accumulated in the current 1 s window
static volatile uint32_t s_loopHz     = 0;   // final value of the previous second
static volatile uint32_t s_maxGapCur  = 0;   // maximum in the current 1 s window
static volatile uint32_t s_maxGapRep  = 0;   // final value of the previous second
static uint32_t          s_prevUs     = 0;
static uint32_t          s_secMarkMs  = 0;

void Perf::loopTick() {
  const uint32_t nowUs = micros();

  if (s_prevUs) {
    const uint32_t gap = nowUs - s_prevUs;
    if (gap > s_maxGapCur) s_maxGapCur = gap;
  }
  s_prevUs = nowUs;
  s_loopCnt++;

  const uint32_t nowMs = millis();
  if (nowMs - s_secMarkMs >= 1000) {
    s_secMarkMs = nowMs;
    s_loopHz    = s_loopCnt;   s_loopCnt   = 0;
    s_maxGapRep = s_maxGapCur; s_maxGapCur = 0;
  }
}

uint32_t Perf::loopHz()       { return s_loopHz; }
uint32_t Perf::loopMaxGapUs() { return s_maxGapRep; }

// =====================================================================
// Per-task CPU share
// =====================================================================
//
// [Principle]
//   When configGENERATE_RUN_TIME_STATS is on, FreeRTOS accumulates ulRunTimeCounter
//   for each task. Arduino-ESP32 enables this option by default.
//   Taking snapshots at two points and computing each task's increase / the total increase
//   gives the CPU share over that interval. Differences are used rather than absolute values
//   because the cumulative value since boot does not tell "what is eating the CPU right now".
//
// [Dual-core caution]
//   The total increase is the sum of both cores, so the denominator is 200%. Here the per-core
//   IDLE tasks are picked out separately to show the spare ratio per core as well.

#if (configUSE_TRACE_FACILITY == 1) && (configGENERATE_RUN_TIME_STATS == 1)

struct Snap {
  UBaseType_t n;
  TaskStatus_t* st;
  uint32_t total;
};

static bool takeSnap(Snap& s) {
  s.n  = uxTaskGetNumberOfTasks();
  s.st = (TaskStatus_t*)malloc(sizeof(TaskStatus_t) * (s.n + 4));
  if (!s.st) return false;
  s.n  = uxTaskGetSystemState(s.st, s.n + 4, &s.total);
  return s.n > 0;
}

void Perf::printTop(Print& out, uint16_t sampleMs) {
  if (sampleMs < 200)   sampleMs = 200;
  if (sampleMs > 10000) sampleMs = 10000;

  Snap a{}, b{};
  if (!takeSnap(a)) { out.println(F("[TOP] out of memory")); free(a.st); return; }

  vTaskDelay(pdMS_TO_TICKS(sampleMs));

  if (!takeSnap(b)) { out.println(F("[TOP] out of memory")); free(a.st); free(b.st); return; }

  const uint32_t dTotal = b.total - a.total;
  if (dTotal == 0) {
    out.println(F("[TOP] run-time counters are not increasing (stats disabled?)"));
    free(a.st); free(b.st);
    return;
  }

  out.println(F("=============== CPU share ==============="));
  out.printf("Sample span : %u ms   (denominator is the 2-core sum = 200%%)\r\n", (unsigned)sampleMs);
  out.printf("loop speed  : %lu Hz   longest pass %.1f ms\r\n",
             (unsigned long)loopHz(), loopMaxGapUs() / 1000.0f);
  out.printf("free heap   : %u B   (lowest %u B)\r\n",
             (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap());
  out.printf("Max block   : %u B   (fragmentation indicator)\r\n",
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
  out.println(F("------------------------------------------"));
  out.println(F(" TASK              CORE   CPU%   STACK free"));

  // walk b as the reference, find the same handle in a and take the difference
  //   (there are about 30 tasks, so O(n^2) is enough)
  float idle0 = 0.0f, idle1 = 0.0f, sumPct = 0.0f;

  for (UBaseType_t i = 0; i < b.n; i++) {
    uint32_t prev = 0;
    for (UBaseType_t j = 0; j < a.n; j++) {
      if (a.st[j].xHandle == b.st[i].xHandle) { prev = a.st[j].ulRunTimeCounter; break; }
    }
    const uint32_t d   = b.st[i].ulRunTimeCounter - prev;
    const float    pct = 100.0f * (float)d / (float)dTotal;

    // below 0.1% is noise and omitted — if the list gets long, the real culprit gets lost
    if (pct < 0.1f) continue;

    char core[6];
    const BaseType_t c = b.st[i].xCoreID;
    if (c == 0 || c == 1) snprintf(core, sizeof(core), "%d", (int)c);
    else                  snprintf(core, sizeof(core), "any");

    out.printf(" %-17s %-4s %6.2f  %6u\r\n",
               b.st[i].pcTaskName, core, pct,
               (unsigned)b.st[i].usStackHighWaterMark);

    sumPct += pct;
    if (strncmp(b.st[i].pcTaskName, "IDLE0", 5) == 0) idle0 = pct;
    if (strncmp(b.st[i].pcTaskName, "IDLE1", 5) == 0) idle1 = pct;
  }

  out.println(F("------------------------------------------"));
  out.printf("Core0 spare : %5.1f %%   (IDLE0 x2)\r\n", idle0 * 2.0f);
  out.printf("Core1 spare : %5.1f %%   (IDLE1 x2)\r\n", idle1 * 2.0f);
  out.println(F("  -> if core 1 spare is below 10%, web/HomeKit responses get delayed"));
  out.println(F("  -> if the longest loop pass exceeds 100ms, there is blocking code inside the loop"));
  out.println(F("=========================================="));

  free(a.st);
  free(b.st);
}

#else   // build with run-time stats disabled

void Perf::printTop(Print& out, uint16_t sampleMs) {
  (void)sampleMs;
  out.println(F("[TOP] FreeRTOS run-time stats are disabled."));
  out.println(F("      (configGENERATE_RUN_TIME_STATS / configUSE_TRACE_FACILITY)"));
  out.printf ("loop speed: %lu Hz   longest pass %.1f ms\r\n",
              (unsigned long)loopHz(), loopMaxGapUs() / 1000.0f);
  out.printf ("free heap : %u B\r\n", (unsigned)ESP.getFreeHeap());
}

#endif
