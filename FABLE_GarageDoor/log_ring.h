// =============================================================================
// log_ring.h
//   메모리 순환 로그 버퍼 - 최근 N라인 보관, Web Console 로그 탭 소스
//
//   [설계]
//     - 고정 크기 ring buffer (RING_LOG_SIZE 라인 = 256)
//     - 각 라인은 최대 LOG_LINE_MAX 길이 (200자)
//     - 단조 증가 sequence 번호 부여 → 클라이언트가 since=N 으로 폴링
//     - Logger::log() 가 매 호출 시 RingLog::push() 호출
//
//   [동시성]
//     - LED 태스크/메인 loop/HomeSpan 모두 Logger 호출 가능 → mutex 필요
//     - 단일 portMUX critical section으로 짧게 보호
//     - 읽기는 read-only이므로 sequence를 atomic하게 캡처 후 인덱스 계산
//
//   [메모리]
//     - 256 * 200 = 51KB 정적. PSRAM이 8MB 있으니 부담 없음
//     - 그래도 절약을 위해 라인 길이는 실제 길이만큼만 사용
//
//   책 매핑:
//     - Ch 12.2: Web Console 로그 탭 소스
// =============================================================================
#pragma once

#include <Arduino.h>
#include "app_config.h"

#define LOG_LINE_MAX  200

class RingLog {
public:
  static void begin();

  // 한 줄 추가. 길이 초과는 자름. 개행 자동 제거.
  static void push(const char* line);

  // 현재까지 누적된 sequence (마지막 push 직후 값)
  static uint32_t currentSeq();

  // since 이후 새 로그를 dest에 텍스트로 기록.
  // 라인 끝마다 \n 추가. 한 번에 maxLines 까지만.
  // 반환값: 새로 출력된 라인 수
  // out_lastSeq: 마지막으로 출력한 라인의 seq (다음 폴링 since 값)
  static size_t dumpSince(uint32_t since, Print& dest, size_t maxLines, uint32_t& out_lastSeq);

  // JSON 형식으로 dump - Web /api/log 응답용
  // {"seq":N,"lines":[{"s":seq,"t":"timestr","msg":"..."}]}
  static void dumpJson(uint32_t since, Print& dest, size_t maxLines);

  // 전체 비우기 (Web 로그 탭 "지우기" 버튼)
  static void clear();
};
