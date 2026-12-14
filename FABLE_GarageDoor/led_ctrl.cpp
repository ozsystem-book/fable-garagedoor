// =============================================================================
// led_ctrl.cpp
// =============================================================================
#include "led_ctrl.h"
#include "app_config.h"
#include "app_log.h"
#include "sys_watchdog.h"
#include <Adafruit_NeoPixel.h>

// =====================================================================
// Internal state
// =====================================================================
// [Colour order/pin — depends on the board selection]
//   The LED pin (PIN_STATUS_LED) and colour order (LED_COLOR_ORDER) are decided in the
//   ★board selection★ block at the top of app_config.h. They are not hard-coded here.
//     DevKitC / LOLIN S3 Pro are both currently NEO_GRB. If the self-test (R→G→B at boot)
//     actually shows that order, the setting is right. If they are swapped, adjust
//     LED_COLOR_ORDER in app_config.h (see the table in app_config.h).
static Adafruit_NeoPixel s_pixel(1, PIN_STATUS_LED, LED_COLOR_ORDER + NEO_KHZ800);

// The state value is volatile - setState() may come from another task/ISR
static volatile LedManager::State s_state    = LedManager::STATE_OFF;
static volatile uint8_t           s_brightness = 80;     // default brightness (0~255, kept low with night in mind)

// One-shot blink overlay
static volatile bool     s_blinkActive = false;
static volatile uint8_t  s_blinkR = 0, s_blinkG = 0, s_blinkB = 0;
static volatile uint32_t s_blinkUntilMs = 0;

// Task handle (for debug/control)
static TaskHandle_t s_taskHandle = nullptr;

// =====================================================================
// Gamma correction table (gamma 2.2)
// =====================================================================
//
// [Why it is needed]
//   The human eye perceives brightness logarithmically (Weber-Fechner). Raising the PWM duty
//   linearly jumps in the dark range and smears in the bright range, so instead of "gradually
//   brightening" it looks like "brightens abruptly at first, then barely changes".
//   The sine wave is taken as the perceived level and the actual duty is passed through this table.
//   → this contributes far more to perceived smoothness than raising the frame rate.
static const uint8_t GAMMA8[256] PROGMEM = {
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   1,
    1,   1,   1,   1,   1,   1,   1,   1,   1,   2,   2,   2,   2,   2,   2,   2,
    3,   3,   3,   3,   3,   4,   4,   4,   4,   5,   5,   5,   5,   6,   6,   6,
    6,   7,   7,   7,   8,   8,   8,   9,   9,   9,  10,  10,  11,  11,  11,  12,
   12,  13,  13,  13,  14,  14,  15,  15,  16,  16,  17,  17,  18,  18,  19,  19,
   20,  20,  21,  22,  22,  23,  23,  24,  25,  25,  26,  26,  27,  28,  28,  29,
   30,  30,  31,  32,  33,  33,  34,  35,  35,  36,  37,  38,  39,  39,  40,  41,
   42,  43,  43,  44,  45,  46,  47,  48,  49,  49,  50,  51,  52,  53,  54,  55,
   56,  57,  58,  59,  60,  61,  62,  63,  64,  65,  66,  67,  68,  69,  70,  71,
   73,  74,  75,  76,  77,  78,  79,  81,  82,  83,  84,  85,  87,  88,  89,  90,
   91,  93,  94,  95,  97,  98,  99, 100, 102, 103, 105, 106, 107, 109, 110, 111,
  113, 114, 116, 117, 119, 120, 121, 123, 124, 126, 127, 129, 130, 132, 133, 135,
  137, 138, 140, 141, 143, 145, 146, 148, 149, 151, 153, 154, 156, 158, 159, 161,
  163, 165, 166, 168, 170, 172, 173, 175, 177, 179, 181, 182, 184, 186, 188, 190,
  192, 194, 196, 197, 199, 201, 203, 205, 207, 209, 211, 213, 215, 217, 219, 221,
  223, 225, 227, 229, 231, 234, 236, 238, 240, 242, 244, 246, 248, 251, 253, 255,
};

// =====================================================================
// Common constants
// =====================================================================
//
// Breathing is unified at a 2 s period for all states. If each state had its own period, the
// user would have to memorise two axes, "colour" and "speed", at once. Reduce it to one axis and
// distinguish states only by colour and "whether it moves".
#define LED_BREATHE_MS   2000

// =====================================================================
// Helper: smooth sine-based breathing (with gamma correction)
// =====================================================================
//   tick   : elapsed time in ms
//   minVal : duty at the darkest point. With 0 it turns fully off at the bottom and looks like
//            "blinking" rather than "breathing", so always give 1 or more.
//   maxVal : duty at the brightest point
static uint8_t breathe(uint32_t tick, uint16_t periodMs, uint8_t minVal, uint8_t maxVal) {
  const float phase = (float)(tick % periodMs) / (float)periodMs;   // 0.0~1.0
  const float s     = sinf(phase * 2.0f * PI);                      // -1~1
  const float n     = (s + 1.0f) * 0.5f;                            // 0~1  (perceived level)

  const uint8_t lvl  = (uint8_t)(n * 255.0f + 0.5f);
  const uint8_t duty = pgm_read_byte(&GAMMA8[lvl]);                 // perceived -> actual duty

  return (uint8_t)(minVal + ((uint16_t)(maxVal - minVal) * duty) / 255);
}

// Blinking (square wave). dutyPct = HIGH ratio (0~100)
// Named blinkPhase to avoid clashing with the class member function's name
static bool blinkPhase(uint32_t tick, uint16_t periodMs, uint8_t dutyPct) {
  uint32_t phase = tick % periodMs;
  return phase < (periodMs * dutyPct / 100);
}

// =====================================================================
// Pattern renderer
// =====================================================================
void LedManager::renderFrame(State s, uint32_t tick, uint8_t& r, uint8_t& g, uint8_t& b) {
  r = g = b = 0;

  switch (s) {
    // -----------------------------------------------------------------
    // [Off]
    // -----------------------------------------------------------------
    case STATE_OFF:
      break;

    // -----------------------------------------------------------------
    // [In progress] — 2 s breathing. "Not settled yet, it will change soon"
    // -----------------------------------------------------------------
    case STATE_BOOT: {                       // blue — boot in progress
      b = breathe(tick, LED_BREATHE_MS, 4, 180);
      break;
    }

    case STATE_AP: {                         // purple — captive portal waiting
      const uint8_t v = breathe(tick, LED_BREATHE_MS, 6, 140);
      r = v / 2;                             // purple = red + blue
      b = v;
      break;
    }

    case STATE_STA_CONN: {                   // yellow — trying to connect to Wi-Fi
      const uint8_t v = breathe(tick, LED_BREATHE_MS, 6, 140);
      r = v;
      g = (uint8_t)((uint16_t)v * 3 / 4);
      break;
    }

    case STATE_DOOR_MOVING:                  // (backward compat) movement of unknown direction → green breathing
    case STATE_DOOR_OPENING: {               // green breathing — opening
      // a smoothly rising breath. The colour matches the final open (green steady) to make the direction intuitive.
      g = breathe(tick, LED_BREATHE_MS, 20, 200);
      break;
    }

    case STATE_DOOR_CLOSING: {               // red breathing — closing
      // matches the final closed (red) colour. Clearly distinct from opening (green).
      r = breathe(tick, LED_BREATHE_MS, 20, 200);
      break;
    }

    case STATE_ERROR: {                      // red — sensor/system error
      // a device that runs all night, so breathing rather than flashing. Noticeable but not irritating.
      r = breathe(tick, LED_BREATHE_MS, 20, 255);
      break;
    }

    // -----------------------------------------------------------------
    // [Settled states] — steady on. They last a long time, so they do not move.
    //   Movement draws attention. On a device left on 24 hours, a normal state that
    //   moves becomes noise in itself.
    // -----------------------------------------------------------------
    case STATE_DOOR_CLOSED:                  // red — door fully closed (normal standby)
      // closed = normal, so subtle. But to stay visible after removing the double brightness,
      // the minimum is raised 6→40 (still perceptible after the library's setBrightness 80 scaling).
      r = 40;
      break;

    case STATE_DOOR_OPEN:                    // green steady — door fully open
      g = 90;
      break;

    case STATE_DOOR_STOPPED:                 // amber — door stopped mid-way (caution)
      // stopped mid-way, neither fully open nor closed. Kept steady so it is visible
      // without stealing attention.
      r = 70;
      g = 26;
      break;

    case STATE_MANUAL:                       // cyan — MANUAL mode (reserved)
      g = 30;
      b = 45;
      break;

    // -----------------------------------------------------------------
    // [Immediate feedback] — the only blinking.
    //   Used only while the user is touching it right now. It disappears when they let go.
    // -----------------------------------------------------------------
    case STATE_BTN_HOLD: {                   // orange fast blink — button countdown
      if (blinkPhase(tick, 250, 50)) { r = 255; g = 100; }
      break;
    }
  }
}

// =====================================================================
// Task main loop
// =====================================================================
void LedManager::taskLoop(void* arg) {
  s_pixel.begin();
  s_pixel.setBrightness(s_brightness);

  // [Boot self-test] check the LED wiring/pin by eye at once on a LOLIN S3 etc.
  //   R→G→B lit for 150ms each, then off. If no colour appears here, it is a pin (38) or
  //   wiring/power problem, not a problem with the state logic.
  s_pixel.setPixelColor(0, s_pixel.Color(255, 0, 0)); s_pixel.show(); vTaskDelay(pdMS_TO_TICKS(150));
  s_pixel.setPixelColor(0, s_pixel.Color(0, 255, 0)); s_pixel.show(); vTaskDelay(pdMS_TO_TICKS(150));
  s_pixel.setPixelColor(0, s_pixel.Color(0, 0, 255)); s_pixel.show(); vTaskDelay(pdMS_TO_TICKS(150));
  s_pixel.clear(); s_pixel.show();   // initially OFF

  uint32_t tickStart = millis();

  // [Frame rate 30Hz]
  //   60Hz is excessive for a one-pixel status light. show() busy-waits 300us for the latch
  //   after the RMT transfer, so every frame carries a fixed cost. Even at 30Hz the breathing/
  //   blinking patterns are indistinguishable to the eye.
  const TickType_t frameDelay = pdMS_TO_TICKS(33);   // ~30Hz

  // [Skip the transfer when nothing changed]
  //   In steady-colour states such as TT_OFF(r=6), TT_IDLE and MANUAL, the same value was being
  //   pushed again every frame. Most of real use time is spent in these steady states, so a single
  //   dirty check makes the LED task's normal load effectively 0.
  //   However, for recovery from any glitch, a resend is forced once every 2 seconds.
  uint8_t  lastR = 0xFF, lastG = 0xFF, lastB = 0xFF;
  uint32_t lastShowMs = 0;
  uint8_t  br_applied = 0xFF;   // brightness last applied to the library

  for (;;) {
    uint32_t now = millis();
    uint32_t tick = now - tickStart;

    uint8_t r, g, b;
    renderFrame(s_state, tick, r, g, b);

    // blink overlay - if in progress it overrides the base pattern
    if (s_blinkActive) {
      if ((int32_t)(now - s_blinkUntilMs) < 0) {
        r = s_blinkR; g = s_blinkG; b = s_blinkB;
      } else {
        s_blinkActive = false;
      }
    }

    // Global brightness is applied only through the NeoPixel library's setBrightness().
    //   (previously a manual scale r*br/255 was multiplied here as well, 'applied twice',
    //    and as a result dark colours (DOOR_CLOSED r=6) were crushed to 0 and invisible.)
    //   If the brightness changed, reflect it in the library.
    if (br_applied != s_brightness) {
      br_applied = s_brightness;
      s_pixel.setBrightness(s_brightness);
      lastR = lastG = lastB = 0xFF;   // force a resend
    }

    const bool changed  = (r != lastR) || (g != lastG) || (b != lastB);
    const bool periodic = (now - lastShowMs) >= 2000;
    if (changed || periodic) {
      lastR = r; lastG = g; lastB = b;
      lastShowMs = now;
      s_pixel.setPixelColor(0, s_pixel.Color(r, g, b));
      s_pixel.show();
    }

    // watchdog heartbeat - signals that the LED task is alive
    // (the task is alive even if show() is skipped, so always update)
    Watchdog::heartbeatLed();

    vTaskDelay(frameDelay);
  }
}

// =====================================================================
// Public API
// =====================================================================
void LedManager::begin() {
  if (s_taskHandle) return;   // already started

  // Apply the brightness stored in NVS (safe even if called before Settings::begin() - uses the default)
  s_brightness = settings.ledBrightness();

  // Task priority slightly below the main loop (1) - the LED is best-effort
  // Generous stack size, since the NeoPixel show() call uses RMT
  BaseType_t ok = xTaskCreatePinnedToCore(
    taskLoop,
    "LedTask",
    3072,
    nullptr,
    1,                  // priority
    &s_taskHandle,
    1                   // core 1 (the main loop usually runs on core 1, but the LED work is short, so OK)
  );

  if (ok != pdPASS) {
    LOGE("LED", "Failed to create LED task");
  } else {
    LOGI("LED", "LED task started");
  }
}

void LedManager::setState(State s) {
  if (s_state == s) return;
  s_state = s;
  LOGD("LED", "State -> %s", stateName(s));
}

void LedManager::blink(uint8_t r, uint8_t g, uint8_t b, uint16_t durationMs) {
  s_blinkR = r;
  s_blinkG = g;
  s_blinkB = b;
  s_blinkUntilMs = millis() + durationMs;
  s_blinkActive = true;
}

void LedManager::setBrightness(uint8_t b) {
  s_brightness = b;
}

const char* LedManager::stateName(State s) {
  switch (s) {
    case STATE_OFF:      return "OFF";
    case STATE_BOOT:     return "BOOT";
    case STATE_AP:       return "AP";
    case STATE_STA_CONN: return "STA_CONN";
    case STATE_DOOR_CLOSED:  return "DOOR_CLOSED";
    case STATE_DOOR_MOVING:  return "DOOR_MOVING";
    case STATE_DOOR_OPEN:    return "DOOR_OPEN";
    case STATE_DOOR_STOPPED: return "DOOR_STOPPED";
    case STATE_DOOR_OPENING: return "DOOR_OPENING";
    case STATE_DOOR_CLOSING: return "DOOR_CLOSING";
    case STATE_MANUAL:      return "MANUAL";
    case STATE_BTN_HOLD:    return "BTN_HOLD";
    case STATE_ERROR:       return "ERROR";
    default:             return "?";
  }
}
