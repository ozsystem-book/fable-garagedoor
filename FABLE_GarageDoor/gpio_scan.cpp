// =============================================================================
// gpio_scan.cpp
//   Unused-GPIO scanner implementation
// =============================================================================
#include "gpio_scan.h"
#include "app_config.h"
#include "app_log.h"

// ---------------------------------------------------------------------
// Scan-target pin list (ESP32-S3, N8R2 module / per the header in the photo)
//
//   [Excluded pins and why]
//     0        BOOT button (PIN_BOOT_BTN)
//     6,7,8    in use (UNPAIR / OPMODE / OPEN_DEDICATE)
//     9,10,11  in use (position sensors TOP/MID/BOT)
//     12,13    in use (motor sensors FWD/RVS)
//     15,16,17,18  in use (RELAY / reserved / reserved / CLOSE_DEDICATE)
//     19,20    built-in USB D-/D+  (touching them breaks USB communication)
//     26~32    built-in SPI flash (absolutely forbidden)
//     43,44    UART0 TX/RX (serial console)
//     48       on-board RGB LED (STATUS_LED_GPIO)
//     3,45,46  strapping pins — affect boot. Readable, but risky, so excluded by default.
//
//   [Included pins — on the header, unused, safe to scan]
//     1,2,4,5,14,21,35,36,37,38,39,40,41,47
//   ※ 42 is assigned to the obstruction sensor (PIN_OBSTRUCTION), so it is excluded from the scan.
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
    s_states[i].level    = true;   // pulled up, so HIGH assumed by default
    s_states[i].everLow  = false;
    s_states[i].lowCount = 0;
  }
  // wait briefly for the pull-up to settle, then read the initial values
  delayMicroseconds(200);
  scanOnce();
  LOGI("GPIOSCAN", "Scanning %u unused GPIOs (pull-up). Watch for LOW.", (unsigned)SCAN_N);
}

void GpioScan::scanOnce() {
  for (size_t i = 0; i < SCAN_N; i++) {
    bool lv = (digitalRead(s_states[i].gpio) == HIGH);
    bool wasHigh = s_states[i].level;
    s_states[i].level = lv;
    if (!lv) {                       // LOW now
      if (wasHigh) {                 // HIGH→LOW edge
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
  // throttle to 20 ms intervals (minimal loop load)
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
  out.println("=== Unused GPIO scan (LOW = detection candidate) ===");
  out.println("GPIO  Now   everLOW  LOW count");
  for (size_t i = 0; i < SCAN_N; i++) {
    out.printf("%-4u  %-4s  %-7s  %u\r\n",
               s_states[i].gpio,
               s_states[i].level ? "HIGH" : "LOW",
               s_states[i].everLow ? "YES *" : "no",
               (unsigned)s_states[i].lowCount);
  }
  out.println("* A sensor is most likely attached to pins with everLOW=YES.");
}
