#ifndef TELEMETRY_LOGGER_HPP
#define TELEMETRY_LOGGER_HPP

#include <iostream>
#include <fstream>
#include <string>
#include <mutex>
#include <filesystem>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include "../core/MessageBus.hpp"
#include "../utils/json.hpp"

namespace fs = std::filesystem;

class TelemetryLogger {
private:
    std::mutex log_mutex;

    TelemetryLogger() {
        // Ensure logs directory exists
        if (!fs::exists("logs/telemetry")) {
            fs::create_directories("logs/telemetry");
        }
    }

    std::string getCurrentDate() {
        auto now = std::chrono::system_clock::now();
        std::time_t now_c = std::chrono::system_clock::to_time_t(now);
        std::stringstream ss;
        ss << std::put_time(std::localtime(&now_c), "%Y-%m-%d");
        return ss.str();
    }

    std::string getCurrentTimestamp() {
        auto now = std::chrono::system_clock::now();
        std::time_t now_c = std::chrono::system_clock::to_time_t(now);
        std::stringstream ss;
        ss << std::put_time(std::localtime(&now_c), "%Y-%m-%d %H:%M:%S");
        return ss.str();
    }

    void handleTelemetry(const Message& msg) {
        // Topic format: Scope/Section/NodeID/Telemetry
        std::string topic = msg.topic;
        size_t first_slash = topic.find('/');
        size_t second_slash = topic.find('/', first_slash + 1);
        size_t third_slash = topic.find('/', second_slash + 1);

        if (first_slash == std::string::npos || second_slash == std::string::npos || third_slash == std::string::npos) {
            return; // Invalid format
        }

        std::string scope = topic.substr(0, first_slash);
        std::string section = topic.substr(first_slash + 1, second_slash - first_slash - 1);
        std::string node_id = topic.substr(second_slash + 1, third_slash - second_slash - 1);

        std::string filename = "logs/telemetry/" + scope + "_" + section + "_" + getCurrentDate() + ".csv";
        
        std::unique_lock<std::mutex> lock(log_mutex);
        
        bool file_exists = fs::exists(filename);
        std::ofstream file;
        
        file.open(filename, std::ios_base::app);
        if (!file.is_open()) return;

        // Determine columns from JSON payload. nlohmann::json.items() iterates alphabetically!
        std::vector<std::string> keys;
        std::vector<std::string> values;
        
        for (auto& el : msg.payload.items()) {
            keys.push_back(el.key());
            if (el.value().is_number()) {
                values.push_back(std::to_string(el.value().get<float>()));
            } else if (el.value().is_string()) {
                values.push_back(el.value().get<std::string>());
            } else {
                values.push_back(el.value().dump());
            }
        }

        // Write header if new file
        if (!file_exists) {
            file << "Timestamp,NodeID";
            for (const auto& k : keys) {
                file << "," << k;
            }
            file << "\n";
        }

        // Write data row
        file << getCurrentTimestamp() << "," << node_id;
        for (const auto& v : values) {
            file << "," << v;
        }
        file << "\n";
        
        file.close();
    }

public:
    static TelemetryLogger& getInstance() {
        static TelemetryLogger instance;
        return instance;
    }

    void start() {
        MessageBus::getInstance().subscribe("#", [this](const Message& msg) {
            if (msg.topic.size() > 10 && msg.topic.substr(msg.topic.size() - 10) == "/Telemetry") {
                this->handleTelemetry(msg);
            }
        });
        std::cout << "[TelemetryLogger] Started persistent CSV logging to logs/telemetry/" << std::endl;
    }
};

#endif // TELEMETRY_LOGGER_HPP
