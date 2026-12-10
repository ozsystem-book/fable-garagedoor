// =============================================================================
// wifi_portal.h
//   AP 모드에서 동작하는 WiFi 설정 캡티브 포털
//   - WiFi 스캔 → 목록 표시 → 선택 → PW 입력 → 저장 → 재부팅
//   - DNS 하이재킹: 모든 도메인을 192.168.4.1로 응답
//     → iOS/Android의 캡티브 감지가 자동으로 페이지를 띄움
//   - 단일 페이지 SPA, 다크/라이트 자동
//
//   [의존성]
//     - WebServer (ESP32 내장)
//     - DNSServer (ESP32 내장)
//     → 외부 라이브러리 0개
//
//   [라우트]
//     /                 메인 페이지 (HTML)
//     /api/scan         JSON: WiFi 스캔 결과
//     /api/save         POST: SSID/PW 저장 후 재부팅
//     /generate_204     Android 캡티브 감지 → / 리다이렉트
//     /hotspot-detect   iOS 캡티브 감지 → / 리다이렉트
//     /*                404 대신 / 리다이렉트
//
//   책 매핑:
//     - Ch 11: WifiManager + Captive Portal
// =============================================================================
#pragma once

#include <Arduino.h>

class CaptivePortal {
public:
  // AP 모드 시작 후 호출. WebServer + DNSServer 시작
  static void begin();

  // main loop()에서 매번 호출 - DNS/HTTP 요청 처리
  static void poll();

  // AP 시작 후 경과 시간 (재부팅 타이머용)
  static uint32_t uptimeMs();
};
