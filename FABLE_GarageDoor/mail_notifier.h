// =============================================================================
// mail_notifier.h
//   Operational notification manager based on Gmail SMTP
//
//   [Core value]
//     - automatic IP notice after the first boot → the user can reach the Web Console without knowing the IP
//     - automatic notice of the cause of an abnormal reboot
//     - event notices such as door state changes
//
//   [Concurrency model]
//     - separate FreeRTOS task (8KB stack, priority 1, core 0)
//     - no effect on the main loop even if SMTP send() blocks for 5~10 s
//     - event queue (FreeRTOS Queue, depth 8) - the send() caller returns at once
//
//   [Rate Limit]
//     - the same event type is limited to once in 30 minutes (prevents mail floods)
//     - except that IP_BOOT/IP_CHANGED are always sent (the most important events)
//
//   [Retry]
//     - on SMTP failure retry after 30 s, at most 3 times
//     - if all fail, move on to the next event (so the queue does not jam)
//
//   [Dependencies]
//     EMailSender by Renzo Mischianti (xreef/EMailSender)
//
//   Book mapping:
//     - Ch 9: Notifier — design of Gmail SMTP as a separate task
// =============================================================================
#pragma once

#include <Arduino.h>

class Notifier {
public:
  // Notification event types - toggled ON/OFF with a bitmask (settings.mailEventMask)
  enum Event : uint8_t {
    EVT_IP_BOOT       = 0,   // bit 0: first IP notice (right after the STA connection following boot)
    EVT_IP_CHANGED    = 1,   // bit 1: IP changed (different from before)
    EVT_BOOT_ABNORMAL = 2,   // bit 2: abnormal boot (HW_WDT/SW_WDT_HANG/PANIC/EXC)
    EVT_FACTORY_RESET = 3,   // bit 3: right after a factory reset
    EVT_HAP_UNPAIR    = 4,   // bit 4: all HomeKit pairings removed
    EVT_DOOR_STATE   = 5,   // bit 5: door state change (recommended off by default)
    EVT_WEB_PASS_CHG  = 6,   // bit 6: Web password changed
    EVT_TEST          = 7,   // bit 7: test mail (Web Console button)
    EVT_COUNT         = 8
  };

  // Start the task + trigger the post-boot notice
  // (can be called after Watchdog::begin(), before the Wi-Fi connection)
  static void begin();

  // Request a mail (queued, returns at once)
  //   subject : email subject (generated automatically if absent)
  //   body    : body text (required)
  // false on rate limit / disabled toggle / full queue
  static bool send(Event evt, const String& subject, const String& body);

  // Short helper - takes only the body (subject automatic)
  static bool send(Event evt, const String& body);

  // Call right after the STA connection - triggers the IP notice (branches to ip_boot or ip_changed automatically)
  static void notifyIpAvailable(const IPAddress& ip);

  // Check the boot reason - notify if abnormal
  static void notifyBootReasonIfAbnormal();

  // Queue status (for debugging)
  static uint8_t queueDepth();

  // Whether an SMTP send() is currently in progress (so the main loop yields homeSpan.poll() for a while)
  //   letting the TLS handshake have the network to itself reduces contention/timeouts.
  static bool isSending();

  // Event name (for logs/UI)
  static const char* eventName(Event evt);

private:
  static void taskLoop(void* arg);
  static bool sendNow(Event evt, const String& subject, const String& body);
  static bool isEventEnabled(Event evt);
  static bool isRateLimited(Event evt);
};
