// =============================================================================
// boot_button.cpp
// =============================================================================
#include "boot_button.h"
#include "app_config.h"
#include "app_log.h"
#include "led_ctrl.h"
#include "sys_watchdog.h"
#include "wifi_config.h"
#include "HomeSpan.h"

static bool g_shortEnabled = false;

// 상태 추적
static bool     s_pressed       = false;
static uint32_t s_pressedAt     = 0;
static uint32_t s_lastSampleAt  = 0;
static uint32_t s_lastTickAt    = 0;
static uint8_t  s_lastReported  = 0;   // 마지막으로 시리얼에 표시한 카운트(초)

static inline bool readButton() {
  // BOOT 버튼은 Active-LOW (눌림 시 GND)
  return digitalRead(PIN_BOOT_BTN) == LOW;
}

void BootButton::begin(bool enableShortPress) {
  g_shortEnabled = enableShortPress;
  pinMode(PIN_BOOT_BTN, INPUT_PULLUP);
  s_pressed = false;
}

void BootButton::poll() {
  uint32_t now = millis();

  // 디바운스 - 50ms마다 샘플
  if (now - s_lastSampleAt < BTN_DEBOUNCE_MS) return;
  s_lastSampleAt = now;

  bool pressedNow = readButton();

  // === 누름 시작 (Edge: released → pressed) ===
  if (pressedNow && !s_pressed) {
    s_pressed = true;
    s_pressedAt = now;
    s_lastReported = 0;
    LOGD("BTN", "Pressed");
    return;
  }

  // === 누름 유지 ===
  if (pressedNow && s_pressed) {
    uint32_t held = now - s_pressedAt;

    // 1초 넘게 누르면 LED를 BTN_HOLD로 (장시간 누름 시각 피드백)
    if (held >= 1000) {
      LedManager::setState(LedManager::STATE_BTN_HOLD);
    }

    // 1초마다 카운트다운 메시지 (길게 누름 임계 도달 전까지)
    if (held >= 1000 && now - s_lastTickAt >= 1000) {
      uint8_t sec = (uint8_t)(held / 1000);
      if (sec != s_lastReported) {
        s_lastReported = sec;
        s_lastTickAt = now;
        if (held < BTN_LONG_PRESS_MS) {
          LOGI("BTN", "Held %us (5s=WiFi reset, 10s=factory reset)", (unsigned)sec);
        } else if (held < BTN_FACTORY_PRESS_MS) {
          LOGI("BTN", "Held %us - release now to reset WiFi (or hold to %us for factory)",
               (unsigned)sec, BTN_FACTORY_PRESS_MS / 1000);
        } else {
          LOGI("BTN", "Held %us - factory reset on release", (unsigned)sec);
        }
      }
    }
    return;
  }

  // === 누름 해제 (Edge: pressed → released) ===
  if (!pressedNow && s_pressed) {
    uint32_t held = now - s_pressedAt;
    s_pressed = false;
    LOGD("BTN", "Released after %ums", (unsigned)held);

    // BTN_HOLD 표시 중이었다면 도어 상태 색으로 복귀시킬 수 있게 OFF 로 둔다
    // (다음 refreshLed() 폴에서 실제 도어 상태색으로 덮인다)
    if (held >= 1000) {
      LedManager::setState(LedManager::STATE_OFF);
    }

    // ===================================================================
    // 누름 시간에 따른 동작 결정
    //
    //   짧게 누름 (debounce ~ 5초)  : (예약 — 현재 미사용)
    //   5초 이상 ( ~ 10초)          : WiFi 자격증명 삭제 → AP 모드 재진입
    //   10초 이상                   : 전체 factory reset (페어링 포함)
    //
    // 임계값을 넘긴 후 손을 떼는 시점에 동작이 결정됨 (release 시점 판정).
    // 사용자가 카운트다운 LED 깜빡임을 보면서 어디서 멈출지 결정 가능.
    // ===================================================================

    // -------------------------------------------------------------------
    // [10초+] Factory reset: 모든 NVS 영역 초기화
    // -------------------------------------------------------------------
    // 다음 데이터를 모두 삭제:
    //   - settings    : 펄스 시간, relock 시간, 메일 자격증명, web 비밀번호 등
    //   - WiFi 자격증명: SSID/PW
    //   - HomeSpan    : HomeKit 페어링 정보 + HomeSpan 자체 NVS 자격증명
    //
    // 다음 부팅 시 동작:
    //   자격증명 없음 → AP 모드(captive portal) 진입 → 사용자가 처음부터 설정
    //
    // [NVS flush 대기 패턴]
    //   여러 NVS write를 연속으로 수행한 후 reboot을 호출할 때는, 각 작업
    //   사이와 마지막 reboot 직전에 충분한 flush 대기를 두어야 한다.
    //   ESP32 NVS는 page rotation 등 비동기 작업이 Preferences::end() 이후
    //   에도 이어지므로, 짧은 delay 후 ESP.restart()를 부르면 partial write
    //   로 NVS 영역이 깨질 수 있고, 인접 페이지(PHY/RF calibration)까지
    //   영향받을 수 있다.
    //
    //   본 흐름의 대기 패턴:
    //     500ms (settings clear) → 500ms (WiFi clear) → 1500ms (HomeSpan X)
    //     → requestReboot 내부에서 추가 1500ms → ESP.restart()
    //   총 reboot까지 약 4초 소요. 재부팅 흐름이므로 사용성 영향 없음.
    //
    //   부록 H "NVS flush 가이드라인" 참고
    if (held >= BTN_FACTORY_PRESS_MS) {
      LOGI("BTN", "Factory reset triggered (held %us)", (unsigned)(held / 1000));
      // NVS 작업 순서대로 수행 - 각 단계가 모두 끝나기를 기다려야 함
      settings.resetToDefaults();
      delay(500);                         // settings clear flush 대기
      WifiManager::clearCredentials();    // WiFi 자격증명 삭제
      delay(500);                         // 자격증명 삭제 flush 대기
      homeSpan.processSerialCommand("X"); // HomeSpan: 페어링 + 자격증명 삭제 (대규모 NVS)
      delay(1500);                        // HomeSpan NVS 작업 완료 대기 (큰 작업이므로 길게)
      Watchdog::requestReboot(Watchdog::REASON_FACTORY);  // 내부에서 추가 1.5s 대기 후 restart
      return;
    }

    // -------------------------------------------------------------------
    // [5초~10초] WiFi reset: WiFi 자격증명만 삭제
    // -------------------------------------------------------------------
    // 페어링 정보와 settings는 보존. WiFi 자격증명만 비워서 재부팅하면
    // captive portal로 진입하여 새 SSID/PW 입력 가능.
    //
    // 사용 케이스: 라우터 비밀번호가 바뀌었거나 새 라우터로 이사한 경우 등
    //   WiFi 설정만 재구성이 필요할 때. HomeKit 페어링은 그대로 살아있어
    //   같은 라우터에 새 PW로 연결되면 사용자 추가 작업 없이 즉시 동작.
    if (held >= BTN_LONG_PRESS_MS) {
      LOGI("BTN", "WiFi reset triggered (held %us) - rebooting to captive portal", (unsigned)(held / 1000));
      // WiFi 자격증명 NVS 삭제 후 재부팅 → Captive Portal 진입
      WifiManager::clearCredentials();
      delay(800);                         // NVS flush 대기 (단일 namespace 2회 remove)
      Watchdog::requestReboot(Watchdog::REASON_USER_REBOOT);
      return;
    }

    // -------------------------------------------------------------------
    // [debounce~5초] 짧게 누름
    // -------------------------------------------------------------------
    // 본 컨트롤러는 버튼 짧게 누름에 동작을 할당하지 않는다(안전상 도어 제어는
    // 홈 앱/CLI 로만). g_shortEnabled 는 항상 false 로 begin() 되므로 이 블록은
    // 실행되지 않는다. 향후 진단 동작을 붙일 자리로 남겨둔다.
    if (held >= BTN_DEBOUNCE_MS && g_shortEnabled) {
      LOGI("BTN", "Short press (no-op)");
    }
    return;
  }
}
