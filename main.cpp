#include <iostream>
#include <thread>
#include <chrono>
#include "managers/ConfigManager.hpp"
#include "managers/NetworkManager.hpp"
#include "core/MessageBus.hpp"
#include "core/SystemManager.hpp"
#include "managers/ErrorManager.hpp"
#include "managers/UIManager.hpp"
#include "managers/TelemetryLogger.hpp"

int main() {
    std::cout << "Starting FarmOS V1..." << std::endl;

    // 1. Load Configuration
    if (!ConfigManager::getInstance().loadConfig("farm_config.json")) {
        std::cerr << "Failed to load configuration. Exiting." << std::endl;
        return 1;
    }

    // 2. Start Message Bus (Event Router)
    MessageBus::getInstance().start();

    // 3. Start System Manager (Handles Handshakes & Dynamic Scope Instantiation)
    SystemManager::getInstance().start();

    // 4. Start Network Manager (MQTT Bridge)
    NetworkManager::getInstance().start();

    // 5. Start Error Manager (Watchdog)
    ErrorManager::getInstance().start();

    // 6. Start UI Manager (Web Dashboard)
    UIManager::getInstance().start();

    // 7. Start Telemetry Logger (Time-Series CSV)
    TelemetryLogger::getInstance().start();

    // Give system time to initialize
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    std::cout << "\n===========================================================" << std::endl;
    std::cout << " [FarmOS V1 KERNEL RUNNING] " << std::endl;
    std::cout << " Waiting for Edge Node Handshakes on MQTT..." << std::endl;
    std::cout << "===========================================================\n" << std::endl;

    // Production Kernel Loop
    // The main thread sleeps infinitely while the 7 background managers handle all processing
    while (true) {
        std::this_thread::sleep_for(std::chrono::hours(24));
    }

    return 0;
}