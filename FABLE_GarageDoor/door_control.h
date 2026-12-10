// =============================================================================
// door_control.h
//   릴레이 펄스 기반 차고문 제어 (열기 / 닫기 / 정지)
//
//   [출력 구성 — 원본 EspHap_GarageDoor 계승]
//     RELAY_PIN      공용 트리거 릴레이
//     OPEN_DEDICATE  열기 전용 라인
//     CLOSE_DEDICATE 닫기 전용 라인
//   모두 Active-HIGH. 한 동작 = RELAY + 해당 전용핀을 RELAY_PULSE_MS 동안 함께 HIGH.
//
//   [정지]
//     원본 click_stop_door() 계승 — 이동 중 반대 명령이 오면 OPEN_DEDICATE 를
//     한 번 눌러 모터를 멈춘다(현장 리모컨 동작을 모사).
//
//   [Fail-Safe]
//     begin() 에서 전 출력 LOW 확정. 부팅 중 오동작 방지.
//
//   [블로킹]
//     펄스는 RELAY_PULSE_MS(200ms) 블로킹. HomeKit 콜백 컨텍스트에서 호출되며
//     이 정도 지연은 원본과 동일하게 허용된다.
// =============================================================================
#pragma once

#include <Arduino.h>
#include "door_sense.h"

class DoorControl {
public:
  static void begin();          // 출력 초기화 (전 출력 LOW)

  // 목표 상태로 제어. 현재 상태를 참조해 적절한 전용핀으로 펄스.
  //   target: DoorSense::ST_OPEN 또는 ST_CLOSED
  //   반환: 실제로 펄스를 냈으면 true (이미 목표거나 무시된 경우 false)
  static bool driveTo(DoorSense::State target);

  // 이동 중 정지 (fail-safe: 항상 OPEN 버튼)
  static void stop();

  // 환기 모드 — 문을 1/3(bottom 센서까지)만 열고 멈춘다.
  //   [시퀀스] 닫힘 상태에서만 시작 → OPEN 펄스 → bottom LOW 감지 즉시
  //            CLOSE 펄스(이동 중 반대버튼=정지) → 최종 위치 확인.
  //   [실패 처리] 타이밍이 빗나가 1/3 이 아니면 로그만 남기고 재시도하지 않음.
  //   비동기: 별도 태스크에서 수행하므로 즉시 반환. 이미 진행 중이면 무시.
  //   반환: 시작했으면 true, (닫힘 아님/이미 진행 중이라) 시작 못하면 false.
  static bool startVentMode();

  // 환기 모드 진행 여부 (웹 UI 표시용)
  static bool ventInProgress();

private:
  static void relayWrite(bool on);
  static void pulse(uint8_t dedicatePin);   // RELAY + 전용핀 동시 펄스
  static void ventTask(void* arg);          // 환기 모드 상태 머신 태스크
};
