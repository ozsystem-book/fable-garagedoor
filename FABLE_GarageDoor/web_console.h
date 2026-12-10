// =============================================================================
// web_console.h
//   STA 모드 운영 중 웹 기반 제어 콘솔
//   - 포트 8080 (HomeSpan 80번과 분리)
//   - 5탭 SPA: 상태 / 기기 / 제어 / 로그 / 설정
//   - 다크/라이트 자동 + 수동 토글
//
//   [라우트]
//     /                메인 SPA (HTML)
//     /api/status      시스템 상태 JSON
//     /api/log?since=N 로그 폴링 (단순 long-poll)
//     /api/control     도어 제어(open/close/stop) / 하드웨어 테스트
//     /api/cli         CLI 명령 실행
//     /api/config      설정 조회/저장
//     /api/wifi        WiFi 자격증명 변경 (재부팅 동반)
//     /api/wifi-scan   주변 WiFi 스캔 (5초 동기)
//     /api/devices     페어링된 컨트롤러 목록
//     /api/mail-test   테스트 메일 발송
//     /api/reset       재부팅 / 초기화류
//
//   [의존성]
//     - WebServer (ESP32 코어 내장)
//     → 외부 라이브러리 0개
//
//   책 매핑:
//     - Ch 12: WebConsole 5탭 SPA
// =============================================================================
#pragma once

#include <Arduino.h>

class WebConsole {
public:
  // 시작. STA 연결 후에 호출 (homeSpan.begin 이후)
  static void begin();

  // 매 메인 loop()에서 호출
  static void poll();

  // 현재 접속된 클라이언트 수 (= 사용 중 LWIP 소켓 수)
  static uint8_t clientCount();

  // === 네트워크 자원 진단 ===
  //   웹만 접속 불가 / 웹만 갱신 안 됨 증상의 1순위 원인은 소켓 고갈이다.
  //   HomeSpan(HAP), mDNS, WebServer, NTP, SMTP 가 같은 풀을 공유한다.
  static uint8_t socketsUsed();
  static uint8_t socketsMax();
  static void    printNetStatus(Print& out);
};
