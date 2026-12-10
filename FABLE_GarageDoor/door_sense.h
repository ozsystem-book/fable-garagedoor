// =============================================================================
// door_sense.h
//   위치센서(top/mid/bot) + 모터방향센서(fwd/rvs) 기반 차고문 상태 추종
//
//   [상태 정의 — HomeKit GarageDoorOpener CurrentDoorState 와 1:1]
//     ST_OPEN     (0) 완전 개방
//     ST_CLOSED   (1) 완전 폐쇄
//     ST_OPENING  (2) 열리는 중
//     ST_CLOSING  (3) 닫히는 중
//     ST_STOPPED  (4) 중간 정지 (개방/폐쇄 어느 끝점도 아님)
//
//   [판정 원리 — 원본 EspHap_GarageDoor 계승]
//     모터 방향 센서의 엣지로 이동 시작/정지를 검출한다.
//       fwd LOW  → 닫히는 중(CLOSING)
//       rvs LOW  → 열리는 중(OPENING)
//       둘 다 HIGH(정지) → 위치센서 top/mid/bot 조합으로 끝점 판정:
//         전부 감지     → 완전 폐쇄(CLOSED)
//         전부 비감지   → 완전 개방(OPEN)
//         그 외         → 중간 정지(STOPPED)
//
//   [채터링 방지]
//     - 모터 엣지: MOTOR_CHAT_MAX × interval 동안 유지 확인 후 확정
//     - 위치센서: 정지 순간 stable_read 로 samples 회 연속 동일할 때만 확정
//       → 접점 바운싱에 의한 STOPPED 오판 제거 (원본 버그 수정 계승)
//
//   [별도 태스크]
//     센서 폴링·판정은 FreeRTOS 태스크에서 수행 → 메인 loop / HomeSpan poll 과 독립.
//     상태 변화 시 등록된 콜백을 호출한다(HomeKit 서비스 갱신용).
//
//   (ParkGuard distance_sense.h 의 인터페이스 형태를 계승 — 감지 백엔드만 교체)
// =============================================================================
#pragma once

#include <Arduino.h>

class DoorSense {
public:
  // HomeKit CurrentDoorState 값과 동일하게 맞춘 enum
  enum State : uint8_t {
    ST_OPEN     = 0,
    ST_CLOSED   = 1,
    ST_OPENING  = 2,
    ST_CLOSING  = 3,
    ST_STOPPED  = 4,
    ST_UNKNOWN  = 255
  };

  // 상태 변화 콜백 - (이전 상태, 새 상태)
  typedef void (*ChangeCallback)(State prev, State now);

  // 측정 태스크 시작. setup()에서 한 번 호출
  static void begin();

  // GPIO 풀업/방향만 즉시 설정 (setup 최상단에서 먼저 호출 권장).
  //   부팅 직후 입력핀 부유 구간을 없애기 위해 begin()보다 앞서 부른다.
  //   중복 호출은 무해(idempotent).
  static void initPins();

  // 상태 변화 콜백 등록
  static void onChange(ChangeCallback cb);

  // === 현재 값 조회 ===
  static State    state();               // 확정된 현재 상태
  static bool     isMoving();            // OPENING/CLOSING 여부
  static uint32_t transitions();         // 누적 상태 전환 횟수
  static uint8_t  openPercent();         // 열린 정도 0/33/66/100 (%)
  static bool     isVentPosition();      // 정확히 1/3(top=L, mid=H, bot=H)인가
  static bool     obstructionDetected(); // 방해물 센서(GPIO42) 안정화 판정 (true=감지)
  static int      obstRaw();             // 원시값 (LOW=감지, 진단용)
  static const char* stateName(State s);

  // === 원시 센서값 조회 (진단/CLI) ===
  static int  topSensor();               // LOW=감지
  static int  midSensor();
  static int  botSensor();
  static int  fwdMotor();                // LOW=구동중
  static int  rvsMotor();

  // 상태/센서 출력
  static void printStatus(Print& out);

private:
  static void  taskLoop(void* arg);
  static int   stableReadPin(uint8_t pin, int samples, int intervalMs);  // 범용 안정화 읽기
  static int   stableReadPos(uint8_t pin);       // 위치센서 안정화 (200ms)
  static int   stableReadMotor(uint8_t pin);     // 모터센서 안정화 (200ms)
  static State classifyStopped();                // 정지 시 끝점 판정
  static void  updateMotorState();               // 모터센서 상시 안정화 판정
  static void  setState(State s);
};
