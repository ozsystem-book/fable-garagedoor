// =============================================================================
// gpio_scan.h
//   미사용 GPIO 스캐너 — 어느 핀에 미지의 센서가 물려 있는지 찾는 진단 도구
//
//   [용도]
//     보드에 물려 있지만 코드가 모르는 센서(예: 물체감지 인터럽트 라인)를
//     찾기 위해, 사용하지 않는 GPIO 를 전부 INPUT_PULLUP 으로 잡고 값을 읽어
//     웹/CLI 에 표시한다. 평소 HIGH 이다가 물체 감지 시 LOW 로 바뀌는 핀을
//     눈으로 찾을 수 있다.
//
//   [안전]
//     플래시/USB/UART/스트래핑 등 건드리면 안 되는 핀은 스캔 목록에서 제외.
//     이미 프로젝트가 사용 중인 핀도 제외(중복 pinMode 방지).
//
//   [사용법]
//     begin()  : 스캔 대상 핀을 INPUT_PULLUP 으로 설정
//     poll()   : 현재 값을 읽어 내부 스냅샷 갱신 + LOW 로 바뀐 핀 로그
//     각 핀의 현재값/변화여부는 web_console 이 JSON 으로 노출
// =============================================================================
#pragma once

#include <Arduino.h>

class GpioScan {
public:
  // 스캔 대상 핀 하나의 상태
  struct PinState {
    uint8_t  gpio;
    bool     level;      // 현재 읽은 값 (true=HIGH)
    bool     everLow;    // 부팅 후 한 번이라도 LOW 였는지 (센서 후보 표시)
    uint32_t lowCount;   // LOW 로 떨어진 횟수 (채터링/트리거 빈도)
  };

  static void begin();                 // 스캔 대상 핀 INPUT_PULLUP 설정
  static void poll();                  // 값 갱신 (메인 loop에서 주기 호출)

  static size_t count();               // 스캔 대상 핀 개수
  static const PinState* states();     // 스냅샷 배열 (count()개)

  static void printStatus(Print& out); // CLI 출력용
  static void resetCounters();         // everLow/lowCount 초기화

private:
  static void scanOnce();
};
