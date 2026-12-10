// =============================================================================
// serial_cli.h
//   CLI 명령 시스템 - {cmd, func, help} 구조체 배열 패턴
//   - 명령 입력은 Web Console 전용 (POST /api/cli)
//   - 출력은 Print& 인자로 추상화 → Web 응답 / 내부 버퍼 어디든 가능
//
//   [Serial을 쓰지 않는 이유]
//     homeSpan.poll()이 Serial을 직접 폴링하며 단문자 명령을 처리한다.
//     우리 CLI가 같은 스트림을 read()하면 서로 문자를 훔쳐가 양쪽 다 깨진다.
//     따라서 Serial = HomeSpan 전용, CLI = Web Console 전용으로 분리한다.
//     Cli::handleSerial()은 인터페이스 호환을 위해 남겨둔 no-op이다.
//
//   [실행 흐름]
//     1) Web Console이 POST /api/cli 로 명령 문자열 수신
//     2) parseAndDispatch() 호출
//     3) 명령 토큰화 → CLI_TABLE 검색 → 매칭 함수 호출
//
//   책 매핑:
//     - Ch 13: CLI Commands (Web Console 전용)
//     - 부록 I: HomeSpan의 Serial 점유와 역할 분리
// =============================================================================
#pragma once

#include <Arduino.h>

// CLI 명령 함수 시그니처
//   argc: 인자 개수 (argv[0]은 명령 자체)
//   argv: 인자 배열 (NULL terminated 아님, argc로 판단)
//   out:  출력 스트림 (Serial 또는 Web 응답)
//   반환값: 0=성공, 음수=오류 (호출자에게 의미 있는 코드)
typedef int (*CliFunc)(int argc, const char** argv, Print& out);

struct CliCommand {
  const char* cmd;
  CliFunc     func;
  const char* help;
};

class Cli {
public:
  // 초기화
  static void begin();

  // no-op (Serial은 HomeSpan 전용). 인터페이스 호환을 위해 유지.
  static void handleSerial();

  // 명령 라인 파싱 후 실행 (Web Console에서도 호출)
  // line: 개행 없는 명령 문자열
  static int parseAndDispatch(const char* line, Print& out);

  // 직접 명령 실행 (테스트/내부용)
  static int dispatch(int argc, const char** argv, Print& out);

  // 외부 공개 - help 명령에서 테이블 순회 시 사용
  static const CliCommand* table();
  static size_t tableSize();
};
