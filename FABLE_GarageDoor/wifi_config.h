// =============================================================================
// wifi_config.h
//   WiFi 자격증명 영속화 + 모드 전환 관리
//   - NVS에서 SSID/PW 로드
//   - 자격증명 있으면 STA 모드(HomeSpan에 위임)
//   - 자격증명 없거나 강제 AP 요청 시 AP 모드 + Captive Portal 활성화
//
//   [HomeSpan과의 분담]
//     - STA 모드: HomeSpan이 직접 WiFi 관리 (homeSpan.setWifiCredentials() 사용)
//     - AP 모드: WifiManager가 직접 AP 띄우고, HomeSpan은 begin() 호출 안 함
//                → AP 모드 동안에는 HomeKit 서비스 비활성
//                → Captive Portal에서 SSID/PW 저장 후 재부팅 → STA 모드로 진입
//
//   책 매핑:
//     - Ch 11: WifiManager + Captive Portal
// =============================================================================
#pragma once

#include <Arduino.h>
#include <WiFi.h>

class WifiManager {
public:
  enum Mode : uint8_t {
    MODE_UNKNOWN = 0,
    MODE_STA     = 1,   // 일반 운영 모드
    MODE_AP      = 2,   // 캡티브 포털 모드
  };

  // NVS 자격증명 로드. begin()은 단순 로드만 하고 실제 WiFi 연결은 시작 안 함
  static void begin();

  // 현재 자격증명 보유 여부 (NVS에 SSID 있는지)
  static bool hasCredentials();

  // 결정된 부팅 모드 - setup()에서 분기 기준으로 사용
  static Mode resolveBootMode();

  // 자격증명 저장 후 재부팅 (Captive Portal에서 호출)
  static bool saveCredentialsAndReboot(const String& ssid, const String& pass);

  // 자격증명 삭제 (factory wifi에서 호출)
  static void clearCredentials();

  // === AP Fallback 메커니즘 ===
  // 자격증명은 있지만 연결이 영속적으로 실패할 때, 자격증명을 보존한 채 AP 모드로
  // 강제 진입하기 위한 플래그. 한 번 사용되면 자동 클리어.
  //   순서: setForceApFallback(true) → ESP.restart() → 다음 부팅의 resolveBootMode()
  //         가 플래그 발견 → AP 모드 + 플래그 즉시 해제
  static bool getForceApFallback();
  static void setForceApFallback(bool v);

  // 캡티브 포털에서 "기존 SSID 재시도" 버튼 - fallback 클리어 후 재부팅
  static void retryStoredCredentials();

  // Getter
  static const String& ssid() { return _ssid; }
  static const String& pass() { return _pass; }
  static Mode currentMode()  { return _mode; }

  // AP 모드 시작 (CaptivePortal에서 호출)
  static bool startAP();

private:
  static String _ssid;
  static String _pass;
  static Mode   _mode;
};
