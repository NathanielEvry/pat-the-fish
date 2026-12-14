#include "net.h"
#include "pat.h"
#include <WiFi.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <WebServer.h>
#include <stdarg.h>
#include "secrets.h"

const char* bootInfo();   // from main.cpp

static constexpr const char* HOST = "pat";
static TFT_eSPI* gfx;
static WiFiServer telnet(23);
static WiFiClient term;
static String termLine;
static bool termAuthed = false;
static WebServer http(80);
static bool started = false;
static uint32_t lastTry = 0;

void netlog(const char* fmt, ...) {
  char buf[192];
  va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
  Serial.print(buf);
  if (term && term.connected()) term.print(buf);
}

// ---------- auth (optional) ----------
static bool httpAuthed() {
#ifdef API_TOKEN
  if (http.arg("token") == API_TOKEN || http.header("X-Token") == API_TOKEN) return true;
  http.send(401, "text/plain", "token required\n");
  return false;
#else
  return true;
#endif
}

// ---------- control page ----------
static const char PAGE[] PROGMEM = R"HTML(<!doctype html><html><head><meta name=viewport content="width=device-width,initial-scale=1">
<title>pat the fish</title><style>
body{font:15px system-ui,sans-serif;background:#05192a;color:#ffd9a8;margin:0;padding:14px;max-width:560px}
h1{font-size:20px;margin:4px 0 2px}h2{font-size:12px;letter-spacing:.08em;text-transform:uppercase;color:#7fb3c8;margin:18px 0 6px}
button{background:#0e3a52;color:#ffe7c4;border:0;border-radius:10px;padding:9px 12px;margin:3px;font:inherit}
button:active{background:#ff8a4c;color:#05192a}
input{width:100%;box-sizing:border-box;padding:11px;border-radius:10px;border:0;background:#0e3a52;color:#ffe7c4;font:inherit}
.row{display:flex;gap:6px}.row input{flex:1}.row button{margin:0}
pre{background:#031220;padding:10px;border-radius:10px;font-size:12px;white-space:pre-wrap;color:#9fd0e0;min-height:2em}
#pad{position:relative;width:200px;height:200px;margin:6px auto;border-radius:50%;background:radial-gradient(#0e3a52,#082436 70%);touch-action:none;box-shadow:inset 0 0 0 2px #15466a}
#pad span{position:absolute;color:#7fb3c8;font-size:12px}
#dot{position:absolute;width:26px;height:26px;margin:-13px 0 0 -13px;border-radius:50%;background:#ff8a4c;left:50%;top:50%;pointer-events:none;box-shadow:0 0 12px #ff8a4c}
#ctr{position:absolute;left:50%;top:50%;width:34px;height:34px;margin:-17px 0 0 -17px;border-radius:50%;border:2px solid #7fb3c8;background:none;padding:0}
#st{color:#9fd0e0;font-size:13px}
input[type=range]{flex:1;padding:0;background:none;accent-color:#ff8a4c;height:32px}
#volv{min-width:3.2em;text-align:right;color:#9fd0e0}
</style></head><body><h1>pat the fish</h1><div id=st>...</div>
<h2>volume</h2><div class=row><input type=range id=vol min=0 max=100 step=5><span id=volv>-</span><button id=mute>mute</button></div>
<h2>say something</h2><div class=row><input id=say maxlength=110 placeholder="type, then enter. pat says it in gibber" onkeydown="if(event.key=='Enter')sayIt()"><button onclick=sayIt()>say</button></div>
<div id=quick></div>
<h2>look</h2><div id=pad><span style="left:94px;top:4px">N</span><span style="right:8px;top:92px">E</span><span style="left:95px;bottom:4px">S</span><span style="left:8px;top:92px">W</span><div id=dot></div><button id=ctr title="let go"></button></div>
<h2>toys</h2><div id=toy></div><h2>emotes</h2><div id=em></div><h2>states</h2><div id=sts></div><h2>flows</h2><div id=fl></div>
<h2>night</h2><div id=nt></div>
<h2>raw command</h2><input id=cmd placeholder="help  |  emote dance loop  |  seq loop emote nod; wait 2; emote spin" onkeydown="if(event.key=='Enter'){go(this.value);this.value=''}">
<pre id=out></pre><h2>status</h2><pre id=js></pre>
<script>
const T=new URLSearchParams(location.search).get('token'),q=T?'&token='+encodeURIComponent(T):'';
const $=id=>document.getElementById(id);
const B=(id,list,f)=>list.forEach(n=>{const b=document.createElement('button');b.textContent=n;b.onclick=()=>go(f(n));$(id).append(b)});
async function go(c){const r=await fetch('/cmd?c='+encodeURIComponent(c)+q);$('out').textContent=await r.text()}
function sayIt(){const v=$('say').value.trim();if(v){go('say '+v);$('say').value=''}}
B('quick',['hi!','who, me?','nom nom nom','i am a fish.','goodnight!','WHAT'],n=>'say '+n);
B('toy',['feed','ball on','kick ball','ball off','SCREAM'],n=>({feed:'food 4','ball on':'ball on','kick ball':'ball kick','ball off':'ball off',SCREAM:'scream'})[n]);
B('em',['boop','wiggle','happy','bubbles','nod','spin','peek','yawn','huff','startle','dance','stop all'],n=>n=='stop all'?'stop all':'emote '+n);
B('sts',['idle','curious','playful','sleepy','asleep','auto on','auto off'],n=>n.startsWith('auto')?n:'state '+n);
B('fl',['wander','home','patrol','orbit','follow'],n=>'flow '+n);
B('nt',['night auto','night now','night off'],n=>n);
// volume: slider sends while dragging (throttled) and on release; mute toggles
let volT=0,volBusy=false,muted=false;
$('vol').oninput=e=>{$('volv').textContent=e.target.value+'%';volBusy=true;const n=Date.now();if(n-volT>200){volT=n;go('volume '+e.target.value)}};
$('vol').onchange=e=>{go('volume '+e.target.value+'; sound bloop');setTimeout(()=>volBusy=false,1500)};
$('mute').onclick=()=>go(muted?'mute off':'mute on');
// look pad: drag a direction; center lets go
const pad=$('pad'),dot=$('dot');let last=0,held=false;
function aim(e){const r=pad.getBoundingClientRect(),R=r.width/2;let x=(e.clientX-r.left-R)/R,y=(e.clientY-r.top-R)/R;
 const m=Math.hypot(x,y);if(m>1){x/=m;y/=m}if(m<.2)return;
 dot.style.left=(50+x*42)+'%';dot.style.top=(50+y*42)+'%';
 const now=Date.now();if(now-last>140){last=now;go('gaze '+x.toFixed(2)+' '+y.toFixed(2)+' 4')}}
pad.onpointerdown=e=>{if(e.target.id=='ctr')return;held=true;pad.setPointerCapture(e.pointerId);aim(e)};
pad.onpointermove=e=>{if(held)aim(e)};pad.onpointerup=()=>held=false;
$('ctr').onclick=()=>{dot.style.left='50%';dot.style.top='50%';go('gaze off; look off')};
async function poll(){try{const j=await (await fetch('/status?'+q)).json();
 $('st').textContent=j.state+' · fed '+j.satiety+' · presence '+j.presence+' · '+(j.night.phase=='day'?'day':'night: '+j.night.phase)+(j.night.clock?' · '+j.night.clock:'')+(j.emotes.length?' · '+j.emotes.join(', '):'');
 if(!volBusy){$('vol').value=j.volume_set;$('volv').textContent=j.volume_set+'%'}
 muted=j.muted;$('mute').textContent=muted?'unmute':'mute';$('mute').style.background=muted?'#ff8a4c':'';
 $('js').textContent=JSON.stringify(j,null,1)}catch(e){$('st').textContent='(offline?)'}}
setInterval(poll,1000);poll();
</script></body></html>)HTML";

static void startServices() {
  configTzTime("EST5EDT,M3.2.0,M11.1.0", "pool.ntp.org", "time.nist.gov");   // America/New_York, for night mode
  MDNS.begin(HOST);
  MDNS.addService("http", "tcp", 80);
  ArduinoOTA.setHostname(HOST);
  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.onStart([] {
    netlog("ota: start\n");
    gfx->fillScreen(TFT_BLACK);
  });
  ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
    static int last = -1; int pct = done * 100 / total;
    if (pct == last) return;
    last = pct;
    gfx->setTextDatum(MC_DATUM);
    gfx->setTextColor(0xFE6A, TFT_BLACK);
    gfx->drawString("pat is getting a new brain...", 120, 150, 2);
    gfx->drawRect(20, 165, 200, 12, 0xFE6A);
    gfx->fillRect(22, 167, 196 * pct / 100, 8, 0xFC49);
  });
  ArduinoOTA.onError([](ota_error_t e) { netlog("ota: error %u\n", e); });
  ArduinoOTA.begin();

  const char* hdrs[] = {"X-Token"};
  http.collectHeaders(hdrs, 1);
  http.on("/", HTTP_GET, [] { if (httpAuthed()) http.send_P(200, "text/html", PAGE); });
  http.on("/status", HTTP_GET, [] {
    if (!httpAuthed()) return;
    http.sendHeader("Access-Control-Allow-Origin", "*");
    http.send(200, "application/json", patStatusJson());
  });
  http.on("/cmd", [] {
    if (!httpAuthed()) return;
    String c = http.hasArg("c") ? http.arg("c") : http.arg("plain");
    http.sendHeader("Access-Control-Allow-Origin", "*");
    http.send(200, "text/plain", patCommand(c));
  });
  http.onNotFound([] { http.send(404, "text/plain", "try / , /status , /cmd?c=help\n"); });
  http.begin();

  telnet.begin();
  telnet.setNoDelay(true);
  started = true;
  netlog("net: up at %s (pat.local)\n", WiFi.localIP().toString().c_str());
}

static void termLoop() {
  if (telnet.hasClient()) {
    if (term) term.stop();
    term = telnet.available();
    termLine = "";
#ifdef API_TOKEN
    termAuthed = false;
#else
    termAuthed = true;
#endif
    term.printf("pat the fish. up %lus, reset reason %d, heap %u\n%s\n", millis() / 1000, (int)esp_reset_reason(), ESP.getFreeHeap(), bootInfo());
    term.print(termAuthed ? "type 'help'. pat> " : "auth <token> first. > ");
  }
  while (term && term.available()) {
    int c = term.read();
    if (c == '\r' || c < 0 || c >= 0x80) continue;   // skip CR and telnet negotiation bytes
    if (c != '\n') { if (termLine.length() < 400) termLine += (char)c; continue; }
    String line = termLine; termLine = "";
    line.trim();
#ifdef API_TOKEN
    if (!termAuthed) {
      termAuthed = line == String("auth ") + API_TOKEN;
      term.print(termAuthed ? "ok. pat> " : "nope. > ");
      continue;
    }
#endif
    if (!line.isEmpty()) term.print(patCommand(line));
    term.print("pat> ");
  }
}

void netBegin(TFT_eSPI* tft) {
  gfx = tft;
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(HOST);
  WiFi.setSleep(false);          // modem sleep made pings 0.4-1.4 s and stalled OTA; Pat runs on wall power
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  lastTry = millis();
}

void netLoop() {
  if (WiFi.status() == WL_CONNECTED) {
    if (!started) startServices();
    ArduinoOTA.handle();
    http.handleClient();
    termLoop();
  } else if (millis() - lastTry > 15000) {
    WiFi.disconnect(); WiFi.begin(WIFI_SSID, WIFI_PASS);
    lastTry = millis();
  }
}
