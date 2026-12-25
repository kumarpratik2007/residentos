# Residence OS — ESP8266 Smart Home Automation

A custom **ESP8266 NodeMCU** smart home automation system powered by **EMQX Cloud Serverless MQTT**, a **4-channel active-LOW relay module**, an **HC-SR501 PIR motion sensor**, and a mobile-friendly web/Android dashboard (**MIT App Inventor APK**).

## Features
- **Real-time Cloud Control** via EMQX Cloud MQTT over TLS (`8883` for ESP8266, `8084` WSS for app/browser)
- **Instant Online/Offline Status** using MQTT Last Will & Testament (`residenceos/avail`)
- **4-Channel Relay Control** (`Light 1`, `Ceiling Fan`, `Light 2`, `5-Pin Socket`)
- **HC-SR501 PIR Motion Security** with adjustable hold timer and auto-link relay option
- **Sleep Countdown Timers** (`5m`, `15m`, `30m`, `60m`, `120m`)
- **Power-Cut Restore** stored in EEPROM (`Safe All-OFF` or `Restore Last State`)
- **Daily IST Schedules** and optional local HTTP fallback

## Wiring Diagram
![Residence OS Final Soldering Wiring Diagram](residence_os_final_wiring_diagram.png)

## NodeMCU Pin Mapping (Active-LOW Relay, Serial Disabled)

| Component | Module Pin | NodeMCU Pin | GPIO |
| :--- | :--- | :--- | :--- |
| Relay K1 (Light 1) | `IN1` | `TX` | `GPIO 1` |
| Relay K2 (Ceiling Fan) | `IN2` | `D6` | `GPIO 12` |
| Relay K3 (Light 2) | `IN3` | `D7` | `GPIO 13` |
| Relay K4 (5-Pin Socket) | `IN4` | `D5` | `GPIO 14` |
| PIR Sensor (HC-SR501) | `OUT` | `D1` | `GPIO 5` |
| Power | `VCC` | `Vin (5V)` | — |
| Common Ground | `GND` | `GND` | — |

> **Hardware Tip:** Add a **`10kΩ` pull-down resistor** between `D1` (`PIR OUT`) and `GND` to eliminate floating ghost motion triggers. Keep a removable jumper on `TX → IN1` so Arduino IDE uploads stay easy.

## Setup
1. **Configure Firmware:** Open `residence_os_esp8266.ino` in Arduino IDE and replace:
   - `YOUR_WIFI_NAME` / `YOUR_WIFI_PASSWORD`
   - `YOUR_EMQX_BROKER_HOST` / `YOUR_MQTT_USERNAME` / `YOUR_MQTT_PASSWORD`
2. **Upload to NodeMCU:** Select **NodeMCU 1.0 (ESP-12E Module)** and upload (temporarily unplug `TX` if upload fails).
3. **Configure App:** Replace `YOUR_EMQX_BROKER_HOST` in `dashboard.html` with your EMQX Serverless WSS endpoint, then load it in MIT App Inventor WebViewer or any browser.

## Files
- `residence_os_esp8266.ino` — ESP8266 firmware (credentials removed for public safety)
- `dashboard.html` — Mobile-ready Residence OS MQTT control app UI
- `residence_os_final_wiring_diagram.png` — Final soldering wiring diagram (no physical switches)

---
**Made by Kumar Pratik**
