// =============================================================================
// time_provider.h — NTP 기반 실시간 + 시간 포맷 제공자
// -----------------------------------------------------------------------------
// 목적
//   - WiFi 연결 후 NTP 서버에서 한국 시간을 동기화하여 로그에 실시간 표시
//   - 동기화 전(부팅 직후, WiFi 연결 전)엔 millis() 경과시간으로 fallback
//   - app_log.cpp 의 formatTimestamp가 이 모듈에 위임
//
// 동기화 흐름
//   1) 부팅 직후: synced=false, 로그는 "00:01:23.456" (millis 경과)
//   2) WiFi 연결 후 begin() 호출: NTP 서버에 시간 요청
//   3) 응답 수신 (보통 1~3초): synced=true 전환
//   4) 이후 로그: "260509-14:23:45.123" (YYMMDD-HH:MM:SS.mmm)
//
// 표준시 오프셋은 Settings(gmtOffsetSec)에서 읽어 적용한다. 기본 KST(UTC+9).
// 설정에서 변경 시 applyTimezone()으로 재부팅 없이 즉시 반영된다.
// =============================================================================
#pragma once

#include <Arduino.h>

class TimeProvider {
public:
  // STA 모드 진입 후 호출. NTP 서버에 시간 동기화 요청.
  // 비동기 — 즉시 리턴, 실제 동기화는 백그라운드에서.
  static void begin();

  // 표준시 오프셋을 Settings에서 다시 읽어 즉시 적용 (재부팅 불필요).
  //   웹/CLI에서 gmtOffsetSec를 바꾼 직후 호출하면 이후 시각 표시에 바로 반영.
  static void applyTimezone();

  // 현재 동기화 상태
  static bool isSynced();

  // 마지막 동기화 시점 (millis). 동기화 전엔 0.
  static uint32_t lastSyncMs();

  // 로그용 타임스탬프 포맷.
  //   - synced=true:  "YYMMDD-HH:MM:SS.mmm"  (19자)
  //   - synced=false: "HH:MM:SS.mmm"          (12자, 부팅 후 경과시간)
  // bufsz는 최소 20 권장 (널 종료 포함).
  static void formatTimestamp(char* buf, size_t bufsz);

  // 단순 epoch 초 반환. 동기화 전엔 0.
  static time_t epochNow();
};
