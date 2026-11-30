# 🛰️ SAT-1 — ESP32 LoRa Satellite & Ground Station (E220-900T30D)

A fun long-range radio project built with two **ESP32** boards, two **Ebyte E220-900T30D LoRa modules (868 MHz)** and two **SH1106 OLED displays**.

One board plays a **satellite in orbit (SAT-1)** that sends messages down to Earth.  
The other board is the **ground station** that receives them, shows the signal strength (RSSI), and counts lost packets.  
You can type messages to the satellite from a **Mission Control web page** on your phone or PC.

![Breadboard build](ESP32-LORA-E220-900T30D-10km-Sender.png)
![Breadboard build](ESP32-LORA-E220-900T30D-10km-Receiver.png)
![Breadboard build](ESP32-LORA-E220-900T30D-10km-Web.png)
---

## ✨ Features

### SAT-1 (Sender)
- 📶 **WiFiManager** – no WiFi password in the code. On first boot it creates the hotspot `SAT1-Setup` where you choose your WiFi.
- 🌐 **Mission Control web page** (dark space theme) – send custom messages, quick-message buttons, transmission log, uptime and WiFi signal.
- 📡 **Auto beacon** – every 8–15 s sends a random space message or fake telemetry (`TLM BAT 87% TEMP -12C ALT 408km`). Can be switched on/off from the web page.
- 🔄 **3 ways to reset WiFi** – double-press RST, hold BOOT for 3 s, or the button on the web page.
- 🖥️ **OLED animations** – twinkling stars, satellite orbiting Earth, radio-wave "DOWNLINK" animation on every transmission.
- 🔗 mDNS: open **http://sat1.local**

### Ground Station (Receiver)
- 📥 Receives every packet and shows the message (word-wrapped).
- 📊 **RSSI** in dBm + 5-bar signal meter.
- ❌ **Lost-packet counter** (detects gaps in the packet numbers).
- 🏷️ Shows message type: `MSG` (from Mission Control) or `TLM` (automatic beacon).
- 🎬 **"SIGNAL ACQUIRED!"** animation (signal travels from the satellite to a dish) and a "Scanning sky…" radar screen while waiting.

---

## 🧰 Hardware

| Qty | Part | Notes |
|---|---|---|
| 2 | ESP32 DevKit (30-pin, USB-C) | Any ESP32 dev board works |
| 2 | Ebyte **E220-900T30D** | LLCC68 LoRa, 850–930 MHz, up to 30 dBm (1 W) |
| 2 | 868 MHz antenna (SMA) | **Always connect before powering!** |
| 2 | SH1106 1.3" OLED 128×64 (I2C) | SSD1306 0.96" also supported (one line change) |
| 2 | Breadboard + jumper wires | |
| – | 5 V supply ≥ 1 A (recommended) | For full 30 dBm output power |

---

## 🔌 Wiring (same on both boards)

| E220-900T30D | ESP32 | Description |
|---|---|---|
| M0  | **GPIO18 (D18)** | Mode select bit 0 |
| M1  | **GPIO19 (D19)** | Mode select bit 1 |
| RXD | **GPIO17 (TX2)** | ESP32 → module data |
| TXD | **GPIO16 (RX2)** | Module → ESP32 data |
| AUX | **GPIO4 (D4)**   | Busy / ready signal |
| VCC | 5 V (or 3.3 V for low power) | 3.3–5.5 V |
| GND | GND | Common ground |

| OLED | ESP32 |
|---|---|
| SDA | GPIO21 |
| SCL | GPIO22 |
| VCC | 3.3 V |
| GND | GND |

```
            ESP32                         E220-900T30D
      ┌───────────────┐                 ┌──────────────┐
      │        GPIO18 ├────────────────►│ M0           │
      │        GPIO19 ├────────────────►│ M1           │
      │  TX2 / GPIO17 ├────────────────►│ RXD          │
      │  RX2 / GPIO16 │◄────────────────┤ TXD          │
      │         GPIO4 │◄────────────────┤ AUX          │   ┌──┐
      │           5V  ├─────────────────┤ VCC      ANT ├───┤  │ 868 MHz
      │           GND ├─────────────────┤ GND          │   └──┘
      │               │                 └──────────────┘
      │        GPIO21 ├──── SDA ┐
      │        GPIO22 ├──── SCL ├── SH1106 OLED
      │          3V3  ├──── VCC │
      │           GND ├──── GND ┘
      └───────────────┘
```

> ⚠️ **Breadboard tip:** a 30-pin ESP32 is often too wide for one breadboard, so only **one row of pins** is plugged in. That's why M0/M1/AUX use **GPIO18 / 19 / 4** (on the plugged-in row) instead of GPIO25 / 26 / 27. If M0 and M1 are not connected, the module most likely stays stuck in config mode: it reports *Config OK* but never sends or receives anything.

---

## 🧠 How it works

```mermaid
flowchart LR
    P[📱 Phone / PC<br>Mission Control page] -- WiFi --> S[🛰️ SAT-1<br>ESP32 + E220]
    S -- "LoRa 868.125 MHz" --> G[📡 Ground Station<br>ESP32 + E220]
    S --> O1[OLED<br>orbit animation]
    G --> O2[OLED<br>message + RSSI]
```

The E220 works like a **wireless serial cable**: bytes written to the sender's UART come out of the receiver's UART. The module handles all the LoRa radio work internally.

1. **Startup:** each ESP32 puts the E220 in config mode (`M0=1, M1=1`), writes the radio settings, then switches to normal mode (`M0=0, M1=0`).
2. **SAT-1** sends a packet when you press *Transmit* on the web page, or automatically as a beacon.
3. **Ground station** collects bytes until 30 ms of silence (= end of packet), reads the extra **RSSI byte** the module appends, and displays everything.

### Packet format

```
#<number>|<type>|<text>\n
```

| Field | Example | Meaning |
|---|---|---|
| number | `12` | Packet counter (used to detect lost packets) |
| type | `M` / `B` | `M` = Mission Control message, `B` = beacon / telemetry |
| text | `Hello Earth!` | Message, max 60 characters |

Example: `#12|M|Hello Earth!`  → the E220 receiver adds 1 byte at the end: **RSSI (dBm) = −(256 − byte)**

### Radio settings

The settings are written at every boot with the **temporary** command `C2` (not saved in the module's flash).

| Register | Value | Meaning |
|---|---|---|
| ADDH / ADDL | `0x00 0x00` | Address 0x0000 |
| REG0 | `0x62` | UART 9600 8N1, air rate **2.4 kbps** |
| REG1 | `0x00` | 200-byte sub-packet, **30 dBm** |
| CHANNEL | `0x12` | 850.125 + 18 = **868.125 MHz** |
| REG3 | `0x80` | **RSSI byte enabled**, transparent mode |

Command sent: `C2 00 06 00 00 62 00 12 80` → module replies `C1 00 06 …`

> Channel and air rate **must be the same** on both boards.

---

## 📦 Software setup

1. Install **Arduino IDE** and the **ESP32 board package** (Espressif).
2. Install the libraries from the Library Manager:
   - **U8g2** by oliver
   - **WiFiManager** by tzapu
3. Upload `E220_Sender/E220_Sender.ino` to the satellite board.
4. Upload `E220_Receiver/E220_Receiver.ino` to the ground station board.
5. Using a 0.96" **SSD1306** OLED? In both sketches, comment out the `U8G2_SH1106…` line and uncomment the `U8G2_SSD1306…` line.

---

## 🚀 Usage

### First-time WiFi setup (SAT-1)
1. Power on SAT-1. The OLED shows **WIFI SETUP**.
2. Connect your phone to the WiFi network **`SAT1-Setup`**.
3. Open **192.168.4.1**, select your home WiFi and enter the password.
4. SAT-1 restarts the connection and shows **IN ORBIT!** with its IP address.

If nobody configures WiFi within **3 minutes**, SAT-1 continues in **beacon-only mode**.

### Mission Control
Open the IP shown on the OLED (or **http://sat1.local**) in a browser on the same network:
- Type a message → **🚀 TRANSMIT**
- Use the quick buttons
- Enable/disable auto beacon
- Watch the transmission log

### Reset WiFi settings
| Method | How |
|---|---|
| Double reset | Press **RST**, then press it **again** during the 3-second countdown |
| BOOT button | Hold **BOOT** for 3 seconds while running |
| Web page | Click **Reset WiFi settings** |

> A single RST press can't be used because the ESP32 can't tell it apart from switching the power on, so the WiFi would be erased at every power-up.

---

## 🖥️ OLED screens

| SAT-1 | Ground Station |
|---|---|
| Boot countdown, WiFi setup instructions | "Scanning sky…" with radar dish |
| `SAT-1 #12  BCN  WEB` header + IP | `GND RX:12 3s` + signal bars |
| Last message (2 lines) | Message (3 lines, word-wrapped) |
| Satellite orbiting above Earth | `#12 MSG -56dBm L:0` footer |
| "DOWNLINK  TX >>>" wave animation | "SIGNAL ACQUIRED!" animation |

### RSSI guide
| RSSI | Signal |
|---|---|
| −50 to −90 dBm | Strong / solid link |
| −90 to −105 dBm | Good |
| −105 to −115 dBm | Weak, near the limit |
| Lost count increasing | Edge of range |

---

## 🛠️ Customize

| What | Where | Example |
|---|---|---|
| Beacon messages | `SPACE_MSGS[]` in sender | Add your own lines |
| Beacon interval | `scheduleBeacon()` | `8000 + random(7000)` ms |
| TX power | `REG1` (both) | `0x00`=30, `0x01`=27, `0x02`=24, `0x03`=21 dBm |
| Air rate / range | `REG0` (both) | `0x60` = 0.3 kbps (longest range), `0x65` = 19.2 kbps |
| Frequency | `CHANNEL` (both) | `0x13` = 869.125 MHz |
| WiFi hotspot name | `AP_NAME` in sender | `"SAT1-Setup"` |

---

## 🐞 Troubleshooting

| Problem | Fix |
|---|---|
| *Config OK* but nothing sent/received | Check that **M0 and M1** are really connected (see breadboard tip) |
| *Config FAIL* | TX/RX crossed? (E220 **TXD → RX2/GPIO16**, **RXD → TX2/GPIO17**). Check AUX |
| Receiver gets nothing at close range | At 30 dBm the modules can overload each other: keep them **1–2 m apart** or lower power to 21 dBm |
| Sender resets / unstable | 30 dBm needs a **5 V ≥ 1 A** supply. From the 3.3 V pin, lower power to 21 dBm |
| OLED blank | Check SDA/SCL, try the SSD1306 line, check I2C address |
| Can't open `sat1.local` | Use the IP address shown on the OLED (mDNS may not work on some Android phones) |

---

## 📁 Project structure

```
├── E220_Sender/
│   └── E220_Sender.ino      # SAT-1: WiFiManager + web page + LoRa TX + OLED
├── E220_Receiver/
│   └── E220_Receiver.ino    # Ground station: LoRa RX + RSSI + OLED
├── images/
│   └── breadboard.jpg
└── README.md
```

---

## ⚠️ Legal note

868 MHz is an ISM band, but power and **duty-cycle limits** depend on your country (e.g. Europe: 25 mW ERP and 1 % duty cycle in most 868 MHz sub-bands). The E220-900T30D can transmit up to 1 W, so check your local regulations and reduce `REG1` power if needed.

---

## 📜 License

MIT – free to use, modify and share. Have fun in orbit! 🚀
