// =============================================================================
// FarmOS Node Firmware — Poultry Scope
// Section  : Broiler_House_A
// Node ID  : ESP32_Poultry_Node_1
// Board    : ESP32 Dev Module
// Author   : FarmOS / KTS Technologies
// Version  : 1.1.0
//
// Sensors  : 2x DHT11, HC-SR04 Ultrasonic, IR Sensor (Feeder Presence)
// Actuators: 4x Servo Motors (Vent Flap, Feeder Gate, Water Valve, Lamp Shade)
// Comms    : WiFi + MQTT (PubSubClient)
//
// FEEDING LOGIC (v1.1):
//   IR sensor mounted AT the feeder detects bird presence.
//   If a bird stays at the feeder for IR_DWELL_MS (3 seconds), the feeder
//   gate servo opens for FEEDER_DISPENSE_MS (1 second) to drop a measured
//   feed portion. A cooldown timer (FEEDER_COOLDOWN_MS = 30s) prevents
//   re-triggering while the bird eats, avoiding overfeeding.
//   All feed events are counted and reported in telemetry.
//
// FUTURE ROADMAP:
//   - pH probe on water inlet line (water quality / toxicity detection)
//   - Auto-drain + auto-fill smart drinker system
//   - Per-bird weight tracking (load cell under feeder)
// =============================================================================

#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <DHT.h>
#include <ESP32Servo.h>

// =============================================================================
// ─── CONFIGURATION — EDIT THESE ──────────────────────────────────────────────
// =============================================================================

// WiFi Credentials
const char* WIFI_SSID     = "Slow";
const char* WIFI_PASSWORD = "123456789";

// MQTT Broker — Your PC's local IP running FarmOS (find it with ipconfig)
const char* MQTT_BROKER   = "172.20.10.4";   // <-- Change this to your PC's IP
const int   MQTT_PORT     = 1883;
const char* MQTT_USER     = "";                // Leave blank if no auth on Mosquitto
const char* MQTT_PASS     = "";

// FarmOS Node Identity
const char* NODE_ID       = "ESP32_Poultry_Node_1";
const char* SCOPE         = "Poultry";
const char* SECTION       = "Broiler_House_A";
const char* ITEM_TYPE     = "Broiler_Chicken";
const char* AUTH_KEY      = "my_secret_farm_key_123"; // Must match farm_config.json

// MQTT Topics
const char* TOPIC_TELEMETRY     = "Poultry/Broiler_House_A/ESP32_Poultry_Node_1/Telemetry";
const char* TOPIC_COMMAND       = "Poultry/Broiler_House_A/ESP32_Poultry_Node_1/Command";
const char* TOPIC_FEED_EVENT    = "Poultry/Broiler_House_A/ESP32_Poultry_Node_1/FeedEvent";

// Telemetry interval (ms) — environmental data sent every 5 seconds
const unsigned long TELEMETRY_INTERVAL_MS = 5000;

// =============================================================================
// ─── GPIO PIN DEFINITIONS ────────────────────────────────────────────────────
// =============================================================================

// DHT11 Sensors
#define DHT1_PIN        4     // Zone ambient sensor
#define DHT2_PIN        5     // Feeder area sensor
#define DHT_TYPE        DHT11

// HC-SR04 Ultrasonic (Water Trough Level)
#define ULTRASONIC_TRIG 18
#define ULTRASONIC_ECHO 19

// IR Sensor — mounted directly AT the feeder pointing across the feeder tray
// When a bird's head breaks the IR beam: pin goes LOW (active LOW module)
#define IR_FEEDER_PIN   34    // GPIO34 = input-only pin on ESP32, perfect for IR

// Servo Motors
#define SERVO1_PIN      13    // Ventilation Flap
#define SERVO2_PIN      12    // Feeder Gate  ← demand-fed by IR
#define SERVO3_PIN      14    // Water Inlet Valve
#define SERVO4_PIN      27    // Brooder Lamp Shade

// =============================================================================
// ─── SAFETY THRESHOLDS (mirrors safety_rules.json → Broiler_Chicken) ─────────
// =============================================================================

const float MIN_TEMP       = 20.0;   // °C — below this, lamp engages
const float MAX_TEMP       = 32.0;   // °C — above this, vent opens
const float MAX_HUMIDITY   = 80.0;   // % — above this, vent opens
const float MIN_WATER_CM   = 5.0;    // cm distance — trough is low (sensor near top)
const float WATER_FULL_CM  = 20.0;   // cm distance — trough full (sensor to water surface)

// Servo positions (degrees)
#define SERVO_CLOSED     0
#define SERVO_HALF_OPEN  90
#define SERVO_FULL_OPEN  180

// =============================================================================
// ─── DEMAND FEEDER CONFIGURATION ─────────────────────────────────────────────
// =============================================================================
//
//  HOW TO TUNE:
//    IR_DWELL_MS       → How long the bird must stand at the feeder before
//                        feed is released. 3 seconds prevents false triggers
//                        from a bird just walking past.
//
//    FEEDER_OPEN_DEG   → The angle the servo rotates to release feed. 
//                        Start at 45° and adjust based on how much feed 
//                        drops per cycle. Increase = more feed per dispense.
//
//    FEEDER_DISPENSE_MS → How long the gate stays open. Combined with angle,
//                        this controls portion size. Start at 800ms.
//
//    FEEDER_COOLDOWN_MS → After dispensing, the system ignores the IR for
//                        this duration (bird is eating). 30 seconds prevents
//                        the same bird triggering multiple feeds in a row.

const unsigned long IR_DWELL_MS        = 3000;   // Bird must stay 3s to trigger
const int           FEEDER_OPEN_DEG    = 55;     // Gate angle when dispensing (~1 portion)
const unsigned long FEEDER_DISPENSE_MS = 800;    // Gate open duration (ms)
const unsigned long FEEDER_COOLDOWN_MS = 30000;  // Cooldown between dispenses (30s)

// =============================================================================
// ─── OBJECT INSTANTIATION ────────────────────────────────────────────────────
// =============================================================================

DHT dht1(DHT1_PIN, DHT_TYPE);
DHT dht2(DHT2_PIN, DHT_TYPE);

Servo servoVentFlap;    // Servo 1 — Ventilation flap
Servo servoFeeder;      // Servo 2 — Demand feeder gate
Servo servoWaterValve;  // Servo 3 — Water inlet valve
Servo servoLampShade;   // Servo 4 — Brooder lamp shade tilt

WiFiClient   wifiClient;
PubSubClient mqttClient(wifiClient);

// =============================================================================
// ─── GLOBAL STATE ────────────────────────────────────────────────────────────
// =============================================================================

// Telemetry & motion tracking
unsigned long lastTelemetryTime  = 0;
unsigned long noMotionAlertStart = 0;    // When "no motion" period started
bool          noMotionAlertSent  = false;

// Servo positions (tracked for telemetry)
int ventFlapPos   = SERVO_CLOSED;
int feederGatePos = SERVO_CLOSED;
int waterValvePos = SERVO_CLOSED;
int lampShadePos  = SERVO_HALF_OPEN;     // Default: lamp at 90° (pointing down)

// ─── Demand Feeder State Machine ─────────────────────────────────────────────
//
//   IDLE ──(bird detected)──► DWELLING ──(dwell elapsed)──► DISPENSING
//     ▲                           │                              │
//     └──(bird left early)────────┘         (dispense done)     │
//     ▲                                                          │
//     └────────────────(cooldown elapsed)──── COOLDOWN ◄────────┘

enum FeederState {
    FEEDER_IDLE,       // Waiting for a bird
    FEEDER_DWELLING,   // Bird detected, counting dwell time
    FEEDER_DISPENSING, // Gate is open, dropping feed
    FEEDER_COOLDOWN    // Waiting after a dispense
};

FeederState   feederState        = FEEDER_IDLE;
unsigned long feederStateStart   = 0;      // When we entered the current state
unsigned long totalFeedsToday    = 0;      // Feed event counter (resets on reboot)
unsigned long lastFeedTimestamp  = 0;      // Uptime (s) of last feed event

// =============================================================================
// ─── WIFI & MQTT ─────────────────────────────────────────────────────────────
// =============================================================================

void connectWifi() {
    Serial.printf("\n[WiFi] Connecting to %s", WIFI_SSID);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < 30) {
        delay(500);
        Serial.print(".");
        attempts++;
    }
    if (WiFi.status() == WL_CONNECTED) {
        Serial.printf("\n[WiFi] Connected! IP: %s\n", WiFi.localIP().toString().c_str());
    } else {
        Serial.println("\n[WiFi] FAILED. Running in STANDALONE mode.");
    }
}

// Forward declaration
void setServo(Servo& servo, int targetPos, int& trackedPos, const char* name);
void publishHandshake();

void mqttCallback(char* topic, byte* payload, unsigned int length) {
    StaticJsonDocument<256> doc;
    DeserializationError err = deserializeJson(doc, payload, length);
    if (err) {
        Serial.printf("[MQTT] Command parse error: %s\n", err.c_str());
        return;
    }

    Serial.println("\n[MQTT] Command received from FarmOS Gateway:");
    serializeJsonPretty(doc, Serial);
    Serial.println();

    // Remote servo commands (FarmOS Gateway / ML override)
    if (doc.containsKey("vent_flap_pos"))
        setServo(servoVentFlap,   doc["vent_flap_pos"].as<int>(),   ventFlapPos,   "Vent Flap");
    if (doc.containsKey("water_valve_pos"))
        setServo(servoWaterValve, doc["water_valve_pos"].as<int>(), waterValvePos, "Water Valve");
    if (doc.containsKey("lamp_shade_pos"))
        setServo(servoLampShade,  doc["lamp_shade_pos"].as<int>(),  lampShadePos,  "Lamp Shade");

    // Remote feeder override — gateway can force-dispense a portion
    if (doc.containsKey("force_feed") && doc["force_feed"].as<bool>()) {
        Serial.println("[MQTT] Remote FORCE FEED command received!");
        if (feederState == FEEDER_IDLE || feederState == FEEDER_COOLDOWN) {
            feederState      = FEEDER_DISPENSING;
            feederStateStart = millis();
            setServo(servoFeeder, FEEDER_OPEN_DEG, feederGatePos, "Feeder Gate");
        }
    }
}

void connectMqtt() {
    if (WiFi.status() != WL_CONNECTED) return;
    mqttClient.setServer(MQTT_BROKER, MQTT_PORT);
    mqttClient.setCallback(mqttCallback);
    mqttClient.setKeepAlive(60);
    mqttClient.setBufferSize(512);

    Serial.printf("[MQTT] Connecting to %s:%d...\n", MQTT_BROKER, MQTT_PORT);
    String clientId = String("FarmOS_") + NODE_ID;
    bool ok = (strlen(MQTT_USER) > 0)
        ? mqttClient.connect(clientId.c_str(), MQTT_USER, MQTT_PASS)
        : mqttClient.connect(clientId.c_str());

    if (ok) {
        Serial.println("[MQTT] Connected!");
        mqttClient.subscribe(TOPIC_COMMAND);
        Serial.printf("[MQTT] Subscribed to: %s\n", TOPIC_COMMAND);
        
        // Introduce node to the FarmOS Kernel
        publishHandshake();
    } else {
        Serial.printf("[MQTT] Failed, rc=%d\n", mqttClient.state());
    }
}

// =============================================================================
// ─── HANDSHAKE PUBLISH ───────────────────────────────────────────────────────
// =============================================================================

void publishHandshake() {
    StaticJsonDocument<512> doc;
    doc["node_id"]    = NODE_ID;
    doc["scope"]      = SCOPE;
    doc["section"]    = SECTION;
    doc["item_type"]  = ITEM_TYPE;
    doc["auth_token"] = AUTH_KEY;
    doc["age_days"]   = 1;  // Default age for auto-grouping

    JsonArray inputs = doc.createNestedArray("inputs");
    inputs.add("temperature_1");
    inputs.add("humidity_1");
    inputs.add("temperature_2");
    inputs.add("humidity_2");
    inputs.add("water_level_cm");
    inputs.add("bird_at_feeder");

    JsonArray outputs = doc.createNestedArray("outputs");
    outputs.add("vent_flap_pos");
    outputs.add("feeder_gate_pos");
    outputs.add("water_valve_pos");
    outputs.add("lamp_shade_pos");

    char buf[512];
    size_t n = serializeJson(doc, buf);
    mqttClient.publish("System/NodeHandshake", buf, n);
    Serial.println("[MQTT] Node Handshake sent to Kernel.");
}

// =============================================================================
// ─── HELPERS ─────────────────────────────────────────────────────────────────
// =============================================================================

void setServo(Servo& servo, int targetPos, int& trackedPos, const char* name) {
    targetPos = constrain(targetPos, 0, 180);
    servo.write(targetPos);
    trackedPos = targetPos;
    Serial.printf("[SERVO] %s → %d°\n", name, targetPos);
}

float readUltrasonicCm() {
    digitalWrite(ULTRASONIC_TRIG, LOW);
    delayMicroseconds(2);
    digitalWrite(ULTRASONIC_TRIG, HIGH);
    delayMicroseconds(10);
    digitalWrite(ULTRASONIC_TRIG, LOW);
    long dur = pulseIn(ULTRASONIC_ECHO, HIGH, 30000);
    if (dur == 0) return -1.0;
    return dur * 0.0343 / 2.0;
}

bool isBirdAtFeeder() {
    static unsigned long lastLowTime = 0;
    
    // Active-LOW: module pulls LOW when object is detected
    if (digitalRead(IR_FEEDER_PIN) == LOW) {
        lastLowTime = millis();
        return true;
    } else {
        // Debounce: If the signal briefly bounces HIGH but was LOW 
        // within the last 500ms, we still consider the bird present.
        if (millis() - lastLowTime < 500) {
            return true;
        }
        return false;
    }
}

// =============================================================================
// ─── DEMAND FEEDER STATE MACHINE ─────────────────────────────────────────────
// =============================================================================
//
//  Called every loop() iteration — non-blocking, no delays.
//  Returns true when a fresh feed event just completed (for telemetry flag).

bool runFeederStateMachine() {
    unsigned long now     = millis();
    bool          birdHere = isBirdAtFeeder();
    bool          freshFeed = false;

    switch (feederState) {

        // ── IDLE: Waiting for a bird ─────────────────────────────────────────
        case FEEDER_IDLE:
            if (birdHere) {
                feederState      = FEEDER_DWELLING;
                feederStateStart = now;
                Serial.println("[FEEDER] Bird detected at feeder — starting dwell timer...");
            }
            break;

        // ── DWELLING: Bird is present, counting dwell time ───────────────────
        case FEEDER_DWELLING:
            if (!birdHere) {
                // Bird left before dwell completed — reset to idle
                Serial.println("[FEEDER] Bird left before dwell elapsed. Resetting.");
                feederState = FEEDER_IDLE;
            } else if (now - feederStateStart >= IR_DWELL_MS) {
                // Bird stayed long enough — open the gate!
                Serial.println("[FEEDER] ✓ Dwell confirmed. Dispensing feed portion...");
                setServo(servoFeeder, FEEDER_OPEN_DEG, feederGatePos, "Feeder Gate");
                feederState      = FEEDER_DISPENSING;
                feederStateStart = now;
            }
            break;

        // ── DISPENSING: Gate is open, feed is dropping ───────────────────────
        case FEEDER_DISPENSING:
            if (now - feederStateStart >= FEEDER_DISPENSE_MS) {
                // Dispense time elapsed — close the gate
                setServo(servoFeeder, SERVO_CLOSED, feederGatePos, "Feeder Gate");
                totalFeedsToday++;
                lastFeedTimestamp = now / 1000; // uptime seconds
                freshFeed         = true;        // Signal telemetry of a new event
                
                Serial.printf("[FEEDER] ✓ Feed dispensed! Total feeds today: %lu\n", totalFeedsToday);
                Serial.printf("[FEEDER] Cooldown started (%lu ms)...\n", FEEDER_COOLDOWN_MS);
                
                feederState      = FEEDER_COOLDOWN;
                feederStateStart = now;
            }
            break;

        // ── COOLDOWN: Bird is eating, ignore IR ──────────────────────────────
        case FEEDER_COOLDOWN:
            if (now - feederStateStart >= FEEDER_COOLDOWN_MS) {
                Serial.println("[FEEDER] Cooldown complete. Ready for next bird.");
                feederState = FEEDER_IDLE;
            }
            break;
    }

    return freshFeed;
}

// Returns a human-readable string for current feeder state (for telemetry)
const char* feederStateStr() {
    switch (feederState) {
        case FEEDER_IDLE:       return "idle";
        case FEEDER_DWELLING:   return "dwelling";
        case FEEDER_DISPENSING: return "dispensing";
        case FEEDER_COOLDOWN:   return "cooldown";
        default:                return "unknown";
    }
}

// =============================================================================
// ─── PUBLISH FEED EVENT (separate high-priority topic) ───────────────────────
// =============================================================================

void publishFeedEvent() {
    StaticJsonDocument<256> doc;
    doc["node_id"]            = NODE_ID;
    doc["scope"]              = SCOPE;
    doc["section"]            = SECTION;
    doc["event"]              = "feed_dispensed";
    doc["feed_count_session"] = totalFeedsToday;
    doc["last_feed_uptime_s"] = lastFeedTimestamp;
    doc["feeder_open_deg"]    = FEEDER_OPEN_DEG;
    doc["dispense_ms"]        = FEEDER_DISPENSE_MS;
    doc["uptime_s"]           = millis() / 1000;

    char buf[256];
    size_t n = serializeJson(doc, buf);

    if (mqttClient.connected()) {
        mqttClient.publish(TOPIC_FEED_EVENT, buf, n);
        Serial.printf("[MQTT] Feed event published → %s\n", TOPIC_FEED_EVENT);
    }
}

// =============================================================================
// ─── LOCAL SAFETY OVERRIDE ───────────────────────────────────────────────────
// =============================================================================

void applySafetyRules(float t1, float t2, float h1, float h2, float waterCm) {
    // Use best available readings
    float avgTemp = (!isnan(t1) && !isnan(t2)) ? (t1 + t2) / 2.0f
                  : (!isnan(t1) ? t1 : t2);
    float avgHum  = (!isnan(h1) && !isnan(h2)) ? (h1 + h2) / 2.0f
                  : (!isnan(h1) ? h1 : h2);

    if (!isnan(avgTemp)) {
        if (avgTemp > MAX_TEMP) {
            Serial.printf("[SAFETY] TEMP HIGH (%.1f°C) → Opening vent!\n", avgTemp);
            setServo(servoVentFlap, SERVO_FULL_OPEN, ventFlapPos, "Vent Flap");
        } else if (avgTemp < MIN_TEMP) {
            Serial.printf("[SAFETY] TEMP LOW (%.1f°C) → Tilting lamp!\n", avgTemp);
            setServo(servoLampShade, SERVO_HALF_OPEN, lampShadePos, "Lamp Shade");
        } else if (!isnan(avgHum) && avgHum <= MAX_HUMIDITY) {
            if (ventFlapPos == SERVO_FULL_OPEN) {
                Serial.println("[SAFETY] Temp normal. Closing vent.");
                setServo(servoVentFlap, SERVO_CLOSED, ventFlapPos, "Vent Flap");
            }
        }
    }

    if (!isnan(avgHum) && avgHum > MAX_HUMIDITY) {
        Serial.printf("[SAFETY] HUMIDITY HIGH (%.1f%%) → Opening vent!\n", avgHum);
        setServo(servoVentFlap, SERVO_FULL_OPEN, ventFlapPos, "Vent Flap");
    }

    if (waterCm > 0) {
        if (waterCm < MIN_WATER_CM) {
            Serial.printf("[SAFETY] WATER LOW (%.1fcm) → Opening valve!\n", waterCm);
            setServo(servoWaterValve, SERVO_FULL_OPEN, waterValvePos, "Water Valve");
        } else if (waterCm >= WATER_FULL_CM && waterValvePos != SERVO_CLOSED) {
            Serial.printf("[SAFETY] WATER FULL (%.1fcm) → Closing valve.\n", waterCm);
            setServo(servoWaterValve, SERVO_CLOSED, waterValvePos, "Water Valve");
        }
    }
}

// =============================================================================
// ─── TELEMETRY PUBLISH ───────────────────────────────────────────────────────
// =============================================================================

void publishTelemetry(float t1, float h1, float t2, float h2, float waterCm) {
    StaticJsonDocument<640> doc;

    doc["node_id"]            = NODE_ID;
    doc["scope"]              = SCOPE;
    doc["section"]            = SECTION;
    doc["item_type"]          = ITEM_TYPE;
    doc["auth_key"]           = AUTH_KEY;

    // Environmental sensors
    doc["temperature_1"]      = isnan(t1) ? -1.0 : (float)(round(t1 * 10.0) / 10.0);
    doc["humidity_1"]         = isnan(h1) ? -1.0 : (float)(round(h1 * 10.0) / 10.0);
    doc["temperature_2"]      = isnan(t2) ? -1.0 : (float)(round(t2 * 10.0) / 10.0);
    doc["humidity_2"]         = isnan(h2) ? -1.0 : (float)(round(h2 * 10.0) / 10.0);
    doc["water_level_cm"]     = waterCm < 0 ? -1.0 : (float)(round(waterCm * 10.0) / 10.0);

    // Feeder telemetry
    doc["bird_at_feeder"]     = isBirdAtFeeder();
    doc["feeder_state"]       = feederStateStr();
    doc["feeds_this_session"] = totalFeedsToday;
    doc["last_feed_uptime_s"] = lastFeedTimestamp;

    // Actuator positions
    doc["vent_flap_pos"]      = ventFlapPos;
    doc["feeder_gate_pos"]    = feederGatePos;
    doc["water_valve_pos"]    = waterValvePos;
    doc["lamp_shade_pos"]     = lampShadePos;

    doc["uptime_s"]           = millis() / 1000;

    char buf[640];
    size_t n = serializeJson(doc, buf);

    if (mqttClient.connected()) {
        bool ok = mqttClient.publish(TOPIC_TELEMETRY, buf, n);
        Serial.printf("[MQTT] Telemetry %s\n", ok ? "OK" : "FAIL");
    } else {
        Serial.printf("[STANDALONE] %s\n", buf);
    }
}

// =============================================================================
// ─── SETUP ───────────────────────────────────────────────────────────────────
// =============================================================================

void setup() {
    Serial.begin(115200);
    delay(500);

    Serial.println("\n╔══════════════════════════════════════════╗");
    Serial.println  ("║  FarmOS Node — Poultry / Broiler A  v1.1 ║");
    Serial.println  ("║  Demand Feeder | KTS Technologies        ║");
    Serial.println  ("╚══════════════════════════════════════════╝");
    Serial.printf( "  IR Dwell:     %lu ms\n",  IR_DWELL_MS);
    Serial.printf( "  Dispense:     %d° for %lu ms\n", FEEDER_OPEN_DEG, FEEDER_DISPENSE_MS);
    Serial.printf( "  Cooldown:     %lu s\n\n", FEEDER_COOLDOWN_MS / 1000);

    // GPIO
    pinMode(ULTRASONIC_TRIG, OUTPUT);
    pinMode(ULTRASONIC_ECHO, INPUT);
    pinMode(IR_FEEDER_PIN, INPUT);

    // DHT
    dht1.begin();
    dht2.begin();
    Serial.println("[INIT] DHT11 sensors ready.");

    // Servos
    ESP32PWM::allocateTimer(0);
    ESP32PWM::allocateTimer(1);
    ESP32PWM::allocateTimer(2);
    ESP32PWM::allocateTimer(3);

    servoVentFlap.setPeriodHertz(50);
    servoFeeder.setPeriodHertz(50);
    servoWaterValve.setPeriodHertz(50);
    servoLampShade.setPeriodHertz(50);

    servoVentFlap.attach(SERVO1_PIN,  500, 2400);
    servoFeeder.attach(SERVO2_PIN,    500, 2400);
    servoWaterValve.attach(SERVO3_PIN, 500, 2400);
    servoLampShade.attach(SERVO4_PIN, 500, 2400);

    // Sweep feeder gate once as startup test
    Serial.println("[INIT] Feeder gate test...");
    servoFeeder.write(FEEDER_OPEN_DEG);
    delay(600);
    servoFeeder.write(SERVO_CLOSED);
    feederGatePos = SERVO_CLOSED;

    // Default positions
    servoVentFlap.write(ventFlapPos);
    servoWaterValve.write(waterValvePos);
    servoLampShade.write(lampShadePos);
    Serial.println("[INIT] Servos at default positions.");
    delay(800);

    // Network
    connectWifi();
    connectMqtt();

    noMotionAlertStart = millis();
    Serial.println("\n[INIT] FarmOS Node ready.\n");
}

// =============================================================================
// ─── MAIN LOOP ───────────────────────────────────────────────────────────────
// =============================================================================

void loop() {
    // ── MQTT keepalive ─────────────────────────────────────────────────────────
    if (WiFi.status() == WL_CONNECTED) {
        if (!mqttClient.connected()) connectMqtt();
        mqttClient.loop();
    }

    // ── Run feeder state machine (non-blocking, every loop tick) ──────────────
    bool freshFeedEvent = runFeederStateMachine();
    if (freshFeedEvent) {
        publishFeedEvent(); // Immediately push a feed event to gateway
    }

    // ── Periodic environmental telemetry ──────────────────────────────────────
    unsigned long now = millis();
    if (now - lastTelemetryTime >= TELEMETRY_INTERVAL_MS) {
        lastTelemetryTime = now;

        Serial.println("\n──────────── Sensor Read ────────────");

        float t1 = dht1.readTemperature();
        float h1 = dht1.readHumidity();
        if (!isnan(t1)) Serial.printf("[DHT1] %.1f°C  %.1f%%\n", t1, h1);
        else            Serial.println("[WARN] DHT11 #1 read failed.");

        float t2 = dht2.readTemperature();
        float h2 = dht2.readHumidity();
        if (!isnan(t2)) Serial.printf("[DHT2] %.1f°C  %.1f%%\n", t2, h2);
        else            Serial.println("[WARN] DHT11 #2 read failed.");

        float waterCm = readUltrasonicCm();
        if (waterCm < 0) Serial.println("[WARN] Ultrasonic timeout.");
        else             Serial.printf("[WATER] %.1f cm from sensor\n", waterCm);

        Serial.printf("[FEEDER] State: %-12s | Feeds today: %lu\n",
                      feederStateStr(), totalFeedsToday);

        // Safety rules (runs locally, no network needed)
        applySafetyRules(t1, t2, h1, h2, waterCm);

        // Publish telemetry
        publishTelemetry(t1, h1, t2, h2, waterCm);

        Serial.println("────────────────────────────────────");
    }
}
