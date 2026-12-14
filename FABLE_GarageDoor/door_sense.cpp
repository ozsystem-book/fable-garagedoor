// =============================================================================
// door_sense.cpp
//   Garage door state tracking from position sensors + motor direction sensors (original logic inherited + chatter fix)
// =============================================================================
#include "door_sense.h"
#include "app_config.h"
#include "app_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// ---- Internal state ----
static volatile DoorSense::State s_state = DoorSense::ST_UNKNOWN;
static DoorSense::ChangeCallback s_cb = nullptr;
static volatile uint32_t s_transitions = 0;

// For continuous motor-sensor debouncing: the last 'confirmed' stable level (0xFF = not initialised at boot)
static int s_stableFwd = 0xFF;
static int s_stableRvs = 0xFF;

// Reverse-direction masking timer right after a stop (0 = no masking)
//   the time one side was confirmed stopped (ACTIVE→INACTIVE). For MOTOR_REVERSE_MASK_MS
//   after that, a new ACTIVE on the opposite channel is ignored.
static uint32_t s_fwdStopMs = 0;   // time FWD stopped
static uint32_t s_rvsStopMs = 0;   // time RVS stopped

// =====================================================================
// Generic debounced read
//   confirmed only when the same value is read samples times in a row. If it wavers, the counter resets and it retries.
//   It is called in task context, so vTaskDelay can be used.
//   → spikes shorter than the hold time (samples×interval) are filtered out automatically.
// =====================================================================
int DoorSense::stableReadPin(uint8_t pin, int samples, int intervalMs) {
  int v = digitalRead(pin);
  int cnt = 0;
  while (cnt < samples) {
    vTaskDelay(pdMS_TO_TICKS(intervalMs));
    int r = digitalRead(pin);
    if (r == v) {
      cnt++;
    } else {
      v = r;
      cnt = 0;
    }
  }
  return v;
}

// Position sensor debounce (200ms) — removes contact bounce
int DoorSense::stableReadPos(uint8_t pin) {
  return stableReadPin(pin, POS_STABLE_SAMPLES, POS_STABLE_INTERVAL);
}

// Motor sensor debounce (200ms) — removes back-EMF spikes at stop
int DoorSense::stableReadMotor(uint8_t pin) {
  return stableReadPin(pin, MOTOR_STABLE_SAMPLES, MOTOR_STABLE_INTERVAL);
}

// =====================================================================
// End-point judgement in the stopped state (with debounced position sensors)
//
//   [Physical layout — 3 mercury tilt sensors, one at every 1/3 of the door]
//     When the door is closed all 3 sensor contacts are OPEN → INPUT_PULLUP, so all HIGH.
//     As the door opens and passes each sensor point, the mercury closes the contact to GND → LOW.
//     So "number of sensors that are LOW = how far open".
//
//        LOW count  position        state
//        --------   -------------   ----------
//          0        fully closed    CLOSED   (top=H mid=H bot=H)
//          1        about 1/3 open  STOPPED  (bot=L)
//          2        about 2/3 open  STOPPED  (bot=L mid=L)
//          3        fully open      OPEN     (top=L mid=L bot=L)
//
//   At boot/stop the position is fully determined by the sensor states alone, even without direction information.
//   (physically more accurate than the original's direction-dependent asymmetric judgement — a unified, direction-independent judgement)
// =====================================================================
DoorSense::State DoorSense::classifyStopped() {
  int t = stableReadPos(PIN_DOOR_TOP);
  int m = stableReadPos(PIN_DOOR_MID);
  int b = stableReadPos(PIN_DOOR_BOT);

  int lowCount = (t == LOW) + (m == LOW) + (b == LOW);  // how far open (0~3)

  if (lowCount == 3) return ST_OPEN;      // fully open
  if (lowCount == 0) return ST_CLOSED;    // fully closed
  return ST_STOPPED;                      // 1~2 = partly open (stopped mid-way)
}

// =====================================================================
// Open percentage (0=closed, 100=fully open)
//   returns an approximate open ratio based on the LOW count. For diagnosis/display.
// =====================================================================
uint8_t DoorSense::openPercent() {
  int t = digitalRead(PIN_DOOR_TOP);
  int m = digitalRead(PIN_DOOR_MID);
  int b = digitalRead(PIN_DOOR_BOT);
  int lowCount = (t == LOW) + (m == LOW) + (b == LOW);
  return (uint8_t)(lowCount * 100 / 3);   // 0/33/66/100
}

// Exactly at the 1/3 vent position? Only top is LOW (detecting); mid/bot are HIGH.
//   (as the door opens they go LOW from top to bottom, so 1/3 = only top has come down)
bool DoorSense::isVentPosition() {
  return (digitalRead(PIN_DOOR_TOP) == LOW) &&
         (digitalRead(PIN_DOOR_MID) == HIGH) &&
         (digitalRead(PIN_DOOR_BOT) == HIGH);
}

// Debounced judgement of the obstruction sensor (GPIO42).
//   'detected' is confirmed only when OBST_SENSOR_ACTIVE (LOW) is read OBST_STABLE_SAMPLES times in a row.
//   Short noise spikes are ignored. Whether to reflect it in HomeKit is up to the caller.
bool DoorSense::obstructionDetected() {
  int v = stableReadPin(PIN_OBSTRUCTION, OBST_STABLE_SAMPLES, OBST_STABLE_INTERVAL);
  return (v == OBST_SENSOR_ACTIVE);
}

int DoorSense::obstRaw() {
  return digitalRead(PIN_OBSTRUCTION);
}

// =====================================================================
// Continuous debounce judgement of the motor sensors (edge scheme → continuous debouncing)
//
//   [The core of the noise handling]
//   On every poll each motor sensor is debounced for 200ms with stableReadMotor() to get the
//   'real level'. The state transitions only when that stable level differs from the last confirmed value.
//   → if the reverse current at the moment of stopping lasts less than 200ms, it is never confirmed
//     as a stable level in the first place, so it is ignored.
//
//   [Reverse-direction masking right after a stop]
//   When one side is confirmed stopped, that time is recorded, and for MOTOR_REVERSE_MASK_MS an
//   ACTIVE transition on the opposite channel is suppressed. This doubly blocks the reverse current
//   induced at the moment of stopping from being mistaken for a momentary drive of the opposite channel.
//
//   Priority: within one poll FWD is handled first and then RVS, and when a stop is confirmed
//   the reverse-direction masking timer is set.
// =====================================================================
void DoorSense::updateMotorState() {
  uint32_t now = millis();

  // debounce each motor sensor for 200ms to get the real level (LOW=running).
  int fwd = stableReadMotor(PIN_MOTOR_FWD);
  int rvs = stableReadMotor(PIN_MOTOR_RVS);

  bool fwdActive = (fwd == DOOR_SENSOR_ACTIVE);   // driving to close
  bool rvsActive = (rvs == DOOR_SENSOR_ACTIVE);   // driving to open

  // =====================================================================
  // Core principle (a hardware fact):
  //   while the motor is running, the 'direction' is decided by the motor sensors alone. Position sensors are not looked at.
  //     FWD active → closing (CLOSING)
  //     RVS active → opening (OPENING)
  //   The position sensors (classifyStopped) are used only when 'both are stopped', i.e. to judge
  //   where it stopped (fully open/closed / stopped mid-way).
  //
  //   ※ classifyStopped is never called while moving. (while driving, the position sensors are at
  //     transitional intermediate values and cause false OPEN/CLOSED judgements — e.g. a false OPEN while closing)
  // =====================================================================

  // ---- driving: reflect only the direction ----
  if (fwdActive && !rvsActive) {
    // masking to avoid mistaking reverse current right after a recent RVS stop
    if (s_rvsStopMs != 0 && (now - s_rvsStopMs) < MOTOR_REVERSE_MASK_MS) {
      // masking window: hold the confirmation
    } else {
      if (s_state != ST_CLOSING) { LOGD("DOOR", "Motor FWD -> CLOSING"); setState(ST_CLOSING); }
    }
    s_stableFwd = fwd; s_stableRvs = rvs;
    return;
  }
  if (rvsActive && !fwdActive) {
    if (s_fwdStopMs != 0 && (now - s_fwdStopMs) < MOTOR_REVERSE_MASK_MS) {
      // masking window: hold the confirmation
    } else {
      if (s_state != ST_OPENING) { LOGD("DOOR", "Motor RVS -> OPENING"); setState(ST_OPENING); }
    }
    s_stableFwd = fwd; s_stableRvs = rvs;
    return;
  }

  // ---- both active (abnormal: cannot drive both at once) → ignore and keep the previous state ----
  if (fwdActive && rvsActive) {
    LOGW("DOOR", "Both motor sensors active (impossible) — ignoring");
    return;
  }

  // ---- both stopped (HIGH) → if it just stopped, record the stop time, then judge the end point from the position ----
  // if the previous state was driving (a stop transition), set the reverse-direction masking timer.
  bool wasMoving = (s_state == ST_CLOSING || s_state == ST_OPENING);
  if (wasMoving) {
    if (s_state == ST_CLOSING) s_fwdStopMs = now;   // stopped while closing
    else                       s_rvsStopMs = now;   // stopped while opening
    LOGD("DOOR", "Motor stopped -> classify by position");
  }
  s_stableFwd = fwd; s_stableRvs = rvs;

  // in the stopped state, judge the end point with the position sensors (fully open/closed or stopped mid-way)
  State pos = classifyStopped();
  if (pos != s_state) setState(pos);
}

// =====================================================================
// State change + callback
// =====================================================================
void DoorSense::setState(State s) {
  State prev = s_state;
  if (s == prev) return;
  s_state = s;
  s_transitions++;
  if (s_cb) s_cb(prev, s);
}

// =====================================================================
// Measurement task
// =====================================================================
void DoorSense::taskLoop(void* arg) {
  (void)arg;
  for (;;) {
    updateMotorState();
    // updateMotorState may itself already take up to ~400ms (FWD+RVS debouncing),
    // but in a steady state that is not wavering the actual wait is very short.
    // The extra poll interval is kept to a minimum.
    vTaskDelay(pdMS_TO_TICKS(DOOR_POLL_MS));
  }
}

// =====================================================================
// Start
// =====================================================================
// =====================================================================
// Set only the GPIO pull-up/direction at once (called at the very top of boot)
//   separated from begin() to minimise the floating period of the input pins. Calling it twice is harmless.
// =====================================================================
void DoorSense::initPins() {
  static bool s_done = false;
  if (s_done) return;              // idempotent

  // position/motor sensor inputs (inherits the original fable_gpio_init)
  pinMode(PIN_DOOR_TOP,  INPUT_PULLUP);
  pinMode(PIN_DOOR_MID,  INPUT_PULLUP);
  pinMode(PIN_DOOR_BOT,  INPUT_PULLUP);
  pinMode(PIN_MOTOR_FWD, INPUT_PULLUP);
  pinMode(PIN_MOTOR_RVS, INPUT_PULLUP);

  // operating-mode pin (inherits the original OPMODE) — INPUT_PULLUP guarantees HIGH.
  pinMode(PIN_OPMODE, INPUT_PULLUP);

  // reserved pins (the original OPEN/CLOSE_SENSOR) — pull-ups to prevent floating.
  pinMode(PIN_RSVD_OPEN_SNS,  INPUT_PULLUP);
  pinMode(PIN_RSVD_CLOSE_SNS, INPUT_PULLUP);

  // unpair button (inherits the original UNPARING_PIN) — polled in the main loop.
  pinMode(PIN_UNPAIR, INPUT_PULLUP);

  // obstruction sensor (GPIO42, LOW=detected) — reflected in HomeKit only when the setting is ON.
  //   the pin is always held with a pull-up; whether to read/link it is decided higher up.
  pinMode(PIN_OBSTRUCTION, INPUT_PULLUP);

  s_done = true;
}

// =====================================================================
// Start
// =====================================================================
void DoorSense::begin() {
  // if the pin pull-ups are not set yet, fix them now (if already called at the very top of
  // setup, it is ignored idempotently).
  initPins();

  // check OPMODE (after the pull-ups settle)
  delayMicroseconds(50);
  if (digitalRead(PIN_OPMODE) == LOW) {
    LOGW("DOOR", "OPMODE=LOW detected (alt sensor mode) — not supported, "
                 "using position+motor sensing anyway");
  }

  // confirm the current state at boot immediately (debounced read)
  // confirm the current state at boot immediately (debounced read)
  //   motor polarity (inherited from the original): running = LOW.
  //     fwd LOW → closing (CLOSING), rvs LOW → opening (OPENING).
  //     both HIGH (stopped) → judge the end point with the position sensors (classifyStopped).
  int fwd = stableReadMotor(PIN_MOTOR_FWD);
  int rvs = stableReadMotor(PIN_MOTOR_RVS);
  if (fwd == DOOR_SENSOR_ACTIVE) {          // LOW = running forward (closing)
    s_state = ST_CLOSING;
  } else if (rvs == DOOR_SENSOR_ACTIVE) {   // LOW = running in reverse (opening)
    s_state = ST_OPENING;
  } else {
    s_state = classifyStopped();
  }
  s_stableFwd = fwd;
  s_stableRvs = rvs;

  LOGI("DOOR", "Initial state: %s", stateName(s_state));

  // detection task (core 0, priority 2)
  xTaskCreatePinnedToCore(taskLoop, "door_sense", 4096, nullptr, 2, nullptr, 0);
}

void DoorSense::onChange(ChangeCallback cb) { s_cb = cb; }

// =====================================================================
// Queries
// =====================================================================
DoorSense::State DoorSense::state()      { return s_state; }
bool     DoorSense::isMoving()           { return s_state == ST_OPENING || s_state == ST_CLOSING; }
uint32_t DoorSense::transitions()        { return s_transitions; }
int      DoorSense::topSensor()          { return digitalRead(PIN_DOOR_TOP); }
int      DoorSense::midSensor()          { return digitalRead(PIN_DOOR_MID); }
int      DoorSense::botSensor()          { return digitalRead(PIN_DOOR_BOT); }
int      DoorSense::fwdMotor()           { return digitalRead(PIN_MOTOR_FWD); }
int      DoorSense::rvsMotor()           { return digitalRead(PIN_MOTOR_RVS); }

const char* DoorSense::stateName(State s) {
  switch (s) {
    case ST_OPEN:    return "OPEN";
    case ST_CLOSED:  return "CLOSED";
    case ST_OPENING: return "OPENING";
    case ST_CLOSING: return "CLOSING";
    case ST_STOPPED: return "STOPPED";
    default:         return "UNKNOWN";
  }
}

void DoorSense::printStatus(Print& out) {
  out.printf("Door state : %s\r\n", stateName(s_state));
  out.printf("Position   : top=%d mid=%d bot=%d  (LOW count = open level)\r\n",
             topSensor(), midSensor(), botSensor());
  out.printf("Open level : %u%%  (0=closed, 33/66=partial, 100=open)\r\n", openPercent());
  out.printf("Motor      : fwd=%d rvs=%d  (LOW=driving)\r\n", fwdMotor(), rvsMotor());
  out.printf("Transitions: %u\r\n", (unsigned)s_transitions);
}
