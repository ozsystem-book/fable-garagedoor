// =============================================================================
// door_control.cpp
//   릴레이 펄스 제어 구현 (원본 relay_write / click_stop_door / 제어 시퀀스 계승)
// =============================================================================
#include "door_control.h"
#include "app_config.h"
#include "app_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// 환기 모드 진행 플래그 (중복 실행 방지)
static volatile bool s_ventBusy = false;


void DoorControl::relayWrite(bool on) {
  digitalWrite(PIN_RELAY, on ? HIGH : LOW);
}

// RELAY + 전용핀을 함께 RELAY_PULSE_MS 동안 HIGH 후 복귀 (원본 시퀀스 계승)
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
  // Fail-Safe: 전 출력 LOW
  digitalWrite(PIN_RELAY,          LOW);
  digitalWrite(PIN_OPEN_DEDICATE,  LOW);
  digitalWrite(PIN_CLOSE_DEDICATE, LOW);
  LOGI("CTRL", "Door control outputs initialized (all LOW)");
}

// 목표 상태로 제어 (2버튼 방식 + fail-safe 정지)
//   이동 중 새 명령이 오면 방향 판단 없이 stop()(항상 OPEN)으로 처리한다.
//   (안전 근거는 stop() 주석 참조. 닫히는 중이면 OPEN=정지, 열리는 중이면
//    OPEN=계속 열림 → 어느 경우든 위험하지 않은 쪽으로 귀결.)
bool DoorControl::driveTo(DoorSense::State target) {
  // 환기 모드 진행 중이면 일반 제어를 막는다(펄스 충돌 방지).
  if (s_ventBusy) {
    LOGW("CTRL", "Ignored: vent mode in progress");
    return false;
  }

  DoorSense::State cur = DoorSense::state();

  // ---- 이동 중: fail-safe 정지 ----
  if (cur == DoorSense::ST_OPENING || cur == DoorSense::ST_CLOSING) {
    LOGI("CTRL", "Door moving (%s) + new cmd -> fail-safe STOP",
         DoorSense::stateName(cur));
    stop();
    return true;
  }

  // ---- 정지/끝점 상태에서 이동 시작 ----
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

// 이동 중 정지 — fail-safe 방식: 항상 OPEN 버튼을 누른다 (원본 계승).
//
//   [설계 근거 — 안전 우선]
//     정지 신호가 어정쩡하게 먹혀 문이 움직이더라도, 그 방향이 '열림'이면
//     사람/차/물건 끼임 사고가 나지 않는다. 반대로 '닫힘' 방향 오작동은
//     위험하다. 그래서 정지는 방향과 무관하게 항상 OPEN 버튼으로 처리한다.
//
//   [하드웨어 특성 — 이 설치 기준]
//     - 닫히는 중(CLOSING)에 OPEN 버튼 = 반대 버튼 → 정지된다. ✅
//     - 열리는 중(OPENING)에 OPEN 버튼 = 같은 버튼 → 정지 안 되고 계속 열린다.
//       즉 '열리는 중'에는 이 방식으로 임의지점 정지가 되지 않고, 문은 끝까지
//       열린 뒤 완전 개방(OPEN)에서 멈춘다. 이는 안전상 허용되는 동작이다
//       (열림 방향은 위험하지 않으므로 굳이 중간 정지를 강제하지 않는다).
void DoorControl::stop() {
  LOGI("CTRL", "STOP (fail-safe: pulse OPEN button)");
  pulse(PIN_OPEN_DEDICATE);
}

// =====================================================================
// 환기 모드 — 문을 1/3(top 센서)까지만 열고 멈춤
//
//   [센서 물리 배치] 문이 열리면 위→아래 순으로 LOW 가 된다:
//     닫힘 1/1/1 → 1/3 열림 0/1/1(top LOW) → 2/3 0/0/1 → 완전개방 0/0/0
//   따라서 1/3 지점 = top 센서가 LOW 가 되는 순간.
//
//   [시퀀스]
//     1) 닫힘(CLOSED) 상태에서만 시작. 아니면 거부.
//     2) OPEN 펄스 → 문이 열리기 시작.
//     3) top 센서 LOW 를 폴링 감시(안정화 2연속 확인) = 1/3 도달.
//     4) 즉시 CLOSE 펄스 → 열리는 중이므로 반대버튼(CLOSE)=정지.
//        (일반 stop()은 fail-safe 로 항상 OPEN 이지만, 환기는 '열림 중'이
//         확실하므로 방향 인식 정지 = CLOSE 를 직접 쓴다.)
//     5) VENT_SETTLE_MS 대기 후 최종 확인:
//          top LOW && mid HIGH && bot HIGH → 1/3 성공
//          그 외 → 실패(로그만, 재시도 안 함).
//   [타임아웃] VENT_TIMEOUT_MS 내 1/3 미도달 시 포기(로그만).
//
//   별도 태스크에서 수행(펄스 delay + 폴링이 블로킹이므로).
// =====================================================================
void DoorControl::ventTask(void* arg) {
  (void)arg;

  // 시작 조건 재확인 (태스크 진입 시점)
  if (DoorSense::state() != DoorSense::ST_CLOSED) {
    LOGW("VENT", "Aborted: door not CLOSED at task start (%s)",
         DoorSense::stateName(DoorSense::state()));
    s_ventBusy = false;
    vTaskDelete(nullptr);
    return;
  }

  LOGI("VENT", "Vent mode start: opening to 1/3 (top sensor)");

  // 2) 열기 시작
  pulse(PIN_OPEN_DEDICATE);

  // 3) top LOW 감시 (안정화: 2연속 LOW 확인) = 1/3 지점 도달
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
    // 타임아웃: 1/3 도달 못함. 안전상 재시도/추가조작 없이 로그만.
    //   (문이 계속 열리는 중일 수 있으나, 열림은 위험 방향이 아니므로 방치)
    LOGW("VENT", "Timeout: top sensor not reached in %ums — no retry",
         (unsigned)VENT_TIMEOUT_MS);
    s_ventBusy = false;
    vTaskDelete(nullptr);
    return;
  }

  // 4) 1/3 도달 → 즉시 정지. 열리는 중이므로 CLOSE 버튼 = 정지(방향 인식).
  LOGI("VENT", "1/3 reached (top LOW) -> pulse CLOSE to stop");
  pulse(PIN_CLOSE_DEDICATE);

  // 5) 최종 상태 확정 대기 후 검증
  vTaskDelay(pdMS_TO_TICKS(VENT_SETTLE_MS));
  int t = DoorSense::topSensor();
  int m = DoorSense::midSensor();
  int b = DoorSense::botSensor();
  if (t == LOW && m == HIGH && b == HIGH) {
    LOGI("VENT", "Success: door held at ~1/3 (top=L mid=H bot=H)");
  } else {
    // 빗나감: 센서 타이밍 오차로 위치가 다름. 로그만 남기고 종료(재시도 안 함).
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
  // 태스크로 실행 (코어 0, 우선순위 2 — DoorSense와 동급)
  xTaskCreatePinnedToCore(ventTask, "vent_mode", 4096, nullptr, 2, nullptr, 0);
  return true;
}

bool DoorControl::ventInProgress() {
  return s_ventBusy;
}
