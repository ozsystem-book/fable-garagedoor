// =============================================================================
// wifi_config.cpp — WifiManager 구현
// -----------------------------------------------------------------------------
// 목적
//   - NVS의 우리 namespace에서 WiFi 자격증명(SSID/PW)과 AP fallback 플래그를
//     읽고 쓰는 단순한 영속 저장소. 실제 STA 연결은 HomeSpan이 담당하고,
//     AP 모드는 startAP()가 직접 다룸.
//
// 핵심 설계 결정
//   1) HomeSpan과 별도의 NVS 공간을 쓴다
//      HomeSpan도 자체적으로 자격증명을 NVS에 저장하지만, 본 펌웨어는
//      WifiManager가 1차 source of truth이고, 매 부팅마다 WifiManager에서
//      읽은 값을 homeSpan.setWifiCredentials()로 전달하는 구조. 이중 저장
//      구조라 약간 비효율적이지만, captive portal/CLI에서 자격증명을 다루는
//      코드 흐름이 단순해지는 이점이 있음.
//
//   2) MAC은 efuse에서 직접 읽는다 (startAP 참조)
//      WiFi.macAddress()는 WiFi 스택 초기화 상태에 의존적이라 Flash clear
//      직후나 AP 단독 모드에서 0을 반환하는 회귀 버그가 있음.
//      esp_read_mac(mac, ESP_MAC_WIFI_STA)는 NVS/PHY 상태와 무관하게 항상
//      정확한 값을 반환하므로 더 안전.
//
//   3) 자격증명 진단 로그
//      매 부팅 시 NVS에서 읽은 SSID와 PASS의 길이/첫끝/체크섬을 출력.
//      비밀번호 평문은 절대 노출하지 않으면서도, 다음 진단이 가능:
//        - 부팅마다 같은 sum이 나오는가 → NVS 일관성 OK
//        - len이 예상값과 같은가 → 입력/저장 단계 오류 없음
//        - 첫끝 문자에 공백/제어문자가 있는가 → 입력 단계 오염 감지
// =============================================================================
#include "wifi_config.h"
#include "app_config.h"
#include "app_log.h"
#include <Preferences.h>
#include <esp_mac.h>          // esp_read_mac() / ESP_MAC_WIFI_STA

String WifiManager::_ssid;
String WifiManager::_pass;
WifiManager::Mode WifiManager::_mode = MODE_UNKNOWN;

// NVS에서 SSID/PW 로드 - 단순 로드만, 연결은 안 시작
//
// 진단 로그를 풍부하게 출력하여 다음 부팅 흐름 디버깅에 활용:
//   - "어제 잘 되던 게 갑자기 안 됨" 시나리오에서 자격증명 변경 여부 확인
//   - Flash clear / 펌웨어 재업로드 후 NVS 영역 손상 여부 추적
//   - captive portal 입력 단계의 공백/특수문자 오염 감지
void WifiManager::begin() {
  Preferences p;
  if (p.begin(NVS_NS_CFG, true)) {
    _ssid = p.getString(NVS_KEY_WIFI_SSID, "");
    _pass = p.getString(NVS_KEY_WIFI_PASS, "");
    p.end();
  }

  // SSID 진단 - 따옴표로 감싸서 전후 공백/제어문자 가시화
  //   예) "WOO&YOON 5.1" 처럼 공백/특수문자 그대로 보여야 함
  //   끝에 \r, \n, 공백이 섞여있으면 연결 실패의 원인 (라우터는 정확 매치 요구)
  //   len과 표시 길이가 다르면 비ASCII 문자 또는 인코딩 문제
  LOGI("WIFI", "Loaded SSID: \"%s\" (len=%u)",
       _ssid.length() ? _ssid.c_str() : "",
       (unsigned)_ssid.length());

  // 비밀번호 진단 — 평문 노출 금지, 다음 4가지 메타정보만 출력
  //
  //   [len]
  //     - 0: 비밀번호 미저장 → AP 모드(captive portal) 진입 예정
  //     - 비정상 길이: NVS 저장 시 잘림 또는 입력 단계에서 잘못 처리됨
  //     - 예상 길이와 다름: 공백 포함 입력, 깨진 문자, 잘림 등
  //
  //   [first/last 문자]
  //     - 첫/끝 문자가 공백(0x20)이거나 제어문자(<0x20, 0x7F)면 입력 오염
  //     - 비밀번호 표시 문자열을 그대로 복사해서 앞뒤 공백이 묻은 경우 흔함
  //
  //   [sum]
  //     - 모든 바이트의 단순 합. 평문 복원은 불가능하지만 동일성 비교는 가능
  //     - 매 부팅 같은 sum이면 NVS 정상 영속
  //     - 저장 직후 sum과 부팅 후 sum이 다르면 NVS 손상 또는 partial write
  //     - portal이나 web console의 저장 시점 sum과 비교하여 흐름 검증 가능
  //
  // 보안 주의: sum만으로는 비밀번호 역추적 불가능. 단순한 메타데이터.
  if (_pass.length() == 0) {
    LOGI("WIFI", "Loaded PASS: (empty - no password set)");
  } else {
    uint32_t sum = 0;
    for (size_t i = 0; i < _pass.length(); i++) sum += (uint8_t)_pass[i];
    LOGI("WIFI", "Loaded PASS: len=%u first='%c'(0x%02X) last='%c'(0x%02X) sum=0x%X",
         (unsigned)_pass.length(),
         _pass[0], (uint8_t)_pass[0],
         _pass[_pass.length() - 1], (uint8_t)_pass[_pass.length() - 1],
         sum);
  }
}

bool WifiManager::hasCredentials() {
  return _ssid.length() > 0;
}

WifiManager::Mode WifiManager::resolveBootMode() {
  // 우선순위 1: 강제 AP fallback 플래그 (이전 부팅에서 STA 실패)
  if (getForceApFallback()) {
    LOGI("WIFI", "AP fallback flag set (previous STA failed) - forcing AP mode");
    // 1회용 플래그 - 즉시 클리어
    setForceApFallback(false);
    _mode = MODE_AP;
    return _mode;
  }

  // 우선순위 2: 자격증명 보유 여부
  _mode = hasCredentials() ? MODE_STA : MODE_AP;
  LOGI("WIFI", "Boot mode = %s", _mode == MODE_STA ? "STA" : "AP (no credentials)");
  return _mode;
}

bool WifiManager::getForceApFallback() {
  Preferences p;
  if (!p.begin(NVS_NS_CFG, true)) return false;
  bool v = p.getBool(NVS_KEY_AP_FALLBACK, false);
  p.end();
  return v;
}

void WifiManager::setForceApFallback(bool v) {
  Preferences p;
  if (!p.begin(NVS_NS_CFG, false)) return;
  if (v) {
    p.putBool(NVS_KEY_AP_FALLBACK, true);
  } else {
    p.remove(NVS_KEY_AP_FALLBACK);
  }
  p.end();
}

// AP fallback 플래그를 클리어하고 재부팅 → 다음 부팅에서 STA 모드로 재시도
//
// 사용 케이스: AP 모드의 captive portal에서 "기존 설정으로 재시도" 버튼.
//   현재 자격증명은 그대로 두고 fallback 플래그만 끄면, 다음 부팅에서
//   resolveBootMode()가 STA를 선택하여 다시 시도하게 됨.
void WifiManager::retryStoredCredentials() {
  setForceApFallback(false);              // NVS write 발생
  LOGI("WIFI", "Retrying stored credentials, rebooting in 1s (NVS flush)...");
  delay(1000);                            // setForceApFallback의 NVS flush 대기
  ESP.restart();
}

// 새 자격증명을 저장하고 즉시 재부팅
//
// 사용 케이스: captive portal에서 SSID/PW 입력 후 [저장] 버튼.
//
// [NVS flush 보호]
//   putString을 두 번 연속 호출 + p.end() 후에도 page rotation 등 비동기
//   작업이 이어질 수 있다. 짧은 delay 후 ESP.restart()를 부르면 partial write
//   로 자격증명이 어중간하게 저장될 위험이 있고, 최악의 경우 인접한 NVS
//   페이지(PHY calibration 등)까지 영향받아 재부팅 후 RF 자체가 동작 안 할
//   수 있음.
//   2초 대기는 가장 안전한 마진. 사용자 경험상 2초는 문제 없음 (한 번 입력
//   후 재부팅 흐름이라 어차피 보드 재부팅을 기다리는 중).
bool WifiManager::saveCredentialsAndReboot(const String& ssid, const String& pass) {
  if (ssid.length() == 0) return false;

  Preferences p;
  if (!p.begin(NVS_NS_CFG, false)) return false;
  p.putString(NVS_KEY_WIFI_SSID, ssid);
  p.putString(NVS_KEY_WIFI_PASS, pass);
  p.end();

  LOGI("WIFI", "Credentials saved (ssid=%s), rebooting in 2s (NVS flush)...", ssid.c_str());
  // NVS flush 대기 - putString 2회 + end() 후에도 비동기 작업이 남을 수 있음
  // 너무 빨리 restart하면 partial write로 자격증명이 깨질 위험
  delay(2000);
  // 와치독 사유는 다음 부팅 시 USER_REBOOT(ESP_RST_SW)로 자동 매핑됨
  ESP.restart();
  return true;  // never reached
}

// 자격증명만 NVS에서 삭제 (재부팅 안 함)
//
// 호출자가 reboot 흐름을 직접 관리하도록 의도적으로 분리함.
// (factory reset 같은 흐름에선 이 함수 호출 후 settings도 지우고 HomeSpan
//  X 명령도 실행한 뒤 한 번에 재부팅해야 하므로, 이 함수가 자체 reboot을
//  부르면 안 됨)
//
// [호출자 책임]
//   이 함수는 NVS write를 수행하므로, 호출 후 즉시 reboot을 부르면
//   partial write로 NVS가 깨질 수 있음.
//   호출자는 이 함수 후에 반드시 충분한 delay()를 두고 reboot 해야 함.
//   참고: 단일 NVS namespace의 remove() × 2 정도면 800ms~1초가 적절.
void WifiManager::clearCredentials() {
  Preferences p;
  if (p.begin(NVS_NS_CFG, false)) {
    p.remove(NVS_KEY_WIFI_SSID);
    p.remove(NVS_KEY_WIFI_PASS);
    p.end();
  }
  _ssid = "";
  _pass = "";
  LOGI("WIFI", "Credentials cleared");
  // 주의: 이 함수는 NVS write만 수행하고 reboot은 호출자 책임
  //       호출자는 이 함수 후 충분한 delay() 후에 reboot을 호출해야 함
}

// AP 모드 시작 — SSID는 GarageDoor-XXXXXX (MAC 끝 6자리)
//
// =====================================================================
// [중요] MAC 읽기 방법의 선택 — efuse 직접 읽기를 사용
// =====================================================================
//
// 단순한 직관: WiFi.macAddress(mac) 한 줄이면 충분할 것 같다.
// 그러나 ESP32 Arduino core 3.x로 올라오면서 다음 회귀 동작이 도입됨:
//
//   증상: WiFi.mode(WIFI_AP) 단독 활성화된 직후 WiFi.macAddress(mac)을
//         호출하면 모든 바이트가 0인 MAC을 반환 → SSID = "GarageDoor-000000"
//
//   원인: core 2.x 시절엔 WiFi가 초기화되지 않은 경우 esp_read_mac()을
//         자동 fallback으로 호출했음. 3.x에서 이 fallback이 제거됨.
//         AP 단독 모드에선 STA 인터페이스가 시작되지 않아 STA MAC 캐시가 0.
//
//   격발 조건: Flash clear 후 첫 부팅. NVS 안의 nvs.net80211 namespace에
//             있던 PHY/MAC 캐시까지 함께 지워졌기 때문.
//             (평소 부팅에선 캐시된 값으로 동작하니 가려져 있는 함정)
//
// 해결: efuse에서 직접 읽는 esp_read_mac(mac, ESP_MAC_WIFI_STA)
//       이 API는 WiFi 스택 초기화 상태와 무관하게 항상 efuse의 공장 출고
//       MAC을 반환한다. Flash clear/Factory reset 직후에도 안전.
//
// 3단계 fallback:
//   1) esp_read_mac(WIFI_STA): 정상 케이스, STA MAC 반환
//   2) esp_efuse_mac_get_default(): WIFI_STA 실패 시 base MAC
//   3) DEADBE 하드코딩: 둘 다 실패 시(거의 발생 안 함) 적어도 0은 피함
//
// 이 함수는 부팅 흐름의 매우 초기에 호출되므로 가능한 한 단순하고 견고하게.
bool WifiManager::startAP() {
  // 1) MAC 먼저 (WiFi 초기화 전이라도 efuse는 항상 읽힘)
  uint8_t mac[6] = {0};
  esp_err_t err = esp_read_mac(mac, ESP_MAC_WIFI_STA);
  if (err != ESP_OK) {
    LOGE("WIFI", "esp_read_mac(WIFI_STA) failed (err=%d), fallback to efuse base", err);
    err = esp_efuse_mac_get_default(mac);
    if (err != ESP_OK) {
      LOGE("WIFI", "esp_efuse_mac_get_default also failed (err=%d)", err);
      // 마지막 fallback — SSID가 '000000'이 되는 것보다는 'DEADBE' 표시가 낫다
      // (사용자가 어떤 보드인지 구별 못해도, 0보다는 디버깅 단서가 됨)
      mac[3] = 0xDE; mac[4] = 0xAD; mac[5] = 0xBE;
    }
  }

  // SSID 형식: AP_SSID_PREFIX + MAC[3..5]를 16진수로
  //   예) "GarageDoor-" + mac[3]=0x08, mac[4]=0x42, mac[5]=0x54 → "GarageDoor-084254"
  //   MAC 앞 3바이트(OUI)는 보드 제조사라 변별력 낮음. 뒤 3바이트가 디바이스 고유.
  char apSsid[32];
  snprintf(apSsid, sizeof(apSsid), "%s%02X%02X%02X",
           AP_SSID_PREFIX, mac[3], mac[4], mac[5]);

  // 2) AP 모드 활성화
  //   MAC 읽기를 먼저 한 이유: WIFI_AP만 활성화 후 MAC을 읽으면 위에서
  //   설명한 회귀 버그에 걸림. efuse 직접 읽기로 회피했지만, 그래도 의존성을
  //   줄이기 위해 MAC을 먼저 확보하고 그 후 mode 변경.
  WiFi.mode(WIFI_AP);

  // [Super Mini 안테나 대응] 채널을 softAP 3번째 인자로 지정.
  //   GPIO 출력 노이즈가 특정 채널과 겹치면 회피용으로 변경(권장 1/6/11).
  uint8_t ch = settings.apChannel();
  if (ch < 1 || ch > 13) ch = DEFAULT_AP_CHANNEL;

  bool ok;
  if (strlen(AP_PASSWORD) == 0) {
    ok = WiFi.softAP(apSsid, nullptr, ch);       // 오픈 AP (설정 편의 우선)
  } else {
    ok = WiFi.softAP(apSsid, AP_PASSWORD, ch);
  }
  if (!ok) {
    LOGE("WIFI", "softAP() failed");
    return false;
  }

  // ⚠️ AP 모드에서는 WiFi.setSleep(false) 를 호출하지 않는다.
  //   setSleep() 은 STA 전력관리 API 로, AP 모드에서 부르면 내부적으로
  //   전력정책/모드가 교란돼 AP 비콘이 깨지고 SSID 가 아예 안 보이게 된다.
  //   (모뎀 슬립 최적화는 STA 연결 시점에만 적용한다.)

  // [Super Mini 안테나 대응] TX 파워는 AP 시작 후에만 유효.
  //   낮추면 반사전력↓ 로 오히려 안정. 0이면 칩 기본(최대) 유지.
  int32_t txp = settings.txPower();
  if (txp != 0) {
    WiFi.setTxPower((wifi_power_t)txp);
  }

  // 기본 IP 192.168.4.1 사용
  IPAddress apIP = WiFi.softAPIP();
  LOGI("WIFI", "AP started: SSID='%s' IP=%s ch=%u txpwr=%d",
       apSsid, apIP.toString().c_str(), ch, (int)WiFi.getTxPower());
  _mode = MODE_AP;
  return true;
}
