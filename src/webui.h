// webui.h - settings web page, live log, firmware upload, OTA, mDNS (http://nd-display.local) and the
// Wi-Fi setup portal. Everything runs in its own FreeRTOS task on core 0, so the page stays responsive
// while the main loop is busy fetching scores. The main loop picks up changes via takePending().
#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <ArduinoJson.h>
#include "config.h"
#include "logbuf.h"
#include "updater.h"
#include "teams.h"
#include "audio.h"

// Kept from the first (Notre Dame only) version so existing displays, QR codes and notes keep working:
#define DEVICE_HOSTNAME "nd-display"          // http://nd-display.local
#define SETUP_AP_SSID   "ND-Display-Setup"    // the board's own Wi-Fi in setup mode

namespace webui {

struct Status {                         // filled in by main.cpp, shown on the page
  char mode[16] = "-";
  char game[72] = "";
  char ranks[40] = "";
  char error[64] = "";
  time_t updated = 0;
};
static Status status;
static volatile bool celebrateReq = false;   // "Test score effect" button: the main loop plays the LED celebration
static volatile bool otaBusy = false;   // a firmware update is running: main loop must stay out of the way

static WebServer server(80);
static DNSServer dns;
static bool apMode = false, started = false, servicesReady = false;
static Config pending; static volatile bool havePending = false;
static volatile uint32_t rebootAt = 0;
static bool uploadOk = false; static String uploadErr;

// ---------------------------------------------------------------- helpers
static String esc(const char* s) {
  String o;
  for (; *s; s++) switch (*s) {
    case '&': o += "&amp;"; break;  case '<': o += "&lt;"; break;  case '>': o += "&gt;"; break;
    case '"': o += "&quot;"; break; case '\'': o += "&#39;"; break; default: o += *s;
  }
  return o;
}

static bool authed() {
  if (apMode || !cfg.adminPass[0]) return true;          // setup network is already password protected
  if (server.authenticate("admin", cfg.adminPass)) return true;
  server.requestAuthentication(BASIC_AUTH, "NCAA Football Display");
  return false;
}

static void trimCopy(char* dst, size_t n, const String& s) { String t = s; t.trim(); cfgCopy(dst, n, t.c_str()); }

static const char STYLE[] = R"CSS(
*{box-sizing:border-box}body{margin:0;background:#0b0b0b;color:#eee;font:16px/1.4 system-ui,-apple-system,Segoe UI,Roboto,sans-serif}
main{max-width:640px;margin:0 auto;padding:16px}h1{font-size:22px;margin:8px 0 2px}h1 b{color:#c9a227}
h2{font-size:13px;letter-spacing:.08em;text-transform:uppercase;color:#999;margin:0 0 10px}
section{background:#161616;border:1px solid #262626;border-radius:12px;padding:14px;margin:12px 0}
label{display:block;margin:10px 0}label span{display:block;font-size:14px;color:#ccc;margin-bottom:4px}
small{display:block;color:#888;font-size:12px;margin-top:3px}
input,select,button{font:inherit;color:#eee;background:#0f0f0f;border:1px solid #333;border-radius:8px;padding:9px;width:100%}
input[type=range]{padding:0;height:32px}input[type=checkbox]{width:auto}input[type=color]{height:44px;padding:3px}
button,.btn{background:#c9a227;color:#111;border:0;font-weight:700;cursor:pointer;text-decoration:none;display:inline-block;text-align:center}
.btn{padding:9px 14px;border-radius:8px}button.alt,.btn.alt{background:#262626;color:#eee}button.danger{background:#7a1f1f;color:#fff}
.grid{display:grid;grid-template-columns:auto 1fr;gap:4px 14px;font-size:14px}.grid div:nth-child(odd){color:#999}
.row{display:flex;gap:8px;align-items:center}.row>*{width:auto}.row input[type=range]{flex:1}output{min-width:2.5em;text-align:right;color:#c9a227}
.ok{background:#12301a;border:1px solid #1f5a2e;padding:10px;border-radius:8px}.warn{background:#3a2d0b;border:1px solid #6b5316;padding:10px;border-radius:8px}
pre{background:#000;border:1px solid #262626;border-radius:8px;padding:10px;font:12px/1.35 ui-monospace,Consolas,monospace;overflow:auto;white-space:pre-wrap;word-break:break-all;height:70vh}
a{color:#c9a227})CSS";

static String pageHead(const char* title) {
  String p; p.reserve(12000);
  p += "<!doctype html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>";
  p += title; p += "</title><style>"; p += STYLE; p += "</style></head><body><main>";
  return p;
}

// ---------------------------------------------------------------- pages
static void handleRoot() {
  if (!authed()) return;
  String p = pageHead("NCAA Football Display");
  p += "<h1>NCAA Football <b>Display</b></h1>";
  if (server.hasArg("saved")) p += "<div class=ok>Saved.</div>";
  if (apMode) p += "<div class=warn>Setup mode: choose your home Wi-Fi below, then press Save. The display will restart and join it.</div>";
  else if (!strcmp(cfg.adminPass, "notredame")) p += "<div class=warn>The admin password is still the default. Set a new one under Security.</div>";

  p += "<section><h2>Status</h2><div class=grid id=st>Loading...</div></section>";
  p += "<form method=post action=/save>";

  p += "<section><h2>Display</h2><label><span>Screen brightness</span><div class=row><input type=range name=screen min=10 max=255 value=";
  p += cfg.screenBright; p += " oninput=\"this.nextElementSibling.value=this.value;live()\"><output>"; p += cfg.screenBright;
  p += "</output></div><small>Applies immediately while you drag. If you hear a faint whine from the board, try a different value.</small></label></section>";

  p += "<section><h2>Sound</h2><label><span>Volume</span><div class=row><input type=range name=vol min=0 max=100 value="; p += cfg.volume;
  p += " oninput=\"this.nextElementSibling.value=this.value;live()\"><output>"; p += cfg.volume;
  p += "</output></div><small>Applies immediately while you drag.</small></label>"
       "<button type=button id=snd onclick=sndClick() class=";
  p += audio::isPlaying() ? "danger>Stop sound" : "alt>Play sound"; p += "</button></section>";

  p += "<section><h2>Stadium lights</h2><label class=row><input type=checkbox name=ledon value=1 onchange=live()";
  if (cfg.ledOn) p += " checked";
  p += "> <span style='margin:0'>LED strip on</span></label>";
  p += "<label><span>Brightness</span><div class=row><input type=range name=led min=0 max=255 value="; p += cfg.ledBright;
  p += " oninput=\"this.nextElementSibling.value=this.value;live()\"><output>"; p += cfg.ledBright; p += "</output></div>"
       "<small>Keep it modest: a full-white strip draws the most power.</small></label>";
  char hex[8]; snprintf(hex, sizeof hex, "#%02x%02x%02x", cfg.ledR, cfg.ledG, cfg.ledB);
  p += "<label><span>Primary color</span><input type=color name=color value="; p += hex; p += " oninput=live()></label>";
  char hex2[8]; snprintf(hex2, sizeof hex2, "#%02x%02x%02x", cfg.ledR2, cfg.ledG2, cfg.ledB2);
  p += "<label><span>Secondary color</span><input type=color name=color2 value="; p += hex2; p += " oninput=live()></label>"
       "<small>When your team scores, the whole strip flashes primary, then secondary, every second for 10 seconds.</small>"
       "<label><span>LEDs per color block</span><input type=number name=lgroup min=1 max=50 value=";
  p += cfg.ledGroup;
  p += " oninput=live()><small>The strip alternates this many LEDs of the primary color, then this many of the secondary. "
       "1 = every other LED, 3 = the default. Applies immediately.</small></label>"
       "<button type=button class=alt onclick=\"fetch('/celebrate',{method:'POST'})\">Test score effect</button>";
  p += "<label><span>Number of LEDs on the strip</span><input type=number name=lcount min=1 max="; p += LED_MAX;
  p += " value="; p += cfg.ledCount; p += "></label></section>";

  p += "<section><h2>Firmware updates</h2><label class=row><input type=checkbox name=autoupd value=1";
  if (cfg.autoUpdate) p += " checked";
  p += "> <span style='margin:0'>Install new versions automatically</span></label>"
       "<small>Checks for a new version every few hours (never during a live game) and restarts once to install it.</small>"
       "<button type=button class=alt onclick=\"fetch('/updatenow',{method:'POST'});this.textContent='Checking... see Status above';setTimeout(()=>this.textContent='Check for updates now',6000)\">Check for updates now</button></section>";

  p += "<section><h2>Team and rotation</h2><label><span>Team</span><input name=team list=teams autocomplete=off autocapitalize=words value=\"";
  { const char* tn = teamNameFromId(cfg.teamId); p += esc(tn ? tn : cfg.teamId); }
  p += "\"><datalist id=teams>";
  for (int i = 0; i < TEAM_COUNT; i++) { p += "<option value=\""; p += esc(TEAMS[i].name); p += "\">"; }
  p += "</datalist><small>Start typing the name of any FBS team (Notre Dame is the default; try Tennessee, Wake Forest, Georgia...) and pick it from the list. "
       "A team outside the list can be entered as its ESPN id number.</small></label>";
  p += "<label><span>Time zone</span><select name=tz>";
  bool known = false;
  for (int i = 0; i < TZ_COUNT; i++) {
    bool sel = !strcmp(cfg.tz, TZ_OPTIONS[i].posix); known |= sel;
    p += "<option value="; p += i; if (sel) p += " selected"; p += ">"; p += TZ_OPTIONS[i].label; p += "</option>";
  }
  p += "<option value=custom"; if (!known) p += " selected"; p += ">Custom (POSIX string below)</option></select>";
  p += "<input name=tzc style='margin-top:6px' value=\""; p += esc(cfg.tz); p += "\"></label>";
  p += "<label><span>Next game screen (seconds)</span><input type=number name=nexts min=3 max=300 value="; p += cfg.nextSecs; p += "></label>";
  p += "<label><span>Rankings screen (seconds)</span><input type=number name=ranks min=3 max=300 value="; p += cfg.rankSecs; p += "></label>";
  p += "<label><span>News screen (seconds)</span><input type=number name=newss min=3 max=300 value="; p += cfg.newsSecs; p += "></label>";
  p += "<label><span>Broadcast delay (seconds)</span><input type=number name=delay min=0 max=60 value="; p += cfg.delaySecs;
  p += "><small>Live scores, lights and the fight song are held back this long, so they match a TV or streaming broadcast that runs behind. 0 = as soon as ESPN reports it. A change applies from the next update.</small></label></section>";

  p += "<section><h2>Wi-Fi</h2><label><span>Network name</span><input name=ssid id=ssid autocapitalize=off value=\"";
  p += esc(cfg.ssid); p += "\"></label><div class=row><button type=button class=alt onclick=scan()>Scan for networks</button>"
       "<select id=nets onchange=\"document.getElementById('ssid').value=this.value\" style='flex:1'><option>-</option></select></div>"
       "<label><span>Password</span><input type=password name=wpass placeholder='(unchanged)' autocomplete=off>"
       "<small>Changing the network restarts the display.</small></label></section>";

  p += "<section><h2>Security</h2><label><span>Admin password</span><input type=password name=apass placeholder='(unchanged)' autocomplete=off>"
       "<small>User name is <b>admin</b>. Also the password for wireless firmware updates. At least 8 characters is best "
       "(it also protects the setup Wi-Fi). Sent unencrypted on your home network, so do not reuse a password you care about.</small></label></section>";

  p += "<button type=submit>Save</button></form>";

  p += "<section><h2>Maintenance</h2><div class=row><a class='btn alt' href=/log>Live log</a><a class='btn alt' href=/update>Upload firmware</a><a class='btn alt' href=/firmware.bin download=football-display-firmware.bin>Download firmware</a>"
       "<form method=post action=/reboot style='margin:0'><button class=alt>Restart</button></form></div>"
       "<form method=post action=/reset style='margin-top:10px' onsubmit=\"return confirm('Erase all saved settings and restart?')\">"
       "<button class=danger>Factory reset</button><small>Back to the built-in defaults (Wi-Fi from secrets.h).</small></form></section>";

  p += "<script>"
       "const $=s=>document.querySelector(s);"
       "function st(){fetch('/status').then(r=>r.json()).then(j=>{const m={Showing:j.mode,Detail:j.game,Rankings:j.ranks,"
       "'Last update':j.updated<0?'-':j.updated+' s ago',Problem:j.error||'none',Network:j.ssid+' ('+j.rssi+' dBm)',Address:j.ip+' / "
       DEVICE_HOSTNAME ".local',Team:j.team,Uptime:Math.floor(j.uptime/60)+' min','Free memory':Math.round(j.heap/1024)+' KB',Firmware:j.fw,Updates:j.upd};snd(!!j.playing);"
       "$('#st').innerHTML=Object.entries(m).map(([k,v])=>'<div>'+k+'</div><div>'+String(v).replace(/</g,'&lt;')+'</div>').join('')}).catch(()=>{})}"
       "var playing=false;function snd(p){playing=p;const b=$('#snd');b.textContent=p?'Stop sound':'Play sound';b.className=p?'danger':'alt'}"
       "function sndClick(){fetch(playing?'/stop':'/play',{method:'POST'}).then(r=>{if(playing)snd(false);else if(r.status==204)snd(true)})}"
       "snd("+String(audio::isPlaying() ? "true" : "false")+");"
       "st();setInterval(st,5000);"
       "let t;function live(){clearTimeout(t);t=setTimeout(()=>{const f=new FormData(document.forms[0]);"
       "fetch('/live',{method:'POST',body:new URLSearchParams({screen:f.get('screen'),vol:f.get('vol'),led:f.get('led'),ledon:f.get('ledon')?1:0,color:f.get('color'),color2:f.get('color2'),lgroup:f.get('lgroup')})})},150)}"
       "function scan(){const s=$('#nets');s.innerHTML='<option>Scanning...</option>';fetch('/scan').then(r=>r.json()).then(a=>{"
       "s.innerHTML='<option value=\"\">Choose a network...</option>'+a.map(n=>'<option>'+n.replace(/</g,'&lt;')+'</option>').join('')})}"
       "</script></main></body></html>";
  server.send(200, "text/html", p);
}

// "#rrggbb" -> three bytes; leaves them unchanged if the text is not a colour.
static void parseColor(const String& col, uint8_t& r, uint8_t& g, uint8_t& b) {
  if (col.length() == 7 && col[0] == '#') { uint32_t v = strtoul(col.c_str() + 1, nullptr, 16); r = (v >> 16) & 255; g = (v >> 8) & 255; b = v & 255; }
}

static void handleSave() {
  if (!authed()) return;
  Config c = cfg;
  if (server.arg("ssid").length()) trimCopy(c.ssid, sizeof c.ssid, server.arg("ssid"));
  if (server.arg("wpass").length()) cfgCopy(c.wifiPass, sizeof c.wifiPass, server.arg("wpass").c_str());
  {
    String tin = server.arg("team"); tin.trim();
    if (tin.length()) {
      char id[12];
      if (!teamIdFromInput(tin.c_str(), id)) {
        String p = pageHead("Team not found");
        p += "<h1>Team not found</h1><p>I don't know a team called <b>" + esc(tin.c_str()) + "</b>. Nothing was saved.</p>"
             "<p>Pick a name from the list that appears as you type (for example Notre Dame, Tennessee, Wake Forest), "
             "or enter the team's ESPN id number.</p><p><a class='btn alt' href='/'>Back</a></p></main></body></html>";
        server.send(400, "text/html", p);
        return;
      }
      cfgCopy(c.teamId, sizeof c.teamId, id);
    }
  }
  const String tz = server.arg("tz");
  if (tz == "custom") trimCopy(c.tz, sizeof c.tz, server.arg("tzc"));
  else if (tz.length()) { int i = tz.toInt(); if (i >= 0 && i < TZ_COUNT) cfgCopy(c.tz, sizeof c.tz, TZ_OPTIONS[i].posix); }
  c.nextSecs = (uint16_t)constrain(server.arg("nexts").toInt(), 0, 1000);
  c.rankSecs = (uint16_t)constrain(server.arg("ranks").toInt(), 0, 1000);
  c.newsSecs = (uint16_t)constrain(server.arg("newss").toInt(), 0, 1000);
  if (server.hasArg("delay")) c.delaySecs = (uint8_t)constrain(server.arg("delay").toInt(), 0, 60);
  c.screenBright = (uint8_t)constrain(server.arg("screen").toInt(), 0, 255);
  if (server.hasArg("vol")) c.volume = (uint8_t)constrain(server.arg("vol").toInt(), 0, 100);
  c.ledOn = server.hasArg("ledon");
  c.autoUpdate = server.hasArg("autoupd");
  c.ledBright = (uint8_t)constrain(server.arg("led").toInt(), 0, 255);
  parseColor(server.arg("color"), c.ledR, c.ledG, c.ledB);
  parseColor(server.arg("color2"), c.ledR2, c.ledG2, c.ledB2);
  c.ledCount = (uint16_t)constrain(server.arg("lcount").toInt(), 0, 1000);
  if (server.hasArg("lgroup")) c.ledGroup = (uint8_t)constrain(server.arg("lgroup").toInt(), 1, 50);
  const String ap = server.arg("apass");
  if (ap.length() >= 4) cfgCopy(c.adminPass, sizeof c.adminPass, ap.c_str());
  c.sanitize();

  const bool wifiChanged = strcmp(c.ssid, cfg.ssid) || strcmp(c.wifiPass, cfg.wifiPass);
  c.save();
  if (servicesReady && c.adminPass[0]) ArduinoOTA.setPassword(c.adminPass);   // new password also for wireless updates
  pending = c; havePending = true;
  nlogf("[web] settings saved%s\n", wifiChanged ? " (Wi-Fi changed, restarting)" : "");

  if (wifiChanged) {
    String p = pageHead("Restarting");
    p += "<h1>Restarting...</h1><p>The display is restarting to join <b>" + esc(c.ssid) + "</b>. "
         "In about 20 seconds open <a href='http://" DEVICE_HOSTNAME ".local'>http://" DEVICE_HOSTNAME ".local</a> "
         "(or the address shown on the display's screen).</p></main></body></html>";
    server.send(200, "text/html", p);
    rebootAt = millis() + 1500; if (!rebootAt) rebootAt = 1;
  } else {
    server.sendHeader("Location", "/?saved=1"); server.send(303);
  }
}

// Live preview from the sliders: applies brightness/color right away without saving.
static void handleLive() {
  if (!authed()) return;
  Config c = havePending ? pending : cfg;      // build on a save the main loop has not applied yet
  c.screenBright = (uint8_t)constrain(server.arg("screen").toInt(), 10, 255);
  if (server.hasArg("vol")) c.volume = (uint8_t)constrain(server.arg("vol").toInt(), 0, 100);
  c.ledBright = (uint8_t)constrain(server.arg("led").toInt(), 0, 255);
  c.ledOn = server.arg("ledon") == "1";
  parseColor(server.arg("color"), c.ledR, c.ledG, c.ledB);
  parseColor(server.arg("color2"), c.ledR2, c.ledG2, c.ledB2);
  if (server.hasArg("lgroup")) c.ledGroup = (uint8_t)constrain(server.arg("lgroup").toInt(), 1, 50);
  pending = c; havePending = true;
  server.send(204);
}

static void handleStatus() {
  if (!authed()) return;
  JsonDocument d;
  d["mode"] = status.mode; d["game"] = status.game; d["ranks"] = status.ranks; d["error"] = status.error;
  d["updated"] = status.updated ? (long)(time(nullptr) - status.updated) : -1L;
  d["uptime"] = (uint32_t)(millis() / 1000);
  d["heap"] = (uint32_t)ESP.getFreeHeap();
  d["rssi"] = WiFi.RSSI();
  d["ip"] = apMode ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
  d["ssid"] = WiFi.SSID();
  { const char* tn = teamNameFromId(cfg.teamId); d["team"] = tn ? tn : cfg.teamId; }
  d["fw"] = FW_VERSION " (" __DATE__ ")";
  d["upd"] = updater::status;
  d["playing"] = audio::isPlaying();
  String out; serializeJson(d, out);
  server.send(200, "application/json", out);
}

static void handleScan() {
  if (!authed()) return;
  int n = WiFi.scanNetworks();
  JsonDocument d; JsonArray a = d.to<JsonArray>();
  for (int i = 0; i < n; i++) {
    String s = WiFi.SSID(i);
    if (!s.length()) continue;
    bool dup = false; for (JsonVariant v : a) if (s == v.as<const char*>()) dup = true;
    if (!dup) a.add(s);
  }
  WiFi.scanDelete();
  String out; serializeJson(d, out);
  server.send(200, "application/json", out);
}

static void handleLogPage() {
  if (!authed()) return;
  String p = pageHead("NCAA Football Display log");
  p += "<h1>Live <b>log</b></h1><p><a href=/>&larr; Settings</a></p><pre id=l></pre><script>"
       "let pos=0;const l=document.getElementById('l');"
       "async function poll(){try{const r=await fetch('/log.txt?since='+pos);pos=+r.headers.get('X-Next');"
       "const t=await r.text();if(t){const atEnd=l.scrollTop+l.clientHeight>=l.scrollHeight-20;l.textContent=(l.textContent+t).slice(-30000);"
       "if(atEnd)l.scrollTop=l.scrollHeight}}catch(e){}}"
       "poll();setInterval(poll,1500)</script></main></body></html>";
  server.send(200, "text/html", p);
}

static void handleLogText() {
  if (!authed()) return;
  static char buf[nlog::N + 1];                        // only the web task uses this
  uint32_t next = 0;
  uint32_t since = (uint32_t)strtoul(server.arg("since").c_str(), nullptr, 10);
  nlog::read(since, buf, sizeof buf, next);
  server.sendHeader("X-Next", String(next));
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/plain", buf);
}

// ---------------------------------------------------------------- firmware upload from the browser
static void handleUpdatePage() {
  if (!authed()) return;
  String p = pageHead("Upload firmware");
  p += "<h1>Upload <b>firmware</b></h1><p><a href=/>&larr; Settings</a></p><section>"
       "<p>Choose the <code>firmware.bin</code> built by PlatformIO (<code>.pio/build/es3c35p/firmware.bin</code>). "
       "The display restarts when the upload finishes. Do not unplug it meanwhile.</p>"
       "<form id=f><input type=file id=fw accept=.bin required>"
       "<p><button id=go>Upload and install</button></p></form>"
       "<progress id=pr value=0 max=100 style='width:100%;display:none'></progress><p id=msg></p>"
       "<p><small>Want a backup first? <a href=/firmware.bin download=football-display-firmware.bin>Download the firmware running now</a>.</small></p></section>";
  p += R"JS(<script>
const $=s=>document.querySelector(s);
function wait(){let n=0;const t=setInterval(()=>{n++;fetch('/status',{cache:'no-store'}).then(r=>{if(r.ok&&n>5){clearInterval(t);location.href='/'}}).catch(()=>{})},3000)}
$('#f').onsubmit=e=>{e.preventDefault();const file=$('#fw').files[0];if(!file)return;
 const fd=new FormData();fd.append('fw',file,file.name);
 const x=new XMLHttpRequest();x.open('POST','/update');
 $('#go').disabled=true;$('#pr').style.display='block';$('#msg').textContent='Uploading...';
 x.upload.onprogress=ev=>{if(ev.lengthComputable){const p=Math.round(ev.loaded*100/ev.total);$('#pr').value=p;$('#msg').textContent='Uploading... '+p+'%'}};
 x.upload.onload=()=>{$('#pr').removeAttribute('value');$('#msg').textContent='Installing. The display restarts when it is done - do not unplug it.'};
 x.onload=()=>{if(x.status==200){$('#msg').textContent='Installed. Restarting... this page reloads when the display is back (about a minute).';wait()}
  else{$('#msg').textContent='Failed: '+x.responseText;$('#go').disabled=false;$('#pr').style.display='none'}};
 x.onerror=()=>{$('#msg').textContent='Connection lost. If the display restarted, the update probably worked. Waiting for it...';wait()};
 x.send(fd)};
</script></main></body></html>)JS";
  server.send(200, "text/html", p);
}

// Sends the firmware that is running right now as a .bin (a backup; it can be uploaded again with "Upload firmware").
static void handleFirmwareDownload() {
  if (!authed()) return;
  const esp_partition_t* part = esp_ota_get_running_partition();
  const size_t size = ESP.getSketchSize();
  if (!part || !size || size > part->size) { server.send(500, "text/plain", "Cannot read the running firmware"); return; }
  uint8_t* buf = (uint8_t*)malloc(4096);
  if (!buf) { server.send(500, "text/plain", "Out of memory"); return; }
  nlogf("[web] firmware download (%u bytes)\n", (unsigned)size);
  server.sendHeader("Content-Disposition", "attachment; filename=\"football-display-firmware.bin\"");
  server.setContentLength(size);
  server.send(200, "application/octet-stream", "");
  auto& cl = server.client();
  size_t off = 0;
  while (off < size && cl.connected()) {
    const size_t n = size - off < 4096 ? size - off : 4096;
    if (esp_partition_read(part, off, buf, n) != ESP_OK) break;
    cl.write(buf, n);
    off += n;
    delay(1);
  }
  free(buf);
  nlogf("[web] firmware download %s\n", off == size ? "done" : "interrupted");
}

static void handleUpdateDone() {
  if (!authed()) return;
  const bool ok = uploadOk && !Update.hasError();
  server.sendHeader("Connection", "close");
  if (ok) {
    server.send(200, "text/plain", "Update installed. Restarting...");
    rebootAt = millis() + 1000; if (!rebootAt) rebootAt = 1;
  } else {
    server.send(500, "text/plain", String("Update failed: ") + (uploadErr.length() ? uploadErr : String("unknown error")));
    otaBusy = false;
  }
}

static void handleUpdateUpload() {
  HTTPUpload& u = server.upload();
  switch (u.status) {
    case UPLOAD_FILE_START:
      uploadOk = false; uploadErr = "";
      if (!(apMode || !cfg.adminPass[0] || server.authenticate("admin", cfg.adminPass))) { uploadErr = "not authorized"; return; }
      otaBusy = true;
      nlogf("[web] firmware upload: %s\n", u.filename.c_str());
      uploadOk = Update.begin(UPDATE_SIZE_UNKNOWN);
      if (!uploadOk) { uploadErr = Update.errorString(); otaBusy = false; }
      break;
    case UPLOAD_FILE_WRITE:
      if (uploadOk && Update.write(u.buf, u.currentSize) != u.currentSize) { uploadOk = false; uploadErr = Update.errorString(); }
      break;
    case UPLOAD_FILE_END:
      if (uploadOk && !Update.end(true)) { uploadOk = false; uploadErr = Update.errorString(); }
      nlogf("[web] firmware upload %s (%u bytes)\n", uploadOk ? "ok" : "FAILED", (unsigned)u.totalSize);
      break;
    case UPLOAD_FILE_ABORTED:
      if (uploadOk) Update.abort();
      uploadOk = false; uploadErr = "aborted"; otaBusy = false;
      break;
  }
}

static void handlePlay() {
  if (!authed()) return;
  server.send(audio::play() ? 204 : 409);
}
static void handleUpdateNow() {
  if (!authed()) return;
  updater::wantCheck = true;
  server.send(204);
}
static void handleCelebrate() {
  if (!authed()) return;
  celebrateReq = true;
  server.send(204);
}
static void handleStop() {
  if (!authed()) return;
  audio::stop();
  server.send(204);
}
static void handleReboot() {
  if (!authed()) return;
  String p = pageHead("Restarting");
  p += "<h1>Restarting...</h1><p>Back in about 20 seconds. <a href=/>Settings</a></p></main></body></html>";
  server.send(200, "text/html", p);
  rebootAt = millis() + 1000; if (!rebootAt) rebootAt = 1;
}

static void handleReset() {
  if (!authed()) return;
  Config::wipe();
  nlogln("[web] factory reset");
  String p = pageHead("Reset");
  p += "<h1>Settings erased</h1><p>Restarting with the built-in defaults.</p></main></body></html>";
  server.send(200, "text/html", p);
  rebootAt = millis() + 1500; if (!rebootAt) rebootAt = 1;
}

static void handleNotFound() {
  if (apMode) { server.sendHeader("Location", "http://192.168.4.1/"); server.send(302); return; }   // captive portal
  server.send(404, "text/plain", "Not found");
}

// ---------------------------------------------------------------- task + startup
static void task(void*) {
  for (;;) {
    if (apMode) dns.processNextRequest();
    server.handleClient();
    if (servicesReady) ArduinoOTA.handle();
    if (rebootAt && (int32_t)(millis() - rebootAt) >= 0) { nlogln("[web] restarting"); delay(100); ESP.restart(); }
    vTaskDelay(pdMS_TO_TICKS(4));
  }
}

// Starts the HTTP server and its task (safe to call more than once). Works in both station and setup-AP mode.
static void startServer() {
  if (started) return;
  started = true;
  server.on("/", HTTP_GET, handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/live", HTTP_POST, handleLive);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/scan", HTTP_GET, handleScan);
  server.on("/log", HTTP_GET, handleLogPage);
  server.on("/log.txt", HTTP_GET, handleLogText);
  server.on("/update", HTTP_GET, handleUpdatePage);
  server.on("/firmware.bin", HTTP_GET, handleFirmwareDownload);
  server.on("/update", HTTP_POST, handleUpdateDone, handleUpdateUpload);
  server.on("/reboot", HTTP_POST, handleReboot);
  server.on("/play", HTTP_POST, handlePlay);
  server.on("/stop", HTTP_POST, handleStop);
  server.on("/celebrate", HTTP_POST, handleCelebrate);
  server.on("/updatenow", HTTP_POST, handleUpdateNow);
  server.on("/reset", HTTP_POST, handleReset);
  server.onNotFound(handleNotFound);
  server.begin();
  xTaskCreatePinnedToCore(task, "web", 12288, nullptr, 1, nullptr, 0);
}

// Call once the board has joined the home Wi-Fi: wireless (OTA) uploads and the nd-display.local name.
static void startServices() {
  if (servicesReady) return;
  ArduinoOTA.setHostname(DEVICE_HOSTNAME);
  if (cfg.adminPass[0]) ArduinoOTA.setPassword(cfg.adminPass);
  ArduinoOTA.onStart([]() { otaBusy = true; nlogln("[ota] update starting"); });
  ArduinoOTA.onEnd([]() { nlogln("[ota] update finished"); });
  ArduinoOTA.onError([](ota_error_t e) { otaBusy = false; nlogf("[ota] error %u\n", (unsigned)e); });
  ArduinoOTA.begin();                                  // also starts mDNS as DEVICE_HOSTNAME.local
  MDNS.addService("http", "tcp", 80);
  servicesReady = true;
}

static void setAp(bool on) {
  if (on == apMode) return;
  apMode = on;
  if (on) dns.start(53, "*", WiFi.softAPIP()); else dns.stop();
}

// Main loop: returns true (and fills `out`) when the web page changed a setting.
static bool takePending(Config& out) {
  if (!havePending) return false;
  out = pending; havePending = false;
  return true;
}

}  // namespace webui
