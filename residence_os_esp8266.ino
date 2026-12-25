#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <EEPROM.h>
#include <time.h>

// ==================================================
// 1) WIFI SETTINGS (FILL YOUR OWN)
// ==================================================
const char* WIFI_SSID = "YOUR_WIFI_NAME";
const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";

// ==================================================
// 2) EMQX CLOUD MQTT SETTINGS (FILL YOUR OWN)
// ==================================================
const char* MQTT_HOST = "YOUR_EMQX_BROKER_HOST";
const uint16_t MQTT_PORT = 8883;
const char* MQTT_USER = "YOUR_MQTT_USERNAME";
const char* MQTT_PASS = "YOUR_MQTT_PASSWORD";

const char* TOPIC_STATUS = "residenceos/status";
const char* TOPIC_CMD    = "residenceos/cmd";
const char* TOPIC_AVAIL  = "residenceos/avail"; // Instant LWT online/offline

// ==================================================
// 3) PIN MAPPING (4 Relays + 4 Physical Switches + PIR)
// ==================================================
// Active LOW Relay: LOW = ON, HIGH = OFF
const bool RELAY_ACTIVE_LOW = true;

// Relays: IN1=TX(1), IN2=D6(12), IN3=D7(13), IN4=D5(14)
// Serial is disabled so TX drives IN1 and RX reads SW4 cleanly.
const uint8_t RELAY_PINS[4] = {1, 12, 13, 14};

// Physical 2-Way Switches (connect each switch between pin & GND):
// SW1=D2(4), SW2=D3(0), SW3=D4(2), SW4=RX(3)
// Flipping any switch toggles its relay & updates the app live!
const uint8_t SWITCH_PINS[4] = {4, 0, 2, 3};

// HC-SR501 PIR OUT = D1(5) — add 10k resistor from D1 to GND to prevent ghost triggers
const uint8_t PIR_PIN = 5;

// ==================================================
// 4) STATE & EEPROM CONFIG (Schedules + Power-Cut Restore)
// ==================================================
struct RelaySchedule {
  bool enabled;
  uint8_t onHour;
  uint8_t onMin;
  uint8_t offHour;
  uint8_t offMin;
};

struct SavedConfig {
  uint8_t magic;
  bool restoreOnBoot;
  bool lastRelays[4];
  RelaySchedule sched[4];
};

const uint8_t CONFIG_MAGIC = 0xA6;
SavedConfig cfg;

bool relayState[4] = {false, false, false, false};
bool pirEnabled = true;
bool autoMode = true;
int linkedRelay = 0;               // 0 = Light 1 (TX)
unsigned long autoOffMs = 15000UL; // Default 15 seconds
unsigned long lastMotionMs = 0;
bool motionDetected = false;
bool autoTurnedOn = false;

// Physical Switch debounce tracking
int lastRawSw[4] = {HIGH, HIGH, HIGH, HIGH};
int stableSw[4]  = {HIGH, HIGH, HIGH, HIGH};
unsigned long lastSwChangeMs[4] = {0, 0, 0, 0};
const unsigned long SW_DEBOUNCE_MS = 60UL;

// Quick Countdown / Sleep Timers (millis target; 0 = inactive)
unsigned long timerEndMs[4] = {0, 0, 0, 0};

int lastOnTriggerMin[4] = {-1, -1, -1, -1};
int lastOffTriggerMin[4] = {-1, -1, -1, -1};
unsigned long lastMqttReconnect = 0;
unsigned long lastStatusPub = 0;
bool eepromDirty = false;
unsigned long lastEepromSave = 0;

ESP8266WebServer server(80);
WiFiClientSecure espClient;
PubSubClient mqtt(espClient);

String fmtHHMM(uint8_t h, uint8_t m) {
  char buf[6];
  snprintf(buf, sizeof(buf), "%02u:%02u", h, m);
  return String(buf);
}

bool parseHHMM(const String& str, uint8_t& outH, uint8_t& outM) {
  int sep = str.indexOf(':');
  if (sep < 1) return false;
  int h = str.substring(0, sep).toInt();
  int m = str.substring(sep + 1).toInt();
  if (h < 0 || h > 23 || m < 0 || m > 59) return false;
  outH = (uint8_t)h;
  outM = (uint8_t)m;
  return true;
}

void saveConfigNow() {
  EEPROM.put(0, cfg);
  EEPROM.commit();
  eepromDirty = false;
  lastEepromSave = millis();
}

void loadConfig() {
  EEPROM.begin(160);
  EEPROM.get(0, cfg);
  if (cfg.magic != CONFIG_MAGIC) {
    cfg.magic = CONFIG_MAGIC;
    cfg.restoreOnBoot = false;
    for (int i = 0; i < 4; i++) {
      cfg.lastRelays[i] = false;
      cfg.sched[i].enabled = false;
      cfg.sched[i].onHour = 18;
      cfg.sched[i].onMin = 0;
      cfg.sched[i].offHour = 23;
      cfg.sched[i].offMin = 0;
    }
    saveConfigNow();
  }
}

void applyRelay(int ch, bool on, bool saveState) {
  if (ch < 0 || ch > 3) return;
  relayState[ch] = on;
  if (RELAY_ACTIVE_LOW) {
    digitalWrite(RELAY_PINS[ch], on ? LOW : HIGH);
  } else {
    digitalWrite(RELAY_PINS[ch], on ? HIGH : LOW);
  }
  if (!on) timerEndMs[ch] = 0;
  if (saveState && cfg.lastRelays[ch] != on) {
    cfg.lastRelays[ch] = on;
    eepromDirty = true;
  }
}

unsigned long getRemainingSec() {
  if (!pirEnabled || !autoMode || !autoTurnedOn) return 0;
  unsigned long elapsed = millis() - lastMotionMs;
  if (elapsed >= autoOffMs) return 0;
  return (autoOffMs - elapsed + 999) / 1000;
}

unsigned long getTimerRemSec(int ch) {
  if (ch < 0 || ch > 3 || timerEndMs[ch] == 0) return 0;
  long diff = (long)(timerEndMs[ch] - millis());
  if (diff <= 0) return 0;
  return (unsigned long)((diff + 999) / 1000);
}

bool isTimeSynced() {
  return time(nullptr) > 1700000000UL;
}

String getEspTimeStr() {
  if (!isTimeSynced()) return "";
  time_t now = time(nullptr);
  struct tm* ti = localtime(&now);
  char buf[9];
  snprintf(buf, sizeof(buf), "%02d:%02d:%02d", ti->tm_hour, ti->tm_min, ti->tm_sec);
  return String(buf);
}

String buildStatusJson() {
  String json = "{";
  json += "\"relays\":[";
  for (int i = 0; i < 4; i++) {
    json += (relayState[i] ? "true" : "false");
    if (i < 3) json += ",";
  }
  json += "],\"timers\":[";
  for (int i = 0; i < 4; i++) {
    json += String(getTimerRemSec(i));
    if (i < 3) json += ",";
  }
  json += "],\"restore\":" + String(cfg.restoreOnBoot ? "true" : "false");
  json += ",\"pirEnabled\":" + String(pirEnabled ? "true" : "false");
  json += ",\"motion\":" + String(motionDetected ? "true" : "false");
  json += ",\"autoMode\":" + String(autoMode ? "true" : "false");
  json += ",\"linkedRelay\":" + String(linkedRelay);
  json += ",\"delaySec\":" + String(autoOffMs / 1000);
  json += ",\"remainingSec\":" + String(getRemainingSec());
  json += ",\"autoTurnedOn\":" + String(autoTurnedOn ? "true" : "false");
  json += ",\"timeSynced\":" + String(isTimeSynced() ? "true" : "false");
  json += ",\"espTime\":\"" + getEspTimeStr() + "\"";
  json += ",\"schedules\":[";
  for (int i = 0; i < 4; i++) {
    json += "{\"en\":" + String(cfg.sched[i].enabled ? "true" : "false");
    json += ",\"on\":\"" + fmtHHMM(cfg.sched[i].onHour, cfg.sched[i].onMin) + "\"";
    json += ",\"off\":\"" + fmtHHMM(cfg.sched[i].offHour, cfg.sched[i].offMin) + "\"}";
    if (i < 3) json += ",";
  }
  json += "]}";
  return json;
}

void publishStatus() {
  if (!mqtt.connected()) return;
  String payload = buildStatusJson();
  mqtt.publish(TOPIC_STATUS, payload.c_str(), true);
  lastStatusPub = millis();
}

void sendCorsJson() {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.sendHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
  server.sendHeader("Access-Control-Allow-Headers", "Content-Type");
  server.send(200, "application/json", buildStatusJson());
}

void handleOptions() {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.sendHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
  server.sendHeader("Access-Control-Allow-Headers", "Content-Type");
  server.send(204);
}

void handleMqttCommand(String cmd) {
  cmd.trim();
  if (cmd == "sync") {
    publishStatus();
    return;
  }
  if (cmd.startsWith("relay:")) {
    int p1 = cmd.indexOf(':');
    int p2 = cmd.indexOf(':', p1 + 1);
    if (p1 > 0 && p2 > p1) {
      int ch = cmd.substring(p1 + 1, p2).toInt();
      bool st = cmd.substring(p2 + 1).toInt() == 1;
      applyRelay(ch, st, true);
      if (ch == linkedRelay && !st) autoTurnedOn = false;
      publishStatus();
    }
    return;
  }
  if (cmd.startsWith("scene:")) {
    String bits = cmd.substring(6);
    if (bits.length() == 4) {
      bool anyOffLinked = false;
      for (int i = 0; i < 4; i++) {
        bool st = bits.charAt(i) == '1';
        applyRelay(i, st, true);
        if (i == linkedRelay && !st) anyOffLinked = true;
      }
      if (anyOffLinked) autoTurnedOn = false;
      publishStatus();
    }
    return;
  }
  if (cmd.startsWith("all:")) {
    bool st = cmd.substring(4).toInt() == 1;
    for (int i = 0; i < 4; i++) applyRelay(i, st, true);
    if (!st) autoTurnedOn = false;
    publishStatus();
    return;
  }
  if (cmd.startsWith("timer:")) {
    int p1 = cmd.indexOf(':');
    int p2 = cmd.indexOf(':', p1 + 1);
    if (p1 > 0 && p2 > p1) {
      int ch = constrain(cmd.substring(p1 + 1, p2).toInt(), 0, 3);
      int mins = constrain(cmd.substring(p2 + 1).toInt(), 0, 360);
      if (mins == 0) {
        timerEndMs[ch] = 0;
      } else {
        applyRelay(ch, true, true);
        timerEndMs[ch] = millis() + ((unsigned long)mins * 60000UL);
      }
      publishStatus();
    }
    return;
  }
  if (cmd.startsWith("restore:")) {
    cfg.restoreOnBoot = cmd.substring(8).toInt() == 1;
    saveConfigNow();
    publishStatus();
    return;
  }
  if (cmd.startsWith("pir:")) {
    pirEnabled = cmd.substring(4).toInt() == 1;
    if (!pirEnabled) {
      motionDetected = false;
      autoTurnedOn = false;
    }
    publishStatus();
    return;
  }
  if (cmd.startsWith("auto:")) {
    int p1 = cmd.indexOf(':');
    int p2 = cmd.indexOf(':', p1 + 1);
    int p3 = cmd.indexOf(':', p2 + 1);
    if (p1 > 0 && p2 > p1 && p3 > p2) {
      autoMode = cmd.substring(p1 + 1, p2).toInt() == 1;
      linkedRelay = constrain(cmd.substring(p2 + 1, p3).toInt(), 0, 3);
      autoOffMs = constrain(cmd.substring(p3 + 1).toInt(), 5, 120) * 1000UL;
      if (!autoMode) autoTurnedOn = false;
      publishStatus();
    }
    return;
  }
  if (cmd.startsWith("sched:")) {
    int p1 = cmd.indexOf(':');
    int p2 = cmd.indexOf(':', p1 + 1);
    int p3 = cmd.indexOf(':', p2 + 1);
    if (p1 > 0 && p2 > p1 && p3 > p2) {
      int ch = constrain(cmd.substring(p1 + 1, p2).toInt(), 0, 3);
      bool en = cmd.substring(p2 + 1, p3).toInt() == 1;
      String rest = cmd.substring(p3 + 1);
      int mid = rest.indexOf('|');
      if (mid > 0) {
        String onStr = rest.substring(0, mid);
        String offStr = rest.substring(mid + 1);
        uint8_t h, m;
        cfg.sched[ch].enabled = en;
        if (parseHHMM(onStr, h, m)) { cfg.sched[ch].onHour = h; cfg.sched[ch].onMin = m; }
        if (parseHHMM(offStr, h, m)) { cfg.sched[ch].offHour = h; cfg.sched[ch].offMin = m; }
        lastOnTriggerMin[ch] = -1;
        lastOffTriggerMin[ch] = -1;
        saveConfigNow();
        publishStatus();
      }
    }
    return;
  }
}

void mqttCallback(char* topic, byte* payload, unsigned int length) {
  String msg;
  msg.reserve(length + 1);
  for (unsigned int i = 0; i < length; i++) {
    msg += (char)payload[i];
  }
  handleMqttCommand(msg);
}

void reconnectMqtt() {
  if (mqtt.connected()) return;
  if (millis() - lastMqttReconnect < 5000UL) return;
  lastMqttReconnect = millis();

  String clientId = "ResidenceOS-ESP8266-" + String(ESP.getChipId(), HEX);
  if (mqtt.connect(clientId.c_str(), MQTT_USER, MQTT_PASS, TOPIC_AVAIL, 1, true, "offline")) {
    mqtt.publish(TOPIC_AVAIL, "online", true);
    mqtt.subscribe(TOPIC_CMD);
    publishStatus();
  }
}

bool checkPhysicalSwitches() {
  bool changed = false;
  unsigned long now = millis();
  for (int i = 0; i < 4; i++) {
    int reading = digitalRead(SWITCH_PINS[i]);
    if (reading != lastRawSw[i]) {
      lastSwChangeMs[i] = now;
      lastRawSw[i] = reading;
    }
    if ((now - lastSwChangeMs[i]) >= SW_DEBOUNCE_MS) {
      if (reading != stableSw[i]) {
        stableSw[i] = reading;
        // 2-Way Toggle: flipping the wall switch ON->OFF or OFF->ON toggles the relay!
        bool nextState = !relayState[i];
        applyRelay(i, nextState, true);
        if (i == linkedRelay && !nextState) autoTurnedOn = false;
        changed = true;
      }
    }
  }
  return changed;
}

void checkSchedules() {
  if (!isTimeSynced()) return;
  time_t now = time(nullptr);
  struct tm* ti = localtime(&now);
  int curMin = ti->tm_hour * 60 + ti->tm_min;
  bool changed = false;

  for (int i = 0; i < 4; i++) {
    if (!cfg.sched[i].enabled) continue;
    int onMin = cfg.sched[i].onHour * 60 + cfg.sched[i].onMin;
    int offMin = cfg.sched[i].offHour * 60 + cfg.sched[i].offMin;

    if (curMin == onMin && lastOnTriggerMin[i] != curMin) {
      lastOnTriggerMin[i] = curMin;
      applyRelay(i, true, true);
      changed = true;
    }
    if (curMin == offMin && lastOffTriggerMin[i] != curMin) {
      lastOffTriggerMin[i] = curMin;
      applyRelay(i, false, true);
      if (i == linkedRelay) autoTurnedOn = false;
      changed = true;
    }
  }
  if (changed) publishStatus();
}

void checkTimers() {
  bool changed = false;
  for (int i = 0; i < 4; i++) {
    if (timerEndMs[i] != 0 && (long)(millis() - timerEndMs[i]) >= 0) {
      timerEndMs[i] = 0;
      applyRelay(i, false, true);
      if (i == linkedRelay) autoTurnedOn = false;
      changed = true;
    }
  }
  if (changed) publishStatus();
}

const char LOCAL_INFO_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head><meta charset="UTF-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Residence OS</title>
<style>body{font-family:system-ui,sans-serif;background:#07080b;color:#f5f3ef;display:flex;align-items:center;justify-content:center;min-height:100vh;padding:20px;text-align:center}
.box{background:#12151d;border:1px solid #e2be7d44;border-radius:18px;padding:26px;max-width:360px}h1{color:#e2be7d;font-size:20px;margin-bottom:8px}p{color:#9b9da6;font-size:13px;line-height:1.5}</style>
</head><body><div class="box"><h1>Residence OS Cloud Node</h1><p>ESP8266 running with 4 Physical 2-Way Switches, Instant LWT, Sleep Timers &amp; Power-Cut Memory.</p></div></body></html>
)rawliteral";

void setup() {
  // Serial disabled so TX(GPIO 1) drives Relay IN1 & RX(GPIO 3) reads SW4
  loadConfig();
  pinMode(PIR_PIN, INPUT);

  for (int i = 0; i < 4; i++) {
    pinMode(RELAY_PINS[i], OUTPUT);
    bool bootState = cfg.restoreOnBoot ? cfg.lastRelays[i] : false;
    applyRelay(i, bootState, false);

    // Physical switch inputs (connect switch between pin and GND)
    pinMode(SWITCH_PINS[i], INPUT_PULLUP);
    int initSw = digitalRead(SWITCH_PINS[i]);
    lastRawSw[i] = initSw;
    stableSw[i]  = initSw;
  }

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  // Keep physical switches working even while WiFi is connecting!
  unsigned long wifiWait = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - wifiWait < 15000UL)) {
    checkPhysicalSwitches();
    delay(50);
  }

  configTime(19800, 0, "pool.ntp.org", "time.nist.gov");

  espClient.setInsecure();
  espClient.setBufferSizes(1024, 512);
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setBufferSize(768);
  mqtt.setKeepAlive(20);
  mqtt.setCallback(mqttCallback);

  // Local HTTP fallback endpoints
  server.on("/", []() { server.send_P(200, "text/html", LOCAL_INFO_HTML); });
  server.on("/status", HTTP_OPTIONS, handleOptions);
  server.on("/status", HTTP_GET, []() { sendCorsJson(); });
  server.on("/relay", HTTP_OPTIONS, handleOptions);
  server.on("/relay", HTTP_GET, []() {
    if (server.hasArg("ch") && server.hasArg("state")) {
      int ch = server.arg("ch").toInt();
      bool st = server.arg("state").toInt() == 1;
      applyRelay(ch, st, true);
      if (ch == linkedRelay && !st) autoTurnedOn = false;
      publishStatus();
    }
    sendCorsJson();
  });
  server.on("/all", HTTP_OPTIONS, handleOptions);
  server.on("/all", HTTP_GET, []() {
    if (server.hasArg("state")) {
      bool st = server.arg("state").toInt() == 1;
      for (int i = 0; i < 4; i++) applyRelay(i, st, true);
      if (!st) autoTurnedOn = false;
      publishStatus();
    }
    sendCorsJson();
  });
  server.on("/timer", HTTP_OPTIONS, handleOptions);
  server.on("/timer", HTTP_GET, []() {
    if (server.hasArg("ch") && server.hasArg("min")) {
      int ch = constrain(server.arg("ch").toInt(), 0, 3);
      int mins = constrain(server.arg("min").toInt(), 0, 360);
      if (mins == 0) timerEndMs[ch] = 0;
      else { applyRelay(ch, true, true); timerEndMs[ch] = millis() + ((unsigned long)mins * 60000UL); }
      publishStatus();
    }
    sendCorsJson();
  });
  server.on("/restore", HTTP_OPTIONS, handleOptions);
  server.on("/restore", HTTP_GET, []() {
    if (server.hasArg("enabled")) {
      cfg.restoreOnBoot = server.arg("enabled").toInt() == 1;
      saveConfigNow();
      publishStatus();
    }
    sendCorsJson();
  });
  server.on("/pir", HTTP_OPTIONS, handleOptions);
  server.on("/pir", HTTP_GET, []() {
    if (server.hasArg("enabled")) {
      pirEnabled = server.arg("enabled").toInt() == 1;
      if (!pirEnabled) { motionDetected = false; autoTurnedOn = false; }
      publishStatus();
    }
    sendCorsJson();
  });
  server.on("/auto", HTTP_OPTIONS, handleOptions);
  server.on("/auto", HTTP_GET, []() {
    if (server.hasArg("enabled")) autoMode = server.arg("enabled").toInt() == 1;
    if (server.hasArg("relay")) linkedRelay = constrain(server.arg("relay").toInt(), 0, 3);
    if (server.hasArg("delay")) autoOffMs = constrain(server.arg("delay").toInt(), 5, 120) * 1000UL;
    if (!autoMode) autoTurnedOn = false;
    publishStatus();
    sendCorsJson();
  });
  server.on("/schedule", HTTP_OPTIONS, handleOptions);
  server.on("/schedule", HTTP_GET, []() {
    if (server.hasArg("ch")) {
      int ch = constrain(server.arg("ch").toInt(), 0, 3);
      if (server.hasArg("en")) cfg.sched[ch].enabled = server.arg("en").toInt() == 1;
      uint8_t h, m;
      if (server.hasArg("on") && parseHHMM(server.arg("on"), h, m)) { cfg.sched[ch].onHour = h; cfg.sched[ch].onMin = m; }
      if (server.hasArg("off") && parseHHMM(server.arg("off"), h, m)) { cfg.sched[ch].offHour = h; cfg.sched[ch].offMin = m; }
      lastOnTriggerMin[ch] = -1;
      lastOffTriggerMin[ch] = -1;
      saveConfigNow();
      publishStatus();
    }
    sendCorsJson();
  });

  server.begin();
}

void loop() {
  // 1) Physical wall switches work INSTANTLY (even if internet/WiFi is OFF!)
  bool changed = checkPhysicalSwitches();

  // 2) Keep cloud & local server responsive
  server.handleClient();
  if (WiFi.status() == WL_CONNECTED) {
    reconnectMqtt();
    mqtt.loop();
  }
  checkSchedules();
  checkTimers();

  if (eepromDirty && cfg.restoreOnBoot && (millis() - lastEepromSave >= 3000UL)) {
    saveConfigNow();
  }

  // 3) PIR Motion Sensor Auto-Link
  if (!pirEnabled) {
    if (motionDetected || autoTurnedOn) {
      motionDetected = false;
      autoTurnedOn = false;
      changed = true;
    }
  } else {
    int pirVal = digitalRead(PIR_PIN);
    if (pirVal == HIGH) {
      if (!motionDetected) changed = true;
      motionDetected = true;
      lastMotionMs = millis();
      if (autoMode && !relayState[linkedRelay]) {
        applyRelay(linkedRelay, true, false);
        autoTurnedOn = true;
        changed = true;
      }
    } else {
      if (motionDetected) changed = true;
      motionDetected = false;
      if (autoMode && autoTurnedOn && (millis() - lastMotionMs >= autoOffMs)) {
        applyRelay(linkedRelay, false, false);
        autoTurnedOn = false;
        changed = true;
      }
    }
  }

  if (changed || (millis() - lastStatusPub >= 5000UL)) {
    publishStatus();
  }
}
