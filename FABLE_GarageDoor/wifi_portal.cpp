// =============================================================================
// wifi_portal.cpp
// =============================================================================
#include "wifi_portal.h"
#include "app_config.h"
#include "app_log.h"
#include "wifi_config.h"

#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>

static WebServer  s_http(80);
static DNSServer  s_dns;
static uint32_t   s_startMs = 0;

// =====================================================================
// HTML page (single file, automatic dark/light)
// =====================================================================
// R"rawliteral( ... )rawliteral" is used to keep it in PROGMEM
static const char PORTAL_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no">
<title>FABLE GarageDoor WiFi Setup</title>
<style>
:root{
  --bg:#0b1220; --card:#111a2e; --fg:#e5edff; --muted:#7d8aa8;
  --accent:#38bdf8; --border:#1f2a44; --danger:#dc2626;
}
@media(prefers-color-scheme:light){
  :root{
    --bg:#f8fafc; --card:#ffffff; --fg:#0f172a; --muted:#64748b;
    --accent:#0284c7; --border:#e2e8f0; --danger:#dc2626;
  }
}
*{box-sizing:border-box}
body{
  margin:0; padding:24px 16px; font-family:-apple-system,'SF Pro Text',system-ui,sans-serif;
  background:var(--bg); color:var(--fg); line-height:1.5;
}
.container{max-width:520px; margin:0 auto}
h1{font-size:28px; margin:0 0 4px 0}
.sub{color:var(--muted); margin:0 0 24px 0; font-size:14px}
.card{
  background:var(--card); border:1px solid var(--border); border-radius:14px;
  padding:18px; margin-bottom:16px;
}
.card h2{font-size:15px; color:var(--accent); margin:0 0 12px 0; font-weight:600}
.network{
  display:flex; justify-content:space-between; align-items:center;
  padding:12px 14px; border-radius:10px; cursor:pointer;
  border:1px solid transparent; transition:.15s; margin-bottom:6px;
}
.network:hover{background:rgba(56,189,248,.08); border-color:var(--accent)}
.network.selected{background:rgba(56,189,248,.15); border-color:var(--accent)}
.ssid{font-weight:500}
.rssi{font-size:12px; color:var(--muted)}
.lock{font-size:12px; color:var(--muted); margin-left:8px}
input[type=text],input[type=password]{
  width:100%; padding:12px 14px; border-radius:10px;
  border:1px solid var(--border); background:var(--bg); color:var(--fg);
  font-size:16px; outline:none; transition:.15s;
}
input:focus{border-color:var(--accent)}
label{display:block; font-size:13px; color:var(--muted); margin:12px 0 6px}
button{
  width:100%; padding:14px; border-radius:10px; border:none;
  background:var(--accent); color:#0b1220; font-size:16px; font-weight:600;
  cursor:pointer; transition:.15s; margin-top:14px;
}
button:hover{filter:brightness(1.1)}
button:disabled{opacity:.5; cursor:not-allowed}
button.secondary{background:transparent; color:var(--accent); border:1px solid var(--accent)}
.status{
  text-align:center; padding:14px; border-radius:10px;
  background:rgba(56,189,248,.1); color:var(--accent); margin-top:14px; font-size:14px;
}
.status.error{background:rgba(220,38,38,.1); color:var(--danger)}
.spinner{
  display:inline-block; width:14px; height:14px; border:2px solid currentColor;
  border-right-color:transparent; border-radius:50%; animation:spin .8s linear infinite;
  margin-right:6px; vertical-align:middle;
}
@keyframes spin{to{transform:rotate(360deg)}}
.row{display:flex; gap:8px}
.row > *{flex:1}
.toggle{
  display:flex; align-items:center; cursor:pointer; user-select:none;
  font-size:13px; color:var(--muted); margin-top:10px;
}
.toggle input{margin-right:8px}
</style>
</head>
<body>
<div class="container">
  <h1>FABLE GarageDoor</h1>
  <p class="sub">HomeKit garage door controller · initial Wi-Fi setup</p>

  <div class="card" id="fallbackNotice" style="display:none">
    <h2 style="color:var(--danger)">⚠️ Previous Wi-Fi connection failed</h2>
    <p style="margin:8px 0;font-size:14px;color:var(--muted)">
      Could not connect to the saved SSID <b id="storedSsid">-</b>, so setup mode was entered.<br>
      If the router was only switched off for a while, retry; if the password changed, enter it again.
    </p>
    <button class="secondary" onclick="retryStored()" style="margin-top:8px">Retry the saved SSID</button>
  </div>

  <div class="card">
    <h2>Nearby Wi-Fi networks</h2>
    <div id="networks">
      <div style="text-align:center;color:var(--muted);padding:20px">
        <span class="spinner"></span>Scanning...
      </div>
    </div>
    <button class="secondary" onclick="scan()" id="rescan" style="margin-top:8px">Scan again</button>
  </div>

  <div class="card">
    <h2>Connection details</h2>
    <label>SSID (network name)</label>
    <input type="text" id="ssid" placeholder="Network name" autocomplete="off">
    <label>Password</label>
    <input type="password" id="pass" placeholder="Password" autocomplete="off">
    <label class="toggle"><input type="checkbox" onchange="document.getElementById('pass').type=this.checked?'text':'password'"> Show password</label>
    <button onclick="save()" id="saveBtn">Save and reboot</button>
    <div id="status"></div>
  </div>

  <div class="card">
    <h2>Gmail notification settings <span style="font-size:11px;color:var(--muted);font-weight:400">(optional)</span></h2>
    <label class="toggle">
      <input type="checkbox" id="mailEn" onchange="toggleMailFields()"> Use Gmail notifications
    </label>
    <div id="mailFields" style="opacity:.5; pointer-events:none">
      <label>Sender mail (Gmail)</label>
      <input type="email" id="mailFrom" placeholder="me@gmail.com" autocomplete="off">
      <label>App password (16 chars, spaces ignored)</label>
      <input type="password" id="mailPass" placeholder="xxxx xxxx xxxx xxxx" autocomplete="off">
      <label class="toggle"><input type="checkbox" onchange="document.getElementById('mailPass').type=this.checked?'text':'password'"> Show password</label>
      <label>Recipient mail (empty = same as sender)</label>
      <input type="email" id="mailTo" placeholder="alert@example.com" autocomplete="off">
    </div>
    <p style="font-size:11px; color:var(--muted); margin-top:8px; line-height:1.6">
      ℹ️ Issue it under Google Account → Security → 2-Step Verification → App passwords<br>
      ℹ️ Only important events such as the first IP notice and abnormal reboots are sent<br>
      ⚠️ Not your normal password ❌, an app password only ⭕
    </p>
  </div>

  <p style="text-align:center;color:var(--muted);font-size:12px;margin-top:20px">
    About 10 seconds after saving it connects to the new Wi-Fi automatically.<br>
    This AP will disappear automatically.
  </p>
</div>

<script>
function rssiBars(rssi){
  if(rssi >= -55) return '●●●●';
  if(rssi >= -65) return '●●●○';
  if(rssi >= -75) return '●●○○';
  return '●○○○';
}
function scan(){
  const root = document.getElementById('networks');
  const btn = document.getElementById('rescan');
  btn.disabled = true;
  root.innerHTML = '<div style="text-align:center;color:var(--muted);padding:20px"><span class="spinner"></span>Scanning...</div>';
  fetch('/api/scan').then(r => r.json()).then(data => {
    if(!data.networks || data.networks.length === 0){
      root.innerHTML = '<div style="text-align:center;color:var(--muted);padding:20px">No networks found</div>';
    } else {
      root.innerHTML = data.networks.map(n => `
        <div class="network" onclick="pick('${n.ssid.replace(/'/g,"\\'")}', this)">
          <div>
            <div class="ssid">${n.ssid || '(no name)'}</div>
          </div>
          <div>
            <span class="rssi">${rssiBars(n.rssi)} ${n.rssi}dBm</span>
            ${n.secure ? '<span class="lock">🔒</span>' : ''}
          </div>
        </div>
      `).join('');
    }
    btn.disabled = false;
  }).catch(e => {
    root.innerHTML = '<div style="text-align:center;color:var(--danger);padding:20px">Scan failed</div>';
    btn.disabled = false;
  });
}
function pick(ssid, el){
  document.getElementById('ssid').value = ssid;
  document.querySelectorAll('.network').forEach(n => n.classList.remove('selected'));
  el.classList.add('selected');
  document.getElementById('pass').focus();
}
function toggleMailFields(){
  const en = document.getElementById('mailEn').checked;
  const f = document.getElementById('mailFields');
  f.style.opacity = en ? '1' : '.5';
  f.style.pointerEvents = en ? 'auto' : 'none';
}
function save(){
  const ssid = document.getElementById('ssid').value.trim();
  const pass = document.getElementById('pass').value;
  const status = document.getElementById('status');
  const btn = document.getElementById('saveBtn');
  if(!ssid){ status.className='status error'; status.textContent='Enter an SSID'; return; }

  // mail details (optional)
  const mailEn = document.getElementById('mailEn').checked;
  const mailFrom = document.getElementById('mailFrom').value.trim();
  // Automatic clean-up of the Gmail app password input
  //   display format: 'xxxx xxxx xxxx xxxx' (4 groups of 4, 19 chars with spaces)
  //   actual value  : 16 chars without spaces
  //   Users often copy it straight from the screen, so spaces are removed
  //   automatically at input. (the same handling as saveMailPass() in the web console)
  const mailPass = document.getElementById('mailPass').value.replace(/\s+/g, '');
  const mailTo = document.getElementById('mailTo').value.trim();

  if(mailEn){
    if(!mailFrom || mailFrom.indexOf('@') < 0){
      status.className='status error';
      status.textContent='The sender mail format is not valid';
      return;
    }
    if(!mailPass){
      status.className='status error';
      status.textContent='Enter the app password';
      return;
    }
  }

  btn.disabled = true;
  status.className = 'status';
  status.innerHTML = '<span class="spinner"></span>Saving...';
  const fd = new FormData();
  fd.append('ssid', ssid);
  fd.append('pass', pass);
  fd.append('mail_en', mailEn ? '1' : '0');
  if(mailEn){
    fd.append('mail_from', mailFrom);
    fd.append('mail_pass', mailPass);
    fd.append('mail_to', mailTo);
  }
  fetch('/api/save', { method:'POST', body:fd }).then(r => r.json()).then(data => {
    if(data.ok){
      let extra = '';
      if(mailEn) extra = '<br>📧 After the boot you will receive the IP address by mail.';
      status.innerHTML = '✓ Saved. Rebooting in about 10 seconds.' + extra;
    } else {
      status.className = 'status error';
      status.textContent = data.error || 'Save failed';
      btn.disabled = false;
    }
  }).catch(e => {
    // a disconnect caused by the reboot = normal
    status.innerHTML = '✓ Rebooting...';
  });
}
window.addEventListener('load', () => {
  scan();
  // check whether this is fallback mode
  fetch('/api/info').then(r => r.json()).then(d => {
    if(d.fallback){
      document.getElementById('fallbackNotice').style.display = 'block';
      document.getElementById('storedSsid').textContent = d.stored_ssid || '(unknown)';
    }
  }).catch(()=>{});
});
function retryStored(){
  if(!confirm('Retry with the saved SSID? The device will reboot.')) return;
  fetch('/api/retry', {method:'POST'}).then(()=>{
    document.body.innerHTML = '<div style="text-align:center;padding:60px;color:var(--accent)">Rebooting...</div>';
  });
}
</script>
</body>
</html>
)rawliteral";

// =====================================================================
// Route handlers
// =====================================================================
static void handleRoot() {
  s_http.send_P(200, "text/html; charset=utf-8", PORTAL_HTML);
}

// Wi-Fi scan result JSON
static void handleScan() {
  LOGD("PORTAL", "WiFi scan requested");

  // scanning is possible in softAP mode but takes time, so a synchronous scan
  int n = WiFi.scanNetworks(false, false);  // async=false, show_hidden=false

  String json = "{\"networks\":[";
  bool first = true;
  for (int i = 0; i < n; i++) {
    String ssid = WiFi.SSID(i);
    if (ssid.length() == 0) continue;       // ignore hidden SSIDs
    if (!first) json += ",";
    first = false;
    // escape quotes inside the SSID
    String escaped;
    for (size_t j = 0; j < ssid.length(); j++) {
      char c = ssid[j];
      if (c == '"' || c == '\\') escaped += '\\';
      escaped += c;
    }
    json += "{\"ssid\":\"" + escaped + "\",";
    json += "\"rssi\":" + String(WiFi.RSSI(i)) + ",";
    json += "\"secure\":" + String(WiFi.encryptionType(i) != WIFI_AUTH_OPEN ? "true" : "false");
    json += "}";
  }
  json += "]}";

  WiFi.scanDelete();
  s_http.send(200, "application/json", json);
}

// Save the credentials, then reboot
static void handleSave() {
  if (!s_http.hasArg("ssid")) {
    s_http.send(400, "application/json", "{\"ok\":false,\"error\":\"missing ssid\"}");
    return;
  }
  String ssid = s_http.arg("ssid");
  String pass = s_http.hasArg("pass") ? s_http.arg("pass") : "";

  if (ssid.length() == 0 || ssid.length() > 32) {
    s_http.send(400, "application/json", "{\"ok\":false,\"error\":\"invalid ssid length\"}");
    return;
  }
  if (pass.length() > 64) {
    s_http.send(400, "application/json", "{\"ok\":false,\"error\":\"password too long\"}");
    return;
  }

  LOGI("PORTAL", "Saving credentials: ssid='%s' pass_len=%u",
       ssid.c_str(), (unsigned)pass.length());

  // mail details (optional)
  bool mailEn = s_http.hasArg("mail_en") && s_http.arg("mail_en") == "1";
  if (mailEn) {
    String mailFrom = s_http.hasArg("mail_from") ? s_http.arg("mail_from") : "";
    String mailPass = s_http.hasArg("mail_pass") ? s_http.arg("mail_pass") : "";
    String mailTo   = s_http.hasArg("mail_to")   ? s_http.arg("mail_to")   : "";

    // validation - empty / too long
    if (mailFrom.length() == 0 || mailFrom.length() > 100 ||
        mailFrom.indexOf('@') < 0) {
      s_http.send(400, "application/json",
                  "{\"ok\":false,\"error\":\"invalid mail_from\"}");
      return;
    }
    if (mailPass.length() == 0 || mailPass.length() > 100) {
      s_http.send(400, "application/json",
                  "{\"ok\":false,\"error\":\"invalid mail_pass\"}");
      return;
    }
    if (mailTo.length() > 100) {
      s_http.send(400, "application/json",
                  "{\"ok\":false,\"error\":\"mail_to too long\"}");
      return;
    }

    // -----------------------------------------------------------------
    // 5 mail NVS writes
    // -----------------------------------------------------------------
    settings.setMailFrom(mailFrom);
    settings.setMailPass(mailPass);
    settings.setMailTo(mailTo);
    settings.setMailEnabled(true);
    settings.setMailEventMask(0xFF);   // all events ON
    LOGI("PORTAL", "Mail credentials saved: from='%s' to='%s'",
         mailFrom.c_str(),
         mailTo.length() > 0 ? mailTo.c_str() : "(=from)");

    // Diagnosis - for checking the stored password value (no plain text)
    //   A Gmail app password is 16 chars. If spaces are mixed in, it comes in as 16+N chars
    //   If the sum printed here matches the sum printed by mail_notifier::begin() on the
    //   next boot, it is strong evidence that the NVS save is fine.
    //   The flow can be verified by comparing the sums at all three points:
    //     1) at portal save (here)
    //     2) NVS load at boot (mail_notifier::begin)
    //     3) right before the SMTP send (mail_notifier::sendNow)
    {
      uint32_t sum = 0;
      for (size_t i = 0; i < mailPass.length(); i++) sum += (uint8_t)mailPass[i];
      LOGI("PORTAL", "  mail_pass: len=%u first='%c'(0x%02X) last='%c'(0x%02X) sum=0x%X",
           (unsigned)mailPass.length(),
           mailPass.length() > 0 ? mailPass[0] : '?',
           mailPass.length() > 0 ? (uint8_t)mailPass[0] : 0,
           mailPass.length() > 0 ? mailPass[mailPass.length() - 1] : '?',
           mailPass.length() > 0 ? (uint8_t)mailPass[mailPass.length() - 1] : 0,
           sum);
    }

    // Wait for all 5 mail NVS writes to finish flushing
    //   Each setMailXxx commits to NVS at once with putString/putBool/putUChar, but
    //   asynchronous work such as page rotation can continue, so enough waiting is needed.
    //   Right after this, saveCredentialsAndReboot() adds another putString × 2, so if
    //   things are not settled here once, the accumulated asynchronous work can enter
    //   partial-write danger territory.
    //   See Appendix H "NVS flush guidelines"
    delay(800);
  } else {
    settings.setMailEnabled(false);
    LOGI("PORTAL", "Mail notifications disabled");
    delay(300);                           // single NVS write flush
  }

  // -----------------------------------------------------------------
  // send the response first → save the Wi-Fi credentials + reboot
  // -----------------------------------------------------------------
  // If it reboots before the client receives the response, the browser shows a
  // "connection lost" error, so the reboot flow starts after send + flush + delay.
  // The NVS flush wait inside saveCredentialsAndReboot (2 s) plus the mail flush
  // wait above (800ms) give a sufficiently safe margin.
  s_http.send(200, "application/json", "{\"ok\":true}");
  s_http.client().flush();
  delay(500);

  WifiManager::saveCredentialsAndReboot(ssid, pass);
}

// For captive detection - redirect both iOS Safari and Android Chrome to /
static void handleCaptive() {
  s_http.sendHeader("Location", "http://" AP_IP_ADDR "/", true);
  s_http.send(302, "text/plain", "");
}

// Unknown path - go to the main page for now
static void handleNotFound() {
  s_http.sendHeader("Location", "http://" AP_IP_ADDR "/", true);
  s_http.send(302, "text/plain", "");
}

// Query why AP mode was entered (fallback or not + the saved SSID)
// On the first boot the fallback flag has already been cleared, so it is inferred from whether credentials exist
static void handleApiInfo() {
  // credentials exist and yet AP mode was entered = the fallback case
  // (none = first boot, the normal case asking for credentials)
  bool fallback = WifiManager::hasCredentials();
  String ssid = fallback ? WifiManager::ssid() : "";

  String json = "{\"fallback\":";
  json += fallback ? "true" : "false";
  json += ",\"stored_ssid\":\"";
  // SSID escaping - quotes/backslashes
  for (size_t i = 0; i < ssid.length(); i++) {
    char c = ssid[i];
    if (c == '"' || c == '\\') json += '\\';
    json += c;
  }
  json += "\"}";

  s_http.send(200, "application/json", json);
}

// Retry with the saved SSID - credentials kept, reboot without keeping the fallback flag either
static void handleApiRetry() {
  s_http.send(200, "application/json", "{\"ok\":true}");
  s_http.client().flush();
  delay(500);
  WifiManager::retryStoredCredentials();   // ESP.restart() inside
}

// =====================================================================
// Start/polling
// =====================================================================
void CaptivePortal::begin() {
  s_startMs = millis();

  // DNS hijacking - answer every domain with the AP IP
  s_dns.setErrorReplyCode(DNSReplyCode::NoError);
  s_dns.start(53, "*", IPAddress(192, 168, 4, 1));

  // HTTP routes
  s_http.on("/", HTTP_GET, handleRoot);
  s_http.on("/api/scan", HTTP_GET, handleScan);
  s_http.on("/api/save", HTTP_POST, handleSave);
  s_http.on("/api/info", HTTP_GET, handleApiInfo);
  s_http.on("/api/retry", HTTP_POST, handleApiRetry);

  // Captive detection endpoints of each OS - all redirected to the main page
  s_http.on("/generate_204", HTTP_GET, handleCaptive);          // Android
  s_http.on("/gen_204", HTTP_GET, handleCaptive);
  s_http.on("/hotspot-detect.html", HTTP_GET, handleCaptive);   // iOS/macOS
  s_http.on("/library/test/success.html", HTTP_GET, handleCaptive);
  s_http.on("/connecttest.txt", HTTP_GET, handleCaptive);       // Windows
  s_http.on("/redirect", HTTP_GET, handleCaptive);
  s_http.on("/ncsi.txt", HTTP_GET, handleCaptive);
  s_http.on("/success.txt", HTTP_GET, handleCaptive);

  s_http.onNotFound(handleNotFound);
  s_http.begin();

  LOGI("PORTAL", "Captive portal started on http://%s/", AP_IP_ADDR);
}

void CaptivePortal::poll() {
  s_dns.processNextRequest();
  s_http.handleClient();

  // Inactivity timeout - if left alone for a while, reboot and try STA again
  if (millis() - s_startMs > AP_TIMEOUT_MS) {
    LOGI("PORTAL", "AP timeout (%lus), rebooting...", AP_TIMEOUT_MS / 1000);
    delay(500);
    ESP.restart();
  }
}

uint32_t CaptivePortal::uptimeMs() {
  return millis() - s_startMs;
}
