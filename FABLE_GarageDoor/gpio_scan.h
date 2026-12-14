// =============================================================================
// gpio_scan.h
//   Unused-GPIO scanner — a diagnostic tool for finding which pin an unknown sensor is attached to
//
//   [Purpose]
//     To find a sensor that is wired to the board but unknown to the code (e.g. an object-detect
//     interrupt line), all unused GPIOs are set to INPUT_PULLUP and read, and the values are
//     shown on the web/CLI. A pin that is normally HIGH and goes LOW when an object is detected
//     can be spotted by eye.
//
//   [Safety]
//     pins that must not be touched (flash/USB/UART/strapping etc.) are excluded from the scan list.
//     pins the project already uses are excluded too (avoids duplicate pinMode).
//
//   [Usage]
//     begin()  : set the scan-target pins to INPUT_PULLUP
//     poll()   : read the current values, update the internal snapshot + log pins that went LOW
//     web_console exposes each pin's current value/whether it changed as JSON
// =============================================================================
#pragma once

#include <Arduino.h>

class GpioScan {
public:
  // state of one scan-target pin
  struct PinState {
    uint8_t  gpio;
    bool     level;      // value currently read (true=HIGH)
    bool     everLow;    // whether it was ever LOW since boot (marks a sensor candidate)
    uint32_t lowCount;   // number of drops to LOW (chatter/trigger frequency)
  };

  static void begin();                 // set the scan-target pins to INPUT_PULLUP
  static void poll();                  // update the values (called periodically from the main loop)

  static size_t count();               // number of scan-target pins
  static const PinState* states();     // snapshot array (count() entries)

  static void printStatus(Print& out); // for CLI output
  static void resetCounters();         // reset everLow/lowCount

private:
  static void scanOnce();
};
