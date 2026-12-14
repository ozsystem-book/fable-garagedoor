// =============================================================================
// door_control.h
//   Relay-pulse garage door control (open / close / stop)
//
//   [Output layout — inherited from the original EspHap_GarageDoor]
//     RELAY_PIN      shared trigger relay
//     OPEN_DEDICATE  open-only line
//     CLOSE_DEDICATE close-only line
//   All active-HIGH. One action = RELAY + the matching dedicated pin HIGH together for RELAY_PULSE_MS.
//
//   [Stop]
//     inherited from the original click_stop_door() — if an opposite command arrives while
//     moving, OPEN_DEDICATE is pressed once to stop the motor (mimics the on-site remote).
//
//   [Fail-Safe]
//     begin() fixes every output LOW. Prevents misoperation during boot.
//
//   [Blocking]
//     the pulse blocks for RELAY_PULSE_MS (200ms). It is called in the HomeKit callback
//     context, and this much delay is tolerated, as in the original.
// =============================================================================
#pragma once

#include <Arduino.h>
#include "door_sense.h"

class DoorControl {
public:
  static void begin();          // output initialisation (every output LOW)

  // Drive toward the target state. Pulses the appropriate dedicated pin based on the current state.
  //   target: DoorSense::ST_OPEN or ST_CLOSED
  //   returns: true if a pulse was actually output (false if already at target or ignored)
  static bool driveTo(DoorSense::State target);

  // Stop while moving (fail-safe: always the OPEN button)
  static void stop();

  // Vent mode — opens the door only 1/3 (up to the bottom sensor) and stops.
  //   [Sequence] starts only from the closed state → OPEN pulse → as soon as bottom LOW is detected,
  //              CLOSE pulse (opposite button while moving = stop) → check the final position.
  //   [Failure handling] if the timing misses and it is not at 1/3, only log it; no retry.
  //   Asynchronous: runs in a separate task, so it returns at once. Ignored if already running.
  //   returns: true if started, false if it could not start (not closed / already running).
  static bool startVentMode();

  // Whether vent mode is in progress (for the web UI display)
  static bool ventInProgress();

private:
  static void relayWrite(bool on);
  static void pulse(uint8_t dedicatePin);   // RELAY + dedicated pin pulsed together
  static void ventTask(void* arg);          // vent mode state machine task
};
