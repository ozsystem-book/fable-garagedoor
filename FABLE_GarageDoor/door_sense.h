// =============================================================================
// door_sense.h
//   Garage door state tracking from position sensors (top/mid/bot) + motor direction sensors (fwd/rvs)
//
//   [State definitions — 1:1 with HomeKit GarageDoorOpener CurrentDoorState]
//     ST_OPEN     (0) fully open
//     ST_CLOSED   (1) fully closed
//     ST_OPENING  (2) opening
//     ST_CLOSING  (3) closing
//     ST_STOPPED  (4) stopped mid-way (at neither the open nor the closed end)
//
//   [Judgement principle — inherited from the original EspHap_GarageDoor]
//     Movement start/stop is detected from the edges of the motor direction sensors.
//       fwd LOW  → closing (CLOSING)
//       rvs LOW  → opening (OPENING)
//       both HIGH (stopped) → end point judged from the top/mid/bot position sensor combination:
//         all detecting   → fully closed (CLOSED)
//         none detecting  → fully open (OPEN)
//         anything else   → stopped mid-way (STOPPED)
//
//   [Chatter prevention]
//     - motor edge: confirmed after holding for MOTOR_CHAT_MAX × interval
//     - position sensors: at the moment of stopping, confirmed only when stable_read gives the same value samples times in a row
//       → removes false STOPPED judgements caused by contact bounce (inherits the original bug fix)
//
//   [Separate task]
//     sensor polling and judgement run in a FreeRTOS task → independent of the main loop / HomeSpan poll.
//     On a state change the registered callback is called (for updating the HomeKit service).
//
//   (inherits the interface shape of ParkGuard distance_sense.h — only the sensing backend is replaced)
// =============================================================================
#pragma once

#include <Arduino.h>

class DoorSense {
public:
  // enum aligned with the HomeKit CurrentDoorState values
  enum State : uint8_t {
    ST_OPEN     = 0,
    ST_CLOSED   = 1,
    ST_OPENING  = 2,
    ST_CLOSING  = 3,
    ST_STOPPED  = 4,
    ST_UNKNOWN  = 255
  };

  // state change callback - (previous state, new state)
  typedef void (*ChangeCallback)(State prev, State now);

  // start the measurement task. Call once from setup()
  static void begin();

  // Set only the GPIO pull-up/direction at once (recommended first, at the very top of setup).
  //   Called before begin() to remove the floating period of the input pins right after boot.
  //   Calling it twice is harmless (idempotent).
  static void initPins();

  // register the state change callback
  static void onChange(ChangeCallback cb);

  // === Current value queries ===
  static State    state();               // confirmed current state
  static bool     isMoving();            // whether OPENING/CLOSING
  static uint32_t transitions();         // cumulative number of state transitions
  static uint8_t  openPercent();         // how far open 0/33/66/100 (%)
  static bool     isVentPosition();      // exactly 1/3 (top=L, mid=H, bot=H)?
  static bool     obstructionDetected(); // debounced judgement of the obstruction sensor (GPIO42) (true=detected)
  static int      obstRaw();             // raw value (LOW=detected, for diagnosis)
  static const char* stateName(State s);

  // === Raw sensor value queries (diagnosis/CLI) ===
  static int  topSensor();               // LOW=detected
  static int  midSensor();
  static int  botSensor();
  static int  fwdMotor();                // LOW=running
  static int  rvsMotor();

  // print state/sensors
  static void printStatus(Print& out);

private:
  static void  taskLoop(void* arg);
  static int   stableReadPin(uint8_t pin, int samples, int intervalMs);  // generic debounced read
  static int   stableReadPos(uint8_t pin);       // position sensor debounce (200ms)
  static int   stableReadMotor(uint8_t pin);     // motor sensor debounce (200ms)
  static State classifyStopped();                // end-point judgement when stopped
  static void  updateMotorState();               // continuous debounce judgement of the motor sensors
  static void  setState(State s);
};
