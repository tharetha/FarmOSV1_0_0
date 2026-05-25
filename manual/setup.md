# Setup and Installation Guide

Follow these steps to set up, build, configure, and run FarmOS V1 on a new machine.

---

## 1. Prerequisites & Toolchain Setup

### C++ Development Environment
- **Windows**: Install [Visual Studio Community](https://visualstudio.microsoft.com/vs/) and check the **Desktop Development with C++** workload.
- **Linux (Ubuntu/Debian)**: Run:
  ```bash
  sudo apt update
  sudo apt install -y build-essential cmake git curl tar unzip zippkg-config
  ```

---

## 2. MQTT Broker Setup (Mosquitto)

An MQTT broker is required to bridge telemetry and commands between the ESP32 Edge Nodes and the C++ Kernel.

### Setup on Windows
1. The repository includes the official Windows installer: `mosquitto-2.1.2-install-windows-x64.exe` in the root folder.
2. Double-click the installer and follow the wizard instructions.
3. Open a Command Prompt or PowerShell as **Administrator** and navigate to the Mosquitto directory (typically `C:\Program Files\mosquitto`).
4. To allow local network devices (like the ESP32) to connect without credentials, edit the configuration file `mosquitto.conf` (or create a new one in that folder) and add the following lines:
   ```ini
   listener 1883 0.0.0.0
   allow_anonymous true
   ```
5. Restart the Mosquitto service:
   ```cmd
   net stop mosquitto
   net start mosquitto
   ```

### Setup on Linux
1. Install Mosquitto:
   ```bash
   sudo apt install -y mosquitto mosquitto-clients
   ```
2. Edit `/etc/mosquitto/mosquitto.conf` and append:
   ```ini
   listener 1883 0.0.0.0
   allow_anonymous true
   ```
3. Restart the service:
   ```bash
   sudo systemctl restart mosquitto
   ```

---

## 3. C++ Dependency Installation (vcpkg)

FarmOS uses `vcpkg` to manage C++ library dependencies. If you are building the system in **MQTT Mode**, you will need to install the required libraries.

1. Navigate to the root of the project directory.
2. If `vcpkg` is not present, clone it:
   ```bash
   git clone https://github.com/microsoft/vcpkg.git
   ```
3. Bootstrap `vcpkg`:
   - **Windows**: `.\vcpkg\bootstrap-vcpkg.bat`
   - **Linux**: `./vcpkg/bootstrap-vcpkg.sh`
4. Install the required libraries:
   ```bash
   .\vcpkg\vcpkg install eclipse-paho-mqtt-c paho-mqttpp3
   ```
   *(Note: JSON support is provided via the single-header `utils/json.hpp` which is already bundled in the repo).*

---

## 4. Compiling the C++ Kernel

You can compile FarmOS in two modes:

### Mode A: Simulation Mode (No external dependencies)
This mode does not require Paho MQTT or vcpkg. It compiles quickly and uses internal mocks to simulate MQTT transmissions. Ideal for testing UI dashboard adjustments or logic testing.

1. Open a terminal in the root of the workspace.
2. Generate build files:
   ```bash
   cmake -B build -S .
   ```
3. Build the executable:
   ```bash
   cmake --build build --config Debug
   ```

### Mode B: Production MQTT Mode (Requires MQTT broker & vcpkg)
This mode links against `PahoMqttCpp` and enables networking with physical hardware.

1. Generate build files using the `vcpkg` toolchain:
   ```bash
   cmake -B build -S . -DENABLE_MQTT=ON -DCMAKE_TOOLCHAIN_FILE=vcpkg/scripts/buildsystems/vcpkg.cmake
   ```
2. Build the executable:
   ```bash
   cmake --build build --config Debug
   ```

---

## 5. Running the Kernel

To start the FarmOS Kernel, execute the generated binary.
> [!IMPORTANT]
> Always execute the binary from the **project root directory** (where `farm_config.json`, `safety_rules.json`, and the `ui/` folder are located). If run from inside `build/`, it will not be able to find the HTML dashboard assets or configuration profiles and will use fallback values.

- **Windows**:
  ```cmd
  .\build\Debug\FarmOSV1_0_0.exe
  ```
- **Linux**:
  ```bash
  ./build/FarmOSV1_0_0
  ```

Once started, the terminal will indicate:
`[UIManager] Web Dashboard running on http://localhost:8080`

Open your web browser and navigate to `http://localhost:8080`.
- The default system login password is `admin` (can be configured in `farm_config.json`).

---

## 6. Flashing the ESP32 Node Firmware

The edge node code resides in [FarmOS_Node_Firmware.ino](file:///c:/Users/TID%20ZAMBIA/Documents/Projects/FarmOSV1_0_0/FarmOS_Node_Firmware/FarmOS_Node_Firmware.ino).

### Arduino IDE Steps
1. Open the [FarmOS_Node_Firmware.ino](file:///c:/Users/TID%20ZAMBIA/Documents/Projects/FarmOSV1_0_0/FarmOS_Node_Firmware/FarmOS_Node_Firmware.ino) file in the Arduino IDE.
2. Open **Library Manager** (`Ctrl+Shift+I` or `Cmd+Shift+I`) and install:
   - `ArduinoJson` (v6.x or v7.x)
   - `DHT sensor library` (by Adafruit)
   - `Adafruit Unified Sensor` (prerequisite for DHT library)
   - `PubSubClient` (by Nick O'Leary)
   - `ESP32Servo` (by Kevin Harrington)
3. Connect your ESP32 board to your PC via a USB cable.
4. Set up the board:
   - Board: `ESP32 Dev Module` (or your matching ESP32 variant)
   - Port: Select the COM port corresponding to your connected ESP32.

### Configuration Configuration (Arduino Code)
Before flashing, you **MUST** update these constants near the top of the file:
```cpp
// 1. Enter your local Wi-Fi connection info
const char* WIFI_SSID     = "Your_WiFi_Name";
const char* WIFI_PASSWORD = "Your_WiFi_Password";

// 2. Find your PC's IP address (run 'ipconfig' in command prompt on Windows)
// and enter it here so the ESP32 knows where the Mosquitto broker is running.
const char* MQTT_BROKER   = "192.168.1.100"; 
```

Click the **Upload** button. Once flashed, open the Serial Monitor (Baud rate: `115200`) to verify the node successfully connects to WiFi, performs a self-test sweep of the feeder servo gate, and connects to the FarmOS MQTT Broker.
