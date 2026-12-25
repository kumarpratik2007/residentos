# Residence OS — ESP8266 Smart Home Automation

A custom **ESP8266 NodeMCU** smart home automation system powered by **EMQX Cloud Serverless MQTT**, a **4-channel active-LOW relay module**, an **HC-SR501 PIR motion sensor**, and a mobile-friendly web/Android dashboard (**MIT App Inventor APK**).

---

## Key Features
- **Real-time Cloud Control** via EMQX Cloud Serverless MQTT (`8883` TLS for ESP8266, `8084` WSS for app/browser)
- **Instant Online/Offline Status** using MQTT Last Will & Testament (`residenceos/avail`)
- **4-Channel Relay Control** (`Light 1`, `Ceiling Fan`, `Light 2`, `5-Pin Socket`)
- **HC-SR501 PIR Motion Security** with adjustable hold timer and auto-link relay option
- **Quick Sleep Countdown Timers** (`5m`, `15m`, `30m`, `60m`, `120m`)
- **Power-Cut Restore** saved in EEPROM (`Safe All-OFF` or `Restore Last State`)
- **Daily IST Schedules** and local HTTP fallback

---

## Step 1: Arduino IDE Setup
1. **Install Arduino IDE** (2.x recommended) on your PC/laptop.
2. Open **File → Preferences** and paste this URL into **Additional boards manager URLs**:
   ```text
   https://arduino.esp8266.com/stable/package_esp8266com_index.json
   ```
3. Go to **Tools → Board → Boards Manager...**, search for **`esp8266`**, and install **`esp8266 by ESP8266 Community`**.
4. Go to **Sketch → Include Library → Manage Libraries...**, search for **`PubSubClient`**, and install **`PubSubClient by Nick O'Leary`**.
   *(The other libraries — `ESP8266WiFi`, `ESP8266WebServer`, `WiFiClientSecure`, `EEPROM`, and `time` — are already built into the ESP8266 core.)*
5. Select your board: **Tools → Board → esp8266 → NodeMCU 1.0 (ESP-12E Module)**.

---

## Step 2: Configure & Upload the Code
1. Download and open **`residence_os_esp8266.ino`** in Arduino IDE.
2. Update your WiFi and EMQX Cloud details at the top of the sketch (from Step 3 below):
   ```cpp
   const char* WIFI_SSID = "YOUR_WIFI_NAME";
   const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";

   const char* MQTT_HOST = "YOUR_EMQX_BROKER_HOST";
   const uint16_t MQTT_PORT = 8883;
   const char* MQTT_USER = "YOUR_MQTT_USERNAME";
   const char* MQTT_PASS = "YOUR_MQTT_PASSWORD";
   ```
3. Connect your NodeMCU via a **data-capable Micro-USB cable** and select the correct COM port under **Tools → Port**.
   *(If no port appears, install the **CH340** or **CP2102** USB driver matching your NodeMCU board.)*
4. Click **Upload**.
   > **Upload Tip:** Because `TX (GPIO 1)` controls **Relay IN1**, temporarily unplug the **`TX → IN1`** wire if uploading fails (`Failed to connect to ESP8266`), then plug it back in after upload completes.

---

## Step 3: EMQX Cloud Server Configuration
1. Sign up for a free account on **EMQX Cloud** and create a **Serverless** deployment.
2. Once the deployment is running, copy your **Broker Address (Host)** from the Overview page (for example: `xxxxxxxx.ala.us-east-1.emqxsl.com`).
   - **ESP8266 MQTT TLS Port:** `8883`
   - **App / Browser WebSocket (WSS) Port:** `8084` (path: `/mqtt`)
3. Open **Access Control → Authentication** in your EMQX deployment and **Add** a Username & Password (use a strong password — never commit your real password to a public GitHub repo).
4. Paste the Host, Username, and Password into **`residence_os_esp8266.ino`** (Step 2).
5. Open **`dashboard.html`** and replace `YOUR_EMQX_BROKER_HOST` with your broker host:
   ```javascript
   var MQTT_WSS_URL = 'wss://YOUR_EMQX_BROKER_HOST:8084/mqtt';
   ```
6. Open `dashboard.html` in a browser (or load it inside your **MIT App Inventor** WebViewer), sign in with your EMQX Username & Password, and verify both **`Cloud Online`** and **`ESP Online`** turn green.

---

## Step 4: Final Wiring Diagram

![Residence OS Final Soldering Wiring Diagram](residence_os_final_wiring_diagram.png)

### NodeMCU Pin Mapping (Active-LOW Relay, Serial Disabled)

| Component | Module Pin | NodeMCU Pin | GPIO |
| :--- | :--- | :--- | :--- |
| Relay K1 (Light 1) | `IN1` | `TX` | `GPIO 1` |
| Relay K2 (Ceiling Fan) | `IN2` | `D6` | `GPIO 12` |
| Relay K3 (Light 2) | `IN3` | `D7` | `GPIO 13` |
| Relay K4 (5-Pin Socket) | `IN4` | `D5` | `GPIO 14` |
| PIR Sensor (HC-SR501) | `OUT` | `D1` | `GPIO 5` |
| Power (`5V / 2A` Adapter) | `VCC` | `Vin (5V)` | — |
| Common Ground | `GND` | `GND` | — |

### Essential Hardware & Safety Tips
- **10kΩ Pull-Down Resistor (`D1 → GND`):** ESP8266 `GPIO 5 (D1)` has no internal pull-down resistor. Soldering a **`10kΩ` resistor** between `D1` and `GND` prevents floating/ghost motion triggers when the PIR wire is loose or idle.
- **Removable `TX` Jumper:** Put a female header/jumper on `TX → IN1` so future code uploads take 2 seconds.
- **Optional Stability Capacitor:** Add a **`470µF / 10V`** electrolytic capacitor across `5V (Vin)` and `GND` (`+` leg to `5V`, stripe `−` leg to `GND`).
- **220V AC Safety:** Always turn **OFF the main MCB** before wiring AC loads (lights, fan, socket) to the relay output terminals.

---

## Repository Files
- `residence_os_esp8266.ino` — ESP8266 firmware (credentials removed for public safety)
- `residence_os_final_wiring_diagram.png` — Final soldering wiring diagram (no physical switches)
- `dashboard.html` — Mobile-ready Residence OS MQTT control UI *(upload manually if not present yet)*

---
**Made by Kumar Pratik**
