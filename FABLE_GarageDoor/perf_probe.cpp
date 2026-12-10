// =============================================================================
// perf_probe.cpp
// =============================================================================
#include "perf_probe.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <esp_heap_caps.h>

// =====================================================================
// loop() 계측
// =====================================================================
static volatile uint32_t s_loopCnt    = 0;   // 현재 1초 구간 누적
static volatile uint32_t s_loopHz     = 0;   // 직전 1초 확정값
static volatile uint32_t s_maxGapCur  = 0;   // 현재 1초 구간 최댓값
static volatile uint32_t s_maxGapRep  = 0;   // 직전 1초 확정값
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
// 태스크별 CPU 점유율
// =====================================================================
//
// [원리]
//   FreeRTOS 는 configGENERATE_RUN_TIME_STATS 가 켜져 있으면 태스크마다
//   ulRunTimeCounter 를 누적한다. Arduino-ESP32 는 이 옵션이 기본 활성이다.
//   두 시점의 스냅샷을 뜨고 태스크별 증가분 / 전체 증가분 을 계산하면
//   그 구간의 CPU 점유율이 된다. 절대값이 아니라 차분을 쓰는 이유는,
//   부팅 이후 누적값은 "지금 무엇이 CPU를 먹고 있는가"를 알려주지 않기 때문.
//
// [듀얼코어 주의]
//   전체 증가분은 두 코어의 합이므로 분모가 200%다. 여기서는 코어별 IDLE
//   태스크를 따로 뽑아 코어 단위 여유율을 함께 보여준다.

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
  if (!takeSnap(a)) { out.println(F("[TOP] 메모리 부족")); free(a.st); return; }

  vTaskDelay(pdMS_TO_TICKS(sampleMs));

  if (!takeSnap(b)) { out.println(F("[TOP] 메모리 부족")); free(a.st); free(b.st); return; }

  const uint32_t dTotal = b.total - a.total;
  if (dTotal == 0) {
    out.println(F("[TOP] 런타임 카운터가 증가하지 않음 (통계 비활성?)"));
    free(a.st); free(b.st);
    return;
  }

  out.println(F("=============== CPU 점유율 ==============="));
  out.printf("샘플 구간   : %u ms   (분모는 2코어 합 = 200%%)\r\n", (unsigned)sampleMs);
  out.printf("loop 속도   : %lu Hz   최장 1회 %.1f ms\r\n",
             (unsigned long)loopHz(), loopMaxGapUs() / 1000.0f);
  out.printf("free heap   : %u B   (최저 %u B)\r\n",
             (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap());
  out.printf("최대 연속블록: %u B   (파편화 지표)\r\n",
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
  out.println(F("------------------------------------------"));
  out.println(F(" TASK              CORE   CPU%   STACK여유"));

  // b 를 기준으로 순회하며 a 에서 같은 핸들을 찾아 차분
  //   (태스크 수가 30개 안팎이라 O(n^2) 로 충분하다)
  float idle0 = 0.0f, idle1 = 0.0f, sumPct = 0.0f;

  for (UBaseType_t i = 0; i < b.n; i++) {
    uint32_t prev = 0;
    for (UBaseType_t j = 0; j < a.n; j++) {
      if (a.st[j].xHandle == b.st[i].xHandle) { prev = a.st[j].ulRunTimeCounter; break; }
    }
    const uint32_t d   = b.st[i].ulRunTimeCounter - prev;
    const float    pct = 100.0f * (float)d / (float)dTotal;

    // 0.1% 미만은 노이즈라 생략 — 목록이 길어지면 정작 범인이 안 보인다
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
  out.printf("코어0 여유  : %5.1f %%   (IDLE0 x2)\r\n", idle0 * 2.0f);
  out.printf("코어1 여유  : %5.1f %%   (IDLE1 x2)\r\n", idle1 * 2.0f);
  out.println(F("  -> 코어1 여유가 10% 미만이면 웹/HomeKit 응답이 밀린다"));
  out.println(F("  -> loop 최장 1회가 100ms 를 넘으면 loop 안에 블로킹 코드가 있다"));
  out.println(F("=========================================="));

  free(a.st);
  free(b.st);
}

#else   // 런타임 통계 비활성 빌드

void Perf::printTop(Print& out, uint16_t sampleMs) {
  (void)sampleMs;
  out.println(F("[TOP] FreeRTOS 런타임 통계가 비활성 상태입니다."));
  out.println(F("      (configGENERATE_RUN_TIME_STATS / configUSE_TRACE_FACILITY)"));
  out.printf ("loop 속도 : %lu Hz   최장 1회 %.1f ms\r\n",
              (unsigned long)loopHz(), loopMaxGapUs() / 1000.0f);
  out.printf ("free heap : %u B\r\n", (unsigned)ESP.getFreeHeap());
}

#endif
