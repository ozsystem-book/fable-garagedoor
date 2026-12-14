// =============================================================================
// boot_button.h
//   Multi-function handling of the BOOT button (GPIO0)
//   - short (< 1 s)          : (reserved — currently unused)
//   - 5 s long press         : reset Wi-Fi credentials
//   - 10 s long press        : factory reset (settings + HAP)
//
//   [Implementation]
//     - polling, 50 ms debounce
//     - during a long press a countdown is shown on Serial
//
//   Book mapping:
//     - Ch 5: overall design (user input)
// =============================================================================
#pragma once

#include <Arduino.h>

class BootButton {
public:
  // if enabled=false, short presses are ignored (for AP mode)
  static void begin(bool enableShortPress);
  static void poll();   // called on every pass of the main loop()
};
