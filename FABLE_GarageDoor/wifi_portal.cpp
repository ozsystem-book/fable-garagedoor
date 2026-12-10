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
// HTML 페이지 (단일 파일, 다크/라이트 자동)
// =====================================================================
// PROGMEM에 두기 위해 R"rawliteral( ... )rawliteral" 사용
static const char PORTAL_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="ko">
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
  <p class="sub">HomeKit 차고문 컨트롤러 · WiFi 초기 설정</p>

  <div class="card" id="fallbackNotice" style="display:none">
    <h2 style="color:var(--danger)">⚠️ 이전 WiFi 연결 실패</h2>
    <p style="margin:8px 0;font-size:14px;color:var(--muted)">
      저장된 SSID <b id="storedSsid">-</b> 에 연결하지 못해 설정 모드로 진입했습니다.<br>
      라우터가 일시적으로 꺼진 거라면 재시도, 비밀번호가 바뀌었다면 새로 입력하세요.
    </p>
    <button class="secondary" onclick="retryStored()" style="margin-top:8px">기존 SSID 다시 시도</button>
  </div>

  <div class="card">
    <h2>주변 WiFi 네트워크</h2>
    <div id="networks">
      <div style="text-align:center;color:var(--muted);padding:20px">
        <span class="spinner"></span>스캔 중...
      </div>
    </div>
    <button class="secondary" onclick="scan()" id="rescan" style="margin-top:8px">다시 스캔</button>
  </div>

  <div class="card">
    <h2>접속 정보 입력</h2>
    <label>SSID (네트워크 이름)</label>
    <input type="text" id="ssid" placeholder="네트워크 이름" autocomplete="off">
    <label>비밀번호</label>
    <input type="password" id="pass" placeholder="비밀번호" autocomplete="off">
    <label class="toggle"><input type="checkbox" onchange="document.getElementById('pass').type=this.checked?'text':'password'"> 비밀번호 표시</label>
    <button onclick="save()" id="saveBtn">저장하고 재부팅</button>
    <div id="status"></div>
  </div>

  <div class="card">
    <h2>Gmail 알림 설정 <span style="font-size:11px;color:var(--muted);font-weight:400">(선택)</span></h2>
    <label class="toggle">
      <input type="checkbox" id="mailEn" onchange="toggleMailFields()"> Gmail 알림 사용함
    </label>
    <div id="mailFields" style="opacity:.5; pointer-events:none">
      <label>발신자 메일 (Gmail)</label>
      <input type="email" id="mailFrom" placeholder="me@gmail.com" autocomplete="off">
      <label>앱 비밀번호 (16자, 공백 무관)</label>
      <input type="password" id="mailPass" placeholder="xxxx xxxx xxxx xxxx" autocomplete="off">
      <label class="toggle"><input type="checkbox" onchange="document.getElementById('mailPass').type=this.checked?'text':'password'"> 비밀번호 표시</label>
      <label>수신자 메일 (비우면 발신자와 동일)</label>
      <input type="email" id="mailTo" placeholder="alert@example.com" autocomplete="off">
    </div>
    <p style="font-size:11px; color:var(--muted); margin-top:8px; line-height:1.6">
      ℹ️ Google 계정 → 보안 → 2단계 인증 → 앱 비밀번호에서 발급<br>
      ℹ️ 첫 IP 통보, 비정상 재부팅 등 중요 이벤트만 발송<br>
      ⚠️ 일반 비밀번호 ❌, 앱 비밀번호만 사용 ⭕
    </p>
  </div>

  <p style="text-align:center;color:var(--muted);font-size:12px;margin-top:20px">
    저장 후 약 10초 뒤 새 WiFi에 자동 접속됩니다.<br>
    이 AP는 자동으로 사라집니다.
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
  root.innerHTML = '<div style="text-align:center;color:var(--muted);padding:20px"><span class="spinner"></span>스캔 중...</div>';
  fetch('/api/scan').then(r => r.json()).then(data => {
    if(!data.networks || data.networks.length === 0){
      root.innerHTML = '<div style="text-align:center;color:var(--muted);padding:20px">발견된 네트워크가 없습니다</div>';
    } else {
      root.innerHTML = data.networks.map(n => `
        <div class="network" onclick="pick('${n.ssid.replace(/'/g,"\\'")}', this)">
          <div>
            <div class="ssid">${n.ssid || '(이름 없음)'}</div>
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
    root.innerHTML = '<div style="text-align:center;color:var(--danger);padding:20px">스캔 실패</div>';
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
  if(!ssid){ status.className='status error'; status.textContent='SSID를 입력하세요'; return; }

  // 메일 정보 (선택)
  const mailEn = document.getElementById('mailEn').checked;
  const mailFrom = document.getElementById('mailFrom').value.trim();
  // Gmail 앱 비밀번호 입력 자동 정제
  //   표시 형식: 'xxxx xxxx xxxx xxxx' (4자×4묶음, 공백 포함 19자)
  //   실제 값  : 공백 제외 16자
  //   사용자가 화면에서 그대로 복사하는 경우가 흔하므로 입력 단계에서
  //   자동으로 공백 제거. (web console의 saveMailPass()와 동일한 처리)
  const mailPass = document.getElementById('mailPass').value.replace(/\s+/g, '');
  const mailTo = document.getElementById('mailTo').value.trim();

  if(mailEn){
    if(!mailFrom || mailFrom.indexOf('@') < 0){
      status.className='status error';
      status.textContent='발신자 메일 형식이 올바르지 않습니다';
      return;
    }
    if(!mailPass){
      status.className='status error';
      status.textContent='앱 비밀번호를 입력하세요';
      return;
    }
  }

  btn.disabled = true;
  status.className = 'status';
  status.innerHTML = '<span class="spinner"></span>저장 중...';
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
      if(mailEn) extra = '<br>📧 부팅 후 메일로 IP 주소를 받아보세요.';
      status.innerHTML = '✓ 저장 완료. 약 10초 후 재부팅됩니다.' + extra;
    } else {
      status.className = 'status error';
      status.textContent = data.error || '저장 실패';
      btn.disabled = false;
    }
  }).catch(e => {
    // 재부팅으로 인한 연결 끊김 = 정상
    status.innerHTML = '✓ 재부팅 중...';
  });
}
window.addEventListener('load', () => {
  scan();
  // fallback 모드 여부 체크
  fetch('/api/info').then(r => r.json()).then(d => {
    if(d.fallback){
      document.getElementById('fallbackNotice').style.display = 'block';
      document.getElementById('storedSsid').textContent = d.stored_ssid || '(unknown)';
    }
  }).catch(()=>{});
});
function retryStored(){
  if(!confirm('저장된 SSID로 다시 시도하시겠습니까? 기기가 재부팅됩니다.')) return;
  fetch('/api/retry', {method:'POST'}).then(()=>{
    document.body.innerHTML = '<div style="text-align:center;padding:60px;color:var(--accent)">재부팅 중...</div>';
  });
}
</script>
</body>
</html>
)rawliteral";

// =====================================================================
// 라우트 핸들러
// =====================================================================
static void handleRoot() {
  s_http.send_P(200, "text/html; charset=utf-8", PORTAL_HTML);
}

// WiFi 스캔 결과 JSON
static void handleScan() {
  LOGD("PORTAL", "WiFi scan requested");

  // softAP 모드 + 스캔이 가능하지만 시간이 걸리므로 sync 스캔
  int n = WiFi.scanNetworks(false, false);  // async=false, show_hidden=false

  String json = "{\"networks\":[";
  bool first = true;
  for (int i = 0; i < n; i++) {
    String ssid = WiFi.SSID(i);
    if (ssid.length() == 0) continue;       // 숨김 SSID 무시
    if (!first) json += ",";
    first = false;
    // SSID 내 따옴표 이스케이프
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

// 자격증명 저장 후 재부팅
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

  // 메일 정보 (선택)
  bool mailEn = s_http.hasArg("mail_en") && s_http.arg("mail_en") == "1";
  if (mailEn) {
    String mailFrom = s_http.hasArg("mail_from") ? s_http.arg("mail_from") : "";
    String mailPass = s_http.hasArg("mail_pass") ? s_http.arg("mail_pass") : "";
    String mailTo   = s_http.hasArg("mail_to")   ? s_http.arg("mail_to")   : "";

    // 검증 - 빈값/너무 김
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
    // 메일 NVS write 5건
    // -----------------------------------------------------------------
    settings.setMailFrom(mailFrom);
    settings.setMailPass(mailPass);
    settings.setMailTo(mailTo);
    settings.setMailEnabled(true);
    settings.setMailEventMask(0xFF);   // 모든 이벤트 ON
    LOGI("PORTAL", "Mail credentials saved: from='%s' to='%s'",
         mailFrom.c_str(),
         mailTo.length() > 0 ? mailTo.c_str() : "(=from)");

    // 진단 - 비밀번호 저장값 확인용 (평문 금지)
    //   Gmail 앱 비밀번호는 16자. 만약 공백이 섞이면 16+N자로 들어옴
    //   여기서 출력한 sum과 다음 부팅의 mail_notifier::begin()이 출력하는
    //   sum이 일치하면 NVS 저장이 정상이라는 강한 증거.
    //   세 시점의 sum을 모두 비교하여 흐름 검증 가능:
    //     1) portal 저장 시점 (여기)
    //     2) 부팅 시 NVS 로드 (mail_notifier::begin)
    //     3) SMTP 발송 직전 (mail_notifier::sendNow)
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

    // 메일 NVS write 5건 모두 flush 완료 대기
    //   각 setMailXxx은 putString/putBool/putUChar로 NVS에 즉시 commit하지만
    //   page rotation 등 비동기 작업이 이어질 수 있어 충분한 대기 필요.
    //   직후 saveCredentialsAndReboot()에서 또 putString × 2가 들어가므로,
    //   여기서 한 번 진정시키지 않으면 누적된 비동기 작업이 partial write
    //   위험 영역에 들어갈 수 있다.
    //   부록 H "NVS flush 가이드라인" 참고
    delay(800);
  } else {
    settings.setMailEnabled(false);
    LOGI("PORTAL", "Mail notifications disabled");
    delay(300);                           // 단일 NVS write flush
  }

  // -----------------------------------------------------------------
  // 응답 먼저 보내고 → WiFi 자격증명 저장 + 재부팅
  // -----------------------------------------------------------------
  // 클라이언트가 응답을 받기 전에 재부팅하면 브라우저는 "연결 끊김" 에러로
  // 표시하므로, send + flush + delay 후에 재부팅 흐름 진입.
  // saveCredentialsAndReboot 내부의 NVS flush 대기(2초)와 위 메일 flush
  // 대기(800ms)가 합쳐져 충분히 안전한 마진 확보.
  s_http.send(200, "application/json", "{\"ok\":true}");
  s_http.client().flush();
  delay(500);

  WifiManager::saveCredentialsAndReboot(ssid, pass);
}

// 캡티브 감지용 - iOS Safari/Android Chrome 모두 / 로 리다이렉트
static void handleCaptive() {
  s_http.sendHeader("Location", "http://" AP_IP_ADDR "/", true);
  s_http.send(302, "text/plain", "");
}

// 알 수 없는 경로 - 일단 메인으로
static void handleNotFound() {
  s_http.sendHeader("Location", "http://" AP_IP_ADDR "/", true);
  s_http.send(302, "text/plain", "");
}

// AP 진입 사유 조회 (fallback 여부 + 저장된 SSID)
// 처음 부팅 시 fallback 플래그는 이미 클리어됐으므로, 자격증명 보유 여부로 추정
static void handleApiInfo() {
  // 자격증명이 있으면서 AP 모드로 진입했다면 = fallback 케이스
  // (없으면 = 첫 부팅, 자격증명 입력하라는 정상 케이스)
  bool fallback = WifiManager::hasCredentials();
  String ssid = fallback ? WifiManager::ssid() : "";

  String json = "{\"fallback\":";
  json += fallback ? "true" : "false";
  json += ",\"stored_ssid\":\"";
  // SSID 이스케이프 - 따옴표/백슬래시
  for (size_t i = 0; i < ssid.length(); i++) {
    char c = ssid[i];
    if (c == '"' || c == '\\') json += '\\';
    json += c;
  }
  json += "\"}";

  s_http.send(200, "application/json", json);
}

// 기존 SSID로 재시도 - 자격증명 보존, fallback 플래그도 보존되지 않은 채 재부팅
static void handleApiRetry() {
  s_http.send(200, "application/json", "{\"ok\":true}");
  s_http.client().flush();
  delay(500);
  WifiManager::retryStoredCredentials();   // 내부에서 ESP.restart()
}

// =====================================================================
// 시작/폴링
// =====================================================================
void CaptivePortal::begin() {
  s_startMs = millis();

  // DNS 하이재킹 - 모든 도메인을 AP IP로 응답
  s_dns.setErrorReplyCode(DNSReplyCode::NoError);
  s_dns.start(53, "*", IPAddress(192, 168, 4, 1));

  // HTTP 라우트
  s_http.on("/", HTTP_GET, handleRoot);
  s_http.on("/api/scan", HTTP_GET, handleScan);
  s_http.on("/api/save", HTTP_POST, handleSave);
  s_http.on("/api/info", HTTP_GET, handleApiInfo);
  s_http.on("/api/retry", HTTP_POST, handleApiRetry);

  // 각 OS별 캡티브 감지 엔드포인트 - 모두 메인으로 리다이렉트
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

  // 무활동 타임아웃 - 일정 시간 동안 방치되면 재부팅하여 다시 STA 시도
  if (millis() - s_startMs > AP_TIMEOUT_MS) {
    LOGI("PORTAL", "AP timeout (%lus), rebooting...", AP_TIMEOUT_MS / 1000);
    delay(500);
    ESP.restart();
  }
}

uint32_t CaptivePortal::uptimeMs() {
  return millis() - s_startMs;
}
