// =============================================================================
// led_ctrl.h
//   상태 표시 RGB LED 매니저 (WS2812 / NeoPixel 단일 픽셀)
//
//   [동작]
//     - 별도 FreeRTOS 태스크에서 30Hz 폴링하며 패턴 렌더링
//       (색이 바뀐 프레임에서만 show() 전송 → 고정 상태에서는 부하 ~0)
//     - 메인 loop()와 독립적 → HomeSpan/Web 처리 중에도 LED 효과 끊김 없음
//     - 상태 변경은 setState() 한 줄 호출만 (atomic, mutex 불필요)
//
//   [설계 원칙 — 축을 두 개로 줄인다]
//     색      = 무슨 상태인가
//     움직임  = 확정된 상태인가, 진행 중인가
//
//     호흡(2초 공통) : 진행 중. 곧 다른 상태로 바뀐다
//     고정 점등      : 확정된 상태. 오래 유지된다
//     빠른 깜빡      : 사용자가 지금 손대고 있는 동안의 즉각 피드백 (유일하게 BTN_HOLD)
//
//     상태마다 호흡 주기를 다르게 두면 사용자가 "색"과 "속도"를 동시에
//     외워야 한다. 주기는 2초로 통일하고 구분은 색에 맡긴다.
//     밝기는 감마 2.2 보정을 거치므로 선형 램프보다 훨씬 매끄럽게 보인다.
//
//   [상태 → 시각 패턴 매핑]
//     ── 진행 중 (호흡 2초) ──────────────────────────────
//     STATE_BOOT         파랑    부팅 진행
//     STATE_AP           보라    캡티브 포털 대기 (WiFi 설정 필요)
//     STATE_STA_CONN     노랑    WiFi 연결 시도 중
//     STATE_DOOR_MOVING  초록 깜빡  도어 이동 중 (열림/닫힘)
//     STATE_ERROR        빨강    센서/시스템 오류
//
//     ── 확정 상태 (고정 점등) ────────────────────────────
//     STATE_DOOR_CLOSED  빨강 최소  도어 완전 폐쇄 (정상 대기, 야간 최소 밝기)
//     STATE_DOOR_OPEN    초록    도어 완전 개방
//     STATE_DOOR_STOPPED 호박    도어 중간 정지 (주의)
//     STATE_MANUAL       청록    MANUAL 모드 (예약)
//
//     ── 즉각 피드백 (빠른 깜빡) ──────────────────────────
//     STATE_BTN_HOLD     주황    버튼 길게 누름 카운트다운
//
//     STATE_OFF                  꺼짐
//
//   [의존성]
//     - Adafruit NeoPixel 라이브러리 (라이브러리 매니저에서 설치)
//
//   [확장]
//     상태를 늘리려면 enum 에 슬롯을 추가하고 renderFrame/stateName 에
//     case 를 더하면 된다.
// =============================================================================
#pragma once

#include <Arduino.h>

class LedManager {
public:
  enum State : uint8_t {
    STATE_OFF         = 0,
    STATE_BOOT        = 1,   // 부팅 진행 - 파랑
    STATE_AP          = 2,   // 캡티브 포털 대기 - 보라
    STATE_STA_CONN    = 3,   // WiFi 연결 시도 - 노랑

    // --- 도어 상태 색상 (색 슬롯) ---
    //   CLOSED  빨강 최소 (닫힘=정상 대기, 야간 눈부심 최소)
    //   OPENING 초록 호흡 (열리는 중 — 최종 열림=초록과 연결)
    //   CLOSING 빨강 호흡 (닫히는 중 — 최종 닫힘=빨강과 연결)
    //   OPEN    초록 고정 (완전 개방)
    //   STOPPED 호박 고정 (중간 정지 주의)
    STATE_DOOR_CLOSED  = 4,   // 빨강 매우 약하게
    STATE_DOOR_MOVING  = 6,   // (하위호환 유지) 초록 호흡 — OPENING 과 동일 취급
    STATE_DOOR_OPEN    = 7,   // 초록 고정
    STATE_DOOR_STOPPED = 11,  // 호박 고정 (중간 정지)
    STATE_DOOR_OPENING = 12,  // 초록 호흡 (열리는 중)
    STATE_DOOR_CLOSING = 13,  // 빨강 호흡 (닫히는 중)

    STATE_MANUAL      = 8,   // MANUAL 모드 - 청록 고정 (예약)
    STATE_BTN_HOLD    = 9,   // 버튼 길게 누름 - 주황 깜빡
    STATE_ERROR       = 10,  // 오류 - 빨강 호흡
  };

  // 태스크 시작. setup() 어디든 한 번만 호출
  static void begin();

  // 상태 변경 (메인 loop 어디서든 호출 가능, 태스크 동기화 불필요)
  static void setState(State s);

  // 일회성 깜빡임 (현재 상태 유지하면서 잠깐 다른 색 표시 - 향후 확장)
  // (예약: 향후 추가 패턴용)
  static void blink(uint8_t r, uint8_t g, uint8_t b, uint16_t durationMs);

  // 전역 밝기 조정 (0~255). 야간엔 낮춰 사용 권장
  static void setBrightness(uint8_t b);

  // 디버그 - 현재 상태 이름
  static const char* stateName(State s);

private:
  // FreeRTOS 태스크 함수
  static void taskLoop(void* arg);

  // 패턴 렌더러 - 매 프레임 호출되어 (r,g,b) 결정
  static void renderFrame(State s, uint32_t tick, uint8_t& r, uint8_t& g, uint8_t& b);
};
