// =============================================================================
// mail_notifier.h
//   Gmail SMTP 기반 운영 알림 매니저
//
//   [핵심 가치]
//     - 첫 부팅 후 IP 자동 통보 → 사용자가 IP 모르고도 Web Console 접근 가능
//     - 비정상 재부팅 사유 자동 알림
//     - 도어 상태 변화 등 이벤트 알림
//
//   [동시성 모델]
//     - 별도 FreeRTOS 태스크 (스택 8KB, 우선순위 1, core 0)
//     - SMTP send() 가 5~10초 블록되어도 메인 loop 영향 없음
//     - 이벤트 큐 (FreeRTOS Queue, 깊이 8) - send() 호출자는 즉시 리턴
//
//   [Rate Limit]
//     - 같은 이벤트 종류는 30분 내 1회로 제한 (메일 폭주 방지)
//     - 단 IP_BOOT/IP_CHANGED는 항상 발송 (가장 중요한 이벤트)
//
//   [재시도]
//     - SMTP 실패 시 30초 후 재시도, 최대 3회
//     - 모두 실패 시 다음 이벤트로 진행 (큐가 막히지 않게)
//
//   [의존성]
//     EMailSender by Renzo Mischianti (xreef/EMailSender)
//
//   책 매핑:
//     - Ch 9: Notifier — Gmail SMTP의 별도 태스크 설계
// =============================================================================
#pragma once

#include <Arduino.h>

class Notifier {
public:
  // 알림 이벤트 종류 - 비트마스크로 ON/OFF 토글 (settings.mailEventMask)
  enum Event : uint8_t {
    EVT_IP_BOOT       = 0,   // bit 0: 첫 IP 통보 (부팅 후 STA 연결 직후)
    EVT_IP_CHANGED    = 1,   // bit 1: IP 변경 (이전과 다른 IP)
    EVT_BOOT_ABNORMAL = 2,   // bit 2: 비정상 부팅 (HW_WDT/SW_WDT_HANG/PANIC/EXC)
    EVT_FACTORY_RESET = 3,   // bit 3: 공장 초기화 직후
    EVT_HAP_UNPAIR    = 4,   // bit 4: HomeKit 페어링 모두 해제
    EVT_DOOR_STATE   = 5,   // bit 5: 도어 상태 변화 (기본 비활성 권장)
    EVT_WEB_PASS_CHG  = 6,   // bit 6: Web 비밀번호 변경
    EVT_TEST          = 7,   // bit 7: 테스트 메일 (Web Console 버튼)
    EVT_COUNT         = 8
  };

  // 태스크 시작 + 부팅 직후 알림 트리거
  // (Watchdog::begin() 이후, WiFi 연결 전에 호출 가능)
  static void begin();

  // 메일 발송 요청 (큐에 적재, 즉시 리턴)
  //   subject : 이메일 제목 (없으면 자동 생성)
  //   body    : 본문 텍스트 (필수)
  // Rate limit / 활성화 토글 / 큐 가득참 시 false
  static bool send(Event evt, const String& subject, const String& body);

  // 짧은 헬퍼 - 본문만 받음 (제목 자동)
  static bool send(Event evt, const String& body);

  // STA 연결 직후 호출 - IP 통보 트리거 (ip_boot or ip_changed 자동 분기)
  static void notifyIpAvailable(const IPAddress& ip);

  // 부팅 사유 검사 - 비정상이면 알림
  static void notifyBootReasonIfAbnormal();

  // 큐 상태 (디버그용)
  static uint8_t queueDepth();

  // 현재 SMTP send() 진행 중인지 (메인 loop이 homeSpan.poll()을 잠시 양보하도록)
  //   TLS 핸드셰이크가 네트워크를 독점하게 해 경합/타임아웃을 줄인다.
  static bool isSending();

  // 이벤트 이름 (로그/UI용)
  static const char* eventName(Event evt);

private:
  static void taskLoop(void* arg);
  static bool sendNow(Event evt, const String& subject, const String& body);
  static bool isEventEnabled(Event evt);
  static bool isRateLimited(Event evt);
};
