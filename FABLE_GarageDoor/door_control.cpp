// =============================================================================
// door_control.cpp
//   Relay pulse control implementation (inherits the original relay_write / click_stop_door / control sequence)
// =============================================================================
#include "door_control.h"
#include "app_config.h"
#include "app_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Vent mode in-progress flag (prevents running twice)
static volatile bool s_ventBusy = false;


void DoorControl::relayWrite(bool on) {
  digitalWrite(PIN_RELAY, on ? HIGH : LOW);
}

// RELAY + dedicated pin HIGH together for RELAY_PULSE_MS, then back (inherits the original sequence)
void DoorControl::pulse(uint8_t dedicatePin) {
  relayWrite(true);
  digitalWrite(dedicatePin, HIGH);
  delay(RELAY_PULSE_MS);
  relayWrite(false);
  digitalWrite(dedicatePin, LOW);
}

void DoorControl::begin() {
  pinMode(PIN_RELAY,          OUTPUT);
  pinMode(PIN_OPEN_DEDICATE,  OUTPUT);
  pinMode(PIN_CLOSE_DEDICATE, OUTPUT);
  // Fail-Safe: every output LOW
  digitalWrite(PIN_RELAY,          LOW);
  digitalWrite(PIN_OPEN_DEDICATE,  LOW);
  digitalWrite(PIN_CLOSE_DEDICATE, LOW);
  LOGI("CTRL", "Door control outputs initialized (all LOW)");
}

// Drive toward the target state (two-button scheme + fail-safe stop)
//   If a new command arrives while moving, it is handled as stop() (always OPEN) without judging direction.
//   (See the stop() comment for the safety rationale. If closing, OPEN = stop; if opening,
//    OPEN = keeps opening → either way it ends up in the non-dangerous direction.)
bool DoorControl::driveTo(DoorSense::State target) {
  // While vent mode is in progress, normal control is blocked (prevents pulse collisions).
  if (s_ventBusy) {
    LOGW("CTRL", "Ignored: vent mode in progress");
    return false;
  }

  DoorSense::State cur = DoorSense::state();

  // ---- moving: fail-safe stop ----
  if (cur == DoorSense::ST_OPENING || cur == DoorSense::ST_CLOSING) {
    LOGI("CTRL", "Door moving (%s) + new cmd -> fail-safe STOP",
         DoorSense::stateName(cur));
    stop();
    return true;
  }

  // ---- start moving from a stopped/end-point state ----
  if (target == DoorSense::ST_OPEN) {
    if (cur == DoorSense::ST_OPEN) {
      LOGD("CTRL", "Already OPEN, ignored");
      return false;
    }
    LOGI("CTRL", "Pulse OPEN");
    pulse(PIN_OPEN_DEDICATE);
    return true;
  }

  if (target == DoorSense::ST_CLOSED) {
    if (cur == DoorSense::ST_CLOSED) {
      LOGD("CTRL", "Already CLOSED, ignored");
      return false;
    }
    LOGI("CTRL", "Pulse CLOSE");
    pulse(PIN_CLOSE_DEDICATE);
    return true;
  }

  return false;
}

// Stop while moving — fail-safe scheme: always press the OPEN button (inherited from the original).
//
//   [Design rationale — safety first]
//     Even if the stop signal only half works and the door keeps moving, if that direction is 'open'
//     no one/no car/nothing gets caught. A misoperation in the 'close' direction, on the other hand,
//     is dangerous. So stop is always handled with the OPEN button, regardless of direction.
//
//   [Hardware behaviour — for this installation]
//     - OPEN button while CLOSING = the opposite button → it stops. ✅
//     - OPEN button while OPENING = the same button → it does not stop and keeps opening.
//       That is, while 'opening' this scheme cannot stop at an arbitrary point; the door opens
//       to the end and stops at fully open (OPEN). This is acceptable for safety
//       (the opening direction is not dangerous, so a mid-way stop is not forced).
void DoorControl::stop() {
  LOGI("CTRL", "STOP (fail-safe: pulse OPEN button)");
  pulse(PIN_OPEN_DEDICATE);
}

// =====================================================================
// Vent mode — open the door only up to 1/3 (top sensor) and stop
//
//   [Physical sensor layout] as the door opens, they go LOW from top to bottom:
//     closed 1/1/1 → 1/3 open 0/1/1 (top LOW) → 2/3 0/0/1 → fully open 0/0/0
//   So the 1/3 point = the moment the top sensor goes LOW.
//
//   [Sequence]
//     1) start only from the CLOSED state. Otherwise refuse.
//     2) OPEN pulse → the door starts opening.
//     3) poll the top sensor for LOW (settled by 2 consecutive readings) = 1/3 reached.
//     4) CLOSE pulse at once → it is opening, so the opposite button (CLOSE) = stop.
//        (the normal stop() is always OPEN as a fail-safe, but in vent mode it is certainly
//         'opening', so a direction-aware stop = CLOSE is used directly.)
//     5) after waiting VENT_SETTLE_MS, final check:
//          top LOW && mid HIGH && bot HIGH → 1/3 success
//          anything else → failure (log only, no retry).
//   [Timeout] give up if 1/3 is not reached within VENT_TIMEOUT_MS (log only).
//
//   Runs in a separate task (the pulse delay + polling are blocking).
// =====================================================================
void DoorControl::ventTask(void* arg) {
  (void)arg;

  // re-check the start condition (at task entry)
  if (DoorSense::state() != DoorSense::ST_CLOSED) {
    LOGW("VENT", "Aborted: door not CLOSED at task start (%s)",
         DoorSense::stateName(DoorSense::state()));
    s_ventBusy = false;
    vTaskDelete(nullptr);
    return;
  }

  LOGI("VENT", "Vent mode start: opening to 1/3 (top sensor)");

  // 2) start opening
  pulse(PIN_OPEN_DEDICATE);

  // 3) watch for top LOW (settling: 2 consecutive LOW readings) = 1/3 point reached
  uint32_t start = millis();
  bool reached = false;
  int lowStreak = 0;
  while ((millis() - start) < VENT_TIMEOUT_MS) {
    if (DoorSense::topSensor() == LOW) {
      if (++lowStreak >= 2) { reached = true; break; }
    } else {
      lowStreak = 0;
    }
    vTaskDelay(pdMS_TO_TICKS(VENT_POLL_MS));
  }

  if (!reached) {
    // timeout: 1/3 not reached. For safety, only log; no retry/extra operation.
    //   (the door may still be opening, but opening is not the dangerous direction, so leave it)
    LOGW("VENT", "Timeout: top sensor not reached in %ums — no retry",
         (unsigned)VENT_TIMEOUT_MS);
    s_ventBusy = false;
    vTaskDelete(nullptr);
    return;
  }

  // 4) 1/3 reached → stop at once. It is opening, so the CLOSE button = stop (direction-aware).
  LOGI("VENT", "1/3 reached (top LOW) -> pulse CLOSE to stop");
  pulse(PIN_CLOSE_DEDICATE);

  // 5) wait for the final state to settle, then verify
  vTaskDelay(pdMS_TO_TICKS(VENT_SETTLE_MS));
  int t = DoorSense::topSensor();
  int m = DoorSense::midSensor();
  int b = DoorSense::botSensor();
  if (t == LOW && m == HIGH && b == HIGH) {
    LOGI("VENT", "Success: door held at ~1/3 (top=L mid=H bot=H)");
  } else {
    // missed: the position differs because of sensor timing error. Log only and finish (no retry).
    LOGW("VENT", "Off-target: top=%d mid=%d bot=%d (expected L H H) — no retry",
         t, m, b);
  }

  s_ventBusy = false;
  vTaskDelete(nullptr);
}

bool DoorControl::startVentMode() {
  if (s_ventBusy) {
    LOGW("VENT", "Already in progress — ignored");
    return false;
  }
  if (DoorSense::state() != DoorSense::ST_CLOSED) {
    LOGW("VENT", "Refused: door must be CLOSED to start vent (now %s)",
         DoorSense::stateName(DoorSense::state()));
    return false;
  }
  s_ventBusy = true;
  // run as a task (core 0, priority 2 — same level as DoorSense)
  xTaskCreatePinnedToCore(ventTask, "vent_mode", 4096, nullptr, 2, nullptr, 0);
  return true;
}

bool DoorControl::ventInProgress() {
  return s_ventBusy;
}
