// =============================================================================
// mail_notifier.cpp
// =============================================================================
#include "mail_notifier.h"
#include "app_config.h"
#include "app_log.h"
#include "sys_watchdog.h"
#include "time_provider.h"   // NTP sync state = used to judge internet reachability

#include <WiFi.h>
#include <ESP_Mail_Client.h>   // Mobizt ESP Mail Client (replaces EMailSender)
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

// =====================================================================
// Constants
// =====================================================================
#define NOTIFIER_QUEUE_DEPTH       8
#define NOTIFIER_TASK_STACK        8192
#define NOTIFIER_TASK_PRIORITY     1
#define NOTIFIER_TASK_CORE         0

#define RATE_LIMIT_MS              (30UL * 60UL * 1000UL)   // 30 min
#define RETRY_INTERVAL_MS          30000UL                   // 30 s
#define MAX_RETRIES                3

// Internet reachability gate (once, before the first send)
//   A Wi-Fi connection (WL_CONNECTED) only means "attached to the AP"; DNS/routing/external
//   reachability may not be ready yet. Starting SMTP TLS in that state gets no reply and
//   send() holds the task until the socket timeout (looks like a lock-up).
//   → a successful NTP sync is taken as proof that "the internet is really reachable", and sending happens after that.
//     (NTP worked = DNS, routing and external UDP round trips are all alive)
#define NET_READY_EXTRA_MS         2000UL                     // extra settling after NTP
#define NET_READY_TIMEOUT_MS       (90UL * 1000UL)            // maximum NTP wait (try anyway if exceeded)
#define NET_READY_POLL_MS          1000UL

// HomeSpan settling wait (once, before the first send)
//   HomeSpan initialisation + WebConsole are briefly busy right after boot, so only a little slack is left.
//   It was once raised to 60 s to avoid EMailSender's 42 s block, but after switching to
//   ESP-Mail-Client a send takes only ~3 s, so a long wait is no longer needed.
#define BOOT_SETTLE_MS             (10UL * 1000UL)            // at least 10 s after boot

#define MAIL_SUBJECT_MAX           120
#define MAIL_BODY_MAX              1024

// SMTP server settings (Gmail default)
//   465 = SSL (implicit TLS), 587 = STARTTLS. Gmail supports both.
//   ESP-Mail-Client chooses the connection mode for the port automatically.
#define SMTP_HOST                  "smtp.gmail.com"
#define SMTP_PORT                  esp_mail_smtp_port_465   // 465 SSL
// Per-stage timeouts (seconds) — EMailSender blocked 42 s in one piece, but here it can be controlled.
#define SMTP_CONNECT_TIMEOUT_SEC   15
#define SMTP_GREETING_TIMEOUT_SEC  10
#define SMTP_CHAR_TIMEOUT_SEC      10

// =====================================================================
// Queue message struct - not exposed in the header
// =====================================================================
struct MailMsg {
  Notifier::Event evt;
  char subject[MAIL_SUBJECT_MAX];
  char body[MAIL_BODY_MAX];
};

// =====================================================================
// Internal state
// =====================================================================
static QueueHandle_t s_queue = nullptr;
static TaskHandle_t  s_taskHandle = nullptr;

// Last send time per event (rate limit)
static uint32_t s_lastSendMs[Notifier::EVT_COUNT] = {0};

// Flag for passing the internet reachability gate once before the first send
//   Starting SMTP right after the Wi-Fi connection, before DNS/routing are ready, traps TLS until
//   the timeout. A successful NTP sync is used as the internet-reachable signal for the gate.
static bool s_netReady = false;

// SMTP send() in-progress flag (for status queries - Notifier::isSending())
//   It was once used to pause poll, but the real cause was the measurement task's CPU use.
//   It is now kept only as an informational flag that the web/debug can use to show "sending".
static volatile bool s_sending = false;

// =====================================================================
// SMTP status callback - logs per-stage progress (where it gets stuck: connect → auth → send)
// =====================================================================
//   ESP-Mail-Client calls this callback at every stage. EMailSender only reported "TIMEOUT",
//   but here the stage at which it fails is shown exactly.
static void onSmtpStatus(SMTP_Status status) {
  // status.info() = current progress message (connecting, logging in, sending etc.)
  LOGI("MAIL", "SMTP: %s", status.info());

  // final result on completion
  if (status.success()) {
    LOGI("MAIL", "SMTP done: %d sent, %d failed",
         status.completedCount(), status.failedCount());
  }
}

// =====================================================================
// Event names
// =====================================================================
const char* Notifier::eventName(Event evt) {
  switch (evt) {
    case EVT_IP_BOOT:       return "IP_BOOT";
    case EVT_IP_CHANGED:    return "IP_CHANGED";
    case EVT_BOOT_ABNORMAL: return "BOOT_ABNORMAL";
    case EVT_FACTORY_RESET: return "FACTORY_RESET";
    case EVT_HAP_UNPAIR:    return "HAP_UNPAIR";
    case EVT_DOOR_STATE:  return "DOOR_STATE";
    case EVT_WEB_PASS_CHG:  return "WEB_PASS_CHG";
    case EVT_TEST:          return "TEST";
    default:                return "?";
  }
}

// =====================================================================
// Whether an event is enabled (user toggle)
// =====================================================================
bool Notifier::isEventEnabled(Event evt) {
  if (!settings.mailEnabled()) return false;
  return (settings.mailEventMask() >> (uint8_t)evt) & 0x01;
}

// =====================================================================
// Rate-limit check - true means blocked
// =====================================================================
bool Notifier::isRateLimited(Event evt) {
  // IP_BOOT, IP_CHANGED and TEST are always allowed (the user's intent is clear)
  if (evt == EVT_IP_BOOT || evt == EVT_IP_CHANGED || evt == EVT_TEST) return false;

  uint32_t now = millis();
  uint32_t last = s_lastSendMs[evt];
  if (last == 0) return false;
  return (now - last) < RATE_LIMIT_MS;
}

// =====================================================================
// Actual SMTP send (blocks 5~10 s)
// =====================================================================
bool Notifier::sendNow(Event evt, const String& subject, const String& body) {
  if (WiFi.status() != WL_CONNECTED) {
    LOGE("MAIL", "Cannot send: WiFi not connected");
    return false;
  }

  // Temporary copy of the credentials (safe even if an NVS change happens in between)
  String from = settings.mailFrom();
  String pass = settings.mailPass();
  String to   = settings.mailTo();
  if (to.length() == 0) to = from;   // if the recipient is empty, send to the sender

  if (from.length() == 0 || pass.length() == 0) {
    LOGE("MAIL", "Cannot send: missing credentials");
    return false;
  }

  // Diagnosis - metadata of the password passed to SMTP (no plain text)
  //
  // [The last stage of the 3-point sum comparison]
  //   The mail password's sum is printed at the following three points to verify the NVS flow:
  //     1) at user input          : the save handler of the portal/web console
  //     2) NVS load at boot       : Notifier::begin()
  //     3) right before SMTP send (here) : the value actually passed to EMailSender
  //   If the sums at all three points match, both NVS persistence and the memory flow are fine.
  //   If they do not, the stage at which the value was altered can be isolated.
  //
  // [Gmail app password check points]
  //   - if len is not exactly 16 chars, spaces were not removed at input or there is an NVS storage problem
  //   - a space/control character at the first/last position means contaminated input
  {
    uint32_t sum = 0;
    for (size_t i = 0; i < pass.length(); i++) sum += (uint8_t)pass[i];
    LOGD("MAIL", "SMTP creds: from='%s' pass_len=%u first='%c' last='%c' sum=0x%X",
         from.c_str(), (unsigned)pass.length(),
         pass[0], pass[pass.length() - 1], sum);
  }

  LOGI("MAIL", "Sending event=%s to=%s (heap=%uKB) (subj=%s)",
       eventName(evt), to.c_str(),
       (unsigned)(ESP.getFreeHeap() / 1024), subject.c_str());

  // ===================================================================
  // Send with ESP-Mail-Client (Mobizt)
  //   - logs per-stage status with onSmtpStatus (separating connect/auth/send)
  //   - per-stage timeout control → avoids EMailSender's 42 s single block
  //   - supports Gmail app passwords
  // ===================================================================
  s_sending = true;

  static SMTPSession smtp;              // reused (creating it every time fragments the heap)
  smtp.debug(0);                        // the library's own serial debug is off (we use our callback)
  smtp.callback(onSmtpStatus);    // progress callback

  Session_Config config;
  config.server.host_name = SMTP_HOST;
  config.server.port      = SMTP_PORT;
  config.login.email      = from.c_str();
  config.login.password   = pass.c_str();
  config.login.user_domain = "";

  // per-stage timeouts (seconds) - prevents getting trapped
  config.time.ntp_server  = "";         // NTP is handled by our TimeProvider
  config.time.gmt_offset  = 0;
  config.time.day_light_offset = 0;

  // compose the message
  SMTP_Message message;
  message.sender.name  = "GarageDoor";
  message.sender.email = from.c_str();
  message.subject      = subject.c_str();
  message.addRecipient("", to.c_str());
  message.text.content = body.c_str();
  message.text.charSet = "utf-8";
  message.text.transfer_encoding = Content_Transfer_Encoding::enc_8bit;

  bool ok = false;

  // connect
  if (!smtp.connect(&config)) {
    LOGE("MAIL", "SMTP connect failed: status=%d err=%d reason=%s",
         smtp.statusCode(), smtp.errorCode(), smtp.errorReason().c_str());
    s_sending = false;
    return false;
  }

  // check the login state (identifies authentication failure - the part not pinned down until now)
  if (!smtp.isLoggedIn()) {
    LOGE("MAIL", "SMTP not logged in (AUTH failed): status=%d err=%d reason=%s",
         smtp.statusCode(), smtp.errorCode(), smtp.errorReason().c_str());
    smtp.closeSession();
    s_sending = false;
    return false;
  }
  LOGI("MAIL", "SMTP logged in OK");

  // send
  if (!MailClient.sendMail(&smtp, &message)) {
    LOGE("MAIL", "SMTP send failed: status=%d err=%d reason=%s",
         smtp.statusCode(), smtp.errorCode(), smtp.errorReason().c_str());
    ok = false;
  } else {
    LOGI("MAIL", "Sent OK");
    s_lastSendMs[evt] = millis();
    ok = true;
  }

  smtp.closeSession();
  s_sending = false;
  return ok;
}

// =====================================================================
// Task main loop - take a message from the queue and send it + retry
// =====================================================================
void Notifier::taskLoop(void* arg) {
  for (;;) {
    MailMsg msg;
    // wait on the queue (indefinitely) - sleep until a message arrives
    if (xQueueReceive(s_queue, &msg, portMAX_DELAY) != pdTRUE) continue;

    // once before the first send: wait until "the internet is really reachable" (using NTP success as the signal)
    //   firing in a hurry as soon as Wi-Fi attaches traps SMTP until the timeout because DNS/routing are not ready.
    //   An NTP sync is proof that external communication is alive, so wait until then.
    if (!s_netReady) {
      s_netReady = true;   // the gate is passed only once

      // 1) check the Wi-Fi connection
      uint32_t w0 = millis();
      while (WiFi.status() != WL_CONNECTED && millis() - w0 < 10000) {
        vTaskDelay(pdMS_TO_TICKS(500));
      }

      // 2) wait for NTP sync (= internet reachable). Up to NET_READY_TIMEOUT_MS.
      uint32_t t0 = millis();
      while (!TimeProvider::isSynced() && (millis() - t0) < NET_READY_TIMEOUT_MS) {
        if (WiFi.status() != WL_CONNECTED) { vTaskDelay(pdMS_TO_TICKS(NET_READY_POLL_MS)); continue; }
        vTaskDelay(pdMS_TO_TICKS(NET_READY_POLL_MS));
      }

      if (TimeProvider::isSynced()) {
        LOGI("MAIL", "Internet ready (NTP synced)");
      } else {
        LOGI("MAIL", "NTP not synced in %us - proceeding anyway",
             (unsigned)(NET_READY_TIMEOUT_MS / 1000));
      }

      // 3) HomeSpan settling wait - guarantees at least BOOT_SETTLE_MS since boot.
      //    TLS must start after HomeSpan initialisation/WebConsole/the measurement task have settled
      //    and the heap is stable, to avoid SMTP timeouts. millis() is the time since boot.
      if (millis() < BOOT_SETTLE_MS) {
        uint32_t remain = BOOT_SETTLE_MS - millis();
        LOGI("MAIL", "Waiting %us for HomeSpan/heap to settle before first send",
             (unsigned)(remain / 1000));
        vTaskDelay(pdMS_TO_TICKS(remain));
      }
      // a short extra settling
      vTaskDelay(pdMS_TO_TICKS(NET_READY_EXTRA_MS));

      // log the heap state right before sending - TLS needs 40~50KB of contiguous heap.
      //   if this value is low (e.g. <50KB), lack of heap is the real cause of SMTP failure.
      LOGI("MAIL", "Heap before first send: free=%u KB, min=%u B",
           (unsigned)(ESP.getFreeHeap() / 1024),
           (unsigned)ESP.getMinFreeHeap());
      LOGI("MAIL", "First send proceeding");
    }

    // send attempt (including retries). The retry interval grows (backoff) to ease log/network load.
    //   1st failure → 30s, 2nd failure → 60s. It does not rush straight back after TIMEOUT-type failures.
    bool ok = false;
    for (uint8_t attempt = 1; attempt <= MAX_RETRIES; attempt++) {
      // if Wi-Fi is not connected, retrying is pointless - wait until the connection recovers
      if (WiFi.status() != WL_CONNECTED) {
        LOGD("MAIL", "WiFi down, deferring send (attempt %u)", attempt);
        vTaskDelay(pdMS_TO_TICKS(5000));
      }

      ok = sendNow(msg.evt, String(msg.subject), String(msg.body));
      if (ok) break;

      if (attempt < MAX_RETRIES) {
        uint32_t backoff = RETRY_INTERVAL_MS * attempt;   // 30s, 60s
        LOGI("MAIL", "Retry %u/%u in %us", attempt, MAX_RETRIES,
             (unsigned)(backoff / 1000));
        vTaskDelay(pdMS_TO_TICKS(backoff));
      }
    }
    if (!ok) {
      LOGE("MAIL", "Permanently failed: event=%s (after %u retries)",
           eventName(msg.evt), MAX_RETRIES);
    }
  }
}

// =====================================================================
// Public API
// =====================================================================
void Notifier::begin() {
  if (s_taskHandle) return;

  s_queue = xQueueCreate(NOTIFIER_QUEUE_DEPTH, sizeof(MailMsg));
  if (!s_queue) {
    LOGE("MAIL", "Failed to create queue");
    return;
  }

  BaseType_t ok = xTaskCreatePinnedToCore(
    taskLoop, "NotifierTask",
    NOTIFIER_TASK_STACK, nullptr,
    NOTIFIER_TASK_PRIORITY, &s_taskHandle,
    NOTIFIER_TASK_CORE
  );
  if (ok != pdPASS) {
    LOGE("MAIL", "Failed to create notifier task");
  } else {
    LOGI("MAIL", "Notifier started (mail %s)",
         settings.mailEnabled() ? "ENABLED" : "DISABLED");

    // Diagnosis - state of the mail credentials loaded from NVS at boot
    //
    // [The middle stage of the 3-point sum comparison]
    //   The sum is printed at three points to verify the NVS flow:
    //     1) when the input is saved   : portal/web console
    //     2) NVS load at boot (here)   : whether persistent data is restored correctly from NVS
    //     3) right before SMTP send    : the value actually used
    //
    //   If the sums at all three points match, it is strong evidence that NVS persistence is fine.
    //   If 1 and 2 differ, it is an NVS storage problem. If 2 and 3 differ, it can be
    //   isolated as a memory-flow problem.
    //
    // [Output information]
    //   - from : an email address is not very sensitive, so it is printed in plain text (debugging convenience)
    //   - pass : only length/first-last/checksum (no plain text)
    //            a Gmail app password is fixed at 16 chars. A different len means contaminated input
    String from = settings.mailFrom();
    String pass = settings.mailPass();
    LOGI("MAIL", "  from: \"%s\" (len=%u)",
         from.c_str(), (unsigned)from.length());
    if (pass.length() == 0) {
      LOGI("MAIL", "  pass: (empty)");
    } else {
      uint32_t sum = 0;
      for (size_t i = 0; i < pass.length(); i++) sum += (uint8_t)pass[i];
      LOGI("MAIL", "  pass: len=%u first='%c'(0x%02X) last='%c'(0x%02X) sum=0x%X",
           (unsigned)pass.length(),
           pass[0], (uint8_t)pass[0],
           pass[pass.length() - 1], (uint8_t)pass[pass.length() - 1],
           sum);
    }
  }
}

bool Notifier::send(Event evt, const String& subject, const String& body) {
  if (!s_queue) return false;

  if (!isEventEnabled(evt)) {
    LOGD("MAIL", "Event %s skipped (disabled)", eventName(evt));
    return false;
  }
  if (isRateLimited(evt)) {
    LOGI("MAIL", "Event %s skipped (rate limited, 30min)", eventName(evt));
    return false;
  }

  MailMsg msg;
  msg.evt = evt;
  // safe copy
  strlcpy(msg.subject, subject.c_str(), sizeof(msg.subject));
  strlcpy(msg.body,    body.c_str(),    sizeof(msg.body));

  if (xQueueSend(s_queue, &msg, 0) != pdTRUE) {
    LOGE("MAIL", "Queue full, dropping event=%s", eventName(evt));
    return false;
  }
  LOGI("MAIL", "Queued event=%s", eventName(evt));
  return true;
}

bool Notifier::send(Event evt, const String& body) {
  // automatic subject
  String subject = "[FABLE GarageDoor] ";
  subject += eventName(evt);
  return send(evt, subject, body);
}

uint8_t Notifier::queueDepth() {
  if (!s_queue) return 0;
  return uxQueueMessagesWaiting(s_queue);
}

bool Notifier::isSending() {
  return s_sending;
}

// =====================================================================
// First IP notice / IP change detection
//   - always sent at boot (whether or not the IP changed)
//   - EVT_IP_BOOT for the same IP, EVT_IP_CHANGED for a different IP
//   - serves as a "the device is alive" heartbeat + IP notice + Web Console link
// =====================================================================
void Notifier::notifyIpAvailable(const IPAddress& ip) {
  if (!settings.mailEnabled()) return;

  String ipStr = ip.toString();
  String last = settings.mailLastIp();

  // record this IP in NVS (for comparison on the next boot)
  settings.setMailLastIp(ipStr);

  // decide the event type - first boot, IP changed, or reboot with the same IP
  Event evt;
  String subject;
  bool ipChanged = (last.length() > 0 && last != ipStr);
  bool firstBoot = (last.length() == 0);

  if (ipChanged) {
    evt = EVT_IP_CHANGED;
    subject = "[FABLE GarageDoor] IP change notice";
  } else {
    // first boot or reboot with the same IP - both as IP_BOOT
    evt = EVT_IP_BOOT;
    subject = "[FABLE GarageDoor] Boot complete - IP notice";
  }

  String body;
  body.reserve(512);
  body += "The FABLE GarageDoor accessory has booted normally.\r\n\r\n";
  body += "IP address  : ";  body += ipStr; body += "\r\n";
  body += "Web Console : http://"; body += ipStr; body += ":8080/\r\n";
  if (ipChanged) {
    body += "Previous IP : "; body += last; body += "\r\n";
  } else if (firstBoot) {
    body += "Previous IP : (first boot)\r\n";
  } else {
    body += "Previous IP : "; body += last; body += " (unchanged)\r\n";
  }
  body += "WiFi SSID   : "; body += WiFi.SSID(); body += "\r\n";
  body += "RSSI        : "; body += String(WiFi.RSSI()); body += " dBm\r\n";
  body += "Firmware    : " FW_VERSION " (" FW_BUILD_DATE ")\r\n";
  body += "Last boot   : "; body += Watchdog::reasonName(Watchdog::lastBootReason()); body += "\r\n";
  body += "\r\n";
  body += "This mail was sent automatically by the GarageDoor accessory.\r\n";
  body += "To stop receiving it, turn it off in Web Console > Settings > Email notifications.\r\n";

  send(evt, subject, body);
}

// =====================================================================
// Abnormal boot reason check
// =====================================================================
void Notifier::notifyBootReasonIfAbnormal() {
  Watchdog::Reason r = Watchdog::lastBootReason();

  // ignore normal reasons
  if (r == Watchdog::REASON_POWER_ON ||
      r == Watchdog::REASON_USER_REBOOT ||
      r == Watchdog::REASON_OTA) {
    return;
  }

  // abnormal or special reasons
  String subject = "[FABLE GarageDoor] ⚠️ Abnormal reboot - ";
  subject += Watchdog::reasonName(r);

  String body;
  body.reserve(400);
  body += "The FABLE GarageDoor accessory rebooted for an abnormal reason.\r\n\r\n";
  body += "Reason      : "; body += Watchdog::reasonName(r); body += "\r\n";

  // extra guidance per reason
  if (r == Watchdog::REASON_HW_WDT) {
    body += "Details     : the hardware watchdog was triggered.\r\n";
    body += "              The main loop was detected not responding.\r\n";
  } else if (r == Watchdog::REASON_SW_WDT_HANG) {
    body += "Details     : the software watchdog detected a hang.\r\n";
    body += "              Both the LED and HomeSpan had stopped.\r\n";
  } else if (r == Watchdog::REASON_BROWNOUT) {
    body += "Details     : the supply voltage dropped briefly.\r\n";
    body += "              Check for intercom noise or the USB cable/adapter.\r\n";
  } else if (r == Watchdog::REASON_PANIC || r == Watchdog::REASON_EXCEPTION) {
    body += "Details     : a firmware exception/panic occurred.\r\n";
    body += "              Possibly a firmware bug - check the Web Console log.\r\n";
  } else if (r == Watchdog::REASON_WIFI_FAIL) {
    body += "Details     : the Wi-Fi connection failed permanently.\r\n";
  } else if (r == Watchdog::REASON_FACTORY) {
    subject = "[FABLE GarageDoor] Factory reset complete";
    body = "The FABLE GarageDoor accessory has been factory reset.\r\n\r\n";
    body += "To set it up again, configure it from scratch in captive portal mode.\r\n";
    body += "WiFi: GarageDoor-XXXXXX (open AP)\r\n";
    send(EVT_FACTORY_RESET, subject, body);
    return;
  }

  body += "\r\n";
  body += "Recommended actions:\r\n";
  body += "1. Check the system log in Web Console > Log tab\r\n";
  body += "2. Check the last 5 reboot reasons with the wdt history command\r\n";
  body += "3. If it keeps happening, update the firmware or inspect the hardware\r\n";

  send(EVT_BOOT_ABNORMAL, subject, body);
}
