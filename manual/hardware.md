# Hardware Configuration & Edge Nodes

This document provides GPIO connections, schematic guidelines, state machine definitions, and safety logic implemented in the **Poultry Scope Edge Node** (`ESP32_Poultry_Node_1`).

---

## 1. GPIO Pin Mapping Table

The node runs on an **ESP32 Dev Module**. Connect your sensors and actuators according to the following pin allocations:

| Category | Device | ESP32 GPIO | Description |
| :--- | :--- | :--- | :--- |
| **Sensors** | DHT11 #1 | `GPIO 4` | Ambient temperature and humidity sensor for general zone coverage. |
| | DHT11 #2 | `GPIO 5` | Ambient sensor positioned close to the feed tray. |
| | HC-SR04 Trig | `GPIO 18` | Trigger pin for measuring water trough water depth. |
| | HC-SR04 Echo | `GPIO 19` | Echo pin for measuring water trough water depth. |
| | IR Presence | `GPIO 34` | Infrared proximity/beam sensor mounted across feeder. *Note: GPIO 34 is input-only on the ESP32.* |
| **Actuators**| Servo 1 (Vent) | `GPIO 13` | Controls ventilation flap position (0° to 180°). |
| | Servo 2 (Feeder)| `GPIO 12` | Controls feed gate opening (0° to 55°). |
| | Servo 3 (Water) | `GPIO 14` | Controls water inlet solenoid or valve gate (0° to 180°). |
| | Servo 4 (Lamp)  | `GPIO 27` | Tilts brooder heating lamp shade to focus heat (0° to 180°). |

---

## 2. Demand Feeder State Machine

To prevent overfeeding and avoid false triggers caused by birds passing by, the firmware runs a non-blocking state machine in the main `loop()` iteration.

```mermaid
stateDiagram-v2
    [*] --> FEEDER_IDLE
    
    FEEDER_IDLE --> FEEDER_DWELLING : Bird Detected (IR = LOW)
    
    FEEDER_DWELLING --> FEEDER_IDLE : Bird Leaves Early (IR = HIGH)
    FEEDER_DWELLING --> FEEDER_DISPENSING : Dwell Time Elapsed (3s)
    
    FEEDER_DISPENSING --> FEEDER_COOLDOWN : Dispense Complete (800ms)
    
    FEEDER_COOLDOWN --> FEEDER_IDLE : Cooldown Complete (30s)
```

### State Explanations

1. **`FEEDER_IDLE`**
   - The feed gate is closed (`SERVO_CLOSED` = 0°).
   - System monitors the IR sensor pin (`GPIO 34`). Active-LOW sensor triggers when the beam is blocked.
2. **`FEEDER_DWELLING`**
   - Triggered when a bird is detected at the feeder.
   - The system waits for **`IR_DWELL_MS` (3000ms)**. If the bird walks away before 3 seconds, the system returns to `FEEDER_IDLE`. This prevents wasting feed on birds that are just passing by.
3. **`FEEDER_DISPENSING`**
   - Triggered when the dwell check succeeds.
   - The gate servo rotates to **`FEEDER_OPEN_DEG` (55°)** for **`FEEDER_DISPENSE_MS` (800ms)** to release a measured feed portion.
   - Once completed, the gate returns to 0°, incrementing `totalFeedsToday`. A feed event packet is immediately dispatched to the MQTT broker.
4. **`FEEDER_COOLDOWN`**
   - After feeding, the node enters a **`FEEDER_COOLDOWN_MS` (30000ms / 30s)** period.
   - During this time, the IR sensor is ignored. This prevents the same bird from continuously triggering dispenses.

---

## 3. Local Safety Override Logic

To safeguard livestock, the ESP32 implements local safety feedback loops. These loops evaluate conditions and command actuators directly. **No network connection is required for safety triggers.**

### Thermal Protection (Vent & Lamp)
- **High Temperature (>32°C)** or **High Humidity (>80%)**: The ventilation flap servo (`Servo 1`) is immediately driven to `SERVO_FULL_OPEN` (180°) to refresh the room.
- **Low Temperature (<20°C)**: The heating lamp shade servo (`Servo 4`) rotates to `SERVO_HALF_OPEN` (90°) to aim the brooder heating element directly onto the brood zone.
- **Normal Conditions**: If temperature and humidity return to safe limits, the ventilation flap closes (`SERVO_CLOSED` = 0°).

### Water Trough Autonomic Hydration
- The HC-SR04 sensor measures the distance from the top of the trough to the water surface.
- **Low Water Level (`waterCm` < 5.0 cm of remaining water)**: The water valve servo (`Servo 3`) opens to `SERVO_FULL_OPEN` (180°) to replenish the trough.
- **Full Water Level (`waterCm` >= 20.0 cm of depth)**: The water valve servo closes to shut off water and prevent overflow.
