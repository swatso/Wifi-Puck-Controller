#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <LittleFS.h>
#include <PubSubClient.h>
#include <Servo.h>
#include <cstring>

#define SERVO_1_PIN D1
#define SERVO_2_PIN D2
#define SERVO_POWER_PIN D5
#define POWER_ON_PIN D6

#define SERVO_1_OFF_US 900
#define SERVO_1_ON_US 1225
#define SERVO_2_OFF_US 1000
#define SERVO_2_ON_US 1350

namespace {
constexpr unsigned long moveDurationMs = 2000;
// Allow a complete target pulse even if the waveform was mid-cycle when updated.
constexpr unsigned long finalPulseMs = 2 * (REFRESH_INTERVAL / 1000);
constexpr unsigned long reconnectIntervalMs = 5000;
constexpr unsigned long batteryIntervalMs = 60000;
constexpr unsigned long keepAliveTimeoutMs = 5UL * 60UL * 1000UL;
constexpr uint64_t deepSleepDurationUs = 60ULL * 1000000ULL;
const char *const attachTopic = "node2B/Attach";
const char *const keepAliveTopic = "node2B/KeepAlive";
const char *const batteryTopic = "node2B/Battery";
const char *const uptimeTopic = "node2B/UpTime";
const char *const rssiTopic = "node2B/RSSI";
const char *const statusTopic = "node2B/Status";
const char *const errorTopic = "node2B/Error";
const IPAddress mqttServer(192, 168, 0, 2);

struct ServoState {
  Servo servo;
  int pin;
  int current;
  int start;
  int target;
  int off;
  int on;
};

ServoState servos[] = {
    {Servo(), SERVO_1_PIN, SERVO_1_OFF_US, SERVO_1_OFF_US, SERVO_1_OFF_US,
     SERVO_1_OFF_US, SERVO_1_ON_US},
    {Servo(), SERVO_2_PIN, SERVO_2_OFF_US, SERVO_2_OFF_US, SERVO_2_OFF_US,
     SERVO_2_OFF_US, SERVO_2_ON_US},
};

WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);
String hostname;
String ssid;
String password;
bool wifiConfigured = false;
bool moving = false;
bool settling = false;
int nodeStatus = 0;
int nodeError = 0;
bool statusPending = false;
bool errorPending = false;
unsigned long moveStarted = 0;
unsigned long settlingStarted = 0;
unsigned long lastWifiAttempt = 0;
unsigned long lastMqttAttempt = 0;
unsigned long lastBatteryPublish = 0;
unsigned long lastStatusAttempt = 0;
unsigned long lastErrorAttempt = 0;
unsigned long lastKeepAlive = 0;
bool sleeping = false;

void publishNodeValue(const char *topic, int value, bool &pending,
                      unsigned long &lastAttempt) {
  char payload[sizeof(int) * 3 + 3];
  snprintf(payload, sizeof(payload), "%d", value);
  lastAttempt = millis();
  pending = !mqtt.publish(topic, payload, false);
  if (pending) {
    Serial.print("Failed to publish ");
    Serial.println(topic);
  }
}

void setNodeValue(int &current, int value, const char *topic, bool &pending,
                  unsigned long &lastAttempt) {
  if (current == value) {
    return;
  }
  current = value;
  pending = true;
  if (mqtt.connected()) {
    publishNodeValue(topic, current, pending, lastAttempt);
  }
}

void setNodeStatus(int status) {
  setNodeValue(nodeStatus, status, statusTopic, statusPending, lastStatusAttempt);
}

void setNodeError(int error) {
  setNodeValue(nodeError, error, errorTopic, errorPending, lastErrorAttempt);
}

void enterDeepSleep() {
  sleeping = true;
  digitalWrite(SERVO_POWER_PIN, LOW);
  ESP.deepSleep(deepSleepDurationUs);
}

bool checkKeepAlive(unsigned long now) {
  if (!sleeping && now - lastKeepAlive >= keepAliveTimeoutMs) {
    Serial.println("Keep-alive timeout.");
    enterDeepSleep();
  }
  return !sleeping;
}

bool readConfig(const char *path, String &value, size_t maxLength) {
  File file = LittleFS.open(path, "r");
  if (!file || file.size() > maxLength + 2) {
    return false;
  }
  value = file.readString();
  while (value.endsWith("\n") || value.endsWith("\r")) {
    value.remove(value.length() - 1);
  }
  return value.length() <= maxLength;
}

void updateServos(unsigned long now) {
  if (!moving) {
    return;
  }
  if (settling) {
    if (now - settlingStarted >= finalPulseMs) {
      for (auto &state : servos) {
        state.servo.detach();
      }
      moving = false;
      settling = false;
    }
    return;
  }
  unsigned long elapsed = now - moveStarted;
  if (elapsed >= moveDurationMs) {
    elapsed = moveDurationMs;
    settling = true;
    settlingStarted = now;
  }
  for (auto &state : servos) {
    state.current = state.start +
                    (state.target - state.start) * static_cast<long>(elapsed) /
                        static_cast<long>(moveDurationMs);
    if (state.servo.attached()) {
      state.servo.writeMicroseconds(state.current);
    }
  }
}

void onMessage(char *topic, byte *payload, unsigned int length) {
  unsigned long now = millis();
  if (!checkKeepAlive(now)) {
    return;
  }
  if (std::strcmp(topic, keepAliveTopic) == 0) {
    if (length > 0 && payload[0] == 'T') {
      lastKeepAlive = now;
    }
    return;
  }
  for (unsigned int i = 0; i < length; i++) {
  }
  if (std::strcmp(topic, attachTopic) != 0) {
    return;
  }
  
  updateServos(now);
  bool raise = length > 0 && payload[0] == 'T';
  bool targetChanged = false;
  for (auto &state : servos) {
    if (state.target != (raise ? state.on : state.off)) {
      targetChanged = true;
    }
  }
  if (!targetChanged) {
    return;
  }

  moving = false;
  settling = false;
  for (auto &state : servos) {
    state.start = state.current;
    state.target = raise ? state.on : state.off;
    if (state.current != state.target) {
      if (!state.servo.attached()) {
        state.servo.attach(state.pin, 200, 3000, state.current);
      }
      moving = true;
    } else {
      state.servo.detach();
    }
  }
  moveStarted = now;
}

void connectWifi() {
  WiFi.begin(ssid.c_str(), password.c_str());
  lastWifiAttempt = millis();
}
}  // namespace

void setup() {
  Serial.begin(115200);
  pinMode(POWER_ON_PIN, INPUT);

  if (digitalRead(POWER_ON_PIN) != HIGH) {
    enterDeepSleep();
    return;
  }
  lastKeepAlive = millis();
  sleeping = false;
  digitalWrite(SERVO_POWER_PIN, LOW);
  pinMode(SERVO_POWER_PIN, OUTPUT);
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, HIGH);
  servos[0].servo.attach(SERVO_1_PIN, 200, 3000, SERVO_1_OFF_US);
  servos[1].servo.attach(SERVO_2_PIN, 200, 3000, SERVO_2_OFF_US);
  digitalWrite(SERVO_POWER_PIN, HIGH);
  moveStarted = millis();
  moving = true;

  if (LittleFS.begin() &&
      readConfig("/host.txt", hostname, 32) && hostname.length() > 0 &&
      readConfig("/ssid.txt", ssid, 32) && ssid.length() > 0 &&
      readConfig("/pass.txt", password, 64)) {
    wifiConfigured = true;
    WiFi.mode(WIFI_STA);
    WiFi.hostname(hostname);
    connectWifi();
  }
  mqtt.setServer(mqttServer, 1883);
  mqtt.setCallback(onMessage);
  setNodeStatus(2);
  setNodeError(0);
}

void loop() {
  unsigned long now = millis();
  if (!checkKeepAlive(now)) {
    return;
  }
  updateServos(now);

  bool wifiConnected = WiFi.status() == WL_CONNECTED;
  digitalWrite(LED_BUILTIN, wifiConnected ? LOW : HIGH);
  if (!wifiConnected) {
    if (wifiConfigured && now - lastWifiAttempt >= reconnectIntervalMs)connectWifi();
    return;
  }

  if (!mqtt.connected()) {
    if (!moving && now - lastMqttAttempt >= reconnectIntervalMs) {
      lastMqttAttempt = now;
      if (mqtt.connect(hostname.c_str(), statusTopic, 0, false, "0")) {
        if (!mqtt.subscribe(attachTopic) || !mqtt.subscribe(keepAliveTopic)) {
          mqtt.disconnect();
        } else {
          statusPending = true;
          lastStatusAttempt = millis() - reconnectIntervalMs;
          errorPending = true;
          lastErrorAttempt = millis() - reconnectIntervalMs;
        }
      }
    }
    return;
  }

  mqtt.loop();
  if (sleeping) {
    return;
  }
  now = millis();
  if (now - lastBatteryPublish >= batteryIntervalMs) {
    char battery[6];
    char uptime[12];
    char rssi[12];
    dtostrf(analogRead(A0) * 0.005122f, 0, 2, battery);
    mqtt.publish(batteryTopic, battery);
    snprintf(uptime, sizeof(uptime), "%lu", millis() / 60000UL);
    snprintf(rssi, sizeof(rssi), "%d", WiFi.RSSI());
    mqtt.publish(uptimeTopic, uptime);
    mqtt.publish(rssiTopic, rssi);
    publishNodeValue(statusTopic, nodeStatus, statusPending, lastStatusAttempt);
    publishNodeValue(errorTopic, nodeError, errorPending, lastErrorAttempt);
    lastBatteryPublish = now;
  } else {
    if (statusPending && now - lastStatusAttempt >= reconnectIntervalMs) {
      publishNodeValue(statusTopic, nodeStatus, statusPending, lastStatusAttempt);
    }
    if (errorPending && now - lastErrorAttempt >= reconnectIntervalMs) {
      publishNodeValue(errorTopic, nodeError, errorPending, lastErrorAttempt);
    }
  }
}
