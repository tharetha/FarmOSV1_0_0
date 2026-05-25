#ifndef SAFETY_MANAGER_HPP
#define SAFETY_MANAGER_HPP

#include <iostream>
#include <string>
#include <fstream>
#include "../utils/json.hpp"

struct DecisionResult {
    bool is_override;
    nlohmann::json actuation_command;
    std::string reason;

    DecisionResult() : is_override(false) {}
};

class SafetyManager {
private:
    nlohmann::json safety_rules;
    bool loaded = false;

public:
    SafetyManager() {}

    bool loadRules(const std::string& filepath) {
        std::ifstream file(filepath);
        if (!file.is_open()) {
            std::cerr << "[SafetyManager] Error: Could not open safety rules file " << filepath << std::endl;
            return false;
        }
        
        try {
            file >> safety_rules;
            loaded = true;
            std::cout << "[SafetyManager] Loaded safety rules successfully." << std::endl;
            return true;
        } catch (const nlohmann::json::parse_error& e) {
            std::cerr << "[SafetyManager] Parse error: " << e.what() << std::endl;
            return false;
        }
    }

    DecisionResult evaluate(const std::string& item_type, int age_days, const nlohmann::json& telemetry) {
        DecisionResult result;

        if (!loaded || !safety_rules.contains(item_type)) {
            return result; // No rules, assume safe
        }

        auto rules = safety_rules[item_type];

        // Garden Overrides
        if (telemetry.contains("moisture_level") && rules.contains("min_moisture")) {
            float moisture = telemetry["moisture_level"].get<float>();
            float min_moisture = rules["min_moisture"].get<float>();
            
            if (moisture < min_moisture) {
                result.is_override = true;
                result.reason = "Moisture dropped below critical threshold of " + std::to_string(min_moisture) + "%.";
                result.actuation_command = {
                    {"valve_state", "OPEN"},
                    {"duration_seconds", 600}, // 10 minutes emergency watering
                    {"priority", "EMERGENCY"}
                };
                return result;
            }
        }

        // Poultry Overrides
        if (telemetry.contains("water_level") && rules.contains("min_water_level")) {
            float water = telemetry["water_level"].get<float>();
            float min_water = rules["min_water_level"].get<float>();
            
            if (water < min_water) {
                result.is_override = true;
                result.reason = "Water supply below critical threshold of " + std::to_string(min_water) + "%.";
                result.actuation_command = {
                    {"water_valve_state", "OPEN"},
                    {"duration_seconds", 300},
                    {"priority", "EMERGENCY"}
                };
                return result;
            }
        }
        
        if (telemetry.contains("ammonia") && rules.contains("max_ammonia")) {
            float ammonia = telemetry["ammonia"].get<float>();
            float max_ammonia = rules["max_ammonia"].get<float>();
            
            if (ammonia > max_ammonia) {
                result.is_override = true;
                result.reason = "Ammonia levels exceeded critical threshold of " + std::to_string(max_ammonia) + "ppm.";
                result.actuation_command = {
                    {"fan_state", "ON"},
                    {"speed", 100},
                    {"priority", "EMERGENCY"}
                };
                return result;
            }
        }

        return result;
    }
};

#endif // SAFETY_MANAGER_HPP
