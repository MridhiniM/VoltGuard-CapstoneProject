
#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <math.h>

// =====================================================
// WIFI CONFIGURATION
// =====================================================

const char* WIFI_SSID = "Mridhini";
const char* WIFI_PASSWORD = "9663616167";

// =====================================================
// MQTT CONFIGURATION
// =====================================================

// Updated Windows laptop Wi-Fi IPv4 address
const char* MQTT_SERVER = "172.20.10.6";
constexpr int MQTT_PORT = 1883;

const char* MQTT_TOPIC = "voltguard/telemetry";
const char* MQTT_CLIENT_ID = "VoltGuard_ESP32";

// =====================================================
// HARDWARE PINS
// =====================================================

constexpr int DS18B20_PIN = 4;

// HFS4-2A-05DM SSR control channels
constexpr int SSR_CH1_PIN = 25;
constexpr int SSR_CH2_PIN = 26;

// LOW-level trigger: LOW activates the channel.
// Verify 3.3 V GPIO compatibility before connecting.
constexpr int SSR_ON = LOW;
constexpr int SSR_OFF = HIGH;

// =====================================================
// SENSOR AND NETWORK OBJECTS
// =====================================================

OneWire oneWire(DS18B20_PIN);
DallasTemperature temperatureSensor(&oneWire);

WiFiClient espClient;
PubSubClient mqttClient(espClient);

// =====================================================
// TIMING
// =====================================================

constexpr unsigned long PUBLISH_INTERVAL_MS = 3000;
constexpr unsigned long WIFI_RETRY_INTERVAL_MS = 5000;
constexpr unsigned long MQTT_RETRY_INTERVAL_MS = 3000;

unsigned long lastPublish = 0;
unsigned long lastWiFiAttempt = 0;
unsigned long lastMQTTAttempt = 0;

// =====================================================
// ELECTRICAL TELEMETRY
// NOTE: Electrical values are SIMULATED.
// Temperature is read from the physical DS18B20.
// =====================================================

float voltage = 245.3f;
float current = 0.034f;
float activePower = 8.2f;
float powerFactor = 0.99f;
float energyWh = 272.0f;
float frequency = 50.0f;
float apparentPower = 8.3f;
float reactivePower = 1.2f;

// =====================================================
// RANDOM FLOAT HELPER
// =====================================================

float randomFloat(float minimum, float maximum) {
  return minimum +
         ((float)random(0, 10001) / 10000.0f) *
         (maximum - minimum);
}

// =====================================================
// SSR CONTROL
// =====================================================

void setSSR(int pin, bool turnOn) {
  digitalWrite(pin, turnOn ? SSR_ON : SSR_OFF);
}

void turnLightOn() {
  setSSR(SSR_CH1_PIN, true);
}

void turnLightOff() {
  setSSR(SSR_CH1_PIN, false);
}

// =====================================================
// WIFI CONNECTION
// =====================================================

void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) {
    return;
  }

  Serial.println("[WiFi] Connecting to Mridhini...");

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  unsigned long start = millis();

  while (WiFi.status() != WL_CONNECTED &&
         millis() - start < 15000) {
    delay(500);
    Serial.print(".");
  }

  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("[WiFi] Connected!");

    Serial.print("[WiFi] ESP32 IP: ");
    Serial.println(WiFi.localIP());

    Serial.print("[MQTT] Broker IP: ");
    Serial.println(MQTT_SERVER);

    Serial.print("[MQTT] Port: ");
    Serial.println(MQTT_PORT);
  } else {
    Serial.println("[WiFi] Connection failed");
  }
}

// =====================================================
// MQTT CONNECTION
// =====================================================

void connectMQTT() {
  if (mqttClient.connected() ||
      WiFi.status() != WL_CONNECTED) {
    return;
  }

  Serial.print("[MQTT] Connecting to ");
  Serial.print(MQTT_SERVER);
  Serial.print(":");
  Serial.println(MQTT_PORT);

  if (mqttClient.connect(MQTT_CLIENT_ID)) {
    Serial.println("[MQTT] Connected successfully");
  } else {
    Serial.print("[MQTT] Connection failed. State: ");
    Serial.println(mqttClient.state());
  }
}

// =====================================================
// SIMULATED ELECTRICAL VALUES
// =====================================================

void updateElectricalValues() {
  static float voltageTrend = 245.3f;

  voltageTrend += randomFloat(-0.65f, 0.65f);
  voltageTrend = constrain(voltageTrend, 228.3f, 252.4f);

  voltage = voltageTrend + randomFloat(-0.15f, 0.15f);

  constexpr float BASE_RESISTANCE_OHMS = 7214.0f;

  float loadFactor = randomFloat(0.97f, 1.03f);

  current = (voltage / BASE_RESISTANCE_OHMS) * loadFactor;

  powerFactor = randomFloat(0.98f, 1.00f);

  apparentPower = voltage * current;
  activePower = apparentPower * powerFactor;

  float reactiveSquared =
    apparentPower * apparentPower -
    activePower * activePower;

  reactivePower = sqrtf(fmaxf(0.0f, reactiveSquared));

  frequency = randomFloat(49.9f, 50.1f);
}

// =====================================================
// REAL DS18B20 TEMPERATURE
// =====================================================

float readTemperature() {
  temperatureSensor.requestTemperatures();

  float temperature = temperatureSensor.getTempCByIndex(0);

  if (temperature == DEVICE_DISCONNECTED_C ||
      !isfinite(temperature) ||
      temperature < -55.0f ||
      temperature > 125.0f) {
    Serial.println("[DS18B20] Invalid reading");
    return NAN;
  }

  return temperature;
}

// =====================================================
// PUBLISH MQTT TELEMETRY
// =====================================================

void publishTelemetry() {
  if (!mqttClient.connected()) {
    return;
  }

  float temperature = readTemperature();

  updateElectricalValues();

  static unsigned long previousEnergyUpdate = millis();

  unsigned long now = millis();

  float elapsedHours =
    (now - previousEnergyUpdate) / 3600000.0f;

  energyWh += activePower * elapsedHours;
  previousEnergyUpdate = now;

  char temperatureField[24];

  if (isfinite(temperature)) {
    snprintf(temperatureField, sizeof(temperatureField),
             "%.2f", temperature);
  } else {
    snprintf(temperatureField, sizeof(temperatureField),
             "null");
  }

  char payload[512];

  snprintf(
    payload,
    sizeof(payload),
    "{"
      "\"voltage\":%.2f,"
      "\"current\":%.4f,"
      "\"activePower\":%.2f,"
      "\"powerFactor\":%.3f,"
      "\"energy\":%.3f,"
      "\"frequency\":%.2f,"
      "\"apparentPower\":%.2f,"
      "\"reactivePower\":%.2f,"
      "\"temperature\":%s,"
      "\"pzem_values\":false,"
      "\"true_values\":false"
    "}",
    voltage,
    current,
    activePower,
    powerFactor,
    energyWh,
    frequency,
    apparentPower,
    reactivePower,
    temperatureField
  );

  if (mqttClient.publish(MQTT_TOPIC, payload)) {
    Serial.println();
    Serial.println("========== VOLTGUARD ==========");

    Serial.printf("Voltage        : %.2f V\n", voltage);
    Serial.printf("Current        : %.4f A\n", current);
    Serial.printf("Active Power   : %.2f W\n", activePower);
    Serial.printf("Power Factor   : %.3f\n", powerFactor);
    Serial.printf("Energy         : %.3f Wh\n", energyWh);
    Serial.printf("Frequency      : %.2f Hz\n", frequency);
    Serial.printf("Apparent Power : %.2f VA\n", apparentPower);
    Serial.printf("Reactive Power : %.2f var\n", reactivePower);

    if (isfinite(temperature)) {
      Serial.printf("Temperature    : %.2f C [DS18B20]\n",
                    temperature);
    } else {
      Serial.println("Temperature    : Invalid");
    }

    Serial.println("[MQTT] Telemetry published");
    Serial.println(payload);
    Serial.println("===============================");
  } else {
    Serial.println("[MQTT] Publish failed");
  }
}

// =====================================================
// SETUP
// =====================================================

void setup() {
  Serial.begin(115200);
  delay(1000);

  randomSeed(esp_random());

  Serial.println();
  Serial.println("==================================");
  Serial.println("          VOLTGUARD ESP32");
  Serial.println("==================================");

  // Initialize both SSR outputs OFF.
  pinMode(SSR_CH1_PIN, OUTPUT);
  pinMode(SSR_CH2_PIN, OUTPUT);

  digitalWrite(SSR_CH1_PIN, SSR_OFF);
  digitalWrite(SSR_CH2_PIN, SSR_OFF);

  // Preserve the previous behavior: turn channel 1 ON.
  // Keep the mains load disconnected during initial testing.
  turnLightOn();

  Serial.println("[SSR] CH1 ON command sent to GPIO25");
  Serial.println("[SSR] CH2 remains OFF on GPIO26");

  temperatureSensor.begin();
  temperatureSensor.setResolution(12);

  Serial.print("[DS18B20] Devices detected: ");
  Serial.println(temperatureSensor.getDeviceCount());

  mqttClient.setServer(MQTT_SERVER, MQTT_PORT);
  mqttClient.setBufferSize(512);
  mqttClient.setKeepAlive(30);

  connectWiFi();

  Serial.println("[SYSTEM] Initialization complete");
}

// =====================================================
// MAIN LOOP
// =====================================================

void loop() {
  unsigned long now = millis();

  if (WiFi.status() != WL_CONNECTED &&
      now - lastWiFiAttempt >= WIFI_RETRY_INTERVAL_MS) {
    lastWiFiAttempt = now;
    connectWiFi();
  }

  if (WiFi.status() == WL_CONNECTED &&
      !mqttClient.connected() &&
      now - lastMQTTAttempt >= MQTT_RETRY_INTERVAL_MS) {
    lastMQTTAttempt = now;
    connectMQTT();
  }

  mqttClient.loop();

  if (now - lastPublish >= PUBLISH_INTERVAL_MS) {
    lastPublish = now;
    publishTelemetry();
  }

  delay(10);
}
  