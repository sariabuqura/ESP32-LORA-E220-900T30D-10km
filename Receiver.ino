/*
  E220-900T30D LoRa FUN RECEIVER + OLED + RSSI  (ESP32)
  -----------------------------------------------------
  Shows a "NEW MESSAGE!" envelope animation, then the
  message (word-wrapped), RSSI and lost-packet count.

  Wiring: same as sender
    TXD -> GPIO16 | RXD -> GPIO17 | AUX -> GPIO4 | M0 -> GPIO18 | M1 -> GPIO19
  OLED (I2C): SDA -> GPIO21, SCL -> GPIO22

  Packet format from sender:  #<number>|<text>\n  + 1 RSSI byte (added by module)
*/

#include <Arduino.h>
#include <U8g2lib.h>
#include <Wire.h>

// ---- OLED: pick ONE ----
U8G2_SH1106_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);   // 1.3" SH1106
// U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE); // 0.96" SSD1306

#define E220_RX   16
#define E220_TX   17
#define E220_M0   18
#define E220_M1   19
#define E220_AUX  4

HardwareSerial LoRa(2);

// ---- Radio settings (MUST match sender) ----
#define ADDH     0x00
#define ADDL     0x00
#define CHANNEL  0x12
#define REG0     0x62
#define REG1     0x00
#define REG3     0x80

bool configOK = false;

uint8_t  rxBuf[256];
int      rxLen = 0;
unsigned long lastByteTime = 0;
const unsigned long PACKET_GAP = 30;

char     lastMsg[100] = "";
uint32_t msgNumber = 0;
int      lastRSSI = 0;
uint32_t received = 0;
uint32_t lost = 0;
unsigned long lastPacketTime = 0;

// --------------------------------------------------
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

// ---- drawing helpers ----
void drawEnvelope(int x, int y, int w, int h) {
  u8g2.drawFrame(x, y, w, h);
  u8g2.drawLine(x, y, x + w / 2, y + h / 2);
  u8g2.drawLine(x + w - 1, y, x + w / 2, y + h / 2);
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

int rssiBars(int rssi) {
  if (rssi >= -60)  return 5;
  if (rssi >= -75)  return 4;
  if (rssi >= -90)  return 3;
  if (rssi >= -105) return 2;
  if (rssi >= -115) return 1;
  return 0;
}

void drawBars(int bars) {
  for (int i = 0; i < 5; i++) {
    int h = 2 + i * 2, x = 102 + i * 5;
    if (i < bars) u8g2.drawBox(x, 10 - h, 4, h);
    else          u8g2.drawFrame(x, 10 - h, 4, h);
  }
}

// envelope drops in, bounces, then opens
void newMessageAnimation() {
  const int ex = 49, ew = 30, eh = 20;
  int ys[] = {-20, -8, 4, 16, 26, 20, 24, 22, 22};   // drop + bounce
  for (int i = 0; i < 9; i++) {
    u8g2.clearBuffer();
    drawEnvelope(ex, ys[i], ew, eh);
    u8g2.sendBuffer();
    delay(40);
  }
  for (int k = 0; k < 3; k++) {                         // flashing text + sparkles
    u8g2.clearBuffer();
    drawEnvelope(ex, 22, ew, eh);
    if (k % 2 == 0) {
      u8g2.setFont(u8g2_font_7x14B_tf);
      u8g2.drawStr(18, 14, "NEW MESSAGE!");
      u8g2.drawStr(38, 60, "* * *");
    }
    u8g2.sendBuffer();
    delay(180);
  }
}

void drawWaiting() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.drawStr(0, 9, configOK ? "Cfg OK 868MHz" : "CFG ERROR");
  u8g2.drawHLine(0, 12, 128);
  int dots = (millis() / 400) % 4;
  char buf[24] = "Waiting";
  for (int i = 0; i < dots; i++) strcat(buf, ".");
  u8g2.setFont(u8g2_font_7x14B_tf);
  u8g2.drawStr(20, 36, buf);
  int y = 42 + (int)(3 * sin(millis() / 200.0));       // floating envelope
  drawEnvelope(54, y, 20, 13);
  u8g2.sendBuffer();
}

void drawScreen() {
  if (received == 0) { drawWaiting(); return; }

  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tf);
  char buf[32];

  // header: count, lost, bars
  snprintf(buf, sizeof(buf), "RX:%lu Lost:%lu", (unsigned long)received, (unsigned long)lost);
  u8g2.drawStr(0, 9, buf);
  drawBars(rssiBars(lastRSSI));
  u8g2.drawHLine(0, 12, 128);

  // message
  drawWrapped(lastMsg, 0, 24, 11, 21, 3);

  // footer: number, RSSI, age
  unsigned long ago = (millis() - lastPacketTime) / 1000;
  snprintf(buf, sizeof(buf), "#%lu %ddBm %lus", (unsigned long)msgNumber, lastRSSI, ago);
  u8g2.drawHLine(0, 53, 128);
  u8g2.drawStr(0, 63, buf);

  u8g2.sendBuffer();
}

void handlePacket() {
  if (rxLen < 2) { rxLen = 0; return; }

  lastRSSI = -(256 - rxBuf[rxLen - 1]);          // last byte = RSSI

  int len = rxLen - 1;
  while (len > 0 && (rxBuf[len - 1] == '\n' || rxBuf[len - 1] == '\r')) len--;
  char payload[128];
  if (len > (int)sizeof(payload) - 1) len = sizeof(payload) - 1;
  memcpy(payload, rxBuf, len);
  payload[len] = '\0';
  rxLen = 0;

  // parse "#<n>|<text>"
  unsigned long n = 0;
  char *bar = strchr(payload, '|');
  if (payload[0] == '#' && bar && sscanf(payload, "#%lu", &n) == 1) {
    strncpy(lastMsg, bar + 1, sizeof(lastMsg) - 1);
    if (msgNumber != 0 && n > msgNumber + 1) lost += n - msgNumber - 1;
    msgNumber = n;
  } else {
    strncpy(lastMsg, payload, sizeof(lastMsg) - 1);   // unknown format: show as-is
  }
  lastMsg[sizeof(lastMsg) - 1] = '\0';

  received++;
  lastPacketTime = millis();
  Serial.printf("RX #%lu: %s | RSSI %d dBm\n", (unsigned long)msgNumber, lastMsg, lastRSSI);

  newMessageAnimation();
  drawScreen();
}

// --------------------------------------------------
void setup() {
  Serial.begin(115200);
  pinMode(E220_M0, OUTPUT);
  pinMode(E220_M1, OUTPUT);
  pinMode(E220_AUX, INPUT);

  u8g2.begin();
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.drawStr(0, 30, "Configuring E220...");
  u8g2.sendBuffer();

  LoRa.begin(9600, SERIAL_8N1, E220_RX, E220_TX);
  delay(100);
  configOK = configE220();
  Serial.println(configOK ? "E220 config OK" : "E220 config FAILED");
}

void loop() {
  while (LoRa.available()) {
    if (rxLen < (int)sizeof(rxBuf)) rxBuf[rxLen++] = LoRa.read();
    else LoRa.read();
    lastByteTime = millis();
  }

  if (rxLen > 0 && millis() - lastByteTime > PACKET_GAP) handlePacket();

  static unsigned long lastDraw = 0;
  if (millis() - lastDraw > 100) {
    lastDraw = millis();
    drawScreen();
  }
}
