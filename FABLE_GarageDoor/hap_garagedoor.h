// =============================================================================
// hap_garagedoor.h
//   HomeKit GarageDoorOpener 서비스 (HomeSpan)
//
//   [특성 — Characteristics]
//     CurrentDoorState  (읽기)  0=Open 1=Closed 2=Opening 3=Closing 4=Stopped
//     TargetDoorState   (읽기/쓰기) 0=Open 1=Closed
//     ObstructionDetected (읽기) 0=없음 1=있음  → 설정 obst_enabled 로 제어
//
//   [동작]
//     - 홈 앱에서 열기/닫기 → update()가 TargetDoorState 쓰기를 받아 DoorControl 구동
//     - 물리 센서(DoorSense)가 상태를 바꾸면 syncFromSensor()로 CurrentDoorState 갱신
//       (현장 리모컨/벽버튼으로 움직여도 홈 앱에 반영)
//     - CurrentDoorState 가 끝점(OPEN/CLOSED)에 도달하면 TargetDoorState 도 일치시켜
//       홈 앱이 "여는 중/닫는 중"에서 벗어나도록 한다.
//
//   [방해물]
//     GPIO42 에 방해물 센서(LOW=감지) 연결. 설정 obst_enabled(웹/CLI로 토글,
//     기본 OFF)가 ON 일 때만 pollObstruction()이 센서를 읽어 ObstructionDetected
//     에 반영한다. OFF 면 항상 0(없음). 안전상 자동 정지 등은 하지 않고 표시만 한다.
//
//   (ParkGuard hap_doorzone.h 의 서비스 클래스 패턴 계승 — 프로파일만 교체)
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
    // 초기값은 부팅 시 센서가 확정한 현재 상태로 맞춘다.
    uint8_t cur = mapCurrent(DoorSense::state());
    uint8_t tgt = mapTarget(DoorSense::state());

    _current = new Characteristic::CurrentDoorState(cur);
    _target  = new Characteristic::TargetDoorState(tgt);
    _obstruct = new Characteristic::ObstructionDetected(false);

    LOGI("HKGD", "GarageDoorOpener service created (cur=%u tgt=%u)", cur, tgt);
  }

  // 홈 앱에서 TargetDoorState 쓰기가 오면 호출됨 (HomeSpan)
  //   [이동 중 명령 = fail-safe 정지]
  //   이동 중 새 명령은 DoorControl 이 stop()(항상 OPEN)으로 처리한다. 그 결과는
  //   방향에 따라 '정지' 또는 '계속 열림'이라 미리 알 수 없으므로, 낙관적
  //   Opening/Closing 표시를 하지 않고 DoorSense(센서) 확정에 맡긴다.
  //   정지 상태에서 새로 이동을 시작하는 경우에만 반응성을 위해 낙관적 표시.
  boolean update() override {
    if (_target->updated()) {
      uint8_t t = _target->getNewVal();
      DoorSense::State cur = DoorSense::state();
      bool wasMoving = (cur == DoorSense::ST_OPENING || cur == DoorSense::ST_CLOSING);

      LOGI("HKGD", "HomeKit target -> %s (cur=%s)",
           (t == 0) ? "OPEN" : "CLOSED", DoorSense::stateName(cur));

      DoorControl::driveTo((t == 0) ? DoorSense::ST_OPEN : DoorSense::ST_CLOSED);

      // 낙관적 방향 표시를 하지 않는다.
      //   과거 명령 즉시 Opening/Closing 을 표시했는데, 이는 모터센서가 반대로
      //   배선돼 있을 때 그 오류를 '가려서' 홈앱 제어는 맞아 보이고 리모컨 제어만
      //   틀려 보이는 혼란을 낳았다. CurrentDoorState 는 항상 DoorSense(센서)가
      //   확정하도록 맡긴다 → 홈앱/리모컨 어느 쪽이든 실제 방향으로 일관 표시.
      (void)wasMoving;
    }
    return true;
  }

  // DoorSense 콜백에서 호출 — 물리 상태를 HomeKit에 반영
  void syncFromSensor(DoorSense::State s) {
    uint8_t cur = mapCurrent(s);
    if (_current->getVal() != cur) {
      _current->setVal(cur);
      LOGI("HKGD", "HomeKit current -> %s", DoorSense::stateName(s));
    }

    // ★ TargetDoorState 를 이동 방향/끝점에 맞춰 갱신한다.
    //   홈 앱의 차고문 애니메이션은 Current 와 Target 의 '관계'로 방향을 그린다.
    //   외부(리모컨) 조작으로 문이 움직일 때 Current 만 OPENING/CLOSING 으로
    //   바꾸고 Target 을 그대로 두면(예: 열리는 중인데 Target=CLOSED), 홈 앱이
    //   방향을 거꾸로 표시한다("여는 중"인데 화면엔 "닫는 중").
    //   → 이동 방향에 Target 을 맞춰 준다:
    //       OPENING/OPEN   → Target=OPEN(0)
    //       CLOSING/CLOSED → Target=CLOSED(1)
    //   (앱 조작 시엔 update()에서 Target 이 먼저 바뀌므로 이미 일치. 여기선
    //    외부 조작으로 센서가 먼저 바뀌는 경우를 보정한다.)
    switch (s) {
      case DoorSense::ST_OPENING:
      case DoorSense::ST_OPEN:
        if (_target->getVal() != 0) _target->setVal(0);   // 목표 = 열림
        break;
      case DoorSense::ST_CLOSING:
      case DoorSense::ST_CLOSED:
        if (_target->getVal() != 1) _target->setVal(1);   // 목표 = 닫힘
        break;
      default:
        // STOPPED/UNKNOWN: target 유지 (억지로 바꾸지 않음)
        break;
    }
    // 방해물은 pollObstruction()에서 주기적으로 갱신한다(여기서 다루지 않음).
  }

  // 방해물 센서 주기 갱신 — 메인 loop 에서 호출.
  //   설정 obst_enabled 가 ON 이면 GPIO42 를 읽어 ObstructionDetected 반영,
  //   OFF 면 항상 0(방해물 없음)으로 유지.
  //   ※ obstructionDetected()는 안정화 읽기라 ~100ms 블로킹 → 과도 호출 방지 위해
  //     상위에서 주기(예: 500ms)를 두고 부른다.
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
  // DoorSense::State → HomeKit CurrentDoorState (enum 값이 이미 동일하지만 명시적 매핑)
  static uint8_t mapCurrent(DoorSense::State s) {
    switch (s) {
      case DoorSense::ST_OPEN:    return 0;
      case DoorSense::ST_CLOSED:  return 1;
      case DoorSense::ST_OPENING: return 2;
      case DoorSense::ST_CLOSING: return 3;
      case DoorSense::ST_STOPPED: return 4;
      default:                    return 4;   // UNKNOWN → Stopped 로 노출
    }
  }
  // 현재 상태로부터 합리적인 TargetDoorState 추정 (초기값용)
  static uint8_t mapTarget(DoorSense::State s) {
    switch (s) {
      case DoorSense::ST_OPEN:
      case DoorSense::ST_OPENING: return 0;   // Open
      case DoorSense::ST_CLOSED:
      case DoorSense::ST_CLOSING: return 1;   // Closed
      default:                    return 1;   // 애매하면 Closed 목표(안전)
    }
  }

  SpanCharacteristic* _current;
  SpanCharacteristic* _target;
  SpanCharacteristic* _obstruct;
};

// =====================================================================
// 환기 모드 스위치 (HomeKit Switch 서비스)
//   ON  = 문을 1/3(환기 위치)로. 실제로 정확히 1/3 일 때만 ON 유지.
//   OFF = 문 닫기.
//   [양방향 동기화] 물리 문 상태가 1/3 이면 스위치 ON, 아니면 OFF 로 자동 반영.
//     (외부 리모컨으로 완전히 닫거나 열면 스위치가 스스로 OFF 가 된다.)
//     동기화는 syncVent() 를 메인 loop 에서 주기 호출해 수행한다.
// =====================================================================
class DevVentSwitch : public Service::Switch {
public:
  DevVentSwitch() : Service::Switch() {
    _on = new Characteristic::On(false);
    _lastReported = false;
  }

  // 홈 앱에서 스위치 토글 시 호출
  boolean update() override {
    if (_on->updated()) {
      bool want = _on->getNewVal();
      if (want) {
        // ON → 환기 모드 실행. 닫힘 상태가 아니면 startVentMode 가 거부하며,
        //   그 경우 스위치는 곧 syncVent 로 실제 상태(대개 OFF)에 맞춰진다.
        LOGI("VENTSW", "HomeKit vent switch ON -> start vent mode");
        DoorControl::startVentMode();
      } else {
        // OFF → 문 닫기 (이미 닫혀 있으면 driveTo 가 무시)
        LOGI("VENTSW", "HomeKit vent switch OFF -> close door");
        DoorControl::driveTo(DoorSense::ST_CLOSED);
      }
    }
    return true;
  }

  // 물리 상태 → 스위치 동기화 (메인 loop 에서 주기 호출).
  //   1/3 환기 위치일 때만 ON, 그 외(닫힘/완전개방/이동중/중간정지) OFF.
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
