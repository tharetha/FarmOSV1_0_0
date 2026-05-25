# FarmOS Architecture

FarmOS V1 is designed around a decoupled, event-driven, multi-threaded C++ kernel. It routes data internally via a thread-safe Message Bus and exposes external control through an MQTT broker and a light HTTP web dashboard.

---

## 1. System Core Components

At the heart of the C++ application are the core kernel services:

```mermaid
graph TD
    A[main.cpp] --> B[MessageBus]
    A --> C[SystemManager]
    A --> D[NetworkManager]
    A --> E[ErrorManager]
    A --> F[UIManager]
    A --> G[TelemetryLogger]
    
    B <-->|Pub/Sub Event Broker| C
    B <-->|Pub/Sub Event Broker| D
    B <-->|Pub/Sub Event Broker| E
    B <-->|Pub/Sub Event Broker| F
    B <-->|Pub/Sub Event Broker| G
```

### Message Bus (`MessageBus.hpp`)
- Implements a thread-safe **Priority Queue** matching topics using simple wildcard paths (e.g., `Poultry/#` or `System/NodeHandshake`).
- Priority levels ensure that critical safety alerts are processed before normal environmental telemetry:
  - `CRITICAL`: System resets, hardware failure reports.
  - `HIGH`: Safety threshold breaches, emergency actuator triggers.
  - `NORMAL`: Standard periodic telemetry updates.
  - `LOW`: Debugging info, non-essential status logs.

### System Manager (`SystemManager.hpp`)
- Dynamically registers edge nodes and scopes.
- Handles registration handshakes to spawn representation objects for scopes (like `Garden` or `Poultry`) and sections (like `Tomato_Field_1` or `Broiler_House_A`) in memory.

---

## 2. Background Managers

The main thread starts 7 background managers, each running in their own thread contexts, communicating asynchronously via the central message bus:

1. **Config Manager (`ConfigManager.hpp`)**
   - Manages configuration values from `farm_config.json`.
   - Supports live hot-reloading without rebooting the C++ process when configurations are updated from the web interface.

2. **Network Manager (`NetworkManager.hpp`)**
   - Integrates the external MQTT broker (e.g., Mosquitto) with the internal `MessageBus`.
   - Inbound MQTT messages (handshakes, sensor data) are published internally.
   - Outbound internal messages ending in `/Command` are translated and sent to external MQTT topics.
   - Includes a **Simulation Mode** that runs if an MQTT broker is not found, allowing full kernel operations without hardware dependencies.

3. **Error Manager (`ErrorManager.hpp`)**
   - Watchdog component that monitors system health.
   - Subscribes to the telemetry stream and tracks errors.
   - Triggers warning alerts if data goes out of safety rule ranges, and critical alerts if a node becomes unresponsive (no telemetry received for >30s).

4. **UI Manager (`UIManager.hpp`)**
   - Spins up an HTTP REST API server on port `8080` (using header-only `httplib.h`).
   - Serves the dashboard files (`ui/index.html`).
   - Translates API calls (auth, scope statistics, crash reporting, reset signals) into internal Message Bus operations.

5. **Telemetry Logger (`TelemetryLogger.hpp`)**
   - Ingests telemetry and appends it to a time-series CSV file (`logs/telemetry.csv`) for analytics.

6. **Training Manager (`TrainingManager.hpp`)**
   - Orchestrates automated ML model training in the background.

7. **Scope Manager (`ScopeManager.hpp`)**
   - Coordinates specific automation scripts for different environments (irrigation scheduling, heating controls).

---

## 3. Communication Sequence Flow

The diagram below represents the startup and runtime telemetry flow between the ESP32 Edge Node, the MQTT Broker, the FarmOS Kernel managers, and the Web Dashboard:

```mermaid
sequenceDiagram
    autonumber
    participant ESP as ESP32 Edge Node
    participant MQTT as MQTT Broker (Mosquitto)
    participant NM as Network Manager
    participant BUS as Message Bus
    participant EM as Error Manager (Watchdog)
    participant UI as UI Manager
    participant DB as Web Dashboard

    Note over ESP, DB: 1. Initialization & Handshake
    ESP->>MQTT: Publish Handshake (node_id, scope, inputs, outputs)
    MQTT->>NM: Forward Handshake (System/NodeHandshake)
    NM->>BUS: Publish "System/NodeHandshake" event
    BUS->>UI: Notify of new board connection
    DB->>UI: Poll "/api/boards"
    UI-->>DB: Return updated board status

    Note over ESP, DB: 2. Periodic Telemetry (5s Interval)
    ESP->>MQTT: Publish Telemetry (sensor values, actuator state)
    MQTT->>NM: Forward Telemetry (Poultry/Broiler_House_A/ESP32_Poultry_Node_1/Telemetry)
    NM->>BUS: Publish Telemetry event
    BUS->>EM: Notify of new sensor values
    BUS->>UI: Notify of latest values
    DB->>UI: Poll "/api/status" & "/api/scopes"
    UI-->>DB: Return live metrics & health percentage

    Note over ESP, DB: 3. Watchdog & Actuator Override (If Anomaly Detected)
    EM->>EM: Check safety rules
    alt Temperature exceeds Max Temp (e.g., 35°C > 32°C)
        EM->>BUS: Publish Critical Alert "UI/System/Alerts" (Severity: HIGH)
        BUS->>UI: Update recent alerts (shows on dashboard)
        EM->>BUS: Publish Actuator Command (vent_flap_pos = 180) on "Poultry/.../Command"
        BUS->>NM: Forward command to Network Manager
        NM->>MQTT: Publish command payload to "Poultry/Broiler_House_A/ESP32_Poultry_Node_1/Command"
        MQTT->>ESP: Deliver command payload
        ESP->>ESP: Rotate Servo 1 (Ventilation Flap) to 180°
    end
```
