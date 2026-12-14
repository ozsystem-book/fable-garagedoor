// =============================================================================
// hap_garagedoor.h
//   HomeKit GarageDoorOpener service (HomeSpan)
//
//   [Characteristics]
//     CurrentDoorState  (read)  0=Open 1=Closed 2=Opening 3=Closing 4=Stopped
//     TargetDoorState   (read/write) 0=Open 1=Closed
//     ObstructionDetected (read) 0=none 1=present  → controlled by the obst_enabled setting
//
//   [Operation]
//     - open/close in the Home app → update() receives the TargetDoorState write and drives DoorControl
//     - when the physical sensors (DoorSense) change the state, syncFromSensor() updates CurrentDoorState
//       (reflected in the Home app even when moved with the on-site remote/wall button)
//     - when CurrentDoorState reaches an end point (OPEN/CLOSED), TargetDoorState is matched too
//       so the Home app leaves "Opening/Closing".
//
//   [Obstruction]
//     an obstruction sensor (LOW=detected) is connected to GPIO42. Only when the obst_enabled
//     setting (toggled from web/CLI, default OFF) is ON does pollObstruction() read the sensor and
//     reflect it in ObstructionDetected. If OFF, always 0 (none). For safety it only displays; no automatic stop etc.
//
//   (inherits the service class pattern of ParkGuard hap_doorzone.h — only the profile is replaced)
// =============================================================================
#pragma once

#include "HomeSpan.h"
#include "app_config.h"
#include "app_log.h"
#include "door_sense.h"
#include "door_control.h"

class DevGarageDoor : public Service::GarageDoorOpener {
public:
  DevGarageDoor() : Service::GarageDoorOpener() {
    // the initial value is set to the current state the sensors confirmed at boot.
    uint8_t cur = mapCurrent(DoorSense::state());
    uint8_t tgt = mapTarget(DoorSense::state());

    _current = new Characteristic::CurrentDoorState(cur);
    _target  = new Characteristic::TargetDoorState(tgt);
    _obstruct = new Characteristic::ObstructionDetected(false);

    LOGI("HKGD", "GarageDoorOpener service created (cur=%u tgt=%u)", cur, tgt);
  }

  // Called when a TargetDoorState write arrives from the Home app (HomeSpan)
  //   [Command while moving = fail-safe stop]
  //   A new command while moving is handled by DoorControl as stop() (always OPEN). Depending on the
  //   direction the result is 'stop' or 'keeps opening', which cannot be known in advance, so no
  //   optimistic Opening/Closing is shown; it is left to DoorSense (sensor) confirmation.
  //   Only when starting a new movement from a stopped state is it shown optimistically, for responsiveness.
  boolean update() override {
    if (_target->updated()) {
      uint8_t t = _target->getNewVal();
      DoorSense::State cur = DoorSense::state();
      bool wasMoving = (cur == DoorSense::ST_OPENING || cur == DoorSense::ST_CLOSING);

      LOGI("HKGD", "HomeKit target -> %s (cur=%s)",
           (t == 0) ? "OPEN" : "CLOSED", DoorSense::stateName(cur));

      DoorControl::driveTo((t == 0) ? DoorSense::ST_OPEN : DoorSense::ST_CLOSED);

      // no optimistic direction display.
      //   Previously Opening/Closing was shown immediately on a command, but when the motor sensors were
      //   wired in reverse this 'masked' the fault, so Home app control looked right and only remote
      //   control looked wrong — a confusing situation. CurrentDoorState is always left for DoorSense
      //   (sensors) to confirm → consistent display of the real direction whether from the Home app or the remote.
      (void)wasMoving;
    }
    return true;
  }

  // Called from the DoorSense callback — reflects the physical state in HomeKit
  void syncFromSensor(DoorSense::State s) {
    uint8_t cur = mapCurrent(s);
    if (_current->getVal() != cur) {
      _current->setVal(cur);
      LOGI("HKGD", "HomeKit current -> %s", DoorSense::stateName(s));
    }

    // ★ Update TargetDoorState to match the movement direction/end point.
    //   The Home app's garage door animation draws the direction from the 'relationship' between Current and Target.
    //   When the door moves by an external (remote) operation, changing only Current to OPENING/CLOSING
    //   and leaving Target as is (e.g. opening while Target=CLOSED) makes the Home app show the
    //   direction backwards ("Opening" in reality, "Closing" on screen).
    //   → match Target to the movement direction:
    //       OPENING/OPEN   → Target=OPEN(0)
    //       CLOSING/CLOSED → Target=CLOSED(1)
    //   (when operated from the app, Target changes first in update(), so it already matches. Here we
    //    correct the case where the sensors change first because of an external operation.)
    switch (s) {
      case DoorSense::ST_OPENING:
      case DoorSense::ST_OPEN:
        if (_target->getVal() != 0) _target->setVal(0);   // target = open
        break;
      case DoorSense::ST_CLOSING:
      case DoorSense::ST_CLOSED:
        if (_target->getVal() != 1) _target->setVal(1);   // target = closed
        break;
      default:
        // STOPPED/UNKNOWN: keep target (do not force a change)
        break;
    }
    // the obstruction is updated periodically in pollObstruction() (not handled here).
  }

  // Periodic obstruction sensor update — called from the main loop.
  //   if the obst_enabled setting is ON, read GPIO42 and reflect it in ObstructionDetected;
  //   if OFF, always keep 0 (no obstruction).
  //   ※ obstructionDetected() is a debounced read that blocks ~100ms → to avoid calling it too often,
  //     the caller uses a period (e.g. 500ms).
  void pollObstruction() {
    bool report = false;
    if (settings.obstEnabled()) {
      report = DoorSense::obstructionDetected();
    }
    if ((_obstruct->getVal() != 0) != report) {
      _obstruct->setVal(report);
      LOGI("HKGD", "ObstructionDetected -> %d%s",
           report ? 1 : 0, settings.obstEnabled() ? "" : " (disabled, forced 0)");
    }
  }

private:
  // DoorSense::State → HomeKit CurrentDoorState (the enum values are already the same, but mapped explicitly)
  static uint8_t mapCurrent(DoorSense::State s) {
    switch (s) {
      case DoorSense::ST_OPEN:    return 0;
      case DoorSense::ST_CLOSED:  return 1;
      case DoorSense::ST_OPENING: return 2;
      case DoorSense::ST_CLOSING: return 3;
      case DoorSense::ST_STOPPED: return 4;
      default:                    return 4;   // UNKNOWN → exposed as Stopped
    }
  }
  // estimate a sensible TargetDoorState from the current state (for the initial value)
  static uint8_t mapTarget(DoorSense::State s) {
    switch (s) {
      case DoorSense::ST_OPEN:
      case DoorSense::ST_OPENING: return 0;   // Open
      case DoorSense::ST_CLOSED:
      case DoorSense::ST_CLOSING: return 1;   // Closed
      default:                    return 1;   // if unclear, target Closed (safe)
    }
  }

  SpanCharacteristic* _current;
  SpanCharacteristic* _target;
  SpanCharacteristic* _obstruct;
};

// =====================================================================
// Vent mode switch (HomeKit Switch service)
//   ON  = door to 1/3 (vent position). Stays ON only when it is actually exactly at 1/3.
//   OFF = close the door.
//   [Two-way sync] if the physical door is at 1/3 the switch is ON, otherwise it is set OFF automatically.
//     (if it is fully closed or opened with the external remote, the switch turns itself OFF.)
//     The sync is done by calling syncVent() periodically from the main loop.
// =====================================================================
class DevVentSwitch : public Service::Switch {
public:
  DevVentSwitch() : Service::Switch() {
    _on = new Characteristic::On(false);
    _lastReported = false;
  }

  // Called when the switch is toggled in the Home app
  boolean update() override {
    if (_on->updated()) {
      bool want = _on->getNewVal();
      if (want) {
        // ON → run vent mode. If not closed, startVentMode refuses, and in that case
        //   the switch is soon matched to the real state (usually OFF) by syncVent.
        LOGI("VENTSW", "HomeKit vent switch ON -> start vent mode");
        DoorControl::startVentMode();
      } else {
        // OFF → close the door (driveTo ignores it if already closed)
        LOGI("VENTSW", "HomeKit vent switch OFF -> close door");
        DoorControl::driveTo(DoorSense::ST_CLOSED);
      }
    }
    return true;
  }

  // Physical state → switch sync (called periodically from the main loop).
  //   ON only at the 1/3 vent position; OFF otherwise (closed/fully open/moving/stopped mid-way).
  void syncVent() {
    bool vent = DoorSense::isVentPosition();
    if (vent != _lastReported) {
      _lastReported = vent;
      if (_on->getVal() != vent) {
        _on->setVal(vent);
        LOGI("VENTSW", "Vent switch synced -> %s", vent ? "ON" : "OFF");
      }
    }
  }

private:
  SpanCharacteristic* _on;
  bool _lastReported;
};
