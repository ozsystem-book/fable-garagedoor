// =============================================================================
// web_console.cpp
//   포트 8080 HTTP 서버. 5탭 SPA 골격 + /api/status + /api/log 동작.
// =============================================================================
#include "web_console.h"
#include <math.h>
#include "app_config.h"
#include "app_log.h"
#include "door_sense.h"
#include "door_control.h"
#include "wifi_config.h"
#include "sys_watchdog.h"
#include "log_ring.h"
#include "serial_cli.h"
#include "mail_notifier.h"
#include "led_ctrl.h"
#include "time_provider.h"
#include "perf_probe.h"
#include "HomeSpan.h"

#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <fcntl.h>
#include "lwip/sockets.h"

#define WEB_PORT  8080

static WebServer    s_http(WEB_PORT);

// =====================================================================
// 메인 SPA HTML (다크/라이트 자동 + 수동 토글)
// =====================================================================
// 5탭 SPA - 모든 탭이 실제 데이터로 채워짐
// 나머지 탭은 "곧 제공됩니다" placeholder
static const char SPA_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="ko" data-theme="auto">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no">
<title>FABLE GarageDoor Console</title>
<style>
:root{
  --bg:#0b1220; --card:#111a2e; --card2:#0e1729; --fg:#e5edff; --muted:#7d8aa8;
  --accent:#38bdf8; --accent-dim:rgba(56,189,248,.15); --border:#1f2a44;
  --danger:#dc2626; --warn:#f59e0b; --ok:#10b981;
}
[data-theme=light]{
  --bg:#f8fafc; --card:#ffffff; --card2:#f1f5f9; --fg:#0f172a; --muted:#64748b;
  --accent:#0284c7; --accent-dim:rgba(2,132,199,.1); --border:#e2e8f0;
}
@media(prefers-color-scheme:light){
  [data-theme=auto]{
    --bg:#f8fafc; --card:#ffffff; --card2:#f1f5f9; --fg:#0f172a; --muted:#64748b;
    --accent:#0284c7; --accent-dim:rgba(2,132,199,.1); --border:#e2e8f0;
  }
}
*{box-sizing:border-box}
body{
  margin:0; padding:16px; font-family:-apple-system,'SF Pro Text',system-ui,sans-serif;
  background:var(--bg); color:var(--fg); line-height:1.5;
  max-width:640px; margin-left:auto; margin-right:auto;
}
.head{display:flex; justify-content:space-between; align-items:flex-start; margin-bottom:8px}
h1{font-size:24px; margin:0 0 2px 0}
.sub{color:var(--muted); margin:0 0 16px 0; font-size:13px}
.theme-btn{
  background:transparent; border:1px solid var(--border); color:var(--fg);
  padding:8px 12px; border-radius:8px; cursor:pointer; font-size:14px;
}
.theme-btn:hover{border-color:var(--accent)}
.tabs{
  display:flex; gap:4px; background:var(--card2); padding:4px; border-radius:10px;
  margin-bottom:16px; overflow-x:auto;
}
.tab{
  flex:1; min-width:60px; padding:10px 12px; text-align:center; cursor:pointer;
  border-radius:7px; font-size:14px; color:var(--muted); transition:.15s;
  white-space:nowrap;
}
.tab:hover{color:var(--fg)}
.tab.active{background:var(--card); color:var(--accent); font-weight:600}
.panel{display:none}
.panel.active{display:block}
.card{
  background:var(--card); border:1px solid var(--border); border-radius:12px;
  padding:14px 16px; margin-bottom:12px;
}
.card h2{font-size:13px; color:var(--accent); margin:0 0 10px 0; font-weight:600;
  text-transform:uppercase; letter-spacing:.5px}
.row{display:flex; justify-content:space-between; align-items:center; padding:6px 0;
  border-bottom:1px solid var(--border);}
.row:last-child{border-bottom:none}
.row .k{color:var(--muted); font-size:13px}
.row .v{font-family:'SF Mono',Menlo,monospace; font-size:13px}
.v.ok{color:var(--ok)}
.v.warn{color:var(--warn)}
.v.err{color:var(--danger)}
.dot{display:inline-block; width:8px; height:8px; border-radius:50%; margin-right:6px;
  vertical-align:middle;}
.dot.ok{background:var(--ok); box-shadow:0 0 6px var(--ok)}
.dot.warn{background:var(--warn)}
.dot.err{background:var(--danger)}
.placeholder{
  text-align:center; color:var(--muted); padding:40px 20px; font-size:14px;
}
.foot{
  text-align:center; color:var(--muted); font-size:11px; margin-top:20px;
  padding-bottom:20px;
}
.refresh-info{font-size:11px; color:var(--muted); text-align:right; margin-top:-8px; margin-bottom:8px}

/* 제어 탭 */
.big-btn{
  width:100%; padding:24px; border-radius:14px; border:none;
  background:linear-gradient(135deg, var(--accent), color-mix(in srgb, var(--accent) 70%, #fff));
  color:#0b1220; cursor:pointer; transition:.15s;
  display:flex; flex-direction:column; align-items:center; gap:6px;
  box-shadow:0 4px 16px rgba(56,189,248,.2);
}
.big-btn:hover{transform:translateY(-1px); box-shadow:0 6px 20px rgba(56,189,248,.3)}
.big-btn:active{transform:translateY(0)}
.big-btn:disabled{opacity:.6; cursor:not-allowed; transform:none}
.big-icon{font-size:36px}
.big-label{font-size:18px; font-weight:700}
.big-sub{font-size:12px; opacity:.7}
.row-buttons{display:flex; gap:8px; margin-top:12px; align-items:stretch}
/* row-buttons 안에서는 primary/secondary 모두 동일 크기로 통일한다.
   (primary 의 margin-top / secondary 의 작은 padding 차이를 여기서 상쇄) */
.row-buttons button{
  flex:1; margin-top:0; padding:12px; font-size:14px; font-weight:600;
  border-radius:8px;
}
.secondary{
  padding:10px 14px; border-radius:8px; border:1px solid var(--border);
  background:transparent; color:var(--fg); cursor:pointer; font-size:14px;
  transition:.15s;
}
.secondary:hover{border-color:var(--accent); color:var(--accent)}
.secondary.mini{padding:6px 10px; font-size:12px}
.status-line{
  margin-top:12px; padding:10px; border-radius:8px;
  background:var(--accent-dim); color:var(--accent);
  font-size:13px; min-height:18px; text-align:center;
  display:none;
}
.status-line.show{display:block}
.status-line.err{background:rgba(220,38,38,.12); color:var(--danger)}
.note{color:var(--muted); font-size:12px; margin:8px 0 0 0}

/* 로그 탭 */
.log-toolbar{
  display:flex; align-items:center; gap:12px; flex-wrap:wrap;
  padding-bottom:10px; border-bottom:1px solid var(--border); margin-bottom:10px;
}
.toggle{
  display:inline-flex; align-items:center; gap:6px; cursor:pointer;
  user-select:none; font-size:13px; color:var(--muted);
}
.toggle input{margin:0}
.log-info{margin-left:auto; font-size:11px; color:var(--muted); font-family:'SF Mono',Menlo,monospace}
.log-view{
  background:var(--card2); border-radius:8px; padding:10px 12px;
  font-family:'SF Mono','Monaco',Menlo,monospace; font-size:11px;
  line-height:1.5; max-height:400px; overflow-y:auto;
  margin:0; white-space:pre-wrap; word-break:break-all;
  color:var(--fg);
}
.log-view .log-err{color:var(--danger)}
.log-view .log-warn{color:var(--warn)}
.log-view .log-info{color:var(--fg); margin-left:0}
.log-view .log-dbg{color:var(--muted)}
.log-view .log-vrb{color:var(--muted); opacity:.7}

/* CLI */
.cli-input{
  display:flex; gap:6px; align-items:center;
  background:var(--card2); border:1px solid var(--border);
  border-radius:8px; padding:6px 10px;
}
.cli-input:focus-within{border-color:var(--accent)}
.cli-prompt{color:var(--accent); font-family:'SF Mono',Menlo,monospace; font-weight:600}
.cli-input input{
  flex:1; background:transparent; border:none; outline:none;
  color:var(--fg); font-family:'SF Mono',Menlo,monospace; font-size:13px;
  padding:6px 0;
}
.cli-hint{
  margin-top:8px; font-size:11px; color:var(--muted);
  display:flex; flex-wrap:wrap; gap:8px; align-items:center;
}
.quick-cmds{display:inline-flex; gap:4px; align-items:center; flex-wrap:wrap}
.chip{
  padding:3px 8px; border-radius:6px; background:var(--card2);
  border:1px solid var(--border); cursor:pointer; font-family:'SF Mono',Menlo,monospace;
  font-size:11px; color:var(--accent); transition:.1s;
}
.chip:hover{background:var(--accent-dim); border-color:var(--accent)}

/* 설정 탭 */
.setting-block{margin-top:8px}
.toggle-row{display:flex; align-items:center; justify-content:space-between; padding:6px 0}
.toggle-row input[type=checkbox]{width:20px; height:20px; cursor:pointer}
.setting-block label{
  display:block; font-size:12px; color:var(--muted); margin:10px 0 6px;
}
.setting-block input[type=text],
.setting-block input[type=password]{
  width:100%; padding:10px 12px; border-radius:8px;
  border:1px solid var(--border); background:var(--card2); color:var(--fg);
  font-size:14px; outline:none; transition:.15s;
}
.setting-block input[type=text]:focus,
.setting-block input[type=password]:focus{border-color:var(--accent)}
.setting-block input[type=range]{
  width:100%; margin-top:6px; accent-color:var(--accent);
}
.range-marks{
  display:flex; justify-content:space-between;
  font-size:10px; color:var(--muted); margin-top:-4px;
}
.slider-val{
  font-family:'SF Mono',Menlo,monospace; color:var(--accent);
  font-weight:600; margin-left:6px;
}
.primary{
  width:100%; padding:12px; border-radius:8px; border:none;
  background:var(--accent); color:#0b1220; font-size:14px; font-weight:600;
  cursor:pointer; transition:.15s; margin-top:14px;
}
.primary:hover{filter:brightness(1.1)}
.primary:disabled{opacity:.5; cursor:not-allowed}

/* 로그 레벨 칩 그룹 */
.chip-group{display:flex; flex-wrap:wrap; gap:6px; margin-top:8px}
.chip-btn{
  padding:8px 14px; border-radius:8px; cursor:pointer;
  background:var(--card2); border:1px solid var(--border);
  color:var(--fg); font-size:13px; transition:.1s;
  font-family:'SF Mono',Menlo,monospace;
}
.chip-btn:hover{border-color:var(--accent); color:var(--accent)}
.chip-btn.active{background:var(--accent); color:#0b1220; border-color:var(--accent); font-weight:600}

/* 초기화 행 */
.reset-row{
  display:flex; justify-content:space-between; align-items:center;
  padding:12px 0; border-bottom:1px solid var(--border); gap:12px;
}
.reset-row:last-child{border-bottom:none}
.reset-title{font-size:14px; color:var(--fg); margin-bottom:2px}
.reset-desc{font-size:11px; color:var(--muted)}
.warn{
  padding:8px 14px; border-radius:8px; border:1px solid var(--warn);
  background:transparent; color:var(--warn); cursor:pointer; font-size:13px;
  transition:.15s; white-space:nowrap;
}
.warn:hover{background:rgba(245,158,11,.1)}
.danger{
  padding:8px 14px; border-radius:8px; border:1px solid var(--danger);
  background:transparent; color:var(--danger); cursor:pointer; font-size:13px;
  transition:.15s; white-space:nowrap;
}
.danger:hover{background:rgba(220,38,38,.1)}

/* 기기 탭 */
.ctrl-list{margin-top:8px}
.ctrl-item{
  display:flex; justify-content:space-between; align-items:center;
  padding:10px; border-radius:8px; background:var(--card2);
  border:1px solid var(--border); margin-bottom:6px;
}
.ctrl-item:last-child{margin-bottom:0}
.ctrl-icon{font-size:20px; margin-right:10px}
.ctrl-info{flex:1}
.ctrl-info .name{font-size:13px; color:var(--fg)}
.ctrl-info .meta{font-size:11px; color:var(--muted); font-family:'SF Mono',Menlo,monospace}
.tag{
  display:inline-block; padding:2px 6px; border-radius:4px;
  font-size:10px; font-weight:600; vertical-align:middle; margin-left:6px;
}
.warn-tag{background:rgba(245,158,11,.15); color:var(--warn)}
.ok-tag{background:rgba(16,185,129,.15); color:var(--ok)}
.placeholder.small{padding:20px; font-size:13px}
.warn.full{width:100%}

/* 감지 임계 + 이메일 알림 */
.tag-inline{
  display:inline-block; padding:2px 8px; border-radius:4px;
  font-size:10px; font-weight:600; vertical-align:middle; margin-left:8px;
  background:var(--card2); color:var(--muted);
}
.tag-inline.ok{background:rgba(16,185,129,.15); color:var(--ok)}
.tag-inline.warn{background:rgba(245,158,11,.15); color:var(--warn)}
.tag-inline.err{background:rgba(220,38,38,.12); color:var(--danger)}
.evt-toggles{
  display:grid; grid-template-columns:1fr 1fr; gap:8px; margin-top:8px;
}
.evt-toggles label{
  display:flex; align-items:center; gap:6px; padding:8px 10px;
  background:var(--card2); border:1px solid var(--border); border-radius:6px;
  font-size:12px; cursor:pointer; color:var(--fg);
  user-select:none;
}
.evt-toggles label:hover{border-color:var(--accent)}
.evt-toggles label input{margin:0; accent-color:var(--accent)}
@media(max-width:480px){.evt-toggles{grid-template-columns:1fr}}

/* 헬프 펼침 (앱 비밀번호 발급 가이드 등) */
.help-details{
  margin-top:14px;
  border:1px solid var(--border); border-radius:8px;
  background:var(--card2); overflow:hidden;
}
.help-details > summary{
  padding:10px 12px; cursor:pointer;
  font-size:12px; color:var(--accent);
  user-select:none; list-style:none;
  position:relative;
}
.help-details > summary::-webkit-details-marker{display:none}
.help-details > summary::after{
  content:'▾'; position:absolute; right:14px; top:50%;
  transform:translateY(-50%); transition:transform .2s; opacity:.6;
}
.help-details[open] > summary::after{transform:translateY(-50%) rotate(180deg)}
.help-details > summary:hover{background:rgba(56,189,248,.05)}
.help-body{
  padding:4px 14px 14px; font-size:12px; line-height:1.7; color:var(--muted);
  border-top:1px solid var(--border);
}
.help-body p{margin:10px 0}
.help-body b{color:var(--fg)}
.help-body a{
  color:var(--accent); text-decoration:none;
  word-break:break-all;       /* 모바일에서 긴 URL 줄바꿈 */
}
.help-body a:hover{text-decoration:underline}
.help-body code{
  background:var(--card); padding:1px 6px; border-radius:4px;
  font-family:'SF Mono',Menlo,monospace; font-size:11px; color:var(--fg);
}
.help-body ul{margin:6px 0 12px 20px; padding:0}
.help-body li{margin:4px 0}
.help-body .warn-note{
  background:rgba(245,158,11,.08); border-left:3px solid var(--warn);
  padding:8px 12px; margin:14px 0 6px;
  border-radius:4px; color:var(--fg);
}

/* 카드 내 서브 그룹 라벨 */
.sub-label{
  display:block; font-size:12px; font-weight:600;
  color:var(--accent); margin-bottom:6px; letter-spacing:.3px;
}

/* WiFi 스캔 리스트 */
.wifi-scan-list{
  margin-top:8px; max-height:280px; overflow-y:auto;
}
.wifi-scan-list:empty{display:none}
.wifi-item{
  display:flex; align-items:center; gap:10px;
  padding:10px 12px; margin-bottom:4px;
  background:var(--card2); border:1px solid var(--border); border-radius:6px;
  cursor:pointer; user-select:none; transition:border-color .15s;
}
.wifi-item:hover{border-color:var(--accent)}
.wifi-item.selected{
  border-color:var(--accent);
  background:rgba(56,189,248,.08);
}
.wifi-item.current{
  border-color:var(--ok);
  background:rgba(16,185,129,.06);
}
.wifi-bars{
  font-family:'SF Mono',Menlo,monospace; font-size:11px;
  color:var(--muted); width:36px; flex-shrink:0;
}
.wifi-bars.strong{color:var(--ok)}
.wifi-bars.medium{color:var(--accent)}
.wifi-bars.weak{color:var(--warn)}
.wifi-name{flex:1; font-size:13px; color:var(--fg); word-break:break-all}
.wifi-name .current-mark{
  font-size:10px; color:var(--ok); margin-left:6px;
  background:rgba(16,185,129,.15); padding:1px 5px; border-radius:3px;
}
.wifi-lock{font-size:12px; color:var(--muted); flex-shrink:0}
.wifi-empty{
  padding:20px; text-align:center; color:var(--muted); font-size:13px;
}
</style>
</head>
<body>
<div class="head">
  <div>
    <h1>FABLE GarageDoor</h1>
    <p class="sub">HomeKit 차고문 개폐 컨트롤러 · 위치/모터 센서 · Web Console</p>
  </div>
  <button class="theme-btn" onclick="toggleTheme()" id="themeBtn">🌓</button>
</div>

<div class="tabs">
  <div class="tab active" onclick="showTab('status')">상태</div>
  <div class="tab" onclick="showTab('devices')">기기</div>
  <div class="tab" onclick="showTab('control')">제어</div>
  <div class="tab" onclick="showTab('logs')">로그</div>
  <div class="tab" onclick="showTab('settings')">설정</div>
</div>

<div class="panel active" id="panel-status">
  <div class="refresh-info" id="refreshInfo">자동 갱신 1초</div>

  <div class="card">
    <h2>도어 상태</h2>
    <div class="row"><span class="k">현재 상태</span><span class="v" id="ttState">-</span></div>
    <div class="row"><span class="k">구동</span><span class="v" id="doorDriveState">-</span></div>
    <div class="row"><span class="k">대기/이동</span><span class="v" id="subMode">-</span></div>
    <div class="row"><span class="k">위치센서 T/M/B</span><span class="v" id="ttMed">-</span></div>
    <div class="row"><span class="k">모터센서 F/R</span><span class="v" id="ttRaw">-</span></div>
    <div class="row"><span class="k">방해물</span><span class="v" id="thrReady">-</span></div>
    <div class="row"><span class="k">상태 전환 횟수</span><span class="v" id="ttTrans">-</span></div>
  </div>

  <div class="card">
    <h2>시스템</h2>
    <div class="row"><span class="k">펌웨어</span><span class="v" id="fwVer">-</span></div>
    <div class="row"><span class="k">가동 시간</span><span class="v" id="uptime">-</span></div>
    <div class="row"><span class="k">현재 시각</span><span class="v" id="ntpNow">-</span></div>
    <div class="row"><span class="k">Free Heap</span><span class="v" id="heap">-</span></div>
    <div class="row"><span class="k">Min Heap</span><span class="v" id="minHeap">-</span></div>
    <div class="row"><span class="k">마지막 부팅 사유</span><span class="v" id="bootReason">-</span></div>
    <div class="row"><span class="k">부팅 #</span><span class="v" id="bootCount">-</span></div>
  </div>

  <div class="card">
    <h2>네트워크</h2>
    <div class="row"><span class="k">WiFi</span><span class="v" id="wifiState">-</span></div>
    <div class="row"><span class="k">SSID</span><span class="v" id="ssid">-</span></div>
    <div class="row"><span class="k">IP</span><span class="v" id="ip">-</span></div>
    <div class="row"><span class="k">RSSI</span><span class="v" id="rssi">-</span></div>
  </div>

  <div class="card">
    <h2>HomeKit</h2>
    <div class="row"><span class="k">페어링됨</span><span class="v" id="hapPaired">-</span></div>
    <div class="row"><span class="k">컨트롤러 수</span><span class="v" id="hapCtrls">-</span></div>
  </div>
</div>

<div class="panel" id="panel-devices">
  <div class="card">
    <h2>Accessory 정보</h2>
    <div class="row"><span class="k">기기 이름</span><span class="v" id="devName">GarageDoor</span></div>
    <div class="row"><span class="k">카테고리</span><span class="v">스위치</span></div>
    <div class="row"><span class="k">액세서리 구성</span><span class="v">브리지 + 3</span></div>
    <div class="row"><span class="k">펌웨어</span><span class="v" id="devFw">-</span></div>
    <div class="row"><span class="k">Setup Code</span><span class="v" id="devSetupCode">-</span></div>
  </div>

  <div class="card">
    <h2>등록된 액세서리</h2>
    <div class="row"><span class="k">GarageDoor</span><span class="v">차고문 개폐기 · 열림/닫힘/이동중/정지</span></div>
    <p class="note">홈 앱에 차고문 타일로 표시됩니다. 탭하면 열기/닫기가 되고,
       위치센서와 모터센서로 실제 상태를 추종합니다. 방해물 감지는
       사용하지 않으므로 홈 앱에는 항상 "방해물 없음"으로 보고됩니다.</p>
  </div>

  <div class="card">
    <h2>페어링된 컨트롤러</h2>
    <div id="ctrlList" class="ctrl-list">
      <div class="placeholder small">로드 중...</div>
    </div>
    <p class="note" id="ctrlNote">컨트롤러 = iPhone, Apple Watch, Apple TV(홈 허브) 등 페어링된 Apple 기기</p>
    <button class="warn full" onclick="doReset('hap', '모든 페어링을 해제하시겠습니까?\\n홈 앱에서 액세서리가 사라집니다.')" style="margin-top:12px">모든 페어링 해제</button>
  </div>

  <div class="card">
    <h2>주의사항</h2>
    <p class="note">
      개별 컨트롤러만 해제하는 기능은 HomeSpan에서 지원하지 않습니다.<br>
      특정 사용자만 제거하려면 홈 앱 → 홈 설정 → 사용자에서 제거하세요.<br>
      그러면 Apple 시스템이 자동으로 해당 컨트롤러의 페어링을 정리합니다.
    </p>
  </div>
</div>

<div class="panel" id="panel-control">
  <div class="card">
    <h2>도어 상태</h2>
    <div class="row"><span class="k">현재 상태</span><span class="v" id="ctrlDoorState">-</span></div>
    <div class="row"><span class="k">이동 중</span><span class="v" id="ctrlDoorMoving">-</span></div>
    <div class="row"><span class="k">위치센서 (T/M/B)</span><span class="v" id="ctrlPosSensors">-</span></div>
    <div class="row"><span class="k">모터센서 (F/R)</span><span class="v" id="ctrlMotSensors">-</span></div>
    <div class="row"><span class="k">전환 횟수</span><span class="v" id="ctrlTransitions">-</span></div>
  </div>

  <div class="card">
    <h2>도어 제어</h2>
    <div class="row-buttons">
      <button class="primary" onclick="doorControl('open', this)">열기</button>
      <button class="primary" onclick="doorControl('close', this)">닫기</button>
      <button class="secondary" onclick="doorControl('stop', this)">정지</button>
    </div>
    <div id="ctrlStatus" class="status-line"></div>
    <p class="note">이동 중 반대/재명령은 먼저 정지 펄스로 처리됩니다.</p>
  </div>

  <div class="card">
    <h2>환기 모드 (1/3 열기)</h2>
    <div class="row-buttons">
      <button class="secondary" onclick="doorControl('vent', this)">환기 모드 실행</button>
    </div>
    <div id="ventStatus" class="status-line"></div>
    <p class="note">문이 <b>닫혀 있을 때만</b> 실행됩니다. 열기 → bottom 센서(1/3)
       감지 시 자동 정지. 타이밍이 빗나가면 재시도 없이 로그만 남깁니다.
       진행 상황은 로그 탭에서 확인하세요.</p>
  </div>

  <div class="card">
    <h2>하드웨어 테스트</h2>
    <div class="row-buttons">
      <button class="secondary" onclick="doorControl('test_relay', this)">릴레이 테스트</button>
      <button class="secondary" onclick="doorControl('test_led', this)">LED 테스트</button>
    </div>
    <p class="note">⚠️ 릴레이 테스트는 모터가 연결돼 있으면 실제로 도어가 움직입니다.</p>
  </div>
</div>

<div class="panel" id="panel-logs">
  <div class="card">
    <div class="log-toolbar">
      <label class="toggle"><input type="checkbox" id="logAutoScroll" checked> 자동 스크롤</label>
      <label class="toggle"><input type="checkbox" id="logPause"> 일시정지</label>
      <button class="secondary mini" onclick="clearLogView()">지우기</button>
      <span class="log-info" id="logInfo">seq 0 · 0줄</span>
    </div>
    <pre class="log-view" id="logView"></pre>
  </div>

  <div class="card">
    <h2>CLI</h2>
    <div class="cli-input">
      <span class="cli-prompt">&gt;</span>
      <input type="text" id="cliInput" placeholder="명령 입력 (예: status, dist, mon on)"
             autocomplete="off" autocapitalize="off" autocorrect="off"
             onkeydown="handleCliKey(event)">
      <button class="secondary mini" onclick="runCli()">실행</button>
    </div>
    <div class="cli-hint">
      <span>↑↓ 이전 명령 · Tab 자동완성</span>
      <span class="quick-cmds">
        빠른 명령:
        <span class="chip" onclick="quickCli('status')">status</span>
        <span class="chip" onclick="quickCli('dist')">dist</span>
        <span class="chip" onclick="quickCli('mon on')">mon on</span>
        <span class="chip" onclick="quickCli('sensor query')">sensor query</span>
        <span class="chip" onclick="quickCli('wdt status')">wdt status</span>
        <span class="chip" onclick="quickCli('wifi status')">wifi status</span>
        <span class="chip" onclick="quickCli('get all')">get all</span>
        <span class="chip" onclick="quickCli('help')">help</span>
      </span>
    </div>
  </div>
</div>

<div class="panel" id="panel-settings">
  <div class="card">
    <h2>WiFi</h2>
    <div class="row"><span class="k">현재 SSID</span><span class="v" id="setSsid">-</span></div>

    <div class="setting-block">
      <button class="secondary" onclick="scanWifi()" id="scanBtn" style="margin-top:10px">
        🔍 주변 WiFi 스캔
      </button>
      <div id="wifiScanList" class="wifi-scan-list"></div>

      <label style="margin-top:14px">새 SSID</label>
      <input type="text" id="newSsid" placeholder="네트워크 이름 (또는 위에서 선택)" autocomplete="off">
      <label>새 비밀번호</label>
      <input type="password" id="newPass" placeholder="비밀번호" autocomplete="off">
      <label class="toggle"><input type="checkbox" onchange="document.getElementById('newPass').type=this.checked?'text':'password'"> 비밀번호 표시</label>
      <button class="primary" onclick="saveWifi()">변경 후 재부팅</button>
      <p class="note">변경 후 새 WiFi에 접속을 시도합니다. 실패하면 90초 후 자동으로 캡티브 포털 모드로 진입합니다.</p>
    </div>
  </div>

  <div class="card">
    <h2>도어 제어</h2>
    <div class="row-buttons">
      <button class="primary" onclick="doorControl('open', this)">열기</button>
      <button class="primary" onclick="doorControl('close', this)">닫기</button>
      <button class="secondary" onclick="doorControl('stop', this)">정지</button>
    </div>
    <p class="note" style="margin-top:10px">현재 상태: <b id="doorStateLabel">-</b></p>
    <p class="note">위치센서(top/mid/bot)와 모터센서(fwd/rvs)로 상태를 추종합니다.
       방해물 감지(GPIO42)는 아래 "방해물 감지" 설정에서 켜고 끌 수 있습니다.</p>
  </div>

  <div class="card">
    <h2>시간대 (GMT Offset)</h2>
    <div class="setting-block">
      <label>표준시 오프셋 <span class="slider-val" id="gmtVal">-</span></label>
      <select id="gmtSelect" onchange="saveGmtOffset(this.value)"
              style="width:100%;padding:10px;border-radius:8px;margin-top:6px;
                     background:var(--card2,#1a2233);color:inherit;
                     border:1px solid var(--line,#2a3550);font-size:15px">
        <option value="-43200">UTC-12:00</option>
        <option value="-36000">UTC-10:00 (하와이)</option>
        <option value="-28800">UTC-08:00 (미 서부)</option>
        <option value="-18000">UTC-05:00 (미 동부)</option>
        <option value="0">UTC±00:00 (런던)</option>
        <option value="3600">UTC+01:00 (중부유럽)</option>
        <option value="19800">UTC+05:30 (인도)</option>
        <option value="28800">UTC+08:00 (중국·싱가포르)</option>
        <option value="32400">UTC+09:00 (한국·일본)</option>
        <option value="36000">UTC+10:00 (호주 동부)</option>
        <option value="43200">UTC+12:00 (뉴질랜드)</option>
      </select>
      <p class="note">로그·메일의 시각 표시에 적용됩니다. 저장 즉시 반영(재부팅 불필요).</p>
      <p class="note" id="gmtMsg" style="color:var(--accent,#4ade80);visibility:hidden">설정이 완료되었습니다.</p>
    </div>
  </div>

  <div class="card">
    <h2>로그 레벨</h2>

    <label class="sub-label">펌웨어 로그 (우리 코드의 LOGI/LOGE 등)</label>
    <p class="note">평상시 INFO 권장. 문제 진단 시 DEBUG 이상.</p>
    <div class="chip-group" id="logLvlChips">
      <span class="chip-btn" onclick="setLogLevel(0)" data-lvl="0">0 · NONE</span>
      <span class="chip-btn" onclick="setLogLevel(1)" data-lvl="1">1 · ERR</span>
      <span class="chip-btn" onclick="setLogLevel(2)" data-lvl="2">2 · INFO</span>
      <span class="chip-btn" onclick="setLogLevel(3)" data-lvl="3">3 · DEBUG</span>
      <span class="chip-btn" onclick="setLogLevel(4)" data-lvl="4">4 · VRB</span>
      <span class="chip-btn" onclick="setLogLevel(5)" data-lvl="5">5 · ALL</span>
    </div>

    <label class="sub-label" style="margin-top:18px">HomeSpan 로그 (라이브러리 페어링/통신)</label>
    <p class="note">평상시 0 권장. 페어링 디버깅 시 1 또는 2로 일시 상승.<br>즉시 적용되며 재부팅 시에도 유지됩니다.</p>
    <div class="chip-group" id="hsLogLvlChips">
      <span class="chip-btn" onclick="setHsLogLevel(0)" data-hslvl="0">0 · Minimal</span>
      <span class="chip-btn" onclick="setHsLogLevel(1)" data-hslvl="1">1 · Basic</span>
      <span class="chip-btn" onclick="setHsLogLevel(2)" data-hslvl="2">2 · Verbose</span>
    </div>
  </div>

  <div class="card">
    <h2>LED 밝기</h2>
    <div class="setting-block">
      <label>밝기 <span class="slider-val" id="ledVal">- / 255</span></label>
      <input type="range" id="ledSlider" min="0" max="255" step="5"
             oninput="document.getElementById('ledVal').textContent = this.value + ' / 255'"
             onchange="saveConfig('led_bright', this.value)">
      <div class="range-marks"><span>꺼짐</span><span>최대</span></div>
      <p class="note">즉시 적용됩니다. 야간엔 30~50 권장.</p>
    </div>
  </div>

  <div class="card">
    <h2>WiFi 안정화 (Super Mini)</h2>
    <div class="setting-block">
      <label>TX 파워</label>
      <select id="cfg_txpwr" onchange="saveConfig('tx_power', this.value)">
        <option value="0">최대 (기본값)</option>
        <option value="78">19.5 dBm</option>
        <option value="60">15 dBm</option>
        <option value="52">13 dBm</option>
        <option value="44">11 dBm (권장)</option>
        <option value="34">8.5 dBm</option>
        <option value="20">5 dBm</option>
        <option value="8">2 dBm</option>
        <option value="-4">-1 dBm</option>
      </select>
      <p class="note">Super Mini는 센서 소켓을 꽂으면 안테나 반사전력으로
         WiFi가 죽는 경우가 있습니다. TX 파워를 낮추면 오히려 안정됩니다.
         11dBm(44)부터 시도하고, 안 되면 더 낮추세요. 즉시 적용됩니다.</p>

      <label style="margin-top:14px">WiFi 채널 (AP 모드)</label>
      <select id="cfg_apch" onchange="saveConfig('ap_channel', this.value)">
        <option value="1">1</option>
        <option value="6">6</option>
        <option value="11">11</option>
      </select>
      <p class="note">GPIO 노이즈가 채널과 겹칠 때 변경(권장 1/6/11).
         AP(캡티브 포털) 모드에만 적용되며 <b>저장 후 재부팅</b>이 필요합니다.</p>
    </div>
  </div>

  <div class="card">
    <h2>도어 상태 <span class="tag-inline" id="thrTag">-</span></h2>
    <div class="setting-block">
      <p class="note">
        위치센서(top/mid/bot)와 모터센서(fwd/rvs)로 문 상태를 추종합니다.
        열기/닫기/정지는 "제어" 탭에서 실행하세요.
      </p>
      <div class="row"><span class="k">현재 상태</span><span class="v" id="thrTt">-</span></div>
      <p class="note" style="margin-top:10px">
        중간 정지(STOPPED)가 자주 뜨면 위치센서 배선/채터링을 점검하세요.
        본 펌웨어는 위치센서 안정화 읽기로 순간 오판을 억제합니다.
      </p>
    </div>
  </div>

  <div class="card">
    <h2>방해물 감지 (GPIO42)</h2>
    <div class="setting-block">
      <label class="toggle-row">
        <span>HomeKit 방해물 연동</span>
        <input type="checkbox" id="obstEnabledChk" onchange="saveConfig('obst_enabled', this.checked)">
      </label>
      <div class="row"><span class="k">센서 현재값</span><span class="v" id="obstRaw">-</span></div>
      <p class="note">
        GPIO42 에 연결된 방해물 센서(LOW=감지)를 Apple 홈의 ObstructionDetected 에
        반영할지 결정합니다. <b>기본은 꺼짐</b>이며, 꺼져 있으면 홈 앱에는 항상
        "방해물 없음"으로 보고됩니다. 켜면 센서가 감지될 때 홈 앱에 방해물로 표시됩니다.
      </p>
    </div>
  </div>

    <div class="setting-block">
      <label class="toggle">
        <input type="checkbox" id="mailEn" onchange="saveConfig('mail_enabled', this.checked ? '1' : '0')"> 메일 알림 사용함
      </label>

      <label>발신자 메일</label>
      <input type="email" id="mailFrom" placeholder="me@gmail.com" autocomplete="off"
             onchange="saveConfig('mail_from', this.value)">

      <label>앱 비밀번호 <span class="slider-val" id="mailPassStatus" style="font-size:11px">-</span></label>
      <input type="password" id="mailPass" placeholder="새 비밀번호 입력 시에만" autocomplete="off">
      <label class="toggle"><input type="checkbox" onchange="document.getElementById('mailPass').type=this.checked?'text':'password'"> 비밀번호 표시</label>
      <button class="secondary mini" onclick="saveMailPass()" style="margin-top:6px">비밀번호 변경</button>

      <details class="help-details">
        <summary>📖 앱 비밀번호 발급/갱신 방법</summary>
        <div class="help-body">
          <p><b>1단계: 2단계 인증 켜기 (필수 선행)</b><br>
          <a href="https://myaccount.google.com/signinoptions/twosv" target="_blank" rel="noopener">https://myaccount.google.com/signinoptions/twosv</a><br>
          이미 켜져 있다면 건너뛰세요.</p>

          <p><b>2단계: 앱 비밀번호 발급 페이지 열기</b><br>
          <a href="https://myaccount.google.com/apppasswords" target="_blank" rel="noopener">https://myaccount.google.com/apppasswords</a><br>
          (검색 시: Google 계정 → 보안 → 앱 비밀번호)</p>

          <p><b>3단계: 새 비밀번호 만들기</b><br>
          앱 이름: <code>GarageDoor</code> (자유롭게)<br>
          → 16자 비밀번호가 표시됨 (예: <code>abcd efgh ijkl mnop</code>)</p>

          <p><b>4단계: 위 입력란에 붙여넣기</b><br>
          공백 포함된 채로 붙여넣어도 자동 제거됩니다.<br>
          → "비밀번호 변경" 버튼 클릭</p>

          <p class="warn-note">⚠️ <b>언제 갱신이 필요한가요?</b></p>
          <ul>
            <li>Google 계정 비밀번호를 변경했을 때 (자동 폐기됨)</li>
            <li>2단계 인증을 끄고 다시 켰을 때</li>
            <li>로그 탭에서 SMTP 535/AUTH 에러가 반복될 때</li>
            <li>의심스러운 활동으로 Google이 자동 폐기했을 때</li>
          </ul>

          <p class="warn-note">ℹ️ <b>일반 Gmail 비밀번호 ❌ — 반드시 앱 비밀번호 ⭕</b><br>
          앱 비밀번호는 메일 발송 권한만 가지므로 노출 시에도 계정은 보호됩니다.<br>
          분실/도난 시 위 페이지에서 즉시 항목 삭제하세요.</p>
        </div>
      </details>

      <label>수신자 메일 (비우면 발신자와 동일)</label>
      <input type="email" id="mailTo" placeholder="alert@example.com" autocomplete="off"
             onchange="saveConfig('mail_to', this.value)">

      <button class="primary" onclick="testMail()" id="mailTestBtn" style="margin-top:14px">📧 테스트 메일 발송</button>
      <div id="mailTestStatus" class="status-line"></div>
    </div>

    <h2 style="margin-top:20px">알림 이벤트 토글</h2>
    <p class="note">각 이벤트 종류별로 메일 발송 ON/OFF</p>
    <div id="evtToggles" class="evt-toggles">
      <label><input type="checkbox" data-bit="0" onchange="updateEvtMask()"> 첫 IP 통보</label>
      <label><input type="checkbox" data-bit="1" onchange="updateEvtMask()"> IP 변경</label>
      <label><input type="checkbox" data-bit="2" onchange="updateEvtMask()"> 비정상 부팅</label>
      <label><input type="checkbox" data-bit="3" onchange="updateEvtMask()"> 공장 초기화</label>
      <label><input type="checkbox" data-bit="4" onchange="updateEvtMask()"> HomeKit 페어링 해제</label>
      <label><input type="checkbox" data-bit="5" onchange="updateEvtMask()"> 접근 상태 변화(FAR/NEAR/STOP)</label>
      <label><input type="checkbox" data-bit="6" onchange="updateEvtMask()"> Web 비밀번호 변경</label>
      <label><input type="checkbox" data-bit="7" onchange="updateEvtMask()"> 테스트 메일</label>
    </div>
  </div>

  <div class="card">
    <h2>고급 / 초기화</h2>
    <p class="note">신중하게 사용하세요. 모든 동작은 즉시 적용됩니다.</p>

    <div class="reset-row">
      <div>
        <div class="reset-title">재부팅</div>
        <div class="reset-desc">설정과 페어링 모두 보존</div>
      </div>
      <button class="secondary" onclick="doReset('reboot', '재부팅하시겠습니까?')">재부팅</button>
    </div>

    <div class="reset-row">
      <div>
        <div class="reset-title">HomeKit 페어링 초기화</div>
        <div class="reset-desc">모든 컨트롤러 페어링 해제. 홈 앱에서 액세서리 다시 추가 필요.</div>
      </div>
      <button class="warn" onclick="doReset('hap', 'HomeKit 페어링을 모두 해제하시겠습니까?\\n홈 앱에서 액세서리가 사라집니다.')">페어링 초기화</button>
    </div>

    <div class="reset-row">
      <div>
        <div class="reset-title">WiFi 자격증명 초기화</div>
        <div class="reset-desc">WiFi 설정 삭제. 다음 부팅 시 캡티브 포털 진입.</div>
      </div>
      <button class="warn" onclick="doReset('wifi', 'WiFi 설정을 삭제하시겠습니까?\\n캡티브 포털 모드로 진입합니다.')">WiFi 초기화</button>
    </div>

    <div class="reset-row">
      <div>
        <div class="reset-title">공장 초기화</div>
        <div class="reset-desc">설정 + WiFi + 페어링 모두 삭제. 첫 부팅 상태로.</div>
      </div>
      <button class="danger" onclick="doReset('factory', '공장 초기화 하시겠습니까?\\n모든 데이터가 삭제됩니다.\\n이 작업은 되돌릴 수 없습니다.')">공장 초기화</button>
    </div>
  </div>
</div>

<div class="foot">FABLE GarageDoor · Web Console</div>

<script>
// ===== 테마 토글 =====
function applyTheme(t){
  document.documentElement.setAttribute('data-theme', t);
  try{ localStorage.setItem('theme', t); }catch(e){}
  document.getElementById('themeBtn').textContent =
    t === 'dark' ? '🌙' : t === 'light' ? '☀️' : '🌓';
}
function toggleTheme(){
  const cur = document.documentElement.getAttribute('data-theme') || 'auto';
  const next = cur === 'auto' ? 'light' : cur === 'light' ? 'dark' : 'auto';
  applyTheme(next);
}
try {
  const saved = localStorage.getItem('theme');
  if(saved) applyTheme(saved);
  else applyTheme('auto');
} catch(e){ applyTheme('auto'); }

// ===== 탭 전환 =====
function showTab(name){
  document.querySelectorAll('.tab').forEach(t => t.classList.remove('active'));
  document.querySelectorAll('.panel').forEach(p => p.classList.remove('active'));
  event.target.classList.add('active');
  document.getElementById('panel-' + name).classList.add('active');
}

// ===== 상태 폴링 =====
function fmtBytes(n){
  if(n < 1024) return n + ' B';
  if(n < 1024*1024) return (n/1024).toFixed(1) + ' KB';
  return (n/1024/1024).toFixed(2) + ' MB';
}
function fmtUptime(sec){
  const d = Math.floor(sec / 86400);
  const h = Math.floor((sec % 86400) / 3600);
  const m = Math.floor((sec % 3600) / 60);
  const s = sec % 60;
  return d + 'd ' + String(h).padStart(2,'0') + ':' +
         String(m).padStart(2,'0') + ':' + String(s).padStart(2,'0');
}

// turn-off 홀드 프리셋 (초). 슬라이더는 이 배열의 인덱스를 다룬다.
const OFF_HOLD_STEPS = [0, 10, 30, 60, 120, 300, 600, 1200, 1800, 3600];

function fmtDur(sec){
  if(sec <= 0)  return '즉시';
  if(sec < 60)  return sec + '초';
  const m = Math.floor(sec / 60), s2 = sec % 60;
  return s2 ? (m + '분 ' + s2 + '초') : (m + '분');
}
function offHoldPreview(idx){
  const el = document.getElementById('offHoldVal');
  if(el) el.textContent = fmtDur(OFF_HOLD_STEPS[idx]);
}
// 임의의 초값 -> 가장 가까운 프리셋 인덱스
//   CLI 로 프리셋에 없는 값(예: 45초)을 넣었을 때 슬라이더가 엉뚱한 곳에
//   가지 않도록 최근접을 고른다. 표시값은 실제값을 그대로 쓴다.
function offHoldIndexOf(sec){
  let best = 0, bd = Infinity;
  for(let i = 0; i < OFF_HOLD_STEPS.length; i++){
    const d2 = Math.abs(OFF_HOLD_STEPS[i] - sec);
    if(d2 < bd){ bd = d2; best = i; }
  }
  return best;
}

function rssiClass(r){
  if(r >= -65) return 'ok';
  if(r >= -75) return '';
  return 'warn';
}
function setText(id, text, cls){
  const el = document.getElementById(id);
  if(!el) return;
  el.textContent = text;
  el.className = 'v' + (cls ? ' ' + cls : '');
}

// ===== 폴링 안전장치 =====
//
// [원래 무슨 일이 벌어졌나]
//   setInterval(1000) 로 fetch 를 던지는데, 이전 요청이 끝났는지 확인하지 않았다.
//   ESP32 의 WebServer 는 한 번에 클라이언트 1개만 처리한다. 응답이 한 번
//   늦어지면 1초 뒤에 또 하나, 또 1초 뒤에 또 하나가 쌓인다. 브라우저는 호스트당
//   6개까지 병렬 연결을 열고, 그 소켓들이 전부 ESP32 의 LWIP 소켓을 물고 있는다.
//   LWIP 기본 소켓 수는 10개 남짓이고 HomeSpan(HAP)도 여기서 가져다 쓴다.
//   → 소켓 고갈 → 새 연결 자체가 안 됨 → "웹만 접속 불가". CLI(시리얼)와
//     HomeKit 이 멀쩡한 이유도 이걸로 설명된다.
//
// [세 가지 방어]
//   1) in-flight 가드 : 직전 요청이 안 끝났으면 이번 틱은 그냥 건너뛴다
//   2) AbortController: 응답이 없으면 스스로 끊는다. 좀비 소켓을 남기지 않는다
//   3) 탭 가시성      : 백그라운드 탭에서는 폴링을 멈춘다
let statusInFlight = false;

function fetchT(url, opts, timeoutMs){
  const ac = new AbortController();
  const t  = setTimeout(() => ac.abort(), timeoutMs || 4000);
  const o  = Object.assign({}, opts || {}, {signal: ac.signal});
  return fetch(url, o).finally(() => clearTimeout(t));
}

async function refreshStatus(){
  if(statusInFlight) return;                        // 1) 겹치기 방지
  if(document.hidden) return;                       // 3) 백그라운드면 정지
  statusInFlight = true;
  try{
    const r = await fetchT('/api/status', {cache:'no-store'}, 4000);
    if(!r.ok) throw 0;
    const d = await r.json();

    // 도어 상태
    const st = d.door.state;
    const zClass = (st === 'OPEN')   ? 'ok'   :
                   (st === 'CLOSED') ? ''     :
                   (st === 'STOPPED')? 'err'  : 'warn';
    const ttEl = document.getElementById('ttState');
    if(ttEl){
      ttEl.innerHTML = '<span class="dot ' + (zClass||'ok') + '"></span>' + st;
      ttEl.className = 'v ' + zClass;
    }
    const doorDriveEl = document.getElementById('doorDriveState');
    if(doorDriveEl){
      doorDriveEl.innerHTML = d.door.moving ? '<span class="dot warn"></span>이동중'
                                         : '<span class="dot ok"></span>정지';
      doorDriveEl.className = 'v';
    }
    setText('subMode', d.door.moving ? '이동중' : '대기');
    setText('ttMed', 'T' + d.door.top + ' M' + d.door.mid + ' B' + d.door.bot);
    setText('ttRaw', 'F' + d.door.fwd + ' R' + d.door.rvs);
    setText('thrReady', d.door.obst_enabled
      ? (d.door.obst_raw_low ? '⚠️ 감지됨' : '연동 ON (없음)')
      : '미사용 (OFF)');
    setText('ttTrans', d.door.transitions);

    // 시스템
    setText('fwVer', d.sys.fw + ' (' + d.sys.build + ')');
    setText('uptime', fmtUptime(d.sys.uptime_sec));
    setText('ntpNow', d.sys.ntp_synced ? d.sys.now : '동기화 대기 중');
    setText('heap', fmtBytes(d.sys.heap));
    setText('minHeap', fmtBytes(d.sys.min_heap));
    setText('bootReason', d.sys.last_boot_reason);
    setText('bootCount', '#' + d.sys.boot_count);

    // 네트워크
    if(d.wifi.connected){
      document.getElementById('wifiState').innerHTML = '<span class="dot ok"></span>연결됨';
      document.getElementById('wifiState').className = 'v ok';
    } else {
      document.getElementById('wifiState').innerHTML = '<span class="dot err"></span>끊김';
      document.getElementById('wifiState').className = 'v err';
    }
    setText('ssid', d.wifi.ssid || '-');
    setText('ip', d.wifi.ip || '-');
    setText('rssi', d.wifi.rssi + ' dBm', rssiClass(d.wifi.rssi));

    // HomeKit
    const paired = d.hap.controllers > 0;
    document.getElementById('hapPaired').innerHTML =
      '<span class="dot ' + (paired ? 'ok' : 'warn') + '"></span>' +
      (paired ? '페어링됨' : '미페어링');
    document.getElementById('hapPaired').className = 'v ' + (paired ? 'ok' : 'warn');
    setText('hapCtrls', d.hap.controllers);

    // 제어 탭 + 설정 탭 임계 표시 동기화
    updateCtrlPanel(d);
    updateThrPanel(d);

    // 성공했으므로 실패 문구를 반드시 되돌린다.
    //   기존 코드는 실패 시에만 문구를 바꾸고 복구하지 않아, 한 번 끊기면
    //   이후 정상화되어도 '통신 실패'가 화면에 영구히 남았다.
    document.getElementById('refreshInfo').textContent = '자동 갱신 1초';

  }catch(e){
    document.getElementById('refreshInfo').textContent = '⚠️ 통신 실패';
  }finally{
    statusInFlight = false;                         // 성공/실패/타임아웃 모두 해제
  }
}
refreshStatus();
// 1초 주기. 겹치기 방지는 주기를 늘리는 게 아니라 statusInFlight 가드가 담당한다.
// 응답이 1초를 넘겨도 다음 틱이 그냥 건너뛰므로 요청이 쌓이지 않는다.
setInterval(refreshStatus, 1000);
// 탭이 다시 보이면 즉시 한 번 갱신 (기다림 없이 최신값)
document.addEventListener('visibilitychange', () => {
  if(!document.hidden) refreshStatus();
});

// ===== 제어 탭 =====
async function ctrl(action, btn){
  const s = document.getElementById('ctrlStatus');
  s.className = 'status-line show';
  s.textContent = '⏳ ' + action + ' 요청 중...';
  if(btn) btn.disabled = true;
  try{
    const fd = new FormData();
    fd.append('action', action);
    const r = await fetch('/api/control', {method:'POST', body:fd});
    const d = await r.json();
    if(d.ok){
      s.className = 'status-line show';
      s.textContent = '✓ ' + action + ' 완료';
    } else {
      s.className = 'status-line show err';
      s.textContent = '✗ ' + (d.error || '실패');
    }
  } catch(e){
    s.className = 'status-line show err';
    s.textContent = '✗ 통신 실패';
  }
  if(btn) btn.disabled = false;
  setTimeout(() => { s.className = 'status-line'; }, 3000);
}

// 제어 탭 표시 갱신 (status 폴링 결과 재활용)
function updateCtrlPanel(d){
  const set = (id, val) => {
    const e = document.getElementById(id);
    if(e) e.textContent = val;
  };
  if(!d.door) return;
  set('ctrlDoorState',  d.door.state);
  set('ctrlDoorMoving', d.door.moving ? '예' : '아니오');
  set('ctrlPosSensors', d.door.top + ' / ' + d.door.mid + ' / ' + d.door.bot + '  (LOW=감지)');
  set('ctrlMotSensors', d.door.fwd + ' / ' + d.door.rvs + '  (LOW=구동중)');
  set('ctrlTransitions', d.door.transitions);
  // 설정 탭 상단 라벨
  const lbl = document.getElementById('doorStateLabel');
  if(lbl) lbl.textContent = d.door.state;
}

// 설정 탭의 도어 상태 표시 (status 폴링 결과 재활용)
function updateThrPanel(d){
  const set = (id, val) => {
    const e = document.getElementById(id);
    if(e) e.textContent = val;
  };
  if(!d.door) return;
  set('thrTt', d.door.state + (d.door.moving ? ' (이동중)' : ''));
  const tag = document.getElementById('thrTag');
  if(tag){
    tag.className = 'tag-inline ok';
    tag.textContent = '방해물 미사용';
  }
}

// 도어 제어 (open/close/stop/test_relay/test_led)
async function doorControl(action, btn){
  // 액션별 상태 표시 위치 (환기 모드는 전용 라인)
  const st = document.getElementById(action === 'vent' ? 'ventStatus' : 'ctrlStatus');
  if(btn) btn.disabled = true;
  if(st){ st.className = 'status-line show'; st.textContent = action + ' 실행 중...'; }
  try{
    const fd = new URLSearchParams({action:action});
    const r = await fetch('/api/control', {method:'POST', body:fd});
    const d = await r.json();
    if(st){
      st.className = 'status-line show ' + (d.ok ? 'ok' : 'err');
      if(action === 'vent'){
        // 환기 모드는 백그라운드 진행 → '시작됨'/'거부됨'으로 표시
        st.textContent = d.ok ? '환기 모드 시작됨 (진행은 로그 확인)'
                              : ('시작 거부: ' + (d.error || '문이 닫혀 있어야 함'));
      } else {
        st.textContent = d.ok ? (action + ' 완료') : (action + ' 실패');
      }
    }
  }catch(e){
    if(st){ st.className = 'status-line show err'; st.textContent = '통신 오류'; }
  }finally{
    if(btn) btn.disabled = false;
    setTimeout(() => { if(st) st.className = 'status-line'; }, 4000);
  }
}


// ===== 로그 폴링 =====
let logLastSeq = 0;
let logLines = [];
const LOG_MAX_LINES = 500;

function colorClassFor(line){
  // 라인 내 [LVL] 패턴으로 색상 결정
  if(line.includes('[ERR]')) return 'log-err';
  if(line.includes('[INF]')) return '';
  if(line.includes('[DBG]')) return 'log-dbg';
  if(line.includes('[VRB]')) return 'log-vrb';
  return '';
}
function appendLogLines(lines){
  if(!lines || lines.length === 0) return;
  for(const item of lines){
    logLines.push({s: item.s, t: item.t, m: item.m});
    if(item.s > logLastSeq) logLastSeq = item.s;
  }
  // 메모리 보호 - 클라이언트도 최대 500줄
  if(logLines.length > LOG_MAX_LINES){
    logLines = logLines.slice(-LOG_MAX_LINES);
  }
  renderLog();
}
function renderLog(){
  const view = document.getElementById('logView');
  if(!view) return;
  // HTML로 렌더 (이스케이프 + 색상 클래스)
  const html = logLines.map(l => {
    const cls = colorClassFor(l.m);
    const esc = l.m.replace(/[&<>]/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;'}[c]));
    return cls ? '<span class="' + cls + '">' + esc + '</span>' : esc;
  }).join('\n');
  view.innerHTML = html;

  document.getElementById('logInfo').textContent = 'seq ' + logLastSeq + ' · ' + logLines.length + '줄';

  if(document.getElementById('logAutoScroll').checked){
    view.scrollTop = view.scrollHeight;
  }
}
function clearLogView(){
  logLines = [];
  renderLog();
}
let logInFlight = false;
async function pollLog(){
  if(logInFlight) return;
  if(document.hidden) return;
  if(document.getElementById('logPause') && document.getElementById('logPause').checked){
    return;
  }
  logInFlight = true;
  try{
    const r = await fetchT('/api/log?since=' + logLastSeq, {cache:'no-store'}, 4000);
    if(!r.ok) return;
    const d = await r.json();
    if(d.lines && d.lines.length > 0){
      appendLogLines(d.lines);
    }
  } catch(e){
  } finally{
    logInFlight = false;
  }
}
// 로그 탭이 활성화되어 있을 때만 폴링 (성능 보호)
let logTimer = null;
function startLogPolling(){
  if(logTimer) return;
  logTimer = setInterval(pollLog, 1000);
  pollLog();   // 즉시 1회
}
function stopLogPolling(){
  if(logTimer){ clearInterval(logTimer); logTimer = null; }
}

// 탭 전환 hook - 로그 탭 활성화 시 폴링 시작, 설정/기기 탭 진입 시 데이터 로드
const origShowTab = showTab;
showTab = function(name){
  origShowTab.apply(this, arguments);
  if(name === 'logs') startLogPolling();
  else stopLogPolling();
  if(name === 'settings') loadSettings();
  if(name === 'devices') loadDevices();
};

// ===== WiFi 스캔 =====
function rssiBars(rssi){
  if(rssi >= -55) return {bars:'●●●●', cls:'strong'};
  if(rssi >= -65) return {bars:'●●●○', cls:'strong'};
  if(rssi >= -75) return {bars:'●●○○', cls:'medium'};
  return {bars:'●○○○', cls:'weak'};
}
async function scanWifi(){
  const btn = document.getElementById('scanBtn');
  const list = document.getElementById('wifiScanList');
  btn.disabled = true;
  btn.textContent = '⏳ 스캔 중... (5초)';
  list.innerHTML = '<div class="wifi-empty"><span class="spinner"></span>주변 네트워크 검색 중...</div>';

  try{
    const r = await fetch('/api/wifi-scan', {cache:'no-store'});
    const d = await r.json();
    const cur = d.current || '';
    const nets = d.networks || [];

    if(nets.length === 0){
      list.innerHTML = '<div class="wifi-empty">검색된 네트워크가 없습니다.<br>다시 스캔해보세요.</div>';
      btn.disabled = false;
      btn.textContent = '🔍 다시 스캔';
      return;
    }

    // 현재 SSID는 맨 위로 정렬
    nets.sort((a, b) => {
      if(a.ssid === cur) return -1;
      if(b.ssid === cur) return 1;
      return b.rssi - a.rssi;   // RSSI 강한 순
    });

    list.innerHTML = '';
    for(const n of nets){
      const div = document.createElement('div');
      div.className = 'wifi-item' + (n.ssid === cur ? ' current' : '');
      const r = rssiBars(n.rssi);
      div.innerHTML =
        '<span class="wifi-bars ' + r.cls + '">' + r.bars + '</span>' +
        '<span class="wifi-name">' +
          escapeHtml(n.ssid) +
          (n.ssid === cur ? '<span class="current-mark">현재</span>' : '') +
        '</span>' +
        '<span class="wifi-lock">' + (n.secure ? '🔒' : '') + '</span>';
      div.onclick = () => selectWifi(n.ssid, div);
      list.appendChild(div);
    }
  } catch(e){
    list.innerHTML = '<div class="wifi-empty">⚠️ 스캔 실패</div>';
  }
  btn.disabled = false;
  btn.textContent = '🔍 다시 스캔';
}

function selectWifi(ssid, el){
  document.getElementById('newSsid').value = ssid;
  // 시각적 피드백
  document.querySelectorAll('.wifi-item').forEach(i => i.classList.remove('selected'));
  el.classList.add('selected');
  document.getElementById('newPass').focus();
}

function escapeHtml(s){
  return s.replace(/&/g, '&amp;')
          .replace(/</g, '&lt;')
          .replace(/>/g, '&gt;')
          .replace(/"/g, '&quot;')
          .replace(/'/g, '&#039;');
}

// ===== 기기 탭 =====
async function loadDevices(){
  // 펌웨어 정보는 status에서 가져옴
  try{
    const r = await fetch('/api/status', {cache:'no-store'});
    const d = await r.json();
    document.getElementById('devFw').textContent = d.sys.fw + ' (' + d.sys.build + ')';
  } catch(e){}

  // Setup Code - 466-37-726 형태로 포맷
  try{
    const rc = await fetch('/api/config', {cache:'no-store'});
    const dc = await rc.json();
    const el = document.getElementById('devSetupCode');
    if(el && dc.setup_code){
      const s = String(dc.setup_code);
      const fmt = s.length === 8
        ? s.slice(0,3) + '-' + s.slice(3,5) + '-' + s.slice(5)
        : s;
      const isDefault = (s === '46637726');
      el.innerHTML = fmt + (isDefault
        ? ' <span class="tag warn-tag">기본값</span>'
        : ' <span class="tag ok-tag">변경됨</span>');
    }
  } catch(e){}

  // 페어링된 컨트롤러
  const list = document.getElementById('ctrlList');
  list.innerHTML = '<div class="placeholder small">로드 중...</div>';

  try{
    const r = await fetch('/api/devices', {cache:'no-store'});
    const d = await r.json();

    if(d.count === 0){
      list.innerHTML = '<div class="placeholder small">아직 페어링된 컨트롤러가 없습니다.<br>홈 앱에서 액세서리를 추가하세요.</div>';
      document.getElementById('ctrlNote').textContent = '미페어링 상태';
      return;
    }

    list.innerHTML = '';
    for(const c of d.controllers){
      const div = document.createElement('div');
      div.className = 'ctrl-item';
      const adminTag = c.admin
        ? '<span class="tag ok-tag">admin</span>'
        : '<span class="tag warn-tag">guest</span>';
      div.innerHTML =
        '<div class="ctrl-icon">📱</div>' +
        '<div class="ctrl-info">' +
          '<div class="name">컨트롤러 #' + (c.slot + 1) + '</div>' +
          '<div class="meta">' + c.id + '... · ' + (c.admin ? 'admin' : 'guest') + '</div>' +
        '</div>' +
        adminTag;
      list.appendChild(div);
    }
    document.getElementById('ctrlNote').textContent =
      '총 ' + d.count + '개 컨트롤러 페어링됨. ID는 처음 8자만 표시(전체 36자).';
  } catch(e){
    list.innerHTML = '<div class="placeholder small">⚠️ 로딩 실패</div>';
  }
}

// ===== 설정 탭 =====
async function loadSettings(){
  try{
    const r = await fetch('/api/config', {cache:'no-store'});
    if(!r.ok) return;
    const d = await r.json();

    // WiFi
    document.getElementById('setSsid').textContent = d.wifi_ssid || '-';

    // 방해물 감지 토글 + 센서값
    const obstChk = document.getElementById('obstEnabledChk');
    if (obstChk && d.obst_enabled !== undefined) obstChk.checked = !!d.obst_enabled;
    const obstRaw = document.getElementById('obstRaw');
    if (obstRaw && d.obst_raw_low !== undefined)
      obstRaw.textContent = d.obst_raw_low ? 'LOW (감지)' : 'HIGH (없음)';

    // 시간대 드롭다운 초기화
    const gs = document.getElementById('gmtSelect');
    if (gs && d.gmt_off_sec !== undefined) {
      gs.value = String(d.gmt_off_sec);
      const gv = document.getElementById('gmtVal');
      if (gv) {
        const off = d.gmt_off_sec;
        const sign = off < 0 ? '-' : '+';
        const a = Math.abs(off);
        const hh = Math.floor(a / 3600);
        const mm = Math.floor((a % 3600) / 60);
        gv.textContent = 'UTC' + sign +
          String(hh).padStart(2,'0') + ':' + String(mm).padStart(2,'0');
      }
    }

    // 슬라이더 - LED
    const ls = document.getElementById('ledSlider');
    ls.value = d.led_bright;
    document.getElementById('ledVal').textContent = d.led_bright + ' / 255';

    // WiFi 안정화 드롭다운
    if (d.tx_power !== undefined) {
      const tp = document.getElementById('cfg_txpwr');
      if (tp) tp.value = String(d.tx_power);
    }
    if (d.ap_channel !== undefined) {
      const ac = document.getElementById('cfg_apch');
      if (ac) ac.value = String(d.ap_channel);
    }

    // 로그 레벨 칩 활성화 - 펌웨어
    document.querySelectorAll('#logLvlChips .chip-btn').forEach(c => {
      c.classList.toggle('active', parseInt(c.dataset.lvl) === d.log_level);
    });
    // HomeSpan 로그 칩 활성화
    document.querySelectorAll('#hsLogLvlChips .chip-btn').forEach(c => {
      c.classList.toggle('active', parseInt(c.dataset.hslvl) === d.hs_log_level);
    });

    // 감지 상태 표시
    const thrTag = document.getElementById('thrTag');
    if(thrTag){
      if(d.sensor_online){ thrTag.className = 'tag-inline ok';   thrTag.textContent = '센서 온라인'; }
      else               { thrTag.className = 'tag-inline warn'; thrTag.textContent = '단선?'; }
    }
    const setT = (id, v) => { const e = document.getElementById(id); if(e) e.textContent = v; };
    setT('thrTt', d.zone_state || '-');

    // 메일 설정 복원
    const me = document.getElementById('mailEn');
    if(me) me.checked = !!d.mail_enabled;
    const mf = document.getElementById('mailFrom');
    if(mf) mf.value = d.mail_from || '';
    const mt = document.getElementById('mailTo');
    if(mt) mt.value = d.mail_to || '';
    const mps = document.getElementById('mailPassStatus');
    if(mps) mps.textContent = d.mail_pass_set ? '✓ 저장됨' : '미설정';

    // 알림 이벤트 마스크 복원
    if(d.mail_evt_mask !== undefined){
      document.querySelectorAll('#evtToggles input[data-bit]').forEach(cb => {
        cb.checked = (d.mail_evt_mask & (1 << parseInt(cb.dataset.bit))) !== 0;
      });
    }
  }catch(e){
    console.error('loadSettings failed', e);
  }
}

// 메일 앱 비밀번호 변경 (별도 버튼 - 빈값 자동저장 방지)
//
// [Gmail 앱 비밀번호 처리]
//   Google이 발급하는 앱 비밀번호는 표시 형식 'xxxx xxxx xxxx xxxx' (4자×4묶음
//   사이 공백 = 공백 포함 19자). 사용자가 화면에서 그대로 복사하면 공백이
//   섞인 채로 입력됨. 실제 SMTP 인증에는 공백 제외 16자만 사용해야 하므로
//   입력 단계에서 자동 정제한다.
//
// [사용자 확인 다이얼로그]
//   - 공백이 감지된 경우: 정제 후 길이를 명시하여 사용자에게 확인 요청
//   - 공백이 없는 경우: 단순 변경 확인만
//   둘 다 confirm()으로 사용자 명시적 동의를 받음 (실수로 빈값 저장 방지).
async function saveMailPass(){
  let v = document.getElementById('mailPass').value;
  if(v.length === 0){
    alert('새 비밀번호를 입력하세요');
    return;
  }
  // Gmail 앱 비밀번호는 16자. 표시 형식의 공백 자동 제거
  const cleaned = v.replace(/\s+/g, '');
  if(cleaned !== v){
    if(!confirm(
      '입력값에서 공백을 제거하여 저장합니다.\n' +
      '저장 길이: ' + cleaned.length + '자\n' +
      '(Gmail 앱 비밀번호는 보통 16자)\n\n계속하시겠습니까?'
    )){
      return;
    }
    v = cleaned;
    document.getElementById('mailPass').value = cleaned;
  } else {
    if(!confirm('앱 비밀번호를 변경하시겠습니까?')) return;
  }
  await saveConfig('mail_pass', v);
  document.getElementById('mailPass').value = '';
  document.getElementById('mailPassStatus').textContent = '✓ 저장됨 (변경 시에만 새로 입력)';
}

// 이벤트 마스크 업데이트 - 8개 체크박스를 1바이트로
function updateEvtMask(){
  let mask = 0;
  document.querySelectorAll('#evtToggles input[data-bit]').forEach(cb => {
    if(cb.checked) mask |= (1 << parseInt(cb.dataset.bit));
  });
  saveConfig('mail_evt_mask', mask);
}

// 테스트 메일
async function testMail(){
  const btn = document.getElementById('mailTestBtn');
  const s = document.getElementById('mailTestStatus');
  btn.disabled = true;
  s.className = 'status-line show';
  s.textContent = '⏳ 메일 발송 큐에 적재 중...';
  try{
    const r = await fetch('/api/mail-test', {method:'POST'});
    const d = await r.json();
    if(d.ok){
      s.className = 'status-line show';
      s.textContent = '✓ 큐 적재 완료. 5~10초 후 수신함 확인';
    } else {
      s.className = 'status-line show err';
      // 영어 에러 메시지 → 한국어 안내
      let msg = d.error || '실패';
      if(msg === 'missing from'){
        msg = '발신자 메일이 저장되어 있지 않습니다. "발신자 메일" 칸에 Gmail 주소를 입력하세요 (입력 후 칸 밖을 터치하면 자동 저장).';
      } else if(msg === 'missing pass'){
        msg = '앱 비밀번호가 저장되어 있지 않습니다. 새 비밀번호를 입력하고 "비밀번호 변경" 버튼을 누르세요.';
      } else if(msg === 'missing both' || msg === 'missing credentials'){
        msg = '발신자 메일과 비밀번호가 모두 비어 있습니다. 발신자 메일을 입력하고, 앱 비밀번호도 입력 후 "비밀번호 변경"을 누르세요.';
      } else if(msg === 'mail disabled'){
        msg = '메일 알림이 비활성화 상태입니다. 위 토글을 켜세요.';
      } else if(msg === 'queue full or rate limited'){
        msg = '메일 큐가 가득 찼거나 잠시 대기 중입니다.';
      }
      s.textContent = '✗ ' + msg;
    }
  } catch(e){
    s.className = 'status-line show err';
    s.textContent = '✗ 통신 실패';
  }
  btn.disabled = false;
  // 에러는 좀 더 오래 보이게 - 사용자가 읽을 시간 필요
  setTimeout(() => { s.className = 'status-line'; }, 8000);
}

async function saveConfig(key, value){
  const fd = new FormData();
  fd.append('key', key);
  fd.append('value', value);
  try{
    const r = await fetch('/api/config', {method:'POST', body:fd});
    const d = await r.json();
    if(!d.ok){
      alert('저장 실패: ' + (d.error || '오류'));
      loadSettings();   // 실패 시 현재값 다시 로드
      return false;
    }
    return true;
  } catch(e){
    alert('통신 실패');
    return false;
  }
}

// 시간대 저장 — 성공 시 인라인 메시지 표시 (팝업/토스트 없이, 캡티브포털 안전)
async function saveGmtOffset(value){
  const msg = document.getElementById('gmtMsg');
  const ok = await saveConfig('gmt_off_sec', value);
  if(ok){
    // 라벨 갱신
    const gv = document.getElementById('gmtVal');
    if(gv){
      const off = parseInt(value);
      const sign = off < 0 ? '-' : '+';
      const a = Math.abs(off);
      const hh = Math.floor(a/3600), mm = Math.floor((a%3600)/60);
      gv.textContent = 'UTC'+sign+String(hh).padStart(2,'0')+':'+String(mm).padStart(2,'0');
    }
    if(msg){
      msg.style.visibility = 'visible';
      clearTimeout(msg._t);
      msg._t = setTimeout(()=>{ msg.style.visibility='hidden'; }, 2500);
    }
  }
}

function setLogLevel(lvl){
  saveConfig('log_level', lvl).then(() => {
    document.querySelectorAll('#logLvlChips .chip-btn').forEach(c => {
      c.classList.toggle('active', parseInt(c.dataset.lvl) === lvl);
    });
  });
}

function setHsLogLevel(lvl){
  saveConfig('hs_log_level', lvl).then(() => {
    document.querySelectorAll('#hsLogLvlChips .chip-btn').forEach(c => {
      c.classList.toggle('active', parseInt(c.dataset.hslvl) === lvl);
    });
  });
}

async function saveWifi(){
  const ssid = document.getElementById('newSsid').value.trim();
  const pass = document.getElementById('newPass').value;
  if(!ssid){ alert('SSID를 입력하세요'); return; }
  if(!confirm('WiFi 설정을 변경하고 재부팅하시겠습니까?\n새 WiFi에 연결되지 않으면 90초 후 자동으로 캡티브 포털로 진입합니다.')) return;

  const fd = new FormData();
  fd.append('ssid', ssid);
  fd.append('pass', pass);
  try{
    const r = await fetch('/api/wifi', {method:'POST', body:fd});
    const d = await r.json();
    if(d.ok){
      document.body.innerHTML = '<div style="text-align:center;padding:60px;color:var(--accent);font-family:-apple-system,sans-serif">재부팅 중...<br><br>새 WiFi 연결 후 다시 접속하세요.</div>';
    } else {
      alert('실패: ' + (d.error || ''));
    }
  } catch(e){
    // 재부팅으로 인한 연결 끊김 = 정상
    document.body.innerHTML = '<div style="text-align:center;padding:60px;color:var(--accent)">재부팅 중...</div>';
  }
}

async function doReset(scope, confirmMsg){
  if(!confirm(confirmMsg)) return;
  const fd = new FormData();
  fd.append('scope', scope);
  try{
    const r = await fetch('/api/reset', {method:'POST', body:fd});
    document.body.innerHTML = '<div style="text-align:center;padding:60px;color:var(--accent);font-family:-apple-system,sans-serif">' +
      (scope === 'reboot' ? '재부팅 중...' :
       scope === 'hap' ? 'HomeKit 페어링 해제 중...' :
       scope === 'wifi' ? 'WiFi 초기화 중... 곧 캡티브 포털로 진입합니다.' :
       '공장 초기화 중...') +
      '</div>';
  } catch(e){
    // 재부팅으로 인한 연결 끊김 = 정상
    document.body.innerHTML = '<div style="text-align:center;padding:60px;color:var(--accent)">처리 중...</div>';
  }
}

// ===== CLI =====
const cliHistory = [];
let cliHistoryIdx = -1;

async function runCli(){
  const inp = document.getElementById('cliInput');
  const cmd = inp.value.trim();
  if(!cmd) return;

  // 히스토리 추가 (중복 제거)
  if(cliHistory.length === 0 || cliHistory[cliHistory.length-1] !== cmd){
    cliHistory.push(cmd);
    if(cliHistory.length > 50) cliHistory.shift();
  }
  cliHistoryIdx = -1;

  // 로그 영역에 입력 표시
  logLines.push({s: 0, t: Date.now(), m: '> ' + cmd});
  renderLog();

  inp.value = '';
  inp.disabled = true;

  try{
    const fd = new FormData();
    fd.append('cmd', cmd);
    const r = await fetch('/api/cli', {method:'POST', body:fd});
    const d = await r.json();
    if(d.output){
      // 출력을 줄 단위로 로그뷰에 추가
      const lines = d.output.split(/\r?\n/);
      for(const ln of lines){
        if(ln.length === 0) continue;
        logLines.push({s: 0, t: Date.now(), m: '  ' + ln});
      }
    }
    if(!d.ok){
      logLines.push({s: 0, t: Date.now(), m: '  [ERR] exit code ' + d.code});
    }
    renderLog();
  } catch(e){
    logLines.push({s: 0, t: Date.now(), m: '  [ERR] CLI 통신 실패'});
    renderLog();
  }

  inp.disabled = false;
  inp.focus();
}

function quickCli(cmd){
  document.getElementById('cliInput').value = cmd;
  runCli();
}

function handleCliKey(e){
  if(e.key === 'Enter'){
    e.preventDefault();
    runCli();
    return;
  }
  if(e.key === 'ArrowUp'){
    e.preventDefault();
    if(cliHistory.length === 0) return;
    if(cliHistoryIdx === -1) cliHistoryIdx = cliHistory.length - 1;
    else if(cliHistoryIdx > 0) cliHistoryIdx--;
    e.target.value = cliHistory[cliHistoryIdx] || '';
    return;
  }
  if(e.key === 'ArrowDown'){
    e.preventDefault();
    if(cliHistoryIdx === -1) return;
    cliHistoryIdx++;
    if(cliHistoryIdx >= cliHistory.length){
      cliHistoryIdx = -1;
      e.target.value = '';
    } else {
      e.target.value = cliHistory[cliHistoryIdx];
    }
    return;
  }
  if(e.key === 'Tab'){
    // 자동완성 - CLI 명령 prefix 매칭
    e.preventDefault();
    const prefix = e.target.value.trim();
    if(!prefix) return;
    const candidates = ['help','status','door','open','close','stop','vent','test',
      'set','get','log','reboot','factory','hap','wifi','wdt','time','mail',
      'top','net'].filter(c => c.startsWith(prefix));
    if(candidates.length === 1){
      e.target.value = candidates[0] + ' ';
    } else if(candidates.length > 1){
      logLines.push({s: 0, t: Date.now(), m: '  후보: ' + candidates.join(', ')});
      renderLog();
    }
  }
}
</script>
</body>
</html>
)rawliteral";

// =====================================================================
// JSON 빌더 헬퍼 - 간단한 인라인 작성
// =====================================================================
static void writeJsonString(Print& p, const char* s) {
  p.print('"');
  for (size_t i = 0; s && s[i]; i++) {
    char c = s[i];
    if (c == '"' || c == '\\') p.print('\\');
    p.print(c);
  }
  p.print('"');
}

// =====================================================================
// 라우트: /
// =====================================================================
//
// [큰 페이지는 청크 전송해야 한다]
//   SPA_HTML은 50KB가 넘는다. send_P()는 전체를 한 번에 밀어넣으려 하는데,
//   ESP32 WebServer의 내부 TCP 송신 버퍼 한계와 WiFi 혼잡이 겹치면
//   응답이 중간에서 잘린다. 브라우저는 잘린 HTML을 그대로 렌더링하므로
//   레이아웃은 보이지만 <script>가 미완성이라 JS 전체가 파싱 실패한다.
//   → 탭 전환도, 다크모드 토글도, 상태 폴링도 전부 죽고 값이 '−'로 남는다.
//
//   setContentLength(CONTENT_LENGTH_UNKNOWN) + sendContent_P() 로
//   chunked transfer encoding을 쓰면 조각 단위로 안전하게 전송된다.
//   1KB씩 끊어 보내고 각 청크 사이에 yield()로 TCP 스택에 처리 시간을 준다.
// 모든 핸들러 진입점에서 호출 — 현재 클라이언트 소켓의 Nagle 알고리즘을 끈다.
//
//   WebServer 는 헤더와 본문을 별도 write() 로 보낸다. Nagle 이 켜져 있으면
//   두 번째 작은 write 가 첫 번째의 ACK 를 기다리며 대기하고, 상대의 지연 ACK
//   (보통 200ms) 와 맞물려 매 응답마다 고정 지연이 붙는다. 청크 전송처럼
//   작은 write 가 수십 번 반복되면 이 지연이 그대로 누적된다.
static inline void webPrep() {
  s_http.client().setNoDelay(true);
}

static void handleRoot() {
  webPrep();
  const size_t total = strlen_P(SPA_HTML);
  // 1KB 씩 58회 → 4KB 씩 15회. write 횟수를 1/4 로 줄인다.
  // 왕복마다 지연이 붙는 링크에서는 write 횟수가 곧 지연 총량이다.
  const size_t CHUNK = 4096;

  s_http.setContentLength(CONTENT_LENGTH_UNKNOWN);
  s_http.send(200, "text/html; charset=utf-8", "");

  char buf[CHUNK + 1];
  for (size_t off = 0; off < total; off += CHUNK) {
    size_t n = (total - off > CHUNK) ? CHUNK : (total - off);
    memcpy_P(buf, SPA_HTML + off, n);
    buf[n] = '\0';
    s_http.sendContent(buf);     // buf는 null-terminated
    yield();                     // TCP 송신 스택에 양보
  }
  s_http.sendContent("");        // 청크 종료 마커
  LOGD("WEB", "Root page sent: %u bytes", (unsigned)total);
}

// =====================================================================
// 라우트: /api/status
// =====================================================================
static void handleApiStatus() {
  webPrep();
  // HomeSpan 페어링 컨트롤러 수는 controllerListBegin/End 공식 API로 정확히 카운트.
  // (이 함수 후반부의 hap 섹션에서 처리)

  String body;
  body.reserve(800);

  // 1. 도어 상태 (door)
  {
    body += "{\"door\":{";
    body += "\"state\":\"";
    body += DoorSense::stateName(DoorSense::state());
    body += "\",\"moving\":";
    body += DoorSense::isMoving() ? "true" : "false";
    body += ",\"top\":";  body += String(DoorSense::topSensor());
    body += ",\"mid\":";  body += String(DoorSense::midSensor());
    body += ",\"bot\":";  body += String(DoorSense::botSensor());
    body += ",\"fwd\":";  body += String(DoorSense::fwdMotor());
    body += ",\"rvs\":";  body += String(DoorSense::rvsMotor());
    body += ",\"transitions\":";
    body += String(DoorSense::transitions());
    body += ",\"open_pct\":";
    body += String(DoorSense::openPercent());   // 0/33/66/100 (수은센서 LOW 개수 기반)
    body += ",\"obst_enabled\":"; body += settings.obstEnabled() ? "true" : "false";
    body += ",\"obst_raw_low\":"; body += (DoorSense::obstRaw() == LOW) ? "true" : "false";
    body += ",\"obstruction\":";
    body += (settings.obstEnabled() && DoorSense::obstRaw() == LOW) ? "true" : "false";
  }
  body += "},";

  // 2. 시스템
  body += "\"sys\":{";
  body += "\"fw\":\"" FW_VERSION "\",";
  body += "\"build\":\"" FW_BUILD_DATE "\",";
  body += "\"uptime_sec\":";
  body += String(millis() / 1000);
  body += ",\"heap\":";
  body += String(ESP.getFreeHeap());
  body += ",\"min_heap\":";
  body += String(ESP.getMinFreeHeap());
  // 소켓 사용량 — 웹이 죽는 원인을 웹 화면에서 바로 확인할 수 있게
  body += ",\"sock_used\":"; body += String(WebConsole::socketsUsed());
  body += ",\"sock_max\":";  body += String(WebConsole::socketsMax());
  body += ",\"loop_hz\":";   body += String(Perf::loopHz());
  body += ",\"loop_max_ms\":"; body += String(Perf::loopMaxGapUs() / 1000.0f, 1);
  body += ",\"last_boot_reason\":\"";
  body += Watchdog::reasonName(Watchdog::lastBootReason());
  body += "\",\"boot_count\":";
  body += String(Watchdog::bootCount());

  // NTP 시간 동기화 상태
  body += ",\"ntp_synced\":";
  body += TimeProvider::isSynced() ? "true" : "false";
  body += ",\"now\":\"";
  if (TimeProvider::isSynced()) {
    char ts[24];
    TimeProvider::formatTimestamp(ts, sizeof(ts));
    body += ts;
  }
  body += "\"";
  body += "},";

  // 3. WiFi
  bool wc = (WiFi.status() == WL_CONNECTED);
  body += "\"wifi\":{\"connected\":";
  body += wc ? "true" : "false";
  body += ",\"ssid\":\"";
  body += wc ? WiFi.SSID() : WifiManager::ssid();
  body += "\",\"ip\":\"";
  body += wc ? WiFi.localIP().toString() : "";
  body += "\",\"rssi\":";
  body += wc ? String(WiFi.RSSI()) : "0";
  body += "},";

  // 4. HomeKit - 페어링된 컨트롤러 수
  //    HomeSpan v1.9+ 공식 API: controllerListBegin/End 이터레이터 사용
  uint8_t controllerCount = 0;
  for (auto it = homeSpan.controllerListBegin();
       it != homeSpan.controllerListEnd(); ++it) {
    controllerCount++;
  }

  body += "\"hap\":{\"controllers\":";
  body += String(controllerCount);
  body += "}";

  body += "}";

  s_http.sendHeader("Cache-Control", "no-store");
  s_http.send(200, "application/json", body);
}

// =====================================================================
// 라우트: /api/log?since=N
// =====================================================================
static void handleApiLog() {
  webPrep();
  uint32_t since = 0;
  if (s_http.hasArg("since")) {
    since = (uint32_t)strtoul(s_http.arg("since").c_str(), nullptr, 10);
  }

  // 청크 크기 제한 (메모리 안전)
  const size_t MAX_LINES = 80;

  // RingLog::dumpJson 은 Print& 받음. WebServer 응답을 Print&로 쓰려면
  // 응답 본문을 String으로 빌드하거나, sendContent를 활용해야 함.
  // 간단하게 String으로 빌드 (라인 80개 * 평균 100B = 8KB - 부담 없음)
  class StringPrint : public Print {
  public:
    String s;
    size_t write(uint8_t b) override { s += (char)b; return 1; }
    size_t write(const uint8_t* buf, size_t sz) override {
      for (size_t i = 0; i < sz; i++) s += (char)buf[i];
      return sz;
    }
  };
  StringPrint sp;
  sp.s.reserve(8192);

  RingLog::dumpJson(since, sp, MAX_LINES);

  s_http.sendHeader("Cache-Control", "no-store");
  s_http.send(200, "application/json", sp.s);
}

// =====================================================================
// 라우트: /api/devices
//   페어링된 HomeKit 컨트롤러 목록을 반환.
//   HomeSpan v1.9+ 공식 API: controllerListBegin/End 이터레이터 사용
//
//   응답 예:
//     {
//       "controllers": [
//         {"slot":0, "id":"E3BDBFA1...", "admin":true},
//         ...
//       ],
//       "count": 1,
//       "ok": true
//     }
// =====================================================================
static void handleApiDevices() {
  webPrep();
  String body;
  body.reserve(512);
  body += "{\"controllers\":[";

  uint8_t controllerCount = 0;
  bool first = true;
  for (auto it = homeSpan.controllerListBegin();
       it != homeSpan.controllerListEnd(); ++it) {
    if (!first) body += ",";
    first = false;

    // ID는 36바이트 - 앞 8자만 표시 (사용자 식별용 단축형)
    const uint8_t* id = it->getID();
    char idShort[9];
    for (int i = 0; i < 8; i++) {
      // ID는 hex char 형태로 저장됨 (UUID 36자, hyphen 포함)
      idShort[i] = (char)id[i];
    }
    idShort[8] = '\0';

    body += "{\"slot\":";
    body += String(controllerCount);
    body += ",\"id\":\"";
    body += idShort;
    body += "\",\"admin\":";
    body += it->isAdmin() ? "true" : "false";
    body += "}";

    controllerCount++;
  }

  body += "],\"count\":";
  body += String(controllerCount);
  body += ",\"ok\":true}";

  s_http.sendHeader("Cache-Control", "no-store");
  s_http.send(200, "application/json", body);
}
//   GET  - 현재 설정 JSON
//   POST - 설정 저장 (key=value 단일 또는 다중)
// =====================================================================
static void handleApiConfigGet() {
  webPrep();
  String body;
  body.reserve(640);
  body += "{";
  body += "\"gmt_off_sec\":"; body += String(settings.gmtOffsetSec());
  body += ",\"log_level\":";  body += String((int)settings.logLevel());
  body += ",\"hs_log_level\":"; body += String((int)settings.hsLogLevel());
  body += ",\"led_bright\":"; body += String(settings.ledBrightness());
  body += ",\"tx_power\":";   body += String(settings.txPower());
  body += ",\"ap_channel\":"; body += String(settings.apChannel());
  body += ",\"web_user\":\""; body += settings.webUser(); body += "\"";
  body += ",\"setup_code\":\""; body += settings.setupCode(); body += "\"";
  // web_pass는 절대 노출하지 않음
  body += ",\"wifi_ssid\":\""; body += WifiManager::ssid(); body += "\"";

  // 도어 상태
  body += ",\"door_state\":\""; body += DoorSense::stateName(DoorSense::state()); body += "\"";
  body += ",\"door_moving\":"; body += DoorSense::isMoving() ? "true" : "false";
  body += ",\"obst_enabled\":"; body += settings.obstEnabled() ? "true" : "false";
  body += ",\"obst_raw_low\":"; body += (DoorSense::obstRaw() == LOW) ? "true" : "false";

  // 이메일 알림
  body += ",\"mail_enabled\":";      body += settings.mailEnabled() ? "true" : "false";
  body += ",\"mail_from\":\"";       body += settings.mailFrom(); body += "\"";
  // mail_pass는 절대 노출하지 않음. 설정됐는지 여부만
  body += ",\"mail_pass_set\":";     body += settings.mailPass().length() > 0 ? "true" : "false";
  body += ",\"mail_to\":\"";         body += settings.mailTo(); body += "\"";
  body += ",\"mail_evt_mask\":";     body += String(settings.mailEventMask());

  body += "}";

  s_http.sendHeader("Cache-Control", "no-store");
  s_http.send(200, "application/json", body);
}

// 단일 키 업데이트. body 인자: key, value
static void handleApiConfigPost() {
  webPrep();
  if (!s_http.hasArg("key") || !s_http.hasArg("value")) {
    s_http.send(400, "application/json", "{\"ok\":false,\"error\":\"missing key/value\"}");
    return;
  }
  String key = s_http.arg("key");
  String val = s_http.arg("value");
  bool ok = false;
  String err = "";

  if (key == "gmt_off_sec") {
    ok = settings.setGmtOffsetSec((int32_t)val.toInt());
    if (!ok) err = "out of range (-43200~50400)";
    else TimeProvider::applyTimezone();   // 재부팅 없이 즉시 반영
  } else if (key == "log_level") {
    ok = settings.setLogLevel((uint8_t)val.toInt());
    if (!ok) err = "out of range (0~5)";
  } else if (key == "hs_log_level") {
    uint8_t lv = (uint8_t)val.toInt();
    ok = settings.setHsLogLevel(lv);
    if (!ok) err = "out of range (0~2)";
    else homeSpan.setLogLevel(lv);   // 즉시 반영
  } else if (key == "led_bright") {
    ok = settings.setLedBrightness((uint8_t)val.toInt());
    if (ok) LedManager::setBrightness(settings.ledBrightness());   // 즉시 반영
  } else if (key == "obst_enabled") {
    // 방해물 HomeKit 연동 ON/OFF. 즉시 반영(다음 폴링에서 적용).
    bool on = (val == "true" || val == "1" || val == "on");
    ok = settings.setObstEnabled(on);
    if (ok) LOGI("HKGD", "Obstruction HomeKit link → %s (web)", on ? "ON" : "OFF");
  } else if (key == "tx_power") {
    // Super Mini 안테나 대응. 유효값 스냅 후 즉시 적용(재부팅 불필요).
    ok = settings.setTxPower(val.toInt());
    if (ok && settings.txPower() != 0) {
      WiFi.setTxPower((wifi_power_t)settings.txPower());
      LOGI("WIFI", "TX power → %d (web)", (int)WiFi.getTxPower());
    }
  } else if (key == "ap_channel") {
    ok = settings.setApChannel((uint8_t)val.toInt());
    if (!ok) err = "range 1~13";   // 채널은 재부팅 후 적용
  } else if (key == "web_user") {
    ok = settings.setWebUser(val);
    if (!ok) err = "length 1~32";
  } else if (key == "web_pass") {
    ok = settings.setWebPass(val);
    if (!ok) err = "length 4~64";
    if (ok) {
      // 보안 알림
      String body = "FABLE GarageDoor Web Console 비밀번호가 변경되었습니다.\r\n\r\n";
      // 시각 표시: NTP 동기화됐으면 한국 시간, 아니면 uptime
      if (TimeProvider::isSynced()) {
        char ts[24];
        TimeProvider::formatTimestamp(ts, sizeof(ts));
        body += "변경 시각: ";  body += ts; body += " (KST)\r\n";
      } else {
        body += "변경 시각: uptime ";  body += String(millis() / 1000); body += "초\r\n";
      }
      body += "변경 출처: Web Console (IP: ";
      body += s_http.client().remoteIP().toString();
      body += ")\r\n\r\n";
      body += "본인이 변경한 것이 아니라면 즉시 공장 초기화 후 재설정하세요.\r\n";
      Notifier::send(Notifier::EVT_WEB_PASS_CHG,
                     "[FABLE GarageDoor] Web 비밀번호 변경 알림", body);
    }
  }
  // 이메일 알림
  else if (key == "mail_enabled") {
    bool b = (val == "1" || val == "true");
    ok = settings.setMailEnabled(b);
  } else if (key == "mail_from") {
    if (val.length() > 0 && val.indexOf('@') < 0) {
      err = "invalid email"; ok = false;
    } else {
      ok = settings.setMailFrom(val);
      if (!ok) err = "too long (max 100)";
    }
  } else if (key == "mail_pass") {
    // 빈 문자열은 거부 (의도치 않은 클리어 방지). 명시적으로 클리어하려면 1자 이상 입력 후 다른 방법.
    if (val.length() == 0) {
      err = "empty not allowed"; ok = false;
    } else {
      ok = settings.setMailPass(val);
      if (!ok) err = "too long (max 100)";
    }
  } else if (key == "mail_to") {
    // 비어도 OK (발신자와 동일하게 사용)
    ok = settings.setMailTo(val);
    if (!ok) err = "too long (max 100)";
  } else if (key == "mail_evt_mask") {
    int v = val.toInt();
    if (v < 0 || v > 255) {
      err = "invalid mask"; ok = false;
    } else {
      ok = settings.setMailEventMask((uint8_t)v);
    }
  }
  else {
    s_http.send(400, "application/json", "{\"ok\":false,\"error\":\"unknown key\"}");
    return;
  }

  String body = "{\"ok\":";
  body += ok ? "true" : "false";
  if (!ok) { body += ",\"error\":\""; body += err; body += "\""; }
  body += "}";
  s_http.send(ok ? 200 : 400, "application/json", body);

  // 보안: 민감 키 값은 로그에 평문 노출 금지 (RingLog → Web 로그탭에 표시되므로)
  //
  // [민감 키의 진단 정보 출력]
  //   비밀번호류는 평문을 절대 로그에 남기지 않으면서도, 다음 메타정보를
  //   출력하여 NVS 흐름 검증을 가능하게 한다:
  //     - len     : 입력 단계의 길이 (Gmail 앱 비밀번호 = 16자 고정)
  //     - first/last 문자 : 앞뒤 공백/제어문자 오염 감지
  //     - sum     : 모든 바이트의 단순 합. 동일성 비교용
  //
  //   이 sum은 다음 시점의 sum과 비교하여 NVS 일관성 검증에 활용:
  //     1) 저장 시점 (여기)              ← 사용자 입력
  //     2) 부팅 시 NVS 로드 (mail_notifier.cpp begin)
  //     3) SMTP 발송 직전 (mail_notifier.cpp sendNow)
  //   세 시점의 sum이 모두 같으면 NVS 영속이 정상이라는 강력한 증거.
  if (ok) {
    bool sensitive = (key == "web_pass" || key == "mail_pass");
    if (sensitive) {
      // 진단 - 길이 + 첫끝 + 체크섬만 (평문 금지)
      //   부팅 후 NVS 로드 시점의 sum과 비교해서 일관성 확인 가능
      uint32_t sum = 0;
      for (size_t i = 0; i < val.length(); i++) sum += (uint8_t)val[i];
      LOGI("WEB", "Config updated: %s=*** len=%u first='%c' last='%c' sum=0x%X",
           key.c_str(), (unsigned)val.length(),
           val.length() > 0 ? val[0] : '?',
           val.length() > 0 ? val[val.length() - 1] : '?',
           sum);
    } else {
      LOGI("WEB", "Config updated: %s=%s", key.c_str(), val.c_str());
    }
  }
}

// =====================================================================
// 라우트: /api/wifi
//   POST  ssid + pass → WifiManager에 저장 후 재부팅
// =====================================================================
static void handleApiWifiSave() {
  webPrep();
  if (!s_http.hasArg("ssid")) {
    s_http.send(400, "application/json", "{\"ok\":false,\"error\":\"missing ssid\"}");
    return;
  }
  String ssid = s_http.arg("ssid");
  String pass = s_http.hasArg("pass") ? s_http.arg("pass") : "";

  if (ssid.length() == 0 || ssid.length() > 32) {
    s_http.send(400, "application/json", "{\"ok\":false,\"error\":\"invalid ssid\"}");
    return;
  }
  if (pass.length() > 64) {
    s_http.send(400, "application/json", "{\"ok\":false,\"error\":\"password too long\"}");
    return;
  }

  LOGI("WEB", "WiFi credentials updated via Web Console: ssid='%s'", ssid.c_str());

  s_http.send(200, "application/json", "{\"ok\":true}");
  s_http.client().flush();
  delay(500);

  WifiManager::saveCredentialsAndReboot(ssid, pass);
}

// =====================================================================
// 라우트: /api/reset
//   POST  scope=reboot|hap|factory|wifi
// =====================================================================
//
// Web Console에서 트리거하는 리셋/재부팅 동작. scope에 따라 4가지 흐름.
//
//   reboot  : 단순 재부팅. NVS 변경 없음.
//   hap     : HomeKit controller 페어링만 해제 (HomeSpan U 명령)
//             자격증명/settings는 보존. 페어링 정보만 초기화.
//   wifi    : WiFi 자격증명만 삭제 → 재부팅 시 captive portal 진입
//   factory : 모든 NVS 영역 초기화 (settings + WiFi + HomeKit 페어링)
//
// [응답 후 reboot 흐름]
//   각 분기는 먼저 200 OK 응답을 보내고 client().flush()로 송신 보장한 후
//   재부팅한다. 클라이언트는 응답을 받은 후 자체적으로 재접속 안내 화면
//   표시. delay(500)은 client가 응답을 완전히 수신할 시간 확보용.
//
// [NVS flush 대기]
//   각 분기의 NVS 작업 후 reboot 직전에 충분한 flush 대기를 둔다.
//   부록 H "NVS flush 가이드라인" 참고.
static void handleApiReset() {
  webPrep();
  String scope = s_http.hasArg("scope") ? s_http.arg("scope") : "";

  // -------------------------------------------------------------------
  // reboot : 단순 재부팅
  // -------------------------------------------------------------------
  // NVS 변경 없음. 즉시 응답 후 재부팅. 일반적인 "재시작" 버튼 동작.
  if (scope == "reboot") {
    s_http.send(200, "application/json", "{\"ok\":true,\"action\":\"reboot\"}");
    s_http.client().flush();
    delay(500);
    Watchdog::requestReboot(Watchdog::REASON_USER_REBOOT);
    return;
  }

  // -------------------------------------------------------------------
  // hap : HomeKit controller 페어링 해제 (자격증명 보존)
  // -------------------------------------------------------------------
  // HomeSpan 'U' 명령은 controller(아이폰 등) 페어링 정보만 삭제하고
  // 액세서리 자체 자격증명은 유지한다. 'X' 명령(전체 reset)보다 가벼움.
  // 사용 케이스: 홈 앱에서 액세서리를 잘못 추가했거나 다른 집으로 옮길 때.
  //
  // 알림 메일을 재부팅 전에 큐에 적재 (실제 송신은 백그라운드 task가 수행)
  if (scope == "hap") {
    LOGI("WEB", "HomeKit pairing reset requested");
    // 알림은 재부팅 전에 발송 - 큐에만 적재되므로 즉시 리턴
    Notifier::send(Notifier::EVT_HAP_UNPAIR,
                   "[FABLE GarageDoor] HomeKit 페어링 모두 해제",
                   "Web Console에서 HomeKit 페어링이 모두 해제되었습니다.\r\n"
                   "홈 앱에서 액세서리를 다시 추가하세요.");
    s_http.send(200, "application/json", "{\"ok\":true,\"action\":\"hap_unpair\"}");
    s_http.client().flush();
    delay(500);
    homeSpan.processSerialCommand("U");   // U는 controller만 삭제 (X보다 가벼움)
    delay(1000);                          // HomeSpan NVS flush 대기
    Watchdog::requestReboot(Watchdog::REASON_USER_REBOOT);
    return;
  }

  // -------------------------------------------------------------------
  // wifi : WiFi 자격증명만 삭제 → captive portal 진입
  // -------------------------------------------------------------------
  // settings와 HomeKit 페어링은 보존. 라우터 PW가 바뀌었거나 새 라우터로
  // 옮길 때 사용. 같은 라우터에 다시 연결되면 페어링 그대로 유지되어
  // 사용자 추가 작업 없이 즉시 정상 동작.
  if (scope == "wifi") {
    LOGI("WEB", "WiFi credentials reset requested");
    s_http.send(200, "application/json", "{\"ok\":true,\"action\":\"wifi_reset\"}");
    s_http.client().flush();
    delay(500);
    WifiManager::clearCredentials();
    delay(800);                           // NVS flush 대기 (단일 namespace 2회 remove)
    Watchdog::requestReboot(Watchdog::REASON_USER_REBOOT);
    return;
  }

  // -------------------------------------------------------------------
  // factory : 모든 NVS 영역 초기화 (boot_button 10초+ 누름과 동일)
  // -------------------------------------------------------------------
  // 다음 데이터를 모두 삭제:
  //   - settings    : 시스템 설정, 메일 자격증명, web 비밀번호
  //   - WiFi 자격증명: SSID/PW
  //   - HomeSpan    : HomeKit 페어링 정보 + HomeSpan 자체 NVS 자격증명
  //
  // [NVS flush 단계별 대기]
  //   여러 NVS write를 연속으로 수행한 후 reboot이 들어오므로 각 단계 사이
  //   에도 flush 대기 필요. boot_button.cpp의 factory reset 분기와 동일한
  //   패턴 (3진입점 일관성). 부록 H "NVS flush 가이드라인" 참고.
  if (scope == "factory") {
    LOGI("WEB", "Factory reset requested");
    s_http.send(200, "application/json", "{\"ok\":true,\"action\":\"factory\"}");
    s_http.client().flush();
    delay(500);
    // NVS 작업을 단계별로 수행 - 각 단계 사이에 flush 대기 필요
    settings.resetToDefaults();
    delay(500);
    WifiManager::clearCredentials();
    delay(500);
    homeSpan.processSerialCommand("X");   // 페어링도 모두 삭제 (대규모 NVS)
    delay(1500);                          // HomeSpan NVS 작업 완료 대기
    Watchdog::requestReboot(Watchdog::REASON_FACTORY);
    return;
  }

  s_http.send(400, "application/json",
              "{\"ok\":false,\"error\":\"scope must be reboot|hap|wifi|factory\"}");
}

// =====================================================================
// 라우트: /api/mail-test
//   테스트 메일 발송. 활성화 + 자격증명 있을 때만.
//   발송은 비동기(큐) - 즉시 리턴
// =====================================================================
static void handleApiMailTest() {
  webPrep();
  if (!settings.mailEnabled()) {
    s_http.send(400, "application/json",
                "{\"ok\":false,\"error\":\"mail disabled\"}");
    return;
  }
  // 발신자 메일 / 비밀번호를 각각 판정하여 어느 쪽이 비었는지 구체적으로 안내.
  //   (이전엔 둘을 "missing credentials"로 뭉뚱그려, 화면상 "비밀번호 저장됨"인데도
  //    발신자 메일만 비어 실패하는 상황을 사용자가 파악할 수 없었다.)
  bool noFrom = (settings.mailFrom().length() == 0);
  bool noPass = (settings.mailPass().length() == 0);
  if (noFrom || noPass) {
    const char* err = noFrom && noPass ? "missing both"
                    : noFrom           ? "missing from"
                                       : "missing pass";
    String resp = "{\"ok\":false,\"error\":\"";
    resp += err;
    resp += "\"}";
    s_http.send(400, "application/json", resp);
    return;
  }

  String body = "이것은 FABLE GarageDoor의 테스트 메일입니다.\r\n\r\n";
  if (TimeProvider::isSynced()) {
    char ts[24];
    TimeProvider::formatTimestamp(ts, sizeof(ts));
    body += "발신 시각: ";  body += ts; body += " (KST)\r\n";
  } else {
    body += "발신 시각: uptime ";  body += String(millis() / 1000); body += "초\r\n";
  }
  body += "펌웨어    : " FW_VERSION "\r\n";
  body += "Free Heap : ";
  body += String(ESP.getFreeHeap() / 1024);
  body += " KB\r\n\r\n";
  body += "이 메일을 받으셨다면 SMTP 설정이 정상 동작 중입니다.\r\n";

  bool queued = Notifier::send(Notifier::EVT_TEST,
                                "[FABLE GarageDoor] 테스트 메일", body);

  String resp = "{\"ok\":";
  resp += queued ? "true" : "false";
  if (!queued) resp += ",\"error\":\"queue full or rate limited\"";
  resp += "}";
  s_http.send(queued ? 200 : 503, "application/json", resp);
}

// =====================================================================
// 라우트: /api/wifi-scan
//   주변 WiFi 네트워크를 스캔하여 JSON 배열로 반환.
//   동기 스캔 (5초 정도 블록). 메인 loop 영향 있으나 와치독 임계값(30초) 내.
//
//   응답 예:
//     {
//       "ok": true,
//       "current": "WOO&YOON 5.1",
//       "networks": [
//         {"ssid":"WOO&YOON 5.1","rssi":-69,"secure":true},
//         {"ssid":"iptime","rssi":-78,"secure":false},
//         ...
//       ]
//     }
// =====================================================================
static void handleApiWifiScan() {
  webPrep();
  LOGI("WEB", "WiFi scan requested");

  // 동기 스캔 (block ~5s)
  int n = WiFi.scanNetworks(false /*async*/, false /*show hidden*/);

  String body;
  body.reserve(1024);
  body += "{\"ok\":true,\"current\":\"";
  body += WiFi.SSID();
  body += "\",\"networks\":[";

  if (n > 0) {
    // RSSI 강한 순으로 표시 (scanNetworks 결과는 이미 RSSI 정렬되어 옴)
    for (int i = 0; i < n; i++) {
      if (i > 0) body += ",";
      body += "{\"ssid\":\"";
      // SSID에 따옴표/역슬래시 들어갈 수 있으므로 escape
      String s = WiFi.SSID(i);
      String esc = "";
      for (size_t k = 0; k < s.length(); k++) {
        char c = s[k];
        if (c == '"' || c == '\\') esc += '\\';
        esc += c;
      }
      body += esc;
      body += "\",\"rssi\":";
      body += String(WiFi.RSSI(i));
      body += ",\"secure\":";
      body += (WiFi.encryptionType(i) != WIFI_AUTH_OPEN) ? "true" : "false";
      body += "}";
    }
  }

  body += "]}";

  // 스캔 결과 메모리 해제
  WiFi.scanDelete();

  s_http.sendHeader("Cache-Control", "no-store");
  s_http.send(200, "application/json", body);
}

// 알 수 없는 경로 - 캡티브 감지 등 무시하고 404
static void handleNotFound() {
  webPrep();
  s_http.send(404, "text/plain", "Not Found");
}

// =====================================================================
// 라우트: /api/control
//   POST: action=open|close|stop|test_relay|test_led
// =====================================================================
static void handleApiControl() {
  webPrep();
  String action = s_http.hasArg("action") ? s_http.arg("action") : "";

  if (action == "open") {
    bool acted = DoorControl::driveTo(DoorSense::ST_OPEN);
    String j = "{\"ok\":true,\"action\":\"open\",\"acted\":";
    j += acted ? "true" : "false"; j += "}";
    s_http.send(200, "application/json", j);
    return;
  }
  if (action == "close") {
    bool acted = DoorControl::driveTo(DoorSense::ST_CLOSED);
    String j = "{\"ok\":true,\"action\":\"close\",\"acted\":";
    j += acted ? "true" : "false"; j += "}";
    s_http.send(200, "application/json", j);
    return;
  }
  if (action == "stop") {
    DoorControl::stop();
    s_http.send(200, "application/json", "{\"ok\":true,\"action\":\"stop\"}");
    return;
  }
  if (action == "vent") {
    // 환기 모드: 닫힘 상태에서 1/3 열고 정지. 비동기 실행.
    bool started = DoorControl::startVentMode();
    String j = "{\"ok\":";
    j += started ? "true" : "false";
    j += ",\"action\":\"vent\"";
    if (!started) j += ",\"error\":\"door must be CLOSED and not busy\"";
    j += "}";
    s_http.send(200, "application/json", j);
    return;
  }
  if (action == "test_relay") {
    // ⚠️ 모터 연결 시 실제로 도어가 움직인다. OPEN 펄스 → 1초 → CLOSE 펄스.
    LOGI("WEB", "Relay wiring test (OPEN then CLOSE pulse)");
    DoorControl::driveTo(DoorSense::ST_OPEN);
    delay(1000);
    DoorControl::driveTo(DoorSense::ST_CLOSED);
    s_http.send(200, "application/json", "{\"ok\":true,\"action\":\"test_relay\"}");
    return;
  }
  if (action == "test_led") {
    LOGI("WEB", "Onboard LED test (door state colors)");
    LedManager::setState(LedManager::STATE_DOOR_OPEN);    delay(800);
    LedManager::setState(LedManager::STATE_DOOR_CLOSED);  delay(800);
    LedManager::setState(LedManager::STATE_DOOR_MOVING);  delay(800);
    LedManager::setState(LedManager::STATE_DOOR_STOPPED); delay(800);
    s_http.send(200, "application/json", "{\"ok\":true,\"action\":\"test_led\"}");
    return;
  }

  s_http.send(400, "application/json",
              "{\"ok\":false,\"error\":\"unknown action\"}");
}

// =====================================================================
// 라우트: /api/cli
//   POST body: cmd=<command line>
//   응답: { ok, output: "...", code: 0 }
// =====================================================================
static void handleApiCli() {
  webPrep();
  if (!s_http.hasArg("cmd")) {
    s_http.send(400, "application/json", "{\"ok\":false,\"error\":\"missing cmd\"}");
    return;
  }
  String cmd = s_http.arg("cmd");
  cmd.trim();
  if (cmd.length() == 0) {
    s_http.send(400, "application/json", "{\"ok\":false,\"error\":\"empty cmd\"}");
    return;
  }

  // CLI 출력을 포착할 String 기반 Print
  class StringPrint : public Print {
  public:
    String s;
    size_t write(uint8_t b) override { s += (char)b; return 1; }
    size_t write(const uint8_t* buf, size_t sz) override {
      s.reserve(s.length() + sz);
      for (size_t i = 0; i < sz; i++) s += (char)buf[i];
      return sz;
    }
  };
  StringPrint sp;
  sp.s.reserve(2048);

  int code = Cli::parseAndDispatch(cmd.c_str(), sp);

  // JSON 출력 - output 필드는 raw string이므로 이스케이프 필요
  String json;
  json.reserve(sp.s.length() + 64);
  json += "{\"ok\":";
  json += (code == 0 ? "true" : "false");
  json += ",\"code\":";
  json += String(code);
  json += ",\"output\":\"";
  for (size_t i = 0; i < sp.s.length(); i++) {
    char c = sp.s[i];
    if (c == '"' || c == '\\') json += '\\';
    else if (c == '\n') { json += "\\n"; continue; }
    else if (c == '\r') { json += "\\r"; continue; }
    else if (c == '\t') { json += "\\t"; continue; }
    json += c;
  }
  json += "\"}";

  s_http.send(200, "application/json", json);
}

// =====================================================================
// Public API
// =====================================================================
void WebConsole::begin() {
  s_http.on("/", HTTP_GET, handleRoot);
  s_http.on("/api/status", HTTP_GET, handleApiStatus);
  s_http.on("/api/log", HTTP_GET, handleApiLog);
  s_http.on("/api/control", HTTP_POST, handleApiControl);
  s_http.on("/api/cli", HTTP_POST, handleApiCli);
  s_http.on("/api/config", HTTP_GET, handleApiConfigGet);
  s_http.on("/api/config", HTTP_POST, handleApiConfigPost);
  s_http.on("/api/wifi", HTTP_POST, handleApiWifiSave);
  s_http.on("/api/reset", HTTP_POST, handleApiReset);
  s_http.on("/api/devices", HTTP_GET, handleApiDevices);
  s_http.on("/api/mail-test", HTTP_POST, handleApiMailTest);
  s_http.on("/api/wifi-scan", HTTP_GET, handleApiWifiScan);

  s_http.onNotFound(handleNotFound);
  s_http.begin();

  LOGI("WEB", "Console started on port %u (http://%s:%u/)",
       WEB_PORT,
       WiFi.localIP().toString().c_str(),
       WEB_PORT);
}

// =====================================================================
// poll — 백로그 배수
// =====================================================================
//
// [왜 한 번이 아니라 여러 번 부르는가]
//   WebServer::handleClient() 는 호출 1회당 클라이언트 1개의 상태만 진행시킨다.
//   브라우저는 호스트당 최대 6개 연결을 열고, 나머지는 LWIP accept 백로그에서
//   대기한다. loop() 1회에 handleClient() 를 1번만 부르면 백로그가 줄어드는
//   속도가 쌓이는 속도를 못 따라간다. 몇 번 더 불러 큐를 비워준다.
//
//   전부 비울 때까지 무한히 돌면 안 된다 — 그러면 loop() 가 웹에 점거되어
//   HomeSpan HAP 응답이 밀린다. 상한을 둔다.
#define WEB_DRAIN_MAX  4

void WebConsole::poll() {
  for (uint8_t i = 0; i < WEB_DRAIN_MAX; i++) {
    s_http.handleClient();
  }
}

// =====================================================================
// 소켓 사용량 — "뭔가 먹고 있는 것"의 정체를 눈으로 본다
// =====================================================================
//
// LWIP 소켓은 CONFIG_LWIP_MAX_SOCKETS(기본 10~16) 개로 고정된 공유 자원이다.
// HomeSpan(HAP), mDNS, WebServer, NTP, SMTP 가 전부 여기서 가져다 쓴다.
// 웹만 접속이 안 되는 증상은 대부분 "웹이 고장난 것"이 아니라 "소켓이 없어서
// accept 를 못 하는 것"이다. 그러면 원인을 웹 코드에서 찾아봐야 안 나온다.
//
// fcntl(fd, F_GETFD) 이 -1 이 아니면 그 디스크립터는 열려 있다는 뜻.
// LWIP 소켓은 LWIP_SOCKET_OFFSET 부터 연속 할당되므로 그 구간만 훑으면 된다.
uint8_t WebConsole::socketsUsed() {
  uint8_t used = 0;
  for (int fd = LWIP_SOCKET_OFFSET; fd < LWIP_SOCKET_OFFSET + CONFIG_LWIP_MAX_SOCKETS; fd++) {
    if (fcntl(fd, F_GETFD) != -1) used++;
  }
  return used;
}

uint8_t WebConsole::socketsMax() {
  return (uint8_t)CONFIG_LWIP_MAX_SOCKETS;
}

void WebConsole::printNetStatus(Print& out) {
  const uint8_t used = socketsUsed();
  const uint8_t max  = socketsMax();

  out.println(F("=============== 네트워크 자원 ==============="));
  out.printf("LWIP 소켓   : %u / %u 사용 중\r\n", used, max);
  if (used >= max - 1) {
    out.println(F("  *** 고갈 임박 — 새 TCP 연결이 거부됩니다 ***"));
    out.println(F("      브라우저 탭을 전부 닫고 30초 뒤 다시 확인하세요."));
    out.println(F("      닫아도 줄지 않으면 소켓이 회수되지 않고 새는 중입니다."));
  } else if (used > max / 2) {
    out.println(F("  주의: 절반 이상 점유. 폴링 주기/동시 탭 수를 확인하세요."));
  } else {
    out.println(F("  양호."));
  }
  out.printf("Web 서버    : 포트 %u  (drain %u/loop)\r\n", WEB_PORT, WEB_DRAIN_MAX);
  const int rssi = WiFi.RSSI();
  out.printf("WiFi        : %s  RSSI %d dBm  %s\r\n",
             WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "미연결",
             rssi,
             rssi > -60 ? "(양호)" : rssi > -70 ? "(보통)" : "(약함 — 지연 원인 가능)");
  out.printf("모뎀 슬립   : %s\r\n",
             WiFi.getSleep() ? "ON  *** 응답 지연 원인. WiFi.setSleep(false) 필요 ***"
                             : "OFF (정상)");
  out.printf("free heap   : %u B   최저 %u B\r\n",
             (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap());
  out.println(F("============================================="));
}

uint8_t WebConsole::clientCount() {
  return socketsUsed();
}
