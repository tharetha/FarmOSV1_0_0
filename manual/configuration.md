# Configuration Reference Guide

FarmOS V1 uses JSON-based configuration systems. These files parameterize the system architecture and specify safety thresholds for different species of crops and livestock.

---

## 1. Main System Configuration (`farm_config.json`)

The main configuration file, located at the root of the project, contains security keys and define the active scopes and sections.

### JSON Schema & Example
```json
{
  "node_auth_key": "my_secret_farm_key_123",
  "ui_password": "admin",
  "scopes": {
    "Garden": {
      "sections": {
        "Tomato_Field_1": {
          "item_type": "Roma_Tomato",
          "age_days": 45
        },
        "Greenhouse_A": {
          "item_type": "Lettuce",
          "age_days": 12
        }
      }
    },
    "Poultry": {
      "sections": {
        "Broiler_House_A": {
          "item_type": "Broiler_Chicken",
          "age_days": 21
        }
      }
    }
  }
}
```

### Parameter Reference

| Field | Type | Description |
| :--- | :--- | :--- |
| `node_auth_key` | String | A shared secret key. Edge nodes must send this token in their handshake payload (`auth_token`). The Kernel rejects handshakes with mismatched tokens. |
| `ui_password` | String | The system password required to unlock the web dashboard. Leave blank if no auth is desired. |
| `scopes` | Object | Dictionary of scopes. A scope corresponds to a major zone (e.g., Poultry, Garden). |
| `scopes.[ScopeName].sections` | Object | Sub-divisions within a scope (e.g. `Broiler_House_A`, `Tomato_Field_1`). |
| `scopes.[ScopeName].sections.[SectionName].item_type` | String | The biological organism inside the section. Must match a key in `safety_rules.json`. |
| `scopes.[ScopeName].sections.[SectionName].age_days` | Integer | The age of the crop or batch of livestock (in days). Used for lifecycle tracking. |

### Hot-Reloading Configuration
The kernel supports live updates. If you add a scope/section via the HTTP REST API (`/api/scope/add`) or modify `farm_config.json` directly, the UI Manager triggers:
```cpp
ConfigManager::getInstance().loadConfig("farm_config.json");
```
This reloads configurations in-memory instantly, preventing system reboots.

---

## 2. Safety Rules Threshold Configuration (`safety_rules.json`)

This file configures the environmental ranges for target crops/livestock. The `ErrorManager` watchdog continuously scans incoming telemetry from sections and raises high-priority alerts on the dashboard if telemetry values violate these rules.

### Schema & Example
```json
{
    "Roma_Tomato": {
        "min_moisture": 35.0,
        "max_moisture": 80.0,
        "min_temp": 15.0,
        "max_temp": 38.0
    },
    "Lettuce": {
        "min_moisture": 50.0,
        "max_moisture": 90.0,
        "min_temp": 5.0,
        "max_temp": 30.0
    },
    "Broiler_Chicken": {
        "min_water_level": 20.0,
        "min_temp": 20.0,
        "max_temp": 32.0,
        "max_ammonia": 25.0
    }
}
```

### Parameter Definitions

- **`min_moisture` / `max_moisture`**: Target soil/air moisture percentage ranges.
- **`min_temp` / `max_temp`**: Safe operating temperatures in Celsius.
- **`min_water_level`**: Water volume threshold. If the water level drops below this, alerts are dispatched.
- **`max_ammonia`**: Maximum parts-per-million (ppm) of ammonia levels. Used in poultry facilities for safety verification.
