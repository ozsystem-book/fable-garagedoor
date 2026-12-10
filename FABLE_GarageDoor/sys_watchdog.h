// =============================================================================
// sys_watchdog.h
//   진단형 SW 와치독 - 진짜 hang 상태일 때만 재부팅
//
//   [철학]
//     주기적 재부팅 X. 홈 앱 "응답 없음" 깜빡임 최소화.
//     진짜 멈춘 게 확실할 때만 살린다.
//
//   [감시 지표]
//     - LED 태스크 heartbeat (별도 태스크라 메인 loop 정지와 독립)
//     - 메인 loop heartbeat
//     - HomeSpan poll heartbeat
//     - WiFi 연결 상태
//
//   [재부팅 정책]
//     - LED + Loop 둘 다 30초 이상 정지 → 즉시 재부팅 (확실한 hang)
//     - WiFi 끊김 5분 + 재연결 5회 실패 → WiFi만 재시작 (재부팅 회피)
//     - 단일 지표만 이상 → 로그만 남기고 모니터링 지속
//
//   [부팅 사유 추적]
//     - 매 재부팅 시 사유 NVS 기록 (마지막 5건 ring buffer)
//     - ESP 자체 reset_reason도 함께 로깅
//     - CLI "wdt history" 로 조회
//
//   책 매핑:
//     - Ch 15: Watchdog — 사유 추적 ring buffer
// =============================================================================
#pragma once

#include <Arduino.h>

class Watchdog {
public:
  // 재부팅 사유 코드
  enum Reason : uint8_t {
    REASON_UNKNOWN     = 0,
    REASON_POWER_ON    = 1,
    REASON_USER_REBOOT = 2,   // CLI/Web에서 명시적 reboot
    REASON_FACTORY     = 3,   // factory reset 직후
    REASON_HW_WDT      = 4,   // ESP 내장 하드웨어 와치독 트리거
    REASON_SW_WDT_HANG = 5,   // 우리가 hang 감지하여 재부팅
    REASON_BROWNOUT    = 6,   // 전원 dip
    REASON_PANIC       = 7,   // 커널 패닉
    REASON_EXCEPTION   = 8,   // 예외 (null pointer 등)
    REASON_WIFI_FAIL   = 9,   // WiFi 영구 실패 (재연결 X)
    REASON_OTA         = 10,  // (예약) OTA 후 재부팅
  };

  // 부팅 직후 호출 - 이전 부팅 사유 로드 + ESP reset reason 매핑
  static void begin();

  // 매 loop()에서 호출 - 모니터링 + heartbeat 갱신
  static void poll();

  // 각 모듈에서 heartbeat 신호
  // (호출 비용 거의 0, atomic 단일 변수 갱신)
  static void heartbeatLed();         // LED 태스크에서
  static void heartbeatLoop();        // 메인 loop에서
  static void heartbeatHomeSpan();    // homeSpan.poll() 직후
  static void heartbeatWifiOk();      // WiFi 연결 확인 시

  // WiFi 감시 활성/비활성. AP 모드(STA 자격증명 없음)에서는 비활성화해야
  // 한다. 안 그러면 "STA 미연결"을 장애로 오판해 재연결·재부팅을 반복한다.
  static void setWifiMonitorEnabled(bool en);

  // 명시적 재부팅 (사유 기록 후 ESP.restart)
  static void requestReboot(Reason r);

  // CLI에서 사용 - 재부팅 이력 출력
  static void printHistory(Print& out);

  // 현재 상태 출력 (status 명령에서 호출)
  static void printStatus(Print& out);

  // 마지막 부팅 사유
  static Reason lastBootReason();
  static const char* reasonName(Reason r);

  // 전원 인가 이후 누적 부팅 횟수 (RTC 메모리 기반, 정전 시 리셋)
  static uint32_t bootCount();

private:
  static void recordReason(Reason r);
  static Reason mapEspResetReason();
};
