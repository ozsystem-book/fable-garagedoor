// =============================================================================
// led_ctrl.cpp
// =============================================================================
#include "led_ctrl.h"
#include "app_config.h"
#include "app_log.h"
#include "sys_watchdog.h"
#include <Adafruit_NeoPixel.h>

// =====================================================================
// 내부 상태
// =====================================================================
// [색 순서/핀 — 보드 선택에 따름]
//   LED 핀(PIN_STATUS_LED)과 색순서(LED_COLOR_ORDER)는 app_config.h 상단의
//   ★보드 선택★ 블록에서 결정된다. 여기서 하드코딩하지 않는다.
//     DevKitC / LOLIN S3 Pro 모두 현재 NEO_GRB. 자가진단(부팅 시 R→G→B)이
//     실제로 그 순서로 보이면 맞는 설정이다. 뒤바뀌면 app_config.h 의
//     LED_COLOR_ORDER 를 조정한다(표는 app_config.h 참조).
static Adafruit_NeoPixel s_pixel(1, PIN_STATUS_LED, LED_COLOR_ORDER + NEO_KHZ800);

// 상태값은 volatile - 다른 태스크/ISR에서 setState() 가능
static volatile LedManager::State s_state    = LedManager::STATE_OFF;
static volatile uint8_t           s_brightness = 80;     // 기본 밝기 (0~255, 야간 고려 낮게)

// 일회성 blink 오버레이
static volatile bool     s_blinkActive = false;
static volatile uint8_t  s_blinkR = 0, s_blinkG = 0, s_blinkB = 0;
static volatile uint32_t s_blinkUntilMs = 0;

// 태스크 핸들 (디버그/제어용)
static TaskHandle_t s_taskHandle = nullptr;

// =====================================================================
// 감마 보정 테이블 (gamma 2.2)
// =====================================================================
//
// [왜 필요한가]
//   사람 눈은 밝기를 로그로 인식한다(Weber-Fechner). PWM duty 를 선형으로
//   올리면 어두운 구간에서 확 튀고 밝은 구간에서 뭉개져, "서서히 밝아진다"가
//   아니라 "초반에 훅 밝아졌다가 나중엔 변화가 없다"로 보인다.
//   사인파를 지각 레벨로 두고, 실제 duty 는 이 테이블을 통과시킨다.
//   → 프레임레이트를 올리는 것보다 체감 부드러움에 훨씬 크게 기여한다.
static const uint8_t GAMMA8[256] PROGMEM = {
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   1,
    1,   1,   1,   1,   1,   1,   1,   1,   1,   2,   2,   2,   2,   2,   2,   2,
    3,   3,   3,   3,   3,   4,   4,   4,   4,   5,   5,   5,   5,   6,   6,   6,
    6,   7,   7,   7,   8,   8,   8,   9,   9,   9,  10,  10,  11,  11,  11,  12,
   12,  13,  13,  13,  14,  14,  15,  15,  16,  16,  17,  17,  18,  18,  19,  19,
   20,  20,  21,  22,  22,  23,  23,  24,  25,  25,  26,  26,  27,  28,  28,  29,
   30,  30,  31,  32,  33,  33,  34,  35,  35,  36,  37,  38,  39,  39,  40,  41,
   42,  43,  43,  44,  45,  46,  47,  48,  49,  49,  50,  51,  52,  53,  54,  55,
   56,  57,  58,  59,  60,  61,  62,  63,  64,  65,  66,  67,  68,  69,  70,  71,
   73,  74,  75,  76,  77,  78,  79,  81,  82,  83,  84,  85,  87,  88,  89,  90,
   91,  93,  94,  95,  97,  98,  99, 100, 102, 103, 105, 106, 107, 109, 110, 111,
  113, 114, 116, 117, 119, 120, 121, 123, 124, 126, 127, 129, 130, 132, 133, 135,
  137, 138, 140, 141, 143, 145, 146, 148, 149, 151, 153, 154, 156, 158, 159, 161,
  163, 165, 166, 168, 170, 172, 173, 175, 177, 179, 181, 182, 184, 186, 188, 190,
  192, 194, 196, 197, 199, 201, 203, 205, 207, 209, 211, 213, 215, 217, 219, 221,
  223, 225, 227, 229, 231, 234, 236, 238, 240, 242, 244, 246, 248, 251, 253, 255,
};

// =====================================================================
// 공통 상수
// =====================================================================
//
// 호흡은 전 상태 공통 2초 주기로 통일한다. 상태마다 주기가 다르면 사용자는
// "색"과 "속도" 두 축을 동시에 외워야 한다. 축을 하나로 줄이고, 상태 구분은
// 색과 "움직임 유무"로만 한다.
#define LED_BREATHE_MS   2000

// =====================================================================
// 헬퍼: 사인 기반 부드러운 호흡 (감마 보정 적용)
// =====================================================================
//   tick   : ms 단위 경과시간
//   minVal : 가장 어두울 때의 duty. 0 으로 두면 바닥에서 완전히 꺼져
//            "호흡"이 아니라 "점멸"로 보이므로 항상 1 이상을 준다.
//   maxVal : 가장 밝을 때의 duty
static uint8_t breathe(uint32_t tick, uint16_t periodMs, uint8_t minVal, uint8_t maxVal) {
  const float phase = (float)(tick % periodMs) / (float)periodMs;   // 0.0~1.0
  const float s     = sinf(phase * 2.0f * PI);                      // -1~1
  const float n     = (s + 1.0f) * 0.5f;                            // 0~1  (지각 레벨)

  const uint8_t lvl  = (uint8_t)(n * 255.0f + 0.5f);
  const uint8_t duty = pgm_read_byte(&GAMMA8[lvl]);                 // 지각 -> 실제 duty

  return (uint8_t)(minVal + ((uint16_t)(maxVal - minVal) * duty) / 255);
}

// 깜빡임 (square wave). dutyPct = HIGH 비율 (0~100)
// 클래스 멤버 함수와 이름 충돌 방지를 위해 blinkPhase로 명명
static bool blinkPhase(uint32_t tick, uint16_t periodMs, uint8_t dutyPct) {
  uint32_t phase = tick % periodMs;
  return phase < (periodMs * dutyPct / 100);
}

// =====================================================================
// 패턴 렌더러
// =====================================================================
void LedManager::renderFrame(State s, uint32_t tick, uint8_t& r, uint8_t& g, uint8_t& b) {
  r = g = b = 0;

  switch (s) {
    // -----------------------------------------------------------------
    // [꺼짐]
    // -----------------------------------------------------------------
    case STATE_OFF:
      break;

    // -----------------------------------------------------------------
    // [진행 중] — 호흡 2초. "아직 확정되지 않았다, 곧 바뀐다"
    // -----------------------------------------------------------------
    case STATE_BOOT: {                       // 파랑 — 부팅 진행
      b = breathe(tick, LED_BREATHE_MS, 4, 180);
      break;
    }

    case STATE_AP: {                         // 보라 — 캡티브 포털 대기
      const uint8_t v = breathe(tick, LED_BREATHE_MS, 6, 140);
      r = v / 2;                             // 보라 = 빨강 + 파랑
      b = v;
      break;
    }

    case STATE_STA_CONN: {                   // 노랑 — WiFi 연결 시도
      const uint8_t v = breathe(tick, LED_BREATHE_MS, 6, 140);
      r = v;
      g = (uint8_t)((uint16_t)v * 3 / 4);
      break;
    }

    case STATE_DOOR_MOVING:                  // (하위호환) 방향 불명 이동 → 초록 호흡
    case STATE_DOOR_OPENING: {               // 초록 호흡 — 열리는 중
      // 부드럽게 차오르는 호흡. 최종 열림(초록 고정)과 색을 맞춰 방향을 직관화.
      g = breathe(tick, LED_BREATHE_MS, 20, 200);
      break;
    }

    case STATE_DOOR_CLOSING: {               // 빨강 호흡 — 닫히는 중
      // 최종 닫힘(빨강)과 색을 맞춤. 열림중(초록)과 확실히 구분된다.
      r = breathe(tick, LED_BREATHE_MS, 20, 200);
      break;
    }

    case STATE_ERROR: {                      // 빨강 — 센서/시스템 오류
      // 야간 상시 동작 기기이므로 점멸 대신 호흡. 눈에 띄되 거슬리지 않게.
      r = breathe(tick, LED_BREATHE_MS, 20, 255);
      break;
    }

    // -----------------------------------------------------------------
    // [확정 상태] — 고정 점등. 오래 유지되므로 움직이지 않는다.
    //   움직임은 주의를 끈다. 24시간 켜두는 기기에서 평상시 상태가
    //   움직이면 그 자체가 소음이 된다.
    // -----------------------------------------------------------------
    case STATE_DOOR_CLOSED:                  // 빨강 — 도어 완전 폐쇄(정상 대기)
      // 닫힘=정상이므로 은은하게. 단, 이중밝기 제거 후에도 보이도록 최소값을
      // 6→40 으로 올린다(라이브러리 setBrightness 80 스케일 후에도 인지 가능).
      r = 40;
      break;

    case STATE_DOOR_OPEN:                    // 초록 고정 — 도어 완전 개방
      g = 90;
      break;

    case STATE_DOOR_STOPPED:                 // 호박색 — 도어 중간 정지(주의)
      // 완전 개방/폐쇄가 아닌 중간 정지. 존재는 보이되 시선을 뺏지 않는
      // 고정 점등으로 둔다.
      r = 70;
      g = 26;
      break;

    case STATE_MANUAL:                       // 청록 — MANUAL 모드(예약)
      g = 30;
      b = 45;
      break;

    // -----------------------------------------------------------------
    // [즉각 피드백] — 유일한 깜빡임.
    //   사용자가 지금 손을 대고 있는 동안에만 쓴다. 손을 떼면 사라진다.
    // -----------------------------------------------------------------
    case STATE_BTN_HOLD: {                   // 주황 빠른 깜빡 — 버튼 카운트다운
      if (blinkPhase(tick, 250, 50)) { r = 255; g = 100; }
      break;
    }
  }
}

// =====================================================================
// 태스크 메인 루프
// =====================================================================
void LedManager::taskLoop(void* arg) {
  s_pixel.begin();
  s_pixel.setBrightness(s_brightness);

  // [부팅 자가진단] LOLIN S3 등에서 LED 배선/핀을 즉시 눈으로 확인.
  //   R→G→B 각 150ms 점등 후 소등. 여기서 색이 안 나오면 핀(38) 또는
  //   배선/전원 문제이지 상태 로직 문제가 아니다.
  s_pixel.setPixelColor(0, s_pixel.Color(255, 0, 0)); s_pixel.show(); vTaskDelay(pdMS_TO_TICKS(150));
  s_pixel.setPixelColor(0, s_pixel.Color(0, 255, 0)); s_pixel.show(); vTaskDelay(pdMS_TO_TICKS(150));
  s_pixel.setPixelColor(0, s_pixel.Color(0, 0, 255)); s_pixel.show(); vTaskDelay(pdMS_TO_TICKS(150));
  s_pixel.clear(); s_pixel.show();   // 초기 OFF

  uint32_t tickStart = millis();

  // [프레임레이트 30Hz]
  //   픽셀 1개짜리 상태등에 60Hz 는 과하다. show() 는 RMT 전송 후 래치를 위해
  //   300us 를 busy-wait 하므로, 프레임마다 고정 비용이 붙는다. 30Hz 로 낮춰도
  //   호흡/깜빡임 패턴은 육안으로 구분되지 않는다.
  const TickType_t frameDelay = pdMS_TO_TICKS(33);   // ~30Hz

  // [변화 없으면 전송 생략]
  //   TT_OFF(r=6), TT_IDLE, MANUAL 같은 고정색 상태에서는 매 프레임 같은 값을
  //   다시 밀어넣고 있었다. 실사용 시간의 대부분이 이 고정 상태이므로,
  //   dirty 체크 하나로 LED 태스크의 평상시 부하가 사실상 0 이 된다.
  //   단, 혹시 모를 글리치 복구를 위해 2초마다 한 번은 강제로 재전송한다.
  uint8_t  lastR = 0xFF, lastG = 0xFF, lastB = 0xFF;
  uint32_t lastShowMs = 0;
  uint8_t  br_applied = 0xFF;   // 마지막으로 라이브러리에 적용한 밝기

  for (;;) {
    uint32_t now = millis();
    uint32_t tick = now - tickStart;

    uint8_t r, g, b;
    renderFrame(s_state, tick, r, g, b);

    // blink 오버레이 - 진행 중이면 베이스 패턴 덮어씀
    if (s_blinkActive) {
      if ((int32_t)(now - s_blinkUntilMs) < 0) {
        r = s_blinkR; g = s_blinkG; b = s_blinkB;
      } else {
        s_blinkActive = false;
      }
    }

    // 전역 밝기는 NeoPixel 라이브러리의 setBrightness() 하나로만 적용한다.
    //   (예전엔 여기서 수동 스케일 r*br/255 를 또 곱해 '이중 적용'되었고,
    //    그 결과 어두운 색(DOOR_CLOSED r=6)이 0 으로 뭉개져 안 보였다.)
    //   밝기가 바뀌었으면 라이브러리에 반영.
    if (br_applied != s_brightness) {
      br_applied = s_brightness;
      s_pixel.setBrightness(s_brightness);
      lastR = lastG = lastB = 0xFF;   // 강제 재전송 유도
    }

    const bool changed  = (r != lastR) || (g != lastG) || (b != lastB);
    const bool periodic = (now - lastShowMs) >= 2000;
    if (changed || periodic) {
      lastR = r; lastG = g; lastB = b;
      lastShowMs = now;
      s_pixel.setPixelColor(0, s_pixel.Color(r, g, b));
      s_pixel.show();
    }

    // 와치독 heartbeat - LED 태스크가 살아있다는 신호
    // (show() 를 건너뛰어도 태스크는 살아 있으므로 무조건 갱신한다)
    Watchdog::heartbeatLed();

    vTaskDelay(frameDelay);
  }
}

// =====================================================================
// Public API
// =====================================================================
void LedManager::begin() {
  if (s_taskHandle) return;   // 이미 시작됨

  // NVS에 저장된 밝기 적용 (Settings::begin() 이전에 호출되어도 안전 - 기본값 사용)
  s_brightness = settings.ledBrightness();

  // 태스크 우선순위는 메인 loop(1)보다 살짝 낮게 - LED는 best-effort
  // 스택 크기는 NeoPixel show() 호출이 RMT 사용하므로 여유있게
  BaseType_t ok = xTaskCreatePinnedToCore(
    taskLoop,
    "LedTask",
    3072,
    nullptr,
    1,                  // priority
    &s_taskHandle,
    1                   // core 1 (메인 loop은 통상 core 1, 하지만 LED는 짧은 작업이라 OK)
  );

  if (ok != pdPASS) {
    LOGE("LED", "Failed to create LED task");
  } else {
    LOGI("LED", "LED task started");
  }
}

void LedManager::setState(State s) {
  if (s_state == s) return;
  s_state = s;
  LOGD("LED", "State -> %s", stateName(s));
}

void LedManager::blink(uint8_t r, uint8_t g, uint8_t b, uint16_t durationMs) {
  s_blinkR = r;
  s_blinkG = g;
  s_blinkB = b;
  s_blinkUntilMs = millis() + durationMs;
  s_blinkActive = true;
}

void LedManager::setBrightness(uint8_t b) {
  s_brightness = b;
}

const char* LedManager::stateName(State s) {
  switch (s) {
    case STATE_OFF:      return "OFF";
    case STATE_BOOT:     return "BOOT";
    case STATE_AP:       return "AP";
    case STATE_STA_CONN: return "STA_CONN";
    case STATE_DOOR_CLOSED:  return "DOOR_CLOSED";
    case STATE_DOOR_MOVING:  return "DOOR_MOVING";
    case STATE_DOOR_OPEN:    return "DOOR_OPEN";
    case STATE_DOOR_STOPPED: return "DOOR_STOPPED";
    case STATE_DOOR_OPENING: return "DOOR_OPENING";
    case STATE_DOOR_CLOSING: return "DOOR_CLOSING";
    case STATE_MANUAL:      return "MANUAL";
    case STATE_BTN_HOLD:    return "BTN_HOLD";
    case STATE_ERROR:       return "ERROR";
    default:             return "?";
  }
}
