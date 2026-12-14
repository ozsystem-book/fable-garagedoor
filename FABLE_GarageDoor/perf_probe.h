// =============================================================================
// perf_probe.h
//   Runtime load meter — see "where the load is concentrated" in numbers rather than by guessing.
//
//   [Why it is needed]
//     The ESP32 runs several tasks. A slow web page does not mean the cause is in the web code,
//     and reading a sensor often does not mean that is the bottleneck. FreeRTOS already keeps a
//     per-task run-time counter, so taking two snapshots and differencing them gives each task's
//     CPU share directly. No guessing needed.
//
//   [Usage]
//     from the Web Console CLI or serial:
//       top          — 1 s sampling, per-task CPU% + loop speed
//       top 3000     — 3 s sampling (longer if short spikes are suspected)
//
//   [How to read it]
//     loop   Hz  : main loop() iterations per second. Normally hundreds~1000 Hz.
//                  if it drops below 100 Hz, something inside the loop is blocking.
//     loop max   : the longest single loop() pass over the last second.
//                  if this is hundreds of ms, web/HomeKit responses are delayed by that much.
//     IDLE0/1 %  : idle ratio of each core. This is the spare CPU.
//                  if IDLE1 is below 10%, core 1 is saturated.
// =============================================================================
#pragma once

#include <Arduino.h>

namespace Perf {

// Call at the very top of loop(). Accumulates the iteration count and per-pass duration.
void loopTick();

uint32_t loopHz();        // loop() iterations over the previous second
uint32_t loopMaxGapUs();  // longest single loop() pass over the previous second (us)

// Per-task CPU share report. Waits sampleMs, then prints the difference.
//   The calling task is blocked for sampleMs (acceptable for a diagnostic command).
void printTop(Print& out, uint16_t sampleMs = 1000);

}  // namespace Perf
