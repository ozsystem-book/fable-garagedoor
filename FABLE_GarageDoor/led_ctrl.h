// =============================================================================
// led_ctrl.h
//   Status RGB LED manager (WS2812 / NeoPixel, single pixel)
//
//   [Operation]
//     - renders patterns while polling at 30 Hz in a separate FreeRTOS task
//       (show() is sent only on frames whose colour changed → near-zero load in a steady state)
//     - independent of the main loop() → no LED glitches even while HomeSpan/Web are busy
//     - a state change is just one setState() call (atomic, no mutex needed)
//
//   [Design principle — reduce it to two axes]
//     colour   = which state it is
//     movement = whether the state is settled or in progress
//
//     breathing (2 s, shared) : in progress. It will change to another state soon
//     steady on               : a settled state. It lasts a long time
//     fast blink              : immediate feedback while the user is touching it right now (BTN_HOLD only)
//
//     If each state had a different breathing period, the user would have to memorise "colour" and
//     "speed" at the same time. The period is unified at 2 s and the distinction is left to colour.
//     Brightness goes through gamma 2.2 correction, so it looks much smoother than a linear ramp.
//
//   [State → visual pattern mapping]
//     ── in progress (breathing, 2 s) ────────────────────
//     STATE_BOOT         blue        boot in progress
//     STATE_AP           purple      captive portal waiting (Wi-Fi setup needed)
//     STATE_STA_CONN     yellow      trying to connect to Wi-Fi
//     STATE_DOOR_MOVING  green blink door moving (opening/closing)
//     STATE_ERROR        red         sensor/system error
//
//     ── settled states (steady on) ──────────────────────
//     STATE_DOOR_CLOSED  dim red     door fully closed (normal standby, minimum brightness at night)
//     STATE_DOOR_OPEN    green       door fully open
//     STATE_DOOR_STOPPED amber       door stopped mid-way (caution)
//     STATE_MANUAL       cyan        MANUAL mode (reserved)
//
//     ── immediate feedback (fast blink) ─────────────────
//     STATE_BTN_HOLD     orange      button long-press countdown
//
//     STATE_OFF                      off
//
//   [Dependencies]
//     - Adafruit NeoPixel library (install from the Library Manager)
//
//   [Extension]
//     To add a state, add a slot to the enum and add a case to
//     renderFrame/stateName.
// =============================================================================
#pragma once

#include <Arduino.h>

class LedManager {
public:
  enum State : uint8_t {
    STATE_OFF         = 0,
    STATE_BOOT        = 1,   // boot in progress - blue
    STATE_AP          = 2,   // captive portal waiting - purple
    STATE_STA_CONN    = 3,   // trying to connect to Wi-Fi - yellow

    // --- door state colours (colour slots) ---
    //   CLOSED  dim red          (closed = normal standby, minimal glare at night)
    //   OPENING green breathing  (opening — matches the final open = green)
    //   CLOSING red breathing    (closing — matches the final closed = red)
    //   OPEN    green steady     (fully open)
    //   STOPPED amber steady     (caution: stopped mid-way)
    STATE_DOOR_CLOSED  = 4,   // very faint red
    STATE_DOOR_MOVING  = 6,   // (kept for backward compatibility) green breathing — treated the same as OPENING
    STATE_DOOR_OPEN    = 7,   // green steady
    STATE_DOOR_STOPPED = 11,  // amber steady (stopped mid-way)
    STATE_DOOR_OPENING = 12,  // green breathing (opening)
    STATE_DOOR_CLOSING = 13,  // red breathing (closing)

    STATE_MANUAL      = 8,   // MANUAL mode - cyan steady (reserved)
    STATE_BTN_HOLD    = 9,   // button long press - orange blink
    STATE_ERROR       = 10,  // error - red breathing
  };

  // Start the task. Call exactly once, anywhere in setup()
  static void begin();

  // Change the state (callable from anywhere in the main loop, no task synchronisation needed)
  static void setState(State s);

  // One-shot blink (briefly show another colour while keeping the current state - future extension)
  // (reserved: for patterns to be added later)
  static void blink(uint8_t r, uint8_t g, uint8_t b, uint16_t durationMs);

  // Global brightness (0~255). Lowering it at night is recommended
  static void setBrightness(uint8_t b);

  // Debug - name of the current state
  static const char* stateName(State s);

private:
  // FreeRTOS task function
  static void taskLoop(void* arg);

  // Pattern renderer - called every frame to decide (r,g,b)
  static void renderFrame(State s, uint32_t tick, uint8_t& r, uint8_t& g, uint8_t& b);
};
