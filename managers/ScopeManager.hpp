#ifndef SCOPE_MANAGER_HPP
#define SCOPE_MANAGER_HPP

#include <iostream>
#include <string>
#include <thread>
#include <atomic>
#include <memory>
#include "../core/MessageBus.hpp"
#include "ConfigManager.hpp"
#include "../engine/DecisionEngine.hpp"

class ScopeManager {
protected:
    std::string scope_name;
    std::string section_name;
    SectionConfig config;
    std::atomic<bool> running{false};
    std::thread manager_thread;
    std::unique_ptr<DecisionEngine> decision_engine;
    std::vector<std::string> hw_inputs;
    std::vector<std::string> hw_outputs;
    nlohmann::json last_telemetry;

    virtual void workerLoop() {
        while (running) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }

public:
    ScopeManager(const std::string& scope, const std::string& section, const SectionConfig& cfg, 
                 const std::vector<std::string>& inputs, const std::vector<std::string>& outputs)
        : scope_name(scope), section_name(section), config(cfg), hw_inputs(inputs), hw_outputs(outputs) {
        
        decision_engine = std::make_unique<DecisionEngine>(scope_name, section_name, config.item_type, config.age_days, hw_inputs, hw_outputs);
    }

    // --- Public Getters for UIManager ---
    std::string getScopeName()   const { return scope_name; }
    std::string getSectionName() const { return section_name; }
    std::string getItemType()    const { return config.item_type; }
    int         getAgeDays()     const { return config.age_days; }
    std::vector<std::string> getHwInputs()  const { return hw_inputs; }
    std::vector<std::string> getHwOutputs() const { return hw_outputs; }
    bool        isRunning()      const { return running.load(); }
    nlohmann::json getLastTelemetry() const { return last_telemetry; }

    virtual ~ScopeManager() {
        stop();
    }

    void start() {
        if (!running) {
            running = true;
            manager_thread = std::thread(&ScopeManager::workerLoop, this);
            
            std::string topic = scope_name + "/" + section_name + "/#";
            MessageBus::getInstance().subscribe(topic, [this](const Message& msg) {
                // Filter only Telemetry messages
                if (msg.topic.size() > 10 && msg.topic.substr(msg.topic.size() - 10) == "/Telemetry") {
                    this->onMessageReceived(msg);
                }
            });
            
            std::cout << "[" << scope_name << "Manager] Started for section: " << section_name 
                      << " (Type: " << config.item_type << ", Age: " << config.age_days << " days)" << std::endl;
        }
    }

    void stop() {
        if (running) {
            running = false;
            if (manager_thread.joinable()) {
                manager_thread.join();
            }
            std::cout << "[" << scope_name << "Manager] Stopped for section: " << section_name << std::endl;
        }
    }

    virtual void onMessageReceived(const Message& msg) {
        // Extract Node ID from topic (e.g. Garden/Tomato_Field_1/ESP32_Valve_1/Telemetry)
        size_t last_slash = msg.topic.find_last_of('/');
        size_t prev_slash = msg.topic.find_last_of('/', last_slash - 1);
        std::string node_id = msg.topic.substr(prev_slash + 1, last_slash - prev_slash - 1);

        last_telemetry = msg.payload; // Cache for UI display
        std::cout << "\n[" << scope_name << "Manager:" << section_name << "] Routing telemetry to DecisionEngine..." << std::endl;
        decision_engine->evaluateTelemetry(node_id, msg.payload);
    }
};

#endif // SCOPE_MANAGER_HPP
