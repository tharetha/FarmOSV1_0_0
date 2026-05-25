# FarmOS V1.0.0 — Product Manual

Welcome to the official product manual for **FarmOS V1.0.0**, an advanced Edge-IoT operating system tailored for precision agriculture, environment monitoring, and automated safety rule enforcement. 

This manual is maintained directly within the source tree in the `/manual` directory, ensuring that documentation updates are tracked in version control alongside code changes.

---

## Table of Contents

1. **[System Architecture](architecture.md)**
   Learn about the core design, the message routing architecture, and the background system managers.
2. **[Setup & Build Guide](setup.md)**
   Step-by-step instructions on setting up dependencies, building the FarmOS Kernel on a new machine (Windows/Linux), and flashing the ESP32 node firmware.
3. **[Hardware Connections & Edge Nodes](hardware.md)**
   Pin mappings, schematics guidelines, and the local safety and demand-feeding state machines.
4. **[Configuration & Rules](configuration.md)**
   Reference schemas and explanations for `farm_config.json` and `safety_rules.json`.

---

## System Overview

FarmOS is structured as a centralized **Kernel** (running on a server or gateway computer on the farm) connected to multiple distributed **Edge Nodes** (ESP32-based microcontrollers) over a local network.

```
       ┌────────────────────────┐
       │   FarmOS Core Kernel   │
       │  (C++17, HTTP, MQTT)   │
       └───────────┬────────────┘
                   │
         Network (WiFi / MQTT)
                   │
         ┌─────────┴─────────┐
         │                   │
  ┌──────▼──────┐     ┌──────▼──────┐
  │  Edge Node  │     │  Edge Node  │
  │  (Garden)   │     │  (Poultry)  │
  └─────────────┘     └─────────────┘
```

- **FarmOS Kernel**: Written in modern C++ (C++17). It operates as a multi-threaded application with a thread-safe message bus and multiple background managers that ingest telemetry, run machine learning models, log time-series data, and host a responsive web dashboard for farm administration.
- **ESP32 Edge Nodes**: Run firmware that interfaces with local environmental sensors (DHT11, Ultrasonic) and actuators (Servos, relays) to perform real-time local control and safety shutoffs, even in the event of network disruption.
