// =============================================================================
// web_console.cpp
//   HTTP server on port 8080. 5-tab SPA skeleton + /api/status + /api/log working.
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
// Main SPA HTML (automatic dark/light + manual toggle)
// =====================================================================
// 5-tab SPA - every tab is filled with real data
// the remaining tabs are a "coming soon" placeholder
static const char SPA_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en" data-theme="auto">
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

/* Control tab */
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
/* inside row-buttons, primary and secondary are unified to the same size.
   (cancels out the difference between primary's margin-top and secondary's smaller padding here) */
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

/* Log tab */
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

/* Settings tab */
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

/* Log level chip group */
.chip-group{display:flex; flex-wrap:wrap; gap:6px; margin-top:8px}
.chip-btn{
  padding:8px 14px; border-radius:8px; cursor:pointer;
  background:var(--card2); border:1px solid var(--border);
  color:var(--fg); font-size:13px; transition:.1s;
  font-family:'SF Mono',Menlo,monospace;
}
.chip-btn:hover{border-color:var(--accent); color:var(--accent)}
.chip-btn.active{background:var(--accent); color:#0b1220; border-color:var(--accent); font-weight:600}

/* Reset rows */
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

/* Devices tab */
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

/* Sensing threshold + email notifications */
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

/* Help expander (app password guide etc.) */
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
  word-break:break-all;       /* wrap long URLs on mobile */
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

/* Sub-group label inside a card */
.sub-label{
  display:block; font-size:12px; font-weight:600;
  color:var(--accent); margin-bottom:6px; letter-spacing:.3px;
}

/* Wi-Fi scan list */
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
    <p class="sub">HomeKit garage door controller · position/motor sensors · Web Console</p>
  </div>
  <button class="theme-btn" onclick="toggleTheme()" id="themeBtn">🌓</button>
</div>

<div class="tabs">
  <div class="tab active" onclick="showTab('status')">Status</div>
  <div class="tab" onclick="showTab('devices')">Devices</div>
  <div class="tab" onclick="showTab('control')">Control</div>
  <div class="tab" onclick="showTab('logs')">Log</div>
  <div class="tab" onclick="showTab('settings')">Settings</div>
</div>

<div class="panel active" id="panel-status">
  <div class="refresh-info" id="refreshInfo">refreshes every 1 s</div>

  <div class="card">
    <h2>Door status</h2>
    <div class="row"><span class="k">Current state</span><span class="v" id="ttState">-</span></div>
    <div class="row"><span class="k">Drive</span><span class="v" id="doorDriveState">-</span></div>
    <div class="row"><span class="k">Idle/moving</span><span class="v" id="subMode">-</span></div>
    <div class="row"><span class="k">Position sensors T/M/B</span><span class="v" id="ttMed">-</span></div>
    <div class="row"><span class="k">Motor sensors F/R</span><span class="v" id="ttRaw">-</span></div>
    <div class="row"><span class="k">Obstruction</span><span class="v" id="thrReady">-</span></div>
    <div class="row"><span class="k">State transitions</span><span class="v" id="ttTrans">-</span></div>
  </div>

  <div class="card">
    <h2>System</h2>
    <div class="row"><span class="k">Firmware</span><span class="v" id="fwVer">-</span></div>
    <div class="row"><span class="k">Uptime</span><span class="v" id="uptime">-</span></div>
    <div class="row"><span class="k">Current time</span><span class="v" id="ntpNow">-</span></div>
    <div class="row"><span class="k">Free Heap</span><span class="v" id="heap">-</span></div>
    <div class="row"><span class="k">Min Heap</span><span class="v" id="minHeap">-</span></div>
    <div class="row"><span class="k">Last boot reason</span><span class="v" id="bootReason">-</span></div>
    <div class="row"><span class="k">Boot #</span><span class="v" id="bootCount">-</span></div>
  </div>

  <div class="card">
    <h2>Network</h2>
    <div class="row"><span class="k">WiFi</span><span class="v" id="wifiState">-</span></div>
    <div class="row"><span class="k">SSID</span><span class="v" id="ssid">-</span></div>
    <div class="row"><span class="k">IP</span><span class="v" id="ip">-</span></div>
    <div class="row"><span class="k">RSSI</span><span class="v" id="rssi">-</span></div>
  </div>

  <div class="card">
    <h2>HomeKit</h2>
    <div class="row"><span class="k">Paired</span><span class="v" id="hapPaired">-</span></div>
    <div class="row"><span class="k">Controllers</span><span class="v" id="hapCtrls">-</span></div>
  </div>
</div>

<div class="panel" id="panel-devices">
  <div class="card">
    <h2>Accessory information</h2>
    <div class="row"><span class="k">Device name</span><span class="v" id="devName">GarageDoor</span></div>
    <div class="row"><span class="k">Category</span><span class="v">Switch</span></div>
    <div class="row"><span class="k">Accessory layout</span><span class="v">bridge + 3</span></div>
    <div class="row"><span class="k">Firmware</span><span class="v" id="devFw">-</span></div>
    <div class="row"><span class="k">Setup Code</span><span class="v" id="devSetupCode">-</span></div>
  </div>

  <div class="card">
    <h2>Registered accessories</h2>
    <div class="row"><span class="k">GarageDoor</span><span class="v">garage door opener · open/closed/moving/stopped</span></div>
    <p class="note">Shown in the Home app as a garage door tile. Tapping it opens/closes the door,
       and the real state is tracked with the position and motor sensors. Obstruction detection
       is not used, so the Home app is always told "no obstruction".</p>
  </div>

  <div class="card">
    <h2>Paired controllers</h2>
    <div id="ctrlList" class="ctrl-list">
      <div class="placeholder small">Loading...</div>
    </div>
    <p class="note" id="ctrlNote">Controller = a paired Apple device such as an iPhone, Apple Watch or Apple TV (home hub)</p>
    <button class="warn full" onclick="doReset('hap', 'Remove all pairings?\\nThe accessory will disappear from the Home app.')" style="margin-top:12px">Remove all pairings</button>
  </div>

  <div class="card">
    <h2>Notes</h2>
    <p class="note">
      HomeSpan does not support removing individual controllers.<br>
      To remove a particular user, remove them in Home app → Home Settings → People.<br>
      The Apple system then cleans up that controller's pairing automatically.
    </p>
  </div>
</div>

<div class="panel" id="panel-control">
  <div class="card">
    <h2>Door status</h2>
    <div class="row"><span class="k">Current state</span><span class="v" id="ctrlDoorState">-</span></div>
    <div class="row"><span class="k">Moving</span><span class="v" id="ctrlDoorMoving">-</span></div>
    <div class="row"><span class="k">Position sensors (T/M/B)</span><span class="v" id="ctrlPosSensors">-</span></div>
    <div class="row"><span class="k">Motor sensors (F/R)</span><span class="v" id="ctrlMotSensors">-</span></div>
    <div class="row"><span class="k">Transitions</span><span class="v" id="ctrlTransitions">-</span></div>
  </div>

  <div class="card">
    <h2>Door control</h2>
    <div class="row-buttons">
      <button class="primary" onclick="doorControl('open', this)">Open</button>
      <button class="primary" onclick="doorControl('close', this)">Close</button>
      <button class="secondary" onclick="doorControl('stop', this)">Stop</button>
    </div>
    <div id="ctrlStatus" class="status-line"></div>
    <p class="note">An opposite/repeated command while moving is handled with a stop pulse first.</p>
  </div>

  <div class="card">
    <h2>Vent mode (open 1/3)</h2>
    <div class="row-buttons">
      <button class="secondary" onclick="doorControl('vent', this)">Run vent mode</button>
    </div>
    <div id="ventStatus" class="status-line"></div>
    <p class="note">Runs <b>only when the door is closed</b>. Open → stops automatically when the bottom
       sensor (1/3) detects. If the timing misses, only a log entry is left, without a retry.
       Check the progress in the Log tab.</p>
  </div>

  <div class="card">
    <h2>Hardware test</h2>
    <div class="row-buttons">
      <button class="secondary" onclick="doorControl('test_relay', this)">Relay test</button>
      <button class="secondary" onclick="doorControl('test_led', this)">LED test</button>
    </div>
    <p class="note">⚠️ If a motor is connected, the relay test really moves the door.</p>
  </div>
</div>

<div class="panel" id="panel-logs">
  <div class="card">
    <div class="log-toolbar">
      <label class="toggle"><input type="checkbox" id="logAutoScroll" checked> Auto-scroll</label>
      <label class="toggle"><input type="checkbox" id="logPause"> Pause</label>
      <button class="secondary mini" onclick="clearLogView()">Clear</button>
      <span class="log-info" id="logInfo">seq 0 · 0 lines</span>
    </div>
    <pre class="log-view" id="logView"></pre>
  </div>

  <div class="card">
    <h2>CLI</h2>
    <div class="cli-input">
      <span class="cli-prompt">&gt;</span>
      <input type="text" id="cliInput" placeholder="Enter a command (e.g. status, dist, mon on)"
             autocomplete="off" autocapitalize="off" autocorrect="off"
             onkeydown="handleCliKey(event)">
      <button class="secondary mini" onclick="runCli()">Run</button>
    </div>
    <div class="cli-hint">
      <span>↑↓ previous commands · Tab autocomplete</span>
      <span class="quick-cmds">
        Quick commands:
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
    <div class="row"><span class="k">Current SSID</span><span class="v" id="setSsid">-</span></div>

    <div class="setting-block">
      <button class="secondary" onclick="scanWifi()" id="scanBtn" style="margin-top:10px">
        🔍 Scan nearby Wi-Fi
      </button>
      <div id="wifiScanList" class="wifi-scan-list"></div>

      <label style="margin-top:14px">New SSID</label>
      <input type="text" id="newSsid" placeholder="Network name (or pick one above)" autocomplete="off">
      <label>New password</label>
      <input type="password" id="newPass" placeholder="Password" autocomplete="off">
      <label class="toggle"><input type="checkbox" onchange="document.getElementById('newPass').type=this.checked?'text':'password'"> Show password</label>
      <button class="primary" onclick="saveWifi()">Change and reboot</button>
      <p class="note">After the change it tries to connect to the new Wi-Fi. If that fails, it enters captive portal mode automatically after 90 seconds.</p>
    </div>
  </div>

  <div class="card">
    <h2>Door control</h2>
    <div class="row-buttons">
      <button class="primary" onclick="doorControl('open', this)">Open</button>
      <button class="primary" onclick="doorControl('close', this)">Close</button>
      <button class="secondary" onclick="doorControl('stop', this)">Stop</button>
    </div>
    <p class="note" style="margin-top:10px">Current state: <b id="doorStateLabel">-</b></p>
    <p class="note">The state is tracked with the position sensors (top/mid/bot) and motor sensors (fwd/rvs).
       Obstruction detection (GPIO42) can be turned on and off in the "Obstruction detection" setting below.</p>
  </div>

  <div class="card">
    <h2>Time zone (GMT Offset)</h2>
    <div class="setting-block">
      <label>Time-zone offset <span class="slider-val" id="gmtVal">-</span></label>
      <select id="gmtSelect" onchange="saveGmtOffset(this.value)"
              style="width:100%;padding:10px;border-radius:8px;margin-top:6px;
                     background:var(--card2,#1a2233);color:inherit;
                     border:1px solid var(--line,#2a3550);font-size:15px">
        <option value="-43200">UTC-12:00</option>
        <option value="-36000">UTC-10:00 (Hawaii)</option>
        <option value="-28800">UTC-08:00 (US West)</option>
        <option value="-18000">UTC-05:00 (US East)</option>
        <option value="0">UTC±00:00 (London)</option>
        <option value="3600">UTC+01:00 (Central Europe)</option>
        <option value="19800">UTC+05:30 (India)</option>
        <option value="28800">UTC+08:00 (China · Singapore)</option>
        <option value="32400">UTC+09:00 (Korea · Japan)</option>
        <option value="36000">UTC+10:00 (Australia East)</option>
        <option value="43200">UTC+12:00 (New Zealand)</option>
      </select>
      <p class="note">Applied to the times shown in logs and mails. Takes effect as soon as it is saved (no reboot needed).</p>
      <p class="note" id="gmtMsg" style="color:var(--accent,#4ade80);visibility:hidden">Setting saved.</p>
    </div>
  </div>

  <div class="card">
    <h2>Log level</h2>

    <label class="sub-label">Firmware log (our code's LOGI/LOGE etc.)</label>
    <p class="note">INFO recommended normally. DEBUG or higher when diagnosing a problem.</p>
    <div class="chip-group" id="logLvlChips">
      <span class="chip-btn" onclick="setLogLevel(0)" data-lvl="0">0 · NONE</span>
      <span class="chip-btn" onclick="setLogLevel(1)" data-lvl="1">1 · ERR</span>
      <span class="chip-btn" onclick="setLogLevel(2)" data-lvl="2">2 · INFO</span>
      <span class="chip-btn" onclick="setLogLevel(3)" data-lvl="3">3 · DEBUG</span>
      <span class="chip-btn" onclick="setLogLevel(4)" data-lvl="4">4 · VRB</span>
      <span class="chip-btn" onclick="setLogLevel(5)" data-lvl="5">5 · ALL</span>
    </div>

    <label class="sub-label" style="margin-top:18px">HomeSpan log (library pairing/communication)</label>
    <p class="note">0 recommended normally. Raise it temporarily to 1 or 2 when debugging pairing.<br>Applied at once and kept across reboots.</p>
    <div class="chip-group" id="hsLogLvlChips">
      <span class="chip-btn" onclick="setHsLogLevel(0)" data-hslvl="0">0 · Minimal</span>
      <span class="chip-btn" onclick="setHsLogLevel(1)" data-hslvl="1">1 · Basic</span>
      <span class="chip-btn" onclick="setHsLogLevel(2)" data-hslvl="2">2 · Verbose</span>
    </div>
  </div>

  <div class="card">
    <h2>LED brightness</h2>
    <div class="setting-block">
      <label>Brightness <span class="slider-val" id="ledVal">- / 255</span></label>
      <input type="range" id="ledSlider" min="0" max="255" step="5"
             oninput="document.getElementById('ledVal').textContent = this.value + ' / 255'"
             onchange="saveConfig('led_bright', this.value)">
      <div class="range-marks"><span>Off</span><span>Max</span></div>
      <p class="note">Applied at once. 30~50 recommended at night.</p>
    </div>
  </div>

  <div class="card">
    <h2>Wi-Fi stabilisation (Super Mini)</h2>
    <div class="setting-block">
      <label>TX power</label>
      <select id="cfg_txpwr" onchange="saveConfig('tx_power', this.value)">
        <option value="0">Max (default)</option>
        <option value="78">19.5 dBm</option>
        <option value="60">15 dBm</option>
        <option value="52">13 dBm</option>
        <option value="44">11 dBm (recommended)</option>
        <option value="34">8.5 dBm</option>
        <option value="20">5 dBm</option>
        <option value="8">2 dBm</option>
        <option value="-4">-1 dBm</option>
      </select>
      <p class="note">On the Super Mini, plugging in the sensor socket can kill Wi-Fi through
         antenna reflected power. Lowering the TX power actually makes it stable.
         Start from 11dBm (44) and go lower if that does not work. Applied at once.</p>

      <label style="margin-top:14px">Wi-Fi channel (AP mode)</label>
      <select id="cfg_apch" onchange="saveConfig('ap_channel', this.value)">
        <option value="1">1</option>
        <option value="6">6</option>
        <option value="11">11</option>
      </select>
      <p class="note">Change it when GPIO noise overlaps the channel (1/6/11 recommended).
         It applies only to AP (captive portal) mode and needs a <b>reboot after saving</b>.</p>
    </div>
  </div>

  <div class="card">
    <h2>Door state <span class="tag-inline" id="thrTag">-</span></h2>
    <div class="setting-block">
      <p class="note">
        The door state is tracked with the position sensors (top/mid/bot) and motor sensors (fwd/rvs).
        Run open/close/stop from the "Control" tab.
      </p>
      <div class="row"><span class="k">Current state</span><span class="v" id="thrTt">-</span></div>
      <p class="note" style="margin-top:10px">
        If stopped mid-way (STOPPED) appears often, check the position sensor wiring/chatter.
        This firmware suppresses momentary misjudgements with debounced position sensor reads.
      </p>
    </div>
  </div>

  <div class="card">
    <h2>Obstruction detection (GPIO42)</h2>
    <div class="setting-block">
      <label class="toggle-row">
        <span>HomeKit obstruction link</span>
        <input type="checkbox" id="obstEnabledChk" onchange="saveConfig('obst_enabled', this.checked)">
      </label>
      <div class="row"><span class="k">Sensor value</span><span class="v" id="obstRaw">-</span></div>
      <p class="note">
        Decides whether the obstruction sensor on GPIO42 (LOW=detected) is reflected in Apple Home's
        ObstructionDetected. <b>Off by default</b>; while off the Home app is always told
        "no obstruction". When on, the Home app shows an obstruction while the sensor detects one.
      </p>
    </div>
  </div>

    <div class="setting-block">
      <label class="toggle">
        <input type="checkbox" id="mailEn" onchange="saveConfig('mail_enabled', this.checked ? '1' : '0')"> Use mail notifications
      </label>

      <label>Sender mail</label>
      <input type="email" id="mailFrom" placeholder="me@gmail.com" autocomplete="off"
             onchange="saveConfig('mail_from', this.value)">

      <label>App password <span class="slider-val" id="mailPassStatus" style="font-size:11px">-</span></label>
      <input type="password" id="mailPass" placeholder="Only when entering a new password" autocomplete="off">
      <label class="toggle"><input type="checkbox" onchange="document.getElementById('mailPass').type=this.checked?'text':'password'"> Show password</label>
      <button class="secondary mini" onclick="saveMailPass()" style="margin-top:6px">Change password</button>

      <details class="help-details">
        <summary>📖 How to issue/renew an app password</summary>
        <div class="help-body">
          <p><b>Step 1: Turn on 2-Step Verification (required first)</b><br>
          <a href="https://myaccount.google.com/signinoptions/twosv" target="_blank" rel="noopener">https://myaccount.google.com/signinoptions/twosv</a><br>
          Skip this if it is already on.</p>

          <p><b>Step 2: Open the app password page</b><br>
          <a href="https://myaccount.google.com/apppasswords" target="_blank" rel="noopener">https://myaccount.google.com/apppasswords</a><br>
          (if searching: Google Account → Security → App passwords)</p>

          <p><b>Step 3: Create a new password</b><br>
          App name: <code>GarageDoor</code> (anything you like)<br>
          → a 16-character password is shown (e.g. <code>abcd efgh ijkl mnop</code>)</p>

          <p><b>Step 4: Paste it into the field above</b><br>
          Spaces are removed automatically even if you paste it with them.<br>
          → click the "Change password" button</p>

          <p class="warn-note">⚠️ <b>When does it need renewing?</b></p>
          <ul>
            <li>When you changed your Google account password (revoked automatically)</li>
            <li>When you turned 2-Step Verification off and on again</li>
            <li>When SMTP 535/AUTH errors keep appearing in the Log tab</li>
            <li>When Google revoked it automatically because of suspicious activity</li>
          </ul>

          <p class="warn-note">ℹ️ <b>Not your normal Gmail password ❌ — always an app password ⭕</b><br>
          An app password only has permission to send mail, so the account stays protected even if it leaks.<br>
          If it is lost or stolen, delete the entry on the page above at once.</p>
        </div>
      </details>

      <label>Recipient mail (empty = same as sender)</label>
      <input type="email" id="mailTo" placeholder="alert@example.com" autocomplete="off"
             onchange="saveConfig('mail_to', this.value)">

      <button class="primary" onclick="testMail()" id="mailTestBtn" style="margin-top:14px">📧 Send test mail</button>
      <div id="mailTestStatus" class="status-line"></div>
    </div>

    <h2 style="margin-top:20px">Notification event toggles</h2>
    <p class="note">Mail ON/OFF for each event type</p>
    <div id="evtToggles" class="evt-toggles">
      <label><input type="checkbox" data-bit="0" onchange="updateEvtMask()"> First IP notice</label>
      <label><input type="checkbox" data-bit="1" onchange="updateEvtMask()"> IP change</label>
      <label><input type="checkbox" data-bit="2" onchange="updateEvtMask()"> Abnormal boot</label>
      <label><input type="checkbox" data-bit="3" onchange="updateEvtMask()"> Factory reset</label>
      <label><input type="checkbox" data-bit="4" onchange="updateEvtMask()"> HomeKit unpairing</label>
      <label><input type="checkbox" data-bit="5" onchange="updateEvtMask()"> Approach state change (FAR/NEAR/STOP)</label>
      <label><input type="checkbox" data-bit="6" onchange="updateEvtMask()"> Web password change</label>
      <label><input type="checkbox" data-bit="7" onchange="updateEvtMask()"> Test mail</label>
    </div>
  </div>

  <div class="card">
    <h2>Advanced / Reset</h2>
    <p class="note">Use with care. Every action takes effect at once.</p>

    <div class="reset-row">
      <div>
        <div class="reset-title">Reboot</div>
        <div class="reset-desc">Keeps both settings and pairing</div>
      </div>
      <button class="secondary" onclick="doReset('reboot', 'Reboot now?')">Reboot</button>
    </div>

    <div class="reset-row">
      <div>
        <div class="reset-title">Reset HomeKit pairing</div>
        <div class="reset-desc">Removes every controller pairing. The accessory must be added again in the Home app.</div>
      </div>
      <button class="warn" onclick="doReset('hap', 'Remove all HomeKit pairings?\\nThe accessory will disappear from the Home app.')">Reset pairing</button>
    </div>

    <div class="reset-row">
      <div>
        <div class="reset-title">Reset Wi-Fi credentials</div>
        <div class="reset-desc">Deletes the Wi-Fi settings. Enters the captive portal on the next boot.</div>
      </div>
      <button class="warn" onclick="doReset('wifi', 'Delete the Wi-Fi settings?\\nIt will enter captive portal mode.')">Reset Wi-Fi</button>
    </div>

    <div class="reset-row">
      <div>
        <div class="reset-title">Factory reset</div>
        <div class="reset-desc">Deletes settings + Wi-Fi + pairing. Back to the first-boot state.</div>
      </div>
      <button class="danger" onclick="doReset('factory', 'Factory reset?\\nAll data will be deleted.\\nThis cannot be undone.')">Factory reset</button>
    </div>
  </div>
</div>

<div class="foot">FABLE GarageDoor · Web Console</div>

<script>
// ===== Theme toggle =====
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

// ===== Tab switching =====
function showTab(name){
  document.querySelectorAll('.tab').forEach(t => t.classList.remove('active'));
  document.querySelectorAll('.panel').forEach(p => p.classList.remove('active'));
  event.target.classList.add('active');
  document.getElementById('panel-' + name).classList.add('active');
}

// ===== Status polling =====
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

// turn-off hold presets (seconds). The slider works with the index of this array.
const OFF_HOLD_STEPS = [0, 10, 30, 60, 120, 300, 600, 1200, 1800, 3600];

function fmtDur(sec){
  if(sec <= 0)  return 'immediately';
  if(sec < 60)  return sec + ' s';
  const m = Math.floor(sec / 60), s2 = sec % 60;
  return s2 ? (m + ' min ' + s2 + ' s') : (m + ' min');
}
function offHoldPreview(idx){
  const el = document.getElementById('offHoldVal');
  if(el) el.textContent = fmtDur(OFF_HOLD_STEPS[idx]);
}
// Arbitrary seconds -> nearest preset index
//   When a value not among the presets (e.g. 45 s) is set from the CLI, the nearest one is chosen
//   so the slider does not land somewhere odd. The displayed value uses the real value as is.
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

// ===== Polling safeguards =====
//
// [What originally happened]
//   setInterval(1000) fired a fetch without checking whether the previous request had finished.
//   The ESP32 WebServer handles only one client at a time. Once a response was late, another
//   piled up a second later, and another a second after that. The browser opens up to 6 parallel
//   connections per host, and all those sockets hold on to the ESP32's LWIP sockets.
//   The default number of LWIP sockets is around 10, and HomeSpan (HAP) takes from the same pool.
//   → socket exhaustion → new connections fail entirely → "only the web is unreachable". It also
//     explains why the CLI (serial) and HomeKit were fine.
//
// [Three defences]
//   1) in-flight guard : if the previous request has not finished, this tick is simply skipped
//   2) AbortController : cut the request ourselves if there is no response. No zombie sockets left
//   3) tab visibility  : stop polling in a background tab
let statusInFlight = false;

function fetchT(url, opts, timeoutMs){
  const ac = new AbortController();
  const t  = setTimeout(() => ac.abort(), timeoutMs || 4000);
  const o  = Object.assign({}, opts || {}, {signal: ac.signal});
  return fetch(url, o).finally(() => clearTimeout(t));
}

async function refreshStatus(){
  if(statusInFlight) return;                        // 1) prevent overlap
  if(document.hidden) return;                       // 3) stop when in the background
  statusInFlight = true;
  try{
    const r = await fetchT('/api/status', {cache:'no-store'}, 4000);
    if(!r.ok) throw 0;
    const d = await r.json();

    // door state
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
      doorDriveEl.innerHTML = d.door.moving ? '<span class="dot warn"></span>moving'
                                         : '<span class="dot ok"></span>stopped';
      doorDriveEl.className = 'v';
    }
    setText('subMode', d.door.moving ? 'moving' : 'idle');
    setText('ttMed', 'T' + d.door.top + ' M' + d.door.mid + ' B' + d.door.bot);
    setText('ttRaw', 'F' + d.door.fwd + ' R' + d.door.rvs);
    setText('thrReady', d.door.obst_enabled
      ? (d.door.obst_raw_low ? '⚠️ detected' : 'link ON (none)')
      : 'not used (OFF)');
    setText('ttTrans', d.door.transitions);

    // system
    setText('fwVer', d.sys.fw + ' (' + d.sys.build + ')');
    setText('uptime', fmtUptime(d.sys.uptime_sec));
    setText('ntpNow', d.sys.ntp_synced ? d.sys.now : 'waiting for sync');
    setText('heap', fmtBytes(d.sys.heap));
    setText('minHeap', fmtBytes(d.sys.min_heap));
    setText('bootReason', d.sys.last_boot_reason);
    setText('bootCount', '#' + d.sys.boot_count);

    // network
    if(d.wifi.connected){
      document.getElementById('wifiState').innerHTML = '<span class="dot ok"></span>connected';
      document.getElementById('wifiState').className = 'v ok';
    } else {
      document.getElementById('wifiState').innerHTML = '<span class="dot err"></span>disconnected';
      document.getElementById('wifiState').className = 'v err';
    }
    setText('ssid', d.wifi.ssid || '-');
    setText('ip', d.wifi.ip || '-');
    setText('rssi', d.wifi.rssi + ' dBm', rssiClass(d.wifi.rssi));

    // HomeKit
    const paired = d.hap.controllers > 0;
    document.getElementById('hapPaired').innerHTML =
      '<span class="dot ' + (paired ? 'ok' : 'warn') + '"></span>' +
      (paired ? 'paired' : 'not paired');
    document.getElementById('hapPaired').className = 'v ' + (paired ? 'ok' : 'warn');
    setText('hapCtrls', d.hap.controllers);

    // sync the Control tab + Settings tab threshold display
    updateCtrlPanel(d);
    updateThrPanel(d);

    // it succeeded, so the failure text must be restored.
    //   the old code changed the text only on failure and never restored it, so after one dropout
    //   'communication failed' stayed on the screen forever even after things recovered.
    document.getElementById('refreshInfo').textContent = 'refreshes every 1 s';

  }catch(e){
    document.getElementById('refreshInfo').textContent = '⚠️ communication failed';
  }finally{
    statusInFlight = false;                         // released on success/failure/timeout alike
  }
}
refreshStatus();
// Every 1 s. Overlap is prevented not by lengthening the period but by the statusInFlight guard.
// Even if a response takes over 1 s, the next tick is simply skipped, so requests do not pile up.
setInterval(refreshStatus, 1000);
// When the tab becomes visible again, refresh once at once (latest values without waiting)
document.addEventListener('visibilitychange', () => {
  if(!document.hidden) refreshStatus();
});

// ===== Control tab =====
async function ctrl(action, btn){
  const s = document.getElementById('ctrlStatus');
  s.className = 'status-line show';
  s.textContent = '⏳ ' + action + ': requesting...';
  if(btn) btn.disabled = true;
  try{
    const fd = new FormData();
    fd.append('action', action);
    const r = await fetch('/api/control', {method:'POST', body:fd});
    const d = await r.json();
    if(d.ok){
      s.className = 'status-line show';
      s.textContent = '✓ ' + action + ' done';
    } else {
      s.className = 'status-line show err';
      s.textContent = '✗ ' + (d.error || 'failed');
    }
  } catch(e){
    s.className = 'status-line show err';
    s.textContent = '✗ communication failed';
  }
  if(btn) btn.disabled = false;
  setTimeout(() => { s.className = 'status-line'; }, 3000);
}

// Update the Control tab display (reuses the status polling result)
function updateCtrlPanel(d){
  const set = (id, val) => {
    const e = document.getElementById(id);
    if(e) e.textContent = val;
  };
  if(!d.door) return;
  set('ctrlDoorState',  d.door.state);
  set('ctrlDoorMoving', d.door.moving ? 'yes' : 'no');
  set('ctrlPosSensors', d.door.top + ' / ' + d.door.mid + ' / ' + d.door.bot + '  (LOW=detected)');
  set('ctrlMotSensors', d.door.fwd + ' / ' + d.door.rvs + '  (LOW=running)');
  set('ctrlTransitions', d.door.transitions);
  // label at the top of the Settings tab
  const lbl = document.getElementById('doorStateLabel');
  if(lbl) lbl.textContent = d.door.state;
}

// Door state display in the Settings tab (reuses the status polling result)
function updateThrPanel(d){
  const set = (id, val) => {
    const e = document.getElementById(id);
    if(e) e.textContent = val;
  };
  if(!d.door) return;
  set('thrTt', d.door.state + (d.door.moving ? ' (moving)' : ''));
  const tag = document.getElementById('thrTag');
  if(tag){
    tag.className = 'tag-inline ok';
    tag.textContent = 'obstruction not used';
  }
}

// Door control (open/close/stop/test_relay/test_led)
async function doorControl(action, btn){
  // where to show the status per action (vent mode has its own line)
  const st = document.getElementById(action === 'vent' ? 'ventStatus' : 'ctrlStatus');
  if(btn) btn.disabled = true;
  if(st){ st.className = 'status-line show'; st.textContent = action + ' running...'; }
  try{
    const fd = new URLSearchParams({action:action});
    const r = await fetch('/api/control', {method:'POST', body:fd});
    const d = await r.json();
    if(st){
      st.className = 'status-line show ' + (d.ok ? 'ok' : 'err');
      if(action === 'vent'){
        // vent mode runs in the background → shown as 'started'/'refused'
        st.textContent = d.ok ? 'Vent mode started (check the log for progress)'
                              : ('Start refused: ' + (d.error || 'the door must be closed'));
      } else {
        st.textContent = d.ok ? (action + ' done') : (action + ' failed');
      }
    }
  }catch(e){
    if(st){ st.className = 'status-line show err'; st.textContent = 'communication error'; }
  }finally{
    if(btn) btn.disabled = false;
    setTimeout(() => { if(st) st.className = 'status-line'; }, 4000);
  }
}


// ===== Log polling =====
let logLastSeq = 0;
let logLines = [];
const LOG_MAX_LINES = 500;

function colorClassFor(line){
  // decide the colour from the [LVL] pattern in the line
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
  // memory protection - the client also keeps at most 500 lines
  if(logLines.length > LOG_MAX_LINES){
    logLines = logLines.slice(-LOG_MAX_LINES);
  }
  renderLog();
}
function renderLog(){
  const view = document.getElementById('logView');
  if(!view) return;
  // render as HTML (escaping + colour classes)
  const html = logLines.map(l => {
    const cls = colorClassFor(l.m);
    const esc = l.m.replace(/[&<>]/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;'}[c]));
    return cls ? '<span class="' + cls + '">' + esc + '</span>' : esc;
  }).join('\n');
  view.innerHTML = html;

  document.getElementById('logInfo').textContent = 'seq ' + logLastSeq + ' · ' + logLines.length + ' lines';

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
// Poll only while the Log tab is active (protects performance)
let logTimer = null;
function startLogPolling(){
  if(logTimer) return;
  logTimer = setInterval(pollLog, 1000);
  pollLog();   // once, immediately
}
function stopLogPolling(){
  if(logTimer){ clearInterval(logTimer); logTimer = null; }
}

// Tab-switch hook - start polling when the Log tab is active, load data on entering the Settings/Devices tabs
const origShowTab = showTab;
showTab = function(name){
  origShowTab.apply(this, arguments);
  if(name === 'logs') startLogPolling();
  else stopLogPolling();
  if(name === 'settings') loadSettings();
  if(name === 'devices') loadDevices();
};

// ===== Wi-Fi scan =====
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
  btn.textContent = '⏳ Scanning... (5 s)';
  list.innerHTML = '<div class="wifi-empty"><span class="spinner"></span>Searching for nearby networks...</div>';

  try{
    const r = await fetch('/api/wifi-scan', {cache:'no-store'});
    const d = await r.json();
    const cur = d.current || '';
    const nets = d.networks || [];

    if(nets.length === 0){
      list.innerHTML = '<div class="wifi-empty">No networks found.<br>Try scanning again.</div>';
      btn.disabled = false;
      btn.textContent = '🔍 Scan again';
      return;
    }

    // sort the current SSID to the top
    nets.sort((a, b) => {
      if(a.ssid === cur) return -1;
      if(b.ssid === cur) return 1;
      return b.rssi - a.rssi;   // strongest RSSI first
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
          (n.ssid === cur ? '<span class="current-mark">current</span>' : '') +
        '</span>' +
        '<span class="wifi-lock">' + (n.secure ? '🔒' : '') + '</span>';
      div.onclick = () => selectWifi(n.ssid, div);
      list.appendChild(div);
    }
  } catch(e){
    list.innerHTML = '<div class="wifi-empty">⚠️ Scan failed</div>';
  }
  btn.disabled = false;
  btn.textContent = '🔍 Scan again';
}

function selectWifi(ssid, el){
  document.getElementById('newSsid').value = ssid;
  // visual feedback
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

// ===== Devices tab =====
async function loadDevices(){
  // firmware information comes from status
  try{
    const r = await fetch('/api/status', {cache:'no-store'});
    const d = await r.json();
    document.getElementById('devFw').textContent = d.sys.fw + ' (' + d.sys.build + ')';
  } catch(e){}

  // Setup Code - formatted as 466-37-726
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
        ? ' <span class="tag warn-tag">default</span>'
        : ' <span class="tag ok-tag">changed</span>');
    }
  } catch(e){}

  // paired controllers
  const list = document.getElementById('ctrlList');
  list.innerHTML = '<div class="placeholder small">Loading...</div>';

  try{
    const r = await fetch('/api/devices', {cache:'no-store'});
    const d = await r.json();

    if(d.count === 0){
      list.innerHTML = '<div class="placeholder small">No controllers are paired yet.<br>Add the accessory in the Home app.</div>';
      document.getElementById('ctrlNote').textContent = 'Not paired';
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
          '<div class="name">Controller #' + (c.slot + 1) + '</div>' +
          '<div class="meta">' + c.id + '... · ' + (c.admin ? 'admin' : 'guest') + '</div>' +
        '</div>' +
        adminTag;
      list.appendChild(div);
    }
    document.getElementById('ctrlNote').textContent =
      'Total ' + d.count + ' controller(s) paired. Only the first 8 characters of each ID are shown (36 in full).';
  } catch(e){
    list.innerHTML = '<div class="placeholder small">⚠️ Loading failed</div>';
  }
}

// ===== Settings tab =====
async function loadSettings(){
  try{
    const r = await fetch('/api/config', {cache:'no-store'});
    if(!r.ok) return;
    const d = await r.json();

    // WiFi
    document.getElementById('setSsid').textContent = d.wifi_ssid || '-';

    // obstruction detection toggle + sensor value
    const obstChk = document.getElementById('obstEnabledChk');
    if (obstChk && d.obst_enabled !== undefined) obstChk.checked = !!d.obst_enabled;
    const obstRaw = document.getElementById('obstRaw');
    if (obstRaw && d.obst_raw_low !== undefined)
      obstRaw.textContent = d.obst_raw_low ? 'LOW (detected)' : 'HIGH (none)';

    // initialise the time-zone dropdown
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

    // slider - LED
    const ls = document.getElementById('ledSlider');
    ls.value = d.led_bright;
    document.getElementById('ledVal').textContent = d.led_bright + ' / 255';

    // Wi-Fi stabilisation dropdown
    if (d.tx_power !== undefined) {
      const tp = document.getElementById('cfg_txpwr');
      if (tp) tp.value = String(d.tx_power);
    }
    if (d.ap_channel !== undefined) {
      const ac = document.getElementById('cfg_apch');
      if (ac) ac.value = String(d.ap_channel);
    }

    // activate the log-level chip - firmware
    document.querySelectorAll('#logLvlChips .chip-btn').forEach(c => {
      c.classList.toggle('active', parseInt(c.dataset.lvl) === d.log_level);
    });
    // activate the HomeSpan log chip
    document.querySelectorAll('#hsLogLvlChips .chip-btn').forEach(c => {
      c.classList.toggle('active', parseInt(c.dataset.hslvl) === d.hs_log_level);
    });

    // sensing state display
    const thrTag = document.getElementById('thrTag');
    if(thrTag){
      if(d.sensor_online){ thrTag.className = 'tag-inline ok';   thrTag.textContent = 'sensor online'; }
      else               { thrTag.className = 'tag-inline warn'; thrTag.textContent = 'broken wire?'; }
    }
    const setT = (id, v) => { const e = document.getElementById(id); if(e) e.textContent = v; };
    setT('thrTt', d.zone_state || '-');

    // restore the mail settings
    const me = document.getElementById('mailEn');
    if(me) me.checked = !!d.mail_enabled;
    const mf = document.getElementById('mailFrom');
    if(mf) mf.value = d.mail_from || '';
    const mt = document.getElementById('mailTo');
    if(mt) mt.value = d.mail_to || '';
    const mps = document.getElementById('mailPassStatus');
    if(mps) mps.textContent = d.mail_pass_set ? '✓ saved' : 'not set';

    // restore the notification event mask
    if(d.mail_evt_mask !== undefined){
      document.querySelectorAll('#evtToggles input[data-bit]').forEach(cb => {
        cb.checked = (d.mail_evt_mask & (1 << parseInt(cb.dataset.bit))) !== 0;
      });
    }
  }catch(e){
    console.error('loadSettings failed', e);
  }
}

// Change the mail app password (separate button - prevents auto-saving an empty value)
//
// [Gmail app password handling]
//   The app password Google issues is shown as 'xxxx xxxx xxxx xxxx' (spaces between
//   4 groups of 4 = 19 chars with spaces). If the user copies it straight from the screen
//   it is entered with the spaces. Real SMTP authentication must use only the 16 chars
//   without spaces, so it is cleaned up automatically at input.
//
// [User confirmation dialog]
//   - if spaces are detected: ask the user to confirm, stating the length after clean-up
//   - if there are no spaces: just a plain change confirmation
//   both take the user's explicit consent with confirm() (prevents saving an empty value by mistake).
async function saveMailPass(){
  let v = document.getElementById('mailPass').value;
  if(v.length === 0){
    alert('Enter a new password');
    return;
  }
  // a Gmail app password is 16 chars. Remove the spaces of the display format automatically
  const cleaned = v.replace(/\s+/g, '');
  if(cleaned !== v){
    if(!confirm(
      'Spaces will be removed from the input before saving.\n' +
      'Saved length: ' + cleaned.length + ' chars\n' +
      '(a Gmail app password is usually 16 chars)\n\nContinue?'
    )){
      return;
    }
    v = cleaned;
    document.getElementById('mailPass').value = cleaned;
  } else {
    if(!confirm('Change the app password?')) return;
  }
  await saveConfig('mail_pass', v);
  document.getElementById('mailPass').value = '';
  document.getElementById('mailPassStatus').textContent = '✓ saved (enter a new one only to change it)';
}

// Update the event mask - 8 checkboxes into 1 byte
function updateEvtMask(){
  let mask = 0;
  document.querySelectorAll('#evtToggles input[data-bit]').forEach(cb => {
    if(cb.checked) mask |= (1 << parseInt(cb.dataset.bit));
  });
  saveConfig('mail_evt_mask', mask);
}

// Test mail
async function testMail(){
  const btn = document.getElementById('mailTestBtn');
  const s = document.getElementById('mailTestStatus');
  btn.disabled = true;
  s.className = 'status-line show';
  s.textContent = '⏳ Adding to the mail queue...';
  try{
    const r = await fetch('/api/mail-test', {method:'POST'});
    const d = await r.json();
    if(d.ok){
      s.className = 'status-line show';
      s.textContent = '✓ Queued. Check your inbox in 5~10 seconds';
    } else {
      s.className = 'status-line show err';
      // English error message → friendlier guidance
      let msg = d.error || 'failed';
      if(msg === 'missing from'){
        msg = 'The sender mail is not saved. Enter a Gmail address in the "Sender mail" field (it is saved automatically when you tap outside the field).';
      } else if(msg === 'missing pass'){
        msg = 'The app password is not saved. Enter a new password and press the "Change password" button.';
      } else if(msg === 'missing both' || msg === 'missing credentials'){
        msg = 'Both the sender mail and the password are empty. Enter the sender mail, enter the app password too, then press "Change password".';
      } else if(msg === 'mail disabled'){
        msg = 'Mail notifications are disabled. Turn on the toggle above.';
      } else if(msg === 'queue full or rate limited'){
        msg = 'The mail queue is full or waiting for a moment.';
      }
      s.textContent = '✗ ' + msg;
    }
  } catch(e){
    s.className = 'status-line show err';
    s.textContent = '✗ communication failed';
  }
  btn.disabled = false;
  // keep errors visible a little longer - the user needs time to read them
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
      alert('Save failed: ' + (d.error || 'error'));
      loadSettings();   // on failure, reload the current values
      return false;
    }
    return true;
  } catch(e){
    alert('Communication failed');
    return false;
  }
}

// Save the time zone — on success show an inline message (no popup/toast, safe in the captive portal)
async function saveGmtOffset(value){
  const msg = document.getElementById('gmtMsg');
  const ok = await saveConfig('gmt_off_sec', value);
  if(ok){
    // update the label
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
  if(!ssid){ alert('Enter an SSID'); return; }
  if(!confirm('Change the Wi-Fi settings and reboot?\nIf it cannot connect to the new Wi-Fi, it enters the captive portal automatically after 90 seconds.')) return;

  const fd = new FormData();
  fd.append('ssid', ssid);
  fd.append('pass', pass);
  try{
    const r = await fetch('/api/wifi', {method:'POST', body:fd});
    const d = await r.json();
    if(d.ok){
      document.body.innerHTML = '<div style="text-align:center;padding:60px;color:var(--accent);font-family:-apple-system,sans-serif">Rebooting...<br><br>Reconnect after it joins the new Wi-Fi.</div>';
    } else {
      alert('Failed: ' + (d.error || ''));
    }
  } catch(e){
    // a disconnect caused by the reboot = normal
    document.body.innerHTML = '<div style="text-align:center;padding:60px;color:var(--accent)">Rebooting...</div>';
  }
}

async function doReset(scope, confirmMsg){
  if(!confirm(confirmMsg)) return;
  const fd = new FormData();
  fd.append('scope', scope);
  try{
    const r = await fetch('/api/reset', {method:'POST', body:fd});
    document.body.innerHTML = '<div style="text-align:center;padding:60px;color:var(--accent);font-family:-apple-system,sans-serif">' +
      (scope === 'reboot' ? 'Rebooting...' :
       scope === 'hap' ? 'Removing HomeKit pairings...' :
       scope === 'wifi' ? 'Resetting Wi-Fi... it will enter the captive portal shortly.' :
       'Factory resetting...') +
      '</div>';
  } catch(e){
    // a disconnect caused by the reboot = normal
    document.body.innerHTML = '<div style="text-align:center;padding:60px;color:var(--accent)">Processing...</div>';
  }
}

// ===== CLI =====
const cliHistory = [];
let cliHistoryIdx = -1;

async function runCli(){
  const inp = document.getElementById('cliInput');
  const cmd = inp.value.trim();
  if(!cmd) return;

  // add to history (removing duplicates)
  if(cliHistory.length === 0 || cliHistory[cliHistory.length-1] !== cmd){
    cliHistory.push(cmd);
    if(cliHistory.length > 50) cliHistory.shift();
  }
  cliHistoryIdx = -1;

  // show the input in the log area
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
      // append the output to the log view line by line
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
    logLines.push({s: 0, t: Date.now(), m: '  [ERR] CLI communication failed'});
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
    // autocompletion - CLI command prefix match
    e.preventDefault();
    const prefix = e.target.value.trim();
    if(!prefix) return;
    const candidates = ['help','status','door','open','close','stop','vent','test',
      'set','get','log','reboot','factory','hap','wifi','wdt','time','mail',
      'top','net'].filter(c => c.startsWith(prefix));
    if(candidates.length === 1){
      e.target.value = candidates[0] + ' ';
    } else if(candidates.length > 1){
      logLines.push({s: 0, t: Date.now(), m: '  Candidates: ' + candidates.join(', ')});
      renderLog();
    }
  }
}
</script>
</body>
</html>
)rawliteral";

// =====================================================================
// JSON builder helper - simple inline writing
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
// Route: /
// =====================================================================
//
// [A large page must be sent in chunks]
//   SPA_HTML is over 50KB. send_P() tries to push it all at once, and when the limit of the
//   ESP32 WebServer's internal TCP send buffer coincides with Wi-Fi congestion, the response is
//   cut off part-way. The browser renders the truncated HTML as is, so the layout appears but
//   the <script> is incomplete and the whole JS fails to parse.
//   → tab switching, the dark-mode toggle and status polling all die and the values stay '−'.
//
//   Using chunked transfer encoding with setContentLength(CONTENT_LENGTH_UNKNOWN) + sendContent_P()
//   sends it safely piece by piece.
//   It is sent 1KB at a time with yield() between chunks to give the TCP stack processing time.
// Called at every handler entry point — turns off the Nagle algorithm on the current client socket.
//
//   WebServer sends the header and body with separate write()s. With Nagle on, the second small
//   write waits for the first one's ACK, and together with the peer's delayed ACK (usually 200ms)
//   a fixed delay is added to every response. When small writes repeat dozens of times, as in a
//   chunked transfer, this delay accumulates as is.
static inline void webPrep() {
  s_http.client().setNoDelay(true);
}

static void handleRoot() {
  webPrep();
  const size_t total = strlen_P(SPA_HTML);
  // 58 times 1KB → 15 times 4KB. Cuts the number of writes to 1/4.
  // on a link where every round trip adds delay, the number of writes is the total delay.
  const size_t CHUNK = 4096;

  s_http.setContentLength(CONTENT_LENGTH_UNKNOWN);
  s_http.send(200, "text/html; charset=utf-8", "");

  char buf[CHUNK + 1];
  for (size_t off = 0; off < total; off += CHUNK) {
    size_t n = (total - off > CHUNK) ? CHUNK : (total - off);
    memcpy_P(buf, SPA_HTML + off, n);
    buf[n] = '\0';
    s_http.sendContent(buf);     // buf is null-terminated
    yield();                     // yield to the TCP send stack
  }
  s_http.sendContent("");        // chunk end marker
  LOGD("WEB", "Root page sent: %u bytes", (unsigned)total);
}

// =====================================================================
// Route: /api/status
// =====================================================================
static void handleApiStatus() {
  webPrep();
  // The HomeSpan paired-controller count is counted exactly with the official controllerListBegin/End API.
  // (handled in the hap section later in this function)

  String body;
  body.reserve(800);

  // 1. door state (door)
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
    body += String(DoorSense::openPercent());   // 0/33/66/100 (based on the number of LOW mercury sensors)
    body += ",\"obst_enabled\":"; body += settings.obstEnabled() ? "true" : "false";
    body += ",\"obst_raw_low\":"; body += (DoorSense::obstRaw() == LOW) ? "true" : "false";
    body += ",\"obstruction\":";
    body += (settings.obstEnabled() && DoorSense::obstRaw() == LOW) ? "true" : "false";
  }
  body += "},";

  // 2. system
  body += "\"sys\":{";
  body += "\"fw\":\"" FW_VERSION "\",";
  body += "\"build\":\"" FW_BUILD_DATE "\",";
  body += "\"uptime_sec\":";
  body += String(millis() / 1000);
  body += ",\"heap\":";
  body += String(ESP.getFreeHeap());
  body += ",\"min_heap\":";
  body += String(ESP.getMinFreeHeap());
  // socket usage — so the cause of the web dying can be checked right on the web page
  body += ",\"sock_used\":"; body += String(WebConsole::socketsUsed());
  body += ",\"sock_max\":";  body += String(WebConsole::socketsMax());
  body += ",\"loop_hz\":";   body += String(Perf::loopHz());
  body += ",\"loop_max_ms\":"; body += String(Perf::loopMaxGapUs() / 1000.0f, 1);
  body += ",\"last_boot_reason\":\"";
  body += Watchdog::reasonName(Watchdog::lastBootReason());
  body += "\",\"boot_count\":";
  body += String(Watchdog::bootCount());

  // NTP time sync state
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

  // 4. HomeKit - number of paired controllers
  //    official HomeSpan v1.9+ API: uses the controllerListBegin/End iterators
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
// Route: /api/log?since=N
// =====================================================================
static void handleApiLog() {
  webPrep();
  uint32_t since = 0;
  if (s_http.hasArg("since")) {
    since = (uint32_t)strtoul(s_http.arg("since").c_str(), nullptr, 10);
  }

  // limit the chunk size (memory safety)
  const size_t MAX_LINES = 80;

  // RingLog::dumpJson takes a Print&. To write the WebServer response through a Print&,
  // the response body must be built as a String or sendContent must be used.
  // Simply build it as a String (80 lines * 100B on average = 8KB - no burden)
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
// Route: /api/devices
//   returns the list of paired HomeKit controllers.
//   official HomeSpan v1.9+ API: uses the controllerListBegin/End iterators
//
//   Example response:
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

    // the ID is 36 bytes - show only the first 8 chars (short form for identifying the user)
    const uint8_t* id = it->getID();
    char idShort[9];
    for (int i = 0; i < 8; i++) {
      // the ID is stored as hex chars (UUID, 36 chars including hyphens)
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
//   GET  - current settings JSON
//   POST - save settings (single or multiple key=value)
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
  // web_pass is never exposed
  body += ",\"wifi_ssid\":\""; body += WifiManager::ssid(); body += "\"";

  // door state
  body += ",\"door_state\":\""; body += DoorSense::stateName(DoorSense::state()); body += "\"";
  body += ",\"door_moving\":"; body += DoorSense::isMoving() ? "true" : "false";
  body += ",\"obst_enabled\":"; body += settings.obstEnabled() ? "true" : "false";
  body += ",\"obst_raw_low\":"; body += (DoorSense::obstRaw() == LOW) ? "true" : "false";

  // email notifications
  body += ",\"mail_enabled\":";      body += settings.mailEnabled() ? "true" : "false";
  body += ",\"mail_from\":\"";       body += settings.mailFrom(); body += "\"";
  // mail_pass is never exposed. Only whether it is set
  body += ",\"mail_pass_set\":";     body += settings.mailPass().length() > 0 ? "true" : "false";
  body += ",\"mail_to\":\"";         body += settings.mailTo(); body += "\"";
  body += ",\"mail_evt_mask\":";     body += String(settings.mailEventMask());

  body += "}";

  s_http.sendHeader("Cache-Control", "no-store");
  s_http.send(200, "application/json", body);
}

// Single-key update. body arguments: key, value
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
    else TimeProvider::applyTimezone();   // takes effect at once without a reboot
  } else if (key == "log_level") {
    ok = settings.setLogLevel((uint8_t)val.toInt());
    if (!ok) err = "out of range (0~5)";
  } else if (key == "hs_log_level") {
    uint8_t lv = (uint8_t)val.toInt();
    ok = settings.setHsLogLevel(lv);
    if (!ok) err = "out of range (0~2)";
    else homeSpan.setLogLevel(lv);   // takes effect at once
  } else if (key == "led_bright") {
    ok = settings.setLedBrightness((uint8_t)val.toInt());
    if (ok) LedManager::setBrightness(settings.ledBrightness());   // takes effect at once
  } else if (key == "obst_enabled") {
    // obstruction HomeKit link ON/OFF. Takes effect at once (applied at the next poll).
    bool on = (val == "true" || val == "1" || val == "on");
    ok = settings.setObstEnabled(on);
    if (ok) LOGI("HKGD", "Obstruction HomeKit link → %s (web)", on ? "ON" : "OFF");
  } else if (key == "tx_power") {
    // Super Mini antenna handling. Snap to a valid value, then apply at once (no reboot needed).
    ok = settings.setTxPower(val.toInt());
    if (ok && settings.txPower() != 0) {
      WiFi.setTxPower((wifi_power_t)settings.txPower());
      LOGI("WIFI", "TX power → %d (web)", (int)WiFi.getTxPower());
    }
  } else if (key == "ap_channel") {
    ok = settings.setApChannel((uint8_t)val.toInt());
    if (!ok) err = "range 1~13";   // the channel applies after a reboot
  } else if (key == "web_user") {
    ok = settings.setWebUser(val);
    if (!ok) err = "length 1~32";
  } else if (key == "web_pass") {
    ok = settings.setWebPass(val);
    if (!ok) err = "length 4~64";
    if (ok) {
      // security notice
      String body = "The FABLE GarageDoor Web Console password has been changed.\r\n\r\n";
      // time display: Korea time if NTP is synced, otherwise uptime
      if (TimeProvider::isSynced()) {
        char ts[24];
        TimeProvider::formatTimestamp(ts, sizeof(ts));
        body += "Changed at : ";  body += ts; body += " (KST)\r\n";
      } else {
        body += "Changed at : uptime ";  body += String(millis() / 1000); body += " s\r\n";
      }
      body += "Changed via: Web Console (IP: ";
      body += s_http.client().remoteIP().toString();
      body += ")\r\n\r\n";
      body += "If you did not make this change, factory reset the device at once and set it up again.\r\n";
      Notifier::send(Notifier::EVT_WEB_PASS_CHG,
                     "[FABLE GarageDoor] Web password change notice", body);
    }
  }
  // email notifications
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
    // an empty string is rejected (prevents an unintended clear). To clear it explicitly, enter 1+ chars and use another method.
    if (val.length() == 0) {
      err = "empty not allowed"; ok = false;
    } else {
      ok = settings.setMailPass(val);
      if (!ok) err = "too long (max 100)";
    }
  } else if (key == "mail_to") {
    // empty is OK (used the same as the sender)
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

  // security: sensitive key values must not be exposed in plain text in the log (RingLog → shown in the Web Log tab)
  //
  // [Diagnostic output for sensitive keys]
  //   Passwords never leave plain text in the log, yet the following metadata is
  //   printed so that the NVS flow can be verified:
  //     - len     : length at input (Gmail app password = fixed 16 chars)
  //     - first/last character : detects leading/trailing space/control-character contamination
  //     - sum     : simple sum of all bytes. For identity comparison
  //
  //   This sum is compared with the sums at the following points to verify NVS consistency:
  //     1) at save time (here)              ← user input
  //     2) NVS load at boot (mail_notifier.cpp begin)
  //     3) right before the SMTP send (mail_notifier.cpp sendNow)
  //   If the sums at all three points are the same, it is strong evidence that NVS persistence is fine.
  if (ok) {
    bool sensitive = (key == "web_pass" || key == "mail_pass");
    if (sensitive) {
      // diagnosis - only length + first/last + checksum (no plain text)
      //   consistency can be checked by comparing with the sum when NVS is loaded after boot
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
// Route: /api/wifi
//   POST  ssid + pass → save in WifiManager, then reboot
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
// Route: /api/reset
//   POST  scope=reboot|hap|factory|wifi
// =====================================================================
//
// Reset/reboot actions triggered from the Web Console. Four flows depending on scope.
//
//   reboot  : a plain reboot. No NVS change.
//   hap     : remove only the HomeKit controller pairings (HomeSpan U command)
//             credentials/settings are kept. Only the pairing data is reset.
//   wifi    : delete only the Wi-Fi credentials → enter the captive portal on reboot
//   factory : reset every NVS area (settings + Wi-Fi + HomeKit pairing)
//
// [Reboot flow after the response]
//   Each branch first sends a 200 OK response, ensures it is transmitted with
//   client().flush(), then reboots. After receiving the response the client shows its own
//   reconnect screen. delay(500) gives the client time to receive the response completely.
//
// [NVS flush wait]
//   After each branch's NVS work, leave enough flush time right before the reboot.
//   See Appendix H "NVS flush guidelines".
static void handleApiReset() {
  webPrep();
  String scope = s_http.hasArg("scope") ? s_http.arg("scope") : "";

  // -------------------------------------------------------------------
  // reboot : a plain reboot
  // -------------------------------------------------------------------
  // no NVS change. Respond at once, then reboot. The ordinary "restart" button behaviour.
  if (scope == "reboot") {
    s_http.send(200, "application/json", "{\"ok\":true,\"action\":\"reboot\"}");
    s_http.client().flush();
    delay(500);
    Watchdog::requestReboot(Watchdog::REASON_USER_REBOOT);
    return;
  }

  // -------------------------------------------------------------------
  // hap : remove the HomeKit controller pairings (credentials kept)
  // -------------------------------------------------------------------
  // The HomeSpan 'U' command deletes only the controller (iPhone etc.) pairing data and
  // keeps the accessory's own credentials. Lighter than the 'X' command (full reset).
  // Use case: the accessory was added wrongly in the Home app, or it is moving to another home.
  //
  // queue the notice mail before the reboot (the actual sending is done by the background task)
  if (scope == "hap") {
    LOGI("WEB", "HomeKit pairing reset requested");
    // the notice is sent before the reboot - it is only queued, so it returns at once
    Notifier::send(Notifier::EVT_HAP_UNPAIR,
                   "[FABLE GarageDoor] All HomeKit pairings removed",
                   "All HomeKit pairings were removed from the Web Console.\r\n"
                   "Add the accessory again in the Home app.");
    s_http.send(200, "application/json", "{\"ok\":true,\"action\":\"hap_unpair\"}");
    s_http.client().flush();
    delay(500);
    homeSpan.processSerialCommand("U");   // U deletes only the controllers (lighter than X)
    delay(1000);                          // wait for HomeSpan's NVS flush
    Watchdog::requestReboot(Watchdog::REASON_USER_REBOOT);
    return;
  }

  // -------------------------------------------------------------------
  // wifi : delete only the Wi-Fi credentials → enter the captive portal
  // -------------------------------------------------------------------
  // settings and HomeKit pairing are kept. Use it when the router PW changed or you
  // move to a new router. When it reconnects to the same router the pairing is kept,
  // so it works normally at once with no extra steps for the user.
  if (scope == "wifi") {
    LOGI("WEB", "WiFi credentials reset requested");
    s_http.send(200, "application/json", "{\"ok\":true,\"action\":\"wifi_reset\"}");
    s_http.client().flush();
    delay(500);
    WifiManager::clearCredentials();
    delay(800);                           // NVS flush wait (two removes in one namespace)
    Watchdog::requestReboot(Watchdog::REASON_USER_REBOOT);
    return;
  }

  // -------------------------------------------------------------------
  // factory : reset every NVS area (same as holding boot_button for 10 s+)
  // -------------------------------------------------------------------
  // Deletes all of the following:
  //   - settings    : system settings, mail credentials, web password
  //   - Wi-Fi creds : SSID/PW
  //   - HomeSpan    : HomeKit pairing data + HomeSpan's own NVS credentials
  //
  // [Step-by-step NVS flush waits]
  //   Several NVS writes are performed in a row before the reboot, so a flush wait is
  //   needed between the steps too. The same pattern as the factory reset branch of
  //   boot_button.cpp (consistency across the 3 entry points). See Appendix H "NVS flush guidelines".
  if (scope == "factory") {
    LOGI("WEB", "Factory reset requested");
    s_http.send(200, "application/json", "{\"ok\":true,\"action\":\"factory\"}");
    s_http.client().flush();
    delay(500);
    // perform the NVS operations step by step - a flush wait is needed between steps
    settings.resetToDefaults();
    delay(500);
    WifiManager::clearCredentials();
    delay(500);
    homeSpan.processSerialCommand("X");   // delete all pairings too (large NVS job)
    delay(1500);                          // wait for HomeSpan's NVS work to finish
    Watchdog::requestReboot(Watchdog::REASON_FACTORY);
    return;
  }

  s_http.send(400, "application/json",
              "{\"ok\":false,\"error\":\"scope must be reboot|hap|wifi|factory\"}");
}

// =====================================================================
// Route: /api/mail-test
//   sends a test mail. Only when enabled + credentials present.
//   sending is asynchronous (queue) - returns at once
// =====================================================================
static void handleApiMailTest() {
  webPrep();
  if (!settings.mailEnabled()) {
    s_http.send(400, "application/json",
                "{\"ok\":false,\"error\":\"mail disabled\"}");
    return;
  }
  // Judge the sender mail / password separately and say specifically which one is empty.
  //   (previously both were lumped together as "missing credentials", so the user could not tell
  //    the case where the screen said "password saved" but only the sender mail was empty and it failed.)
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

  String body = "This is a test mail from FABLE GarageDoor.\r\n\r\n";
  if (TimeProvider::isSynced()) {
    char ts[24];
    TimeProvider::formatTimestamp(ts, sizeof(ts));
    body += "Sent at   : ";  body += ts; body += " (KST)\r\n";
  } else {
    body += "Sent at   : uptime ";  body += String(millis() / 1000); body += " s\r\n";
  }
  body += "Firmware  : " FW_VERSION "\r\n";
  body += "Free Heap : ";
  body += String(ESP.getFreeHeap() / 1024);
  body += " KB\r\n\r\n";
  body += "If you received this mail, the SMTP settings are working.\r\n";

  bool queued = Notifier::send(Notifier::EVT_TEST,
                                "[FABLE GarageDoor] Test mail", body);

  String resp = "{\"ok\":";
  resp += queued ? "true" : "false";
  if (!queued) resp += ",\"error\":\"queue full or rate limited\"";
  resp += "}";
  s_http.send(queued ? 200 : 503, "application/json", resp);
}

// =====================================================================
// Route: /api/wifi-scan
//   scans nearby Wi-Fi networks and returns them as a JSON array.
//   synchronous scan (blocks about 5 s). It affects the main loop but stays within the watchdog threshold (30 s).
//
//   Example response:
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

  // synchronous scan (block ~5s)
  int n = WiFi.scanNetworks(false /*async*/, false /*show hidden*/);

  String body;
  body.reserve(1024);
  body += "{\"ok\":true,\"current\":\"";
  body += WiFi.SSID();
  body += "\",\"networks\":[";

  if (n > 0) {
    // shown strongest RSSI first (the scanNetworks results already come sorted by RSSI)
    for (int i = 0; i < n; i++) {
      if (i > 0) body += ",";
      body += "{\"ssid\":\"";
      // the SSID may contain quotes/backslashes, so escape them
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

  // free the scan result memory
  WiFi.scanDelete();

  s_http.sendHeader("Cache-Control", "no-store");
  s_http.send(200, "application/json", body);
}

// Unknown path - ignore captive detection etc. and return 404
static void handleNotFound() {
  webPrep();
  s_http.send(404, "text/plain", "Not Found");
}

// =====================================================================
// Route: /api/control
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
    // vent mode: from closed, open 1/3 and stop. Runs asynchronously.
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
    // ⚠️ with a motor connected the door really moves. OPEN pulse → 1 s → CLOSE pulse.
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
// Route: /api/cli
//   POST body: cmd=<command line>
//   Response: { ok, output: "...", code: 0 }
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

  // String-based Print that captures the CLI output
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

  // JSON output - the output field is a raw string, so it needs escaping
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
// poll — draining the backlog
// =====================================================================
//
// [Why call it several times rather than once]
//   WebServer::handleClient() advances the state of only one client per call.
//   The browser opens up to 6 connections per host, and the rest wait in the LWIP accept backlog.
//   If handleClient() is called only once per loop(), the backlog shrinks more slowly than it
//   grows. Calling it a few more times empties the queue.
//
//   It must not loop forever until everything is empty — then loop() would be taken over by the web
//   and HomeSpan HAP responses would be delayed. There is a cap.
#define WEB_DRAIN_MAX  4

void WebConsole::poll() {
  for (uint8_t i = 0; i < WEB_DRAIN_MAX; i++) {
    s_http.handleClient();
  }
}

// =====================================================================
// Socket usage — see with your own eyes what is "eating something"
// =====================================================================
//
// LWIP sockets are a shared resource fixed at CONFIG_LWIP_MAX_SOCKETS (default 10~16).
// HomeSpan (HAP), mDNS, WebServer, NTP and SMTP all take from it.
// The symptom of only the web being unreachable is mostly not "the web is broken" but "there are no
// sockets, so it cannot accept". Then looking for the cause in the web code finds nothing.
//
// If fcntl(fd, F_GETFD) is not -1, that descriptor is open.
// LWIP sockets are allocated contiguously from LWIP_SOCKET_OFFSET, so only that range needs scanning.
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

  out.println(F("=============== Network resources ==============="));
  out.printf("LWIP sockets: %u / %u in use\r\n", used, max);
  if (used >= max - 1) {
    out.println(F("  *** Nearly exhausted — new TCP connections are refused ***"));
    out.println(F("      Close every browser tab and check again 30 seconds later."));
    out.println(F("      If it does not drop after closing them, sockets are leaking and not being reclaimed."));
  } else if (used > max / 2) {
    out.println(F("  Caution: over half occupied. Check the polling period/number of open tabs."));
  } else {
    out.println(F("  Good."));
  }
  out.printf("Web server  : port %u  (drain %u/loop)\r\n", WEB_PORT, WEB_DRAIN_MAX);
  const int rssi = WiFi.RSSI();
  out.printf("WiFi        : %s  RSSI %d dBm  %s\r\n",
             WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "not connected",
             rssi,
             rssi > -60 ? "(good)" : rssi > -70 ? "(fair)" : "(weak — may cause delays)");
  out.printf("Modem sleep : %s\r\n",
             WiFi.getSleep() ? "ON  *** causes response delays. WiFi.setSleep(false) needed ***"
                             : "OFF (normal)");
  out.printf("free heap   : %u B   lowest %u B\r\n",
             (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap());
  out.println(F("============================================="));
}

uint8_t WebConsole::clientCount() {
  return socketsUsed();
}
