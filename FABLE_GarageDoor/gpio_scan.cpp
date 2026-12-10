// =============================================================================
// gpio_scan.cpp
//   미사용 GPIO 스캐너 구현
// =============================================================================
#include "gpio_scan.h"
#include "app_config.h"
#include "app_log.h"

// ---------------------------------------------------------------------
// 스캔 대상 핀 목록 (ESP32-S3, N8R2 모듈 / 사진 헤더 기준)
//
//   [제외한 핀과 이유]
//     0        BOOT 버튼 (PIN_BOOT_BTN)
//     6,7,8    사용 중 (UNPAIR / OPMODE / OPEN_DEDICATE)
//     9,10,11  사용 중 (위치센서 TOP/MID/BOT)
//     12,13    사용 중 (모터센서 FWD/RVS)
//     15,16,17,18  사용 중 (RELAY / 예약 / 예약 / CLOSE_DEDICATE)
//     19,20    내장 USB D-/D+  (건드리면 USB 통신 깨짐)
//     26~32    내장 SPI 플래시 (절대 금지)
//     43,44    UART0 TX/RX (시리얼 콘솔)
//     48       온보드 RGB LED (STATUS_LED_GPIO)
//     3,45,46  스트래핑 핀 — 부팅에 영향. 읽기는 되지만 위험도 있어 기본 제외.
//
//   [포함한 핀 — 헤더에 나와 있고 미사용, 스캔 안전]
//     1,2,4,5,14,21,35,36,37,38,39,40,41,47
//   ※ 42 는 방해물 센서(PIN_OBSTRUCTION)로 지정되어 스캔에서 제외.
// ---------------------------------------------------------------------
static const uint8_t SCAN_PINS[] = {
  1, 2, 4, 5, 14, 21, 35, 36, 37, 38, 39, 40, 41, 47
};
static const size_t SCAN_N = sizeof(SCAN_PINS) / sizeof(SCAN_PINS[0]);

static GpioScan::PinState s_states[SCAN_N];

void GpioScan::begin() {
  for (size_t i = 0; i < SCAN_N; i++) {
    uint8_t p = SCAN_PINS[i];
    pinMode(p, INPUT_PULLUP);
    s_states[i].gpio     = p;
    s_states[i].level    = true;   // 풀업이라 기본 HIGH 가정
    s_states[i].everLow  = false;
    s_states[i].lowCount = 0;
  }
  // 풀업 안정화 잠깐 대기 후 초기값 읽기
  delayMicroseconds(200);
  scanOnce();
  LOGI("GPIOSCAN", "Scanning %u unused GPIOs (pull-up). Watch for LOW.", (unsigned)SCAN_N);
}

void GpioScan::scanOnce() {
  for (size_t i = 0; i < SCAN_N; i++) {
    bool lv = (digitalRead(s_states[i].gpio) == HIGH);
    bool wasHigh = s_states[i].level;
    s_states[i].level = lv;
    if (!lv) {                       // 지금 LOW
      if (wasHigh) {                 // HIGH→LOW 엣지
        s_states[i].lowCount++;
        if (!s_states[i].everLow) {
          s_states[i].everLow = true;
          LOGI("GPIOSCAN", "GPIO%u went LOW (sensor candidate!)", s_states[i].gpio);
        }
      }
    }
  }
}

void GpioScan::poll() {
  // 20ms 간격 스로틀 (loop 부하 최소화)
  static uint32_t last = 0;
  uint32_t now = millis();
  if (now - last < 20) return;
  last = now;
  scanOnce();
}

size_t GpioScan::count() { return SCAN_N; }
const GpioScan::PinState* GpioScan::states() { return s_states; }

void GpioScan::resetCounters() {
  for (size_t i = 0; i < SCAN_N; i++) {
    s_states[i].everLow  = false;
    s_states[i].lowCount = 0;
  }
  LOGI("GPIOSCAN", "Counters reset");
}

void GpioScan::printStatus(Print& out) {
  out.println("=== 미사용 GPIO 스캔 (LOW=감지 후보) ===");
  out.println("GPIO  현재  everLOW  LOW횟수");
  for (size_t i = 0; i < SCAN_N; i++) {
    out.printf("%-4u  %-4s  %-7s  %u\r\n",
               s_states[i].gpio,
               s_states[i].level ? "HIGH" : "LOW",
               s_states[i].everLow ? "YES *" : "no",
               (unsigned)s_states[i].lowCount);
  }
  out.println("* everLOW=YES 인 핀에 센서가 물려 있을 가능성이 높습니다.");
}
