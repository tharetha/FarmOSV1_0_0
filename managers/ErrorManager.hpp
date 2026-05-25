#ifndef ERROR_MANAGER_HPP
#define ERROR_MANAGER_HPP

#include <iostream>
#include <string>
#include <map>
#include <mutex>
#include <thread>
#include "../core/MessageBus.hpp"
#include "../engine/LlmEngine.hpp"
#include "../utils/json.hpp"

class ErrorManager {
private:
    std::map<std::string, int> error_counts;
    std::mutex err_mutex;
    LlmEngine llm;
    const int MAX_ERROR_THRESHOLD = 5;

    ErrorManager() {}

    void handleAlert(const Message& msg) {
        std::thread([this, msg]() {
            std::string error_desc = msg.payload.value("error", "Unknown Error");
            std::string origin = msg.topic;
            
            std::string error_key = origin + "::" + error_desc;
            int current_count = 0;

            {
                std::unique_lock<std::mutex> lock(err_mutex);
                error_counts[error_key]++;
                current_count = error_counts[error_key];
            }

            std::cout << "[ErrorManager] Tracking error: " << error_desc << " (Count: " << current_count << "/" << MAX_ERROR_THRESHOLD << ")" << std::endl;

            // Generate Troubleshooting Steps via LLM
            std::string steps = llm.generateTroubleshootingSteps(msg.payload);

            // Construct UI Payload
            nlohmann::json ui_alert = msg.payload;
            ui_alert["origin"] = origin;
            ui_alert["troubleshooting_steps"] = steps;
            ui_alert["status"] = "UNRESOLVED";

            // Broadcast to UI
            MessageBus::getInstance().publish("UI/System/Alerts", ui_alert, MessagePriority::HIGH);

            // Check Shutdown Protocol Threshold
            if (current_count >= MAX_ERROR_THRESHOLD) {
                std::cout << "\n===========================================================" << std::endl;
                std::cout << " [SHUTDOWN PROTOCOL INITIATED] Threshold breached!" << std::endl;
                
                nlohmann::json cmd_payload;
                cmd_payload["reason"] = "Repeated error threshold breached: " + error_desc;

                if (msg.payload.contains("scope") && msg.payload.contains("section")) {
                    // Section specific error -> Soft Reset
                    cmd_payload["scope"] = msg.payload["scope"];
                    cmd_payload["section"] = msg.payload["section"];
                    std::cout << " Initiating SOFT RESET for " << cmd_payload["scope"] << "/" << cmd_payload["section"] << std::endl;
                    MessageBus::getInstance().publish("System/Command/SoftReset", cmd_payload, MessagePriority::CRITICAL);
                } else {
                    // System wide or undefined brain error -> Hard Reset
                    std::cout << " Initiating HARD RESET for OS Kernel." << std::endl;
                    MessageBus::getInstance().publish("System/Command/HardReset", cmd_payload, MessagePriority::CRITICAL);
                }
                std::cout << "===========================================================\n" << std::endl;

                // Reset the counter so it doesn't spam shutdown commands infinitely
                {
                    std::unique_lock<std::mutex> lock(err_mutex);
                    error_counts[error_key] = 0;
                }
            }
        }).detach();
    }

public:
    static ErrorManager& getInstance() {
        static ErrorManager instance;
        return instance;
    }

    void start() {
        MessageBus::getInstance().subscribe("System/Alert/#", [this](const Message& msg) {
            this->handleAlert(msg);
        });
        std::cout << "[ErrorManager] Started monitoring System/Alert/#" << std::endl;
    }
};

#endif // ERROR_MANAGER_HPP
