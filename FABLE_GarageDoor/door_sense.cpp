// =============================================================================
// door_sense.cpp
//   위치센서 + 모터방향센서 기반 차고문 상태 추종 (원본 로직 계승 + 채터링 수정)
// =============================================================================
#include "door_sense.h"
#include "app_config.h"
#include "app_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// ---- 내부 상태 ----
static volatile DoorSense::State s_state = DoorSense::ST_UNKNOWN;
static DoorSense::ChangeCallback s_cb = nullptr;
static volatile uint32_t s_transitions = 0;

// 모터센서 상시 안정화용: 마지막으로 '확정된' 안정 레벨 (0xFF=부팅 미초기화)
static int s_stableFwd = 0xFF;
static int s_stableRvs = 0xFF;

// 정지 직후 반대방향 마스킹 타이머 (0 = 마스킹 없음)
//   한쪽이 정지(ACTIVE→INACTIVE)로 확정된 시각. 이후 MOTOR_REVERSE_MASK_MS
//   동안 반대 채널의 새 ACTIVE 를 무시한다.
static uint32_t s_fwdStopMs = 0;   // FWD 가 정지한 시각
static uint32_t s_rvsStopMs = 0;   // RVS 가 정지한 시각

// =====================================================================
// 범용 안정화 읽기
//   samples 회 연속 동일할 때만 확정. 흔들리면 카운터 리셋 후 재시도.
//   태스크 컨텍스트에서 호출되므로 vTaskDelay 사용 가능.
//   → 유지시간(samples×interval) 미만의 스파이크는 자동으로 걸러진다.
// =====================================================================
int DoorSense::stableReadPin(uint8_t pin, int samples, int intervalMs) {
  int v = digitalRead(pin);
  int cnt = 0;
  while (cnt < samples) {
    vTaskDelay(pdMS_TO_TICKS(intervalMs));
    int r = digitalRead(pin);
    if (r == v) {
      cnt++;
    } else {
      v = r;
      cnt = 0;
    }
  }
  return v;
}

// 위치센서 안정화 (200ms) — 접점 바운싱 제거
int DoorSense::stableReadPos(uint8_t pin) {
  return stableReadPin(pin, POS_STABLE_SAMPLES, POS_STABLE_INTERVAL);
}

// 모터센서 안정화 (200ms) — 정지 시 역기전력 스파이크 제거
int DoorSense::stableReadMotor(uint8_t pin) {
  return stableReadPin(pin, MOTOR_STABLE_SAMPLES, MOTOR_STABLE_INTERVAL);
}

// =====================================================================
// 정지 상태에서 끝점 판정 (안정화된 위치센서로)
//
//   [물리 구조 — 수은 틸트 센서 3개, 도어 1/3 지점마다 부착]
//     도어가 닫히면 3개 센서 모두 접점 OPEN → INPUT_PULLUP 이라 전부 HIGH.
//     도어가 열리며 각 센서 지점을 지날 때 수은이 접점을 GND 로 붙임 → LOW.
//     즉 "LOW 인 센서 개수 = 열린 정도".
//
//        LOW 개수   위치            상태
//        --------   -------------   ----------
//          0        완전 닫힘        CLOSED   (top=H mid=H bot=H)
//          1        약 1/3 열림      STOPPED  (bot=L)
//          2        약 2/3 열림      STOPPED  (bot=L mid=L)
//          3        완전 열림        OPEN     (top=L mid=L bot=L)
//
//   부팅/정지 시 방향 정보가 없어도 센서 상태만으로 위치가 완전히 결정된다.
//   (원본의 방향별 비대칭 판정보다 물리적으로 정확 — 방향 무관 통합 판정)
// =====================================================================
DoorSense::State DoorSense::classifyStopped() {
  int t = stableReadPos(PIN_DOOR_TOP);
  int m = stableReadPos(PIN_DOOR_MID);
  int b = stableReadPos(PIN_DOOR_BOT);

  int lowCount = (t == LOW) + (m == LOW) + (b == LOW);  // 열린 정도(0~3)

  if (lowCount == 3) return ST_OPEN;      // 완전 개방
  if (lowCount == 0) return ST_CLOSED;    // 완전 폐쇄
  return ST_STOPPED;                      // 1~2개 = 부분 개방(중간 정지)
}

// =====================================================================
// 열린 정도 백분율 (0=닫힘, 100=완전개방)
//   LOW 개수를 기반으로 대략적 개방률 반환. 진단/표시용.
// =====================================================================
uint8_t DoorSense::openPercent() {
  int t = digitalRead(PIN_DOOR_TOP);
  int m = digitalRead(PIN_DOOR_MID);
  int b = digitalRead(PIN_DOOR_BOT);
  int lowCount = (t == LOW) + (m == LOW) + (b == LOW);
  return (uint8_t)(lowCount * 100 / 3);   // 0/33/66/100
}

// 정확히 1/3 환기 위치인가? top 만 LOW(감지), mid/bot 은 HIGH.
//   (문이 열리며 위→아래 순으로 LOW 가 되므로, 1/3 = top 만 내려온 상태)
bool DoorSense::isVentPosition() {
  return (digitalRead(PIN_DOOR_TOP) == LOW) &&
         (digitalRead(PIN_DOOR_MID) == HIGH) &&
         (digitalRead(PIN_DOOR_BOT) == HIGH);
}

// 방해물 센서(GPIO42) 안정화 판정.
//   OBST_SENSOR_ACTIVE(LOW) 가 OBST_STABLE_SAMPLES 회 연속일 때만 '감지' 확정.
//   짧은 노이즈 스파이크는 무시된다. HomeKit 반영 여부는 호출자가 판단.
bool DoorSense::obstructionDetected() {
  int v = stableReadPin(PIN_OBSTRUCTION, OBST_STABLE_SAMPLES, OBST_STABLE_INTERVAL);
  return (v == OBST_SENSOR_ACTIVE);
}

int DoorSense::obstRaw() {
  return digitalRead(PIN_OBSTRUCTION);
}

// =====================================================================
// 모터 센서 상시 안정화 판정 (엣지 방식 → 상시 안정화 전환)
//
//   [노이즈 대응 핵심]
//   매 폴마다 각 모터센서를 stableReadMotor()로 200ms 안정화해 '진짜 레벨'을
//   얻는다. 그 안정 레벨이 직전 확정값과 다를 때만 상태를 전이한다.
//   → 정지 시점 역방향 전류가 200ms 미만이면 애초에 안정 레벨로 확정되지
//     않으므로 무시된다.
//
//   [정지 직후 반대방향 마스킹]
//   한쪽이 정지로 확정되면 그 시각을 기록하고, MOTOR_REVERSE_MASK_MS 동안
//   반대 채널의 ACTIVE 전이를 억제한다. 정지 순간 유도되는 역전류가 반대
//   채널을 순간 구동으로 오인하는 것을 이중으로 차단한다.
//
//   우선순위: 한 폴에서 FWD 를 먼저 처리하고 RVS 를 처리하되, 정지 확정 시
//   반대방향 마스킹 타이머를 세팅한다.
// =====================================================================
void DoorSense::updateMotorState() {
  uint32_t now = millis();

  // 각 모터센서를 200ms 안정화해 진짜 레벨 확보 (LOW=구동중).
  int fwd = stableReadMotor(PIN_MOTOR_FWD);
  int rvs = stableReadMotor(PIN_MOTOR_RVS);

  bool fwdActive = (fwd == DOOR_SENSOR_ACTIVE);   // 닫힘 구동 중
  bool rvsActive = (rvs == DOOR_SENSOR_ACTIVE);   // 열림 구동 중

  // =====================================================================
  // 핵심 원칙 (하드웨어 사실):
  //   모터가 구동 중이면 '방향'은 모터센서만으로 결정된다. 위치센서는 보지 않는다.
  //     FWD active → 닫히는 중(CLOSING)
  //     RVS active → 열리는 중(OPENING)
  //   위치센서(classifyStopped)는 '둘 다 정지'일 때, 즉 어디서 멈췄는지
  //   (완전개폐/중간정지)를 판정할 때만 사용한다.
  //
  //   ※ 이동 중에는 절대 classifyStopped 를 부르지 않는다. (구동 중 위치센서는
  //     전환 중간값이라 OPEN/CLOSED 오판을 유발한다 — 예: 닫는 중 OPEN 오탐)
  // =====================================================================

  // ---- 구동 중: 방향만 반영 ----
  if (fwdActive && !rvsActive) {
    // 최근 RVS 정지 직후의 역전류 오인 방지 마스킹
    if (s_rvsStopMs != 0 && (now - s_rvsStopMs) < MOTOR_REVERSE_MASK_MS) {
      // 마스킹 구간: 확정 보류
    } else {
      if (s_state != ST_CLOSING) { LOGD("DOOR", "Motor FWD -> CLOSING"); setState(ST_CLOSING); }
    }
    s_stableFwd = fwd; s_stableRvs = rvs;
    return;
  }
  if (rvsActive && !fwdActive) {
    if (s_fwdStopMs != 0 && (now - s_fwdStopMs) < MOTOR_REVERSE_MASK_MS) {
      // 마스킹 구간: 확정 보류
    } else {
      if (s_state != ST_OPENING) { LOGD("DOOR", "Motor RVS -> OPENING"); setState(ST_OPENING); }
    }
    s_stableFwd = fwd; s_stableRvs = rvs;
    return;
  }

  // ---- 둘 다 active (비정상: 동시 구동 불가) → 무시하고 이전 상태 유지 ----
  if (fwdActive && rvsActive) {
    LOGW("DOOR", "Both motor sensors active (impossible) — ignoring");
    return;
  }

  // ---- 둘 다 정지(HIGH) → 방금 멈췄으면 정지시각 기록 후 위치로 끝점 판정 ----
  // 직전이 구동 상태였다면(정지 전환) 반대방향 마스킹 타이머 세팅.
  bool wasMoving = (s_state == ST_CLOSING || s_state == ST_OPENING);
  if (wasMoving) {
    if (s_state == ST_CLOSING) s_fwdStopMs = now;   // 닫다가 정지
    else                       s_rvsStopMs = now;   // 열다가 정지
    LOGD("DOOR", "Motor stopped -> classify by position");
  }
  s_stableFwd = fwd; s_stableRvs = rvs;

  // 정지 상태에서 위치센서로 끝점 판정 (완전개폐 or 중간정지)
  State pos = classifyStopped();
  if (pos != s_state) setState(pos);
}

// =====================================================================
// 상태 변경 + 콜백
// =====================================================================
void DoorSense::setState(State s) {
  State prev = s_state;
  if (s == prev) return;
  s_state = s;
  s_transitions++;
  if (s_cb) s_cb(prev, s);
}

// =====================================================================
// 측정 태스크
// =====================================================================
void DoorSense::taskLoop(void* arg) {
  (void)arg;
  for (;;) {
    updateMotorState();
    // updateMotorState 내부에서 이미 최대 ~400ms(FWD+RVS 안정화) 소요될 수
    // 있으나, 흔들리지 않는 정상 상태에서는 실제 대기가 매우 짧다.
    // 추가 폴 간격은 최소화한다.
    vTaskDelay(pdMS_TO_TICKS(DOOR_POLL_MS));
  }
}

// =====================================================================
// 시작
// =====================================================================
// =====================================================================
// GPIO 풀업/방향만 즉시 설정 (부팅 최상단에서 호출)
//   입력핀 부유 구간을 최소화하기 위해 begin()과 분리. 중복 호출 무해.
// =====================================================================
void DoorSense::initPins() {
  static bool s_done = false;
  if (s_done) return;              // idempotent

  // 위치·모터 센서 입력 (원본 fable_gpio_init 계승)
  pinMode(PIN_DOOR_TOP,  INPUT_PULLUP);
  pinMode(PIN_DOOR_MID,  INPUT_PULLUP);
  pinMode(PIN_DOOR_BOT,  INPUT_PULLUP);
  pinMode(PIN_MOTOR_FWD, INPUT_PULLUP);
  pinMode(PIN_MOTOR_RVS, INPUT_PULLUP);

  // 운영 모드 핀 (원본 OPMODE 계승) — INPUT_PULLUP 으로 HIGH 보장.
  pinMode(PIN_OPMODE, INPUT_PULLUP);

  // 예약 핀(원본 OPEN/CLOSE_SENSOR) — 부유 방지 풀업.
  pinMode(PIN_RSVD_OPEN_SNS,  INPUT_PULLUP);
  pinMode(PIN_RSVD_CLOSE_SNS, INPUT_PULLUP);

  // 페어링 해제 버튼 (원본 UNPARING_PIN 계승) — 메인 loop 에서 폴링.
  pinMode(PIN_UNPAIR, INPUT_PULLUP);

  // 방해물 센서 (GPIO42, LOW=감지) — 설정 ON 일 때만 HomeKit 에 반영.
  //   핀은 항상 풀업으로 잡아두고, 읽기/연동 여부는 상위에서 판단.
  pinMode(PIN_OBSTRUCTION, INPUT_PULLUP);

  s_done = true;
}

// =====================================================================
// 시작
// =====================================================================
void DoorSense::begin() {
  // 핀 풀업이 아직 안 됐으면 지금이라도 확정 (setup 최상단에서 이미
  // 불렀다면 idempotent 하게 무시됨).
  initPins();

  // OPMODE 확인 (풀업 안정화 후)
  delayMicroseconds(50);
  if (digitalRead(PIN_OPMODE) == LOW) {
    LOGW("DOOR", "OPMODE=LOW detected (alt sensor mode) — not supported, "
                 "using position+motor sensing anyway");
  }

  // 부팅 시점 현재 상태 즉시 확정 (안정화 읽기)
  // 부팅 시점 현재 상태 즉시 확정 (안정화 읽기)
  //   모터 극성(원본 계승): 구동 중 = LOW.
  //     fwd LOW → 닫히는 중(CLOSING), rvs LOW → 열리는 중(OPENING).
  //     둘 다 HIGH(정지) → 위치센서로 끝점 판정(classifyStopped).
  int fwd = stableReadMotor(PIN_MOTOR_FWD);
  int rvs = stableReadMotor(PIN_MOTOR_RVS);
  if (fwd == DOOR_SENSOR_ACTIVE) {          // LOW = 정방향(닫힘) 구동 중
    s_state = ST_CLOSING;
  } else if (rvs == DOOR_SENSOR_ACTIVE) {   // LOW = 역방향(열림) 구동 중
    s_state = ST_OPENING;
  } else {
    s_state = classifyStopped();
  }
  s_stableFwd = fwd;
  s_stableRvs = rvs;

  LOGI("DOOR", "Initial state: %s", stateName(s_state));

  // 감지 태스크 (코어 0, 우선순위 2)
  xTaskCreatePinnedToCore(taskLoop, "door_sense", 4096, nullptr, 2, nullptr, 0);
}

void DoorSense::onChange(ChangeCallback cb) { s_cb = cb; }

// =====================================================================
// 조회
// =====================================================================
DoorSense::State DoorSense::state()      { return s_state; }
bool     DoorSense::isMoving()           { return s_state == ST_OPENING || s_state == ST_CLOSING; }
uint32_t DoorSense::transitions()        { return s_transitions; }
int      DoorSense::topSensor()          { return digitalRead(PIN_DOOR_TOP); }
int      DoorSense::midSensor()          { return digitalRead(PIN_DOOR_MID); }
int      DoorSense::botSensor()          { return digitalRead(PIN_DOOR_BOT); }
int      DoorSense::fwdMotor()           { return digitalRead(PIN_MOTOR_FWD); }
int      DoorSense::rvsMotor()           { return digitalRead(PIN_MOTOR_RVS); }

const char* DoorSense::stateName(State s) {
  switch (s) {
    case ST_OPEN:    return "OPEN";
    case ST_CLOSED:  return "CLOSED";
    case ST_OPENING: return "OPENING";
    case ST_CLOSING: return "CLOSING";
    case ST_STOPPED: return "STOPPED";
    default:         return "UNKNOWN";
  }
}

void DoorSense::printStatus(Print& out) {
  out.printf("Door state : %s\r\n", stateName(s_state));
  out.printf("Position   : top=%d mid=%d bot=%d  (LOW count = open level)\r\n",
             topSensor(), midSensor(), botSensor());
  out.printf("Open level : %u%%  (0=closed, 33/66=partial, 100=open)\r\n", openPercent());
  out.printf("Motor      : fwd=%d rvs=%d  (LOW=driving)\r\n", fwdMotor(), rvsMotor());
  out.printf("Transitions: %u\r\n", (unsigned)s_transitions);
}
