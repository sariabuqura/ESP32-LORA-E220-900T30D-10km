/*
  ================================================================
   SAT-1  —  "SATELLITE IN ORBIT"  (LoRa E220 SENDER + WiFi + OLED)
  ================================================================
  - WiFiManager: first boot (or after WiFi reset) creates an access
    point "SAT1-Setup". Connect to it with your phone and pick your
    home WiFi. After that it connects automatically.
  - Mission Control web page: open the IP shown on the OLED
    (or http://sat1.local) to type messages that are sent by LoRa
    to the ground station.
  - Auto beacon: random space messages / telemetry every 8-15 s
    (can be turned on/off from the web page).

  RESET WiFi settings (3 ways):
    1) Press the RST/EN button, then press it AGAIN within 3 seconds
       (the OLED shows a countdown after each reset).
    2) Hold the BOOT button (GPIO0) for 3 seconds while running.
    3) "Reset WiFi" button on the web page.

  Wiring (E220 -> ESP32):
    TXD -> GPIO16 | RXD -> GPIO17 | AUX -> GPIO4 | M0 -> GPIO18 | M1 -> GPIO19
    VCC -> 5V/3.3V, GND -> GND
  OLED (I2C): SDA -> GPIO21, SCL -> GPIO22

  Libraries (Library Manager):
    - U8g2 (oliver)
    - WiFiManager (tzapu)
  ================================================================
*/

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <U8g2lib.h>
#include <Wire.h>

// ---- OLED: pick ONE ----
U8G2_SH1106_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);   // 1.3" SH1106
// U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE); // 0.96" SSD1306

// ---- Pins ----
#define E220_RX    16
#define E220_TX    17
#define E220_M0    18
#define E220_M1    19
#define E220_AUX   4
#define BOOT_BTN   0

// ---- Radio settings (MUST match ground station) ----
#define ADDH     0x00
#define ADDL     0x00
#define CHANNEL  0x12   // 868.125 MHz
#define REG0     0x62   // 9600 8N1, 2.4 kbps
#define REG1     0x00   // 200-byte packets, 30 dBm
#define REG3     0x80   // RSSI byte on, transparent

#define AP_NAME  "SAT1-Setup"

HardwareSerial LoRa(2);
WebServer server(80);
WiFiManager wm;
Preferences prefs;

bool configOK = false;
bool wifiOK = false;
bool beaconOn = true;

uint32_t counter = 0;
char lastMsg[64] = "Standing by...";
char lastType = 'B';
int  lastSpaceIdx = -1;

String pendingMsg;
bool   hasPending = false;
unsigned long nextBeaconAt = 0;

#define LOG_SIZE 8
String logBuf[LOG_SIZE];
int logHead = 0, logCount = 0;

// ---- Space beacon messages ----
const char *SPACE_MSGS[] = {
  "Hello Earth! Greetings from orbit",
  "Houston, we have a packet!",
  "Orbit stable. All systems nominal",
  "Solar panels fully deployed",
  "The view from up here is amazing",
  "Passing over the Middle East now",
  "Spotted a meteor! Make a wish",
  "Zero gravity, zero problems",
  "Ground station, do you copy?",
  "Space is quiet... too quiet",
  "Dodging space debris. Phew!",
  "One small packet for LoRa...",
  "Moon looks bright tonight",
  "Sunrise #16 today. Beautiful!",
  "Aliens said hi. Not joking.",
  "Sending love from 408 km up",
  "Gyros calibrated. Pointing nadir",
  "Next pass in 90 minutes"
};
const int SPACE_COUNT = sizeof(SPACE_MSGS) / sizeof(SPACE_MSGS[0]);

// ================================================================
//  WEB PAGE (Mission Control)
// ================================================================
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>SAT-1 Mission Control</title>
<style>
body{margin:0;font-family:monospace;color:#cfe8ff;min-height:100vh;background:#02030a;
background-image:radial-gradient(1px 1px at 20px 30px,#fff,transparent),
radial-gradient(1px 1px at 120px 80px,#fff,transparent),
radial-gradient(1.5px 1.5px at 200px 150px,#9cf,transparent),
radial-gradient(1px 1px at 300px 40px,#fff,transparent),
radial-gradient(1px 1px at 80px 200px,#fff,transparent),
radial-gradient(1.5px 1.5px at 260px 220px,#fc9,transparent);
background-size:350px 250px}
.wrap{max-width:520px;margin:auto;padding:16px}
h1{font-size:20px;text-align:center;color:#7df9ff;letter-spacing:2px;text-shadow:0 0 10px #0ff}
.sub{text-align:center;font-size:12px;color:#6a8;margin-top:-8px}
.card{background:rgba(10,20,40,.85);border:1px solid #1f4f7f;border-radius:10px;padding:14px;margin:12px 0}
.stat{display:flex;justify-content:space-between;font-size:13px}
input[type=text]{width:100%;box-sizing:border-box;padding:12px;background:#000;border:1px solid #2a6;
color:#7f7;font-family:monospace;font-size:16px;border-radius:6px}
button{background:#0a3d62;color:#fff;border:1px solid #3c9;padding:8px 10px;border-radius:6px;
font-family:monospace;cursor:pointer;margin:3px 2px}
button:active{transform:scale(.96)}
.big{width:100%;font-size:18px;background:#0b6;margin-top:10px;padding:12px}
.q button{font-size:12px}
#log div{border-bottom:1px dashed #234;padding:5px 0;font-size:13px}
.danger{background:#611;border-color:#f55}
#toast{text-align:center;height:18px;color:#ff0;margin-top:8px}
.sat{display:inline-block;animation:orbit 4s ease-in-out infinite}
@keyframes orbit{0%,100%{transform:translateY(0) rotate(-8deg)}50%{transform:translateY(-6px) rotate(8deg)}}
</style></head><body><div class="wrap">
<h1><span class="sat">🛰️</span> SAT-1 MISSION CONTROL</h1>
<div class="sub">LoRa 868 MHz downlink &rarr; Ground Station</div>
<div class="card stat">
 <span>PKTS: <b id="n">0</b></span><span>UPTIME: <b id="up">0</b>s</span><span>WIFI: <b id="rssi">0</b> dBm</span>
</div>
<div class="card">
 <div>📝 MESSAGE TO GROUND STATION</div><br>
 <input type="text" id="msg" maxlength="60" placeholder="Type a message from space...">
 <button class="big" onclick="sendMsg()">🚀 TRANSMIT</button>
 <div id="toast"></div>
 <div class="q">Quick:
  <button onclick="q(this)">Hello Earth! 👋</button>
  <button onclick="q(this)">Houston, we have a problem</button>
  <button onclick="q(this)">All systems GO</button>
  <button onclick="q(this)">Returning to base</button>
  <button onclick="q(this)">Aliens spotted!</button>
 </div>
</div>
<div class="card"><label><input type="checkbox" id="bcn" onchange="setBeacon()"> 📡 Auto beacon / telemetry</label></div>
<div class="card"><div>🗒️ TRANSMISSION LOG</div><div id="log">no packets yet</div></div>
<div class="card" style="text-align:center"><button class="danger" onclick="resetWifi()">Reset WiFi settings</button></div>
</div>
<script>
const $=id=>document.getElementById(id);
function toast(t){$('toast').textContent=t;clearTimeout(window.tt);window.tt=setTimeout(()=>$('toast').textContent='',2500);}
async function sendMsg(){
  const m=$('msg').value.trim(); if(!m) return;
  try{
    const r=await fetch('/send?msg='+encodeURIComponent(m));
    if(r.ok){toast('📡 Transmitting to ground...');$('msg').value='';setTimeout(load,1500);}
    else toast('⚠️ Radio busy, try again');
  }catch(e){toast('⚠️ Lost contact with SAT-1');}
}
function q(b){$('msg').value=b.textContent;sendMsg();}
async function setBeacon(){await fetch('/beacon?on='+($('bcn').checked?1:0));toast($('bcn').checked?'Beacon ON':'Beacon OFF');}
async function resetWifi(){
  if(!confirm('Reset WiFi settings and restart SAT-1?')) return;
  await fetch('/resetwifi'); toast('Restarting... connect to SAT1-Setup');
}
async function load(){
  try{
    const s=await (await fetch('/status')).json();
    $('n').textContent=s.n; $('up').textContent=s.up; $('rssi').textContent=s.rssi;
    $('bcn').checked=s.beacon;
    if(s.log.length) $('log').innerHTML=s.log.map(l=>'<div>'+l.replace(/</g,'&lt;')+'</div>').join('');
  }catch(e){}
}
$('msg').addEventListener('keydown',e=>{if(e.key==='Enter')sendMsg();});
load(); setInterval(load,3000);
</script></body></html>
)rawliteral";

// ================================================================
//  E220 helpers
// ================================================================
void waitAux(unsigned long timeout = 1000) {
  unsigned long t = millis();
  while (digitalRead(E220_AUX) == LOW && millis() - t < timeout) delay(1);
  delay(5);
}

void setMode(bool m0, bool m1) {
  waitAux();
  digitalWrite(E220_M0, m0);
  digitalWrite(E220_M1, m1);
  delay(20);
  waitAux();
}

bool configE220() {
  setMode(HIGH, HIGH);
  while (LoRa.available()) LoRa.read();
  uint8_t cmd[] = {0xC2, 0x00, 0x06, ADDH, ADDL, REG0, REG1, CHANNEL, REG3};
  LoRa.write(cmd, sizeof(cmd));
  uint8_t resp[9]; int n = 0;
  unsigned long t = millis();
  while (n < 9 && millis() - t < 500) {
    if (LoRa.available()) resp[n++] = LoRa.read();
  }
  setMode(LOW, LOW);
  return (n == 9 && resp[0] == 0xC1);
}

// ================================================================
//  OLED drawing
// ================================================================
const uint8_t starX[] = {3, 18, 33, 47, 71, 90, 104, 121, 60, 115};
const uint8_t starY[] = {17, 27, 20, 30, 16, 26, 19, 31, 25, 42};

void drawStars() {
  for (int i = 0; i < 10; i++)
    if ((millis() / 350 + i) % 4) u8g2.drawPixel(starX[i], starY[i]);
}

void drawSat(int x, int y) {
  u8g2.drawBox(x - 3, y - 3, 7, 7);          // body
  u8g2.drawFrame(x - 13, y - 2, 9, 5);       // left panel
  u8g2.drawFrame(x + 5, y - 2, 9, 5);        // right panel
  u8g2.drawVLine(x - 9, y - 2, 5);
  u8g2.drawVLine(x + 9, y - 2, 5);
  u8g2.drawLine(x, y + 3, x, y + 6);         // antenna
}

void drawWrapped(const char *text, int x, int y, int lineH, int maxChars, int maxLines) {
  char line[24];
  int len = strlen(text), pos = 0, lineNo = 0;
  while (pos < len && lineNo < maxLines) {
    while (text[pos] == ' ') pos++;
    int remaining = len - pos;
    int take = remaining <= maxChars ? remaining : maxChars;
    if (remaining > maxChars) {
      int b = take;
      while (b > 0 && text[pos + b] != ' ') b--;
      if (b > 0) take = b;
    }
    memcpy(line, text + pos, take);
    line[take] = '\0';
    u8g2.drawStr(x, y + lineNo * lineH, line);
    pos += take;
    lineNo++;
  }
}

void showLines(const char *l1, const char *l2 = "", const char *l3 = "", const char *l4 = "") {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_7x14B_tf);
  u8g2.drawStr(0, 13, l1);
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.drawStr(0, 32, l2);
  u8g2.drawStr(0, 46, l3);
  u8g2.drawStr(0, 60, l4);
  u8g2.sendBuffer();
}

// satellite beams radio waves down to Earth
void txAnimation() {
  for (int f = 0; f < 16; f++) {
    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_6x10_tf);
    u8g2.drawStr(0, 9, "DOWNLINK");
    if (f % 4 < 2) u8g2.drawStr(80, 9, "TX >>>");
    drawSat(64, 18);
    for (int k = 0; k < 3; k++) {
      int r = ((f * 3) + k * 12) % 36 + 4;
      u8g2.drawCircle(64, 22, r, U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT);
    }
    u8g2.setDrawColor(0);
    u8g2.drawDisc(64, 112, 54);               // clear waves inside Earth
    u8g2.setDrawColor(1);
    u8g2.drawCircle(64, 112, 54);             // Earth
    u8g2.drawStr(46, 63, "EARTH");
    u8g2.sendBuffer();
    delay(35);
  }
}

void drawMain() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tf);
  char buf[32];

  // header
  snprintf(buf, sizeof(buf), "SAT-1 #%lu", (unsigned long)counter);
  u8g2.drawStr(0, 9, buf);
  if (beaconOn && (millis() / 500) % 2) u8g2.drawStr(74, 9, "BCN");
  u8g2.drawStr(104, 9, wifiOK ? "WEB" : "OFF");
  u8g2.drawHLine(0, 11, 128);

  drawStars();

  // IP / status line
  if (wifiOK) u8g2.drawStr(0, 22, WiFi.localIP().toString().c_str());
  else        u8g2.drawStr(0, 22, configOK ? "No WiFi: beacon only" : "E220 CONFIG ERROR");

  // last message
  drawWrapped(lastMsg, 0, 34, 10, 21, 2);

  // satellite orbiting above Earth
  int x = (millis() / 35) % 160 - 16;
  drawSat(x, 54);
  u8g2.drawCircle(64, 120, 60);
  u8g2.sendBuffer();
}

// ================================================================
//  Sending
// ================================================================
void addLog(const String &s) {
  logBuf[logHead] = s;
  logHead = (logHead + 1) % LOG_SIZE;
  if (logCount < LOG_SIZE) logCount++;
}

void sendPacket(char type, const char *text) {
  counter++;
  strncpy(lastMsg, text, sizeof(lastMsg) - 1);
  lastMsg[sizeof(lastMsg) - 1] = '\0';
  lastType = type;

  // packet: #<n>|<type>|<text>\n    type: B = beacon, M = mission control
  char packet[100];
  snprintf(packet, sizeof(packet), "#%lu|%c|%s\n", (unsigned long)counter, type, lastMsg);
  waitAux();
  LoRa.print(packet);
  Serial.printf("TX -> %s", packet);

  addLog("#" + String(counter) + (type == 'M' ? " MSG " : " BCN ") + String(lastMsg));
  txAnimation();
}

void makeBeacon(char *out, size_t sz) {
  if (esp_random() % 3 == 0) {          // fake telemetry
    snprintf(out, sz, "TLM BAT %d%% TEMP %dC ALT %dkm",
             70 + (int)(esp_random() % 30),
             (int)(esp_random() % 60) - 40,
             400 + (int)(esp_random() % 20));
  } else {
    int idx;
    do { idx = esp_random() % SPACE_COUNT; } while (idx == lastSpaceIdx);
    lastSpaceIdx = idx;
    strncpy(out, SPACE_MSGS[idx], sz - 1);
    out[sz - 1] = '\0';
  }
}

void scheduleBeacon() {
  nextBeaconAt = millis() + 8000 + esp_random() % 7001;   // 8-15 s
}

// keep only safe printable characters (no '|' or quotes)
String sanitize(const String &s) {
  String o;
  for (unsigned int i = 0; i < s.length() && o.length() < 60; i++) {
    char c = s[i];
    if (c >= 32 && c <= 126 && c != '|' && c != '"' && c != '\\') o += c;
  }
  o.trim();
  return o;
}

// ================================================================
//  Web handlers
// ================================================================
void handleRoot() { server.send_P(200, "text/html", INDEX_HTML); }

void handleSend() {
  String m = sanitize(server.arg("msg"));
  if (m.length() == 0) { server.send(400, "application/json", "{\"ok\":false}"); return; }
  if (hasPending)      { server.send(429, "application/json", "{\"ok\":false,\"busy\":true}"); return; }
  pendingMsg = m;
  hasPending = true;
  server.send(200, "application/json", "{\"ok\":true}");
}

void handleStatus() {
  String j = "{\"n\":" + String(counter);
  j += ",\"beacon\":" + String(beaconOn ? "true" : "false");
  j += ",\"up\":" + String(millis() / 1000);
  j += ",\"rssi\":" + String(WiFi.RSSI());
  j += ",\"log\":[";
  for (int i = 0; i < logCount; i++) {
    int idx = (logHead - 1 - i + LOG_SIZE) % LOG_SIZE;   // newest first
    if (i) j += ",";
    j += "\"" + logBuf[idx] + "\"";
  }
  j += "]}";
  server.send(200, "application/json", j);
}

void handleBeacon() {
  beaconOn = server.arg("on") == "1";
  scheduleBeacon();
  server.send(200, "application/json", "{\"ok\":true}");
}

void resetWifiAndRestart() {
  showLines("WIFI RESET", "Erasing WiFi...", "Restarting.", "Then join " AP_NAME);
  delay(1500);
  wm.resetSettings();
  ESP.restart();
}

void handleResetWifi() {
  server.send(200, "text/plain", "Resetting WiFi...");
  delay(300);
  resetWifiAndRestart();
}

// ================================================================
//  Double-reset detector (press RST twice within 3 s)
// ================================================================
bool checkDoubleReset() {
  prefs.begin("drd", false);
  bool flag = prefs.getBool("flag", false);
  prefs.putBool("flag", true);
  prefs.end();
  return flag;
}

void clearDoubleReset() {
  prefs.begin("drd", false);
  prefs.putBool("flag", false);
  prefs.end();
}

void apCallback(WiFiManager *m) {
  showLines("WIFI SETUP", "1) Join WiFi:", "   " AP_NAME, "2) Open 192.168.4.1");
  Serial.println("Config portal started: " AP_NAME);
}

// ================================================================
void setup() {
  Serial.begin(115200);
  pinMode(E220_M0, OUTPUT);
  pinMode(E220_M1, OUTPUT);
  pinMode(E220_AUX, INPUT);
  pinMode(BOOT_BTN, INPUT_PULLUP);

  u8g2.begin();
  showLines("SAT-1 BOOT", "Configuring radio...");

  LoRa.begin(9600, SERIAL_8N1, E220_RX, E220_TX);
  delay(100);
  configOK = configE220();
  Serial.println(configOK ? "E220 config OK" : "E220 config FAILED");

  WiFi.mode(WIFI_STA);

  // ---- double reset check ----
  if (checkDoubleReset()) {
    clearDoubleReset();
    Serial.println("Double reset -> erasing WiFi settings");
    showLines("WIFI RESET", "Double reset found", "Erasing WiFi...");
    wm.resetSettings();
    delay(1500);
  } else {
    for (int s = 3; s > 0; s--) {
      char buf[24];
      snprintf(buf, sizeof(buf), "      ...%d", s);
      showLines("SAT-1 BOOT", "Press RST again", "to reset WiFi", buf);
      delay(1000);
    }
    clearDoubleReset();
  }

  // ---- WiFiManager ----
  showLines("SAT-1 BOOT", "Connecting WiFi...");
  wm.setAPCallback(apCallback);
  wm.setConfigPortalTimeout(180);          // 3 min, then fly without WiFi
  wifiOK = wm.autoConnect(AP_NAME);

  if (wifiOK) {
    Serial.print("WiFi OK, IP: ");
    Serial.println(WiFi.localIP());
    MDNS.begin("sat1");                    // http://sat1.local
    server.on("/", handleRoot);
    server.on("/send", handleSend);
    server.on("/status", handleStatus);
    server.on("/beacon", handleBeacon);
    server.on("/resetwifi", handleResetWifi);
    server.begin();
    showLines("IN ORBIT!", "Mission Control:", WiFi.localIP().toString().c_str(), "or sat1.local");
    delay(3000);
  } else {
    Serial.println("No WiFi - beacon only");
    showLines("IN ORBIT!", "No WiFi.", "Beacon mode only", "Hold BOOT = WiFi setup");
    delay(2500);
  }

  scheduleBeacon();
}

void loop() {
  if (wifiOK) server.handleClient();

  // ---- hold BOOT 3 s = reset WiFi ----
  static unsigned long bootPressedAt = 0;
  if (digitalRead(BOOT_BTN) == LOW) {
    if (bootPressedAt == 0) bootPressedAt = millis();
    else if (millis() - bootPressedAt > 3000) resetWifiAndRestart();
  } else {
    bootPressedAt = 0;
  }

  // ---- message from web page ----
  if (hasPending) {
    sendPacket('M', pendingMsg.c_str());
    hasPending = false;
    scheduleBeacon();
  }

  // ---- automatic beacon ----
  if (beaconOn && (long)(millis() - nextBeaconAt) >= 0) {
    char msg[64];
    makeBeacon(msg, sizeof(msg));
    sendPacket('B', msg);
    scheduleBeacon();
  }

  static unsigned long lastDraw = 0;
  if (millis() - lastDraw > 60) {
    lastDraw = millis();
    drawMain();
  }
}
