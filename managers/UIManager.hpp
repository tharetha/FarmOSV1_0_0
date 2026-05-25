#ifndef UI_MANAGER_HPP
#define UI_MANAGER_HPP

#include <iostream>
#include <string>
#include <thread>
#include <mutex>
#include <vector>
#include <map>
#include <fstream>
#include <sstream>
#include <chrono>

#ifdef _WIN32
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include "../utils/httplib.h"
#include "../utils/json.hpp"
#include "ConfigManager.hpp"
#include "../core/MessageBus.hpp"
#include "../core/SystemManager.hpp"

class UIManager {
private:
    httplib::Server svr;
    std::thread ui_thread;
    std::string session_token;
    std::mutex ui_mutex;

    // State
    std::vector<nlohmann::json> recent_alerts;
    std::vector<nlohmann::json> connected_boards;
    std::chrono::steady_clock::time_point start_time;

    UIManager() {
        session_token = "sess_" + std::to_string(std::rand());
        start_time = std::chrono::steady_clock::now();
    }

    bool isAuthenticated(const httplib::Request& req) {
        std::string expected = ConfigManager::getInstance().getUiPassword();
        if (expected.empty()) return true;
        if (req.has_header("Authorization")) {
            if (req.get_header_value("Authorization") == "Bearer " + session_token)
                return true;
        }
        return false;
    }

    long long getUptimeSeconds() {
        auto now = std::chrono::steady_clock::now();
        return std::chrono::duration_cast<std::chrono::seconds>(now - start_time).count();
    }

    // Load dashboard HTML from file (falls back to minimal inline if not found)
    std::string getDashboardHtml() {
        std::ifstream f("ui/index.html");
        if (f.good()) {
            std::ostringstream ss;
            ss << f.rdbuf();
            return ss.str();
        }
        // Minimal fallback
        return R"(<html><body style="background:#0a0f1e;color:#7dd3fc;font-family:monospace;padding:40px">
            <h1>FarmOS Edge OS</h1><p>UI assets not found. Please ensure ui/index.html exists.</p>
            <p>API is running. Try <a href="/api/status" style="color:#38bdf8">/api/status</a></p>
            </body></html>)";
    }

    // Send critical crash report to KTS Technologies
    void sendCrashReport(const nlohmann::json& error_payload) {
        std::thread([error_payload]() {
            nlohmann::json report;
            report["system"]    = "FarmOS V1";
            report["vendor"]    = "KTS Technologies Ltd";
            report["severity"]  = "CRITICAL";
            report["error"]     = error_payload;
            report["timestamp"] = std::time(nullptr);

            std::string payload = report.dump();
            std::string tmp = "kts_crash_report.json";
            std::ofstream out(tmp);
            out << payload;
            out.close();

            // POST to KTS crash intake endpoint via curl
            std::string cmd = "curl -s -X POST -H \"Content-Type: application/json\" "
                              "-d @" + tmp + " "
                              "\"https://kts-technologies.example.com/api/crash-report\" "
                              "> nul 2>&1";
            system(cmd.c_str());
            std::remove(tmp.c_str());

            std::cout << "[UIManager] KTS Crash Report submitted." << std::endl;
        }).detach();
    }

    void setupRoutes() {
        // ── Serve dashboard HTML ──────────────────────────────────────────
        svr.Get("/", [this](const httplib::Request&, httplib::Response& res) {
            res.set_content(getDashboardHtml(), "text/html");
        });

        // ── Auth ──────────────────────────────────────────────────────────
        svr.Post("/api/login", [this](const httplib::Request& req, httplib::Response& res) {
            try {
                auto body = nlohmann::json::parse(req.body);
                std::string pwd = body.value("password", "");
                std::string expected = ConfigManager::getInstance().getUiPassword();
                if (expected.empty() || pwd == expected) {
                    res.set_content(nlohmann::json{{"success", true}, {"token", session_token}}.dump(), "application/json");
                } else {
                    res.status = 401;
                    res.set_content(nlohmann::json{{"error", "Invalid password"}}.dump(), "application/json");
                }
            } catch(...) { res.status = 400; }
        });

        // ── System Status ─────────────────────────────────────────────────
        svr.Get("/api/status", [this](const httplib::Request& req, httplib::Response& res) {
            if (!isAuthenticated(req)) { res.status = 401; return; }

            std::unique_lock<std::mutex> lock(ui_mutex);
            nlohmann::json s;
            s["uptime_seconds"]  = getUptimeSeconds();
            s["mqtt_connected"]  = true;
            s["llm_ready"]       = (std::getenv("GEMINI_API_KEY") != nullptr);
            s["alert_count"]     = recent_alerts.size();
            s["scope_count"]     = SystemManager::getInstance().getActiveScopesJson().size();
            s["board_count"]     = connected_boards.size();
            s["alerts"]          = recent_alerts;
            res.set_content(s.dump(), "application/json");
        });

        // ── Active Scopes ─────────────────────────────────────────────────
        svr.Get("/api/scopes", [this](const httplib::Request& req, httplib::Response& res) {
            if (!isAuthenticated(req)) { res.status = 401; return; }
            auto scopes = SystemManager::getInstance().getActiveScopesJson();
            res.set_content(scopes.dump(), "application/json");
        });

        // ── Single Scope Detail (with last telemetry) ─────────────────────
        svr.Get("/api/scope/detail", [this](const httplib::Request& req, httplib::Response& res) {
            if (!isAuthenticated(req)) { res.status = 401; return; }
            std::string key = req.get_param_value("key"); // e.g. Garden/Tomato_Field_1
            auto scopes = SystemManager::getInstance().getActiveScopesJson();
            for (auto& s : scopes) {
                if (s.value("key", "") == key) {
                    res.set_content(s.dump(), "application/json");
                    return;
                }
            }
            res.status = 404;
            res.set_content(R"({"error":"scope not found"})", "application/json");
        });

        // ── Connected Boards ──────────────────────────────────────────────
        svr.Get("/api/boards", [this](const httplib::Request& req, httplib::Response& res) {
            if (!isAuthenticated(req)) { res.status = 401; return; }
            std::unique_lock<std::mutex> lock(ui_mutex);
            res.set_content(nlohmann::json(connected_boards).dump(), "application/json");
        });

        // ── Error Logs ────────────────────────────────────────────────────
        svr.Get("/api/alerts", [this](const httplib::Request& req, httplib::Response& res) {
            if (!isAuthenticated(req)) { res.status = 401; return; }
            std::unique_lock<std::mutex> lock(ui_mutex);
            res.set_content(nlohmann::json(recent_alerts).dump(), "application/json");
        });

        svr.Delete("/api/alerts", [this](const httplib::Request& req, httplib::Response& res) {
            if (!isAuthenticated(req)) { res.status = 401; return; }
            std::unique_lock<std::mutex> lock(ui_mutex);
            recent_alerts.clear();
            res.set_content(R"({"success":true})", "application/json");
        });

        // ── Add New Scope/Section ─────────────────────────────────────────
        svr.Post("/api/scope/add", [this](const httplib::Request& req, httplib::Response& res) {
            if (!isAuthenticated(req)) { res.status = 401; return; }
            try {
                auto body = nlohmann::json::parse(req.body);
                std::string scope   = body.at("scope").get<std::string>();
                std::string section = body.at("section").get<std::string>();
                std::string item    = body.at("item_type").get<std::string>();
                int age             = body.value("age_days", 0);

                // Update farm_config.json
                std::ifstream cfgIn("farm_config.json");
                nlohmann::json cfg = nlohmann::json::parse(cfgIn);
                cfgIn.close();

                cfg["scopes"][scope]["sections"][section]["item_type"] = item;
                cfg["scopes"][scope]["sections"][section]["age_days"]  = age;

                std::ofstream cfgOut("farm_config.json");
                cfgOut << cfg.dump(2);
                cfgOut.close();

                // Hot-reload the ConfigManager
                ConfigManager::getInstance().loadConfig("farm_config.json");

                res.set_content(R"({"success":true,"message":"Scope/section added. Board can now handshake."})", "application/json");
            } catch(const std::exception& e) {
                res.status = 400;
                res.set_content(nlohmann::json{{"error", e.what()}}.dump(), "application/json");
            }
        });

        // ── Soft Reset a Scope ────────────────────────────────────────────
        svr.Post("/api/command/soft-reset", [this](const httplib::Request& req, httplib::Response& res) {
            if (!isAuthenticated(req)) { res.status = 401; return; }
            try {
                auto body = nlohmann::json::parse(req.body);
                MessageBus::getInstance().publish("System/Command/SoftReset", body, MessagePriority::HIGH);
                res.set_content(R"({"success":true})", "application/json");
            } catch(...) { res.status = 400; }
        });

        // ── Hard Reset (Full) ─────────────────────────────────────────────
        svr.Post("/api/command/hard-reset", [this](const httplib::Request& req, httplib::Response& res) {
            if (!isAuthenticated(req)) { res.status = 401; return; }
            auto body = nlohmann::json::parse(req.body);
            MessageBus::getInstance().publish("System/Command/HardReset", body, MessagePriority::CRITICAL);
            res.set_content(R"({"success":true})", "application/json");
        });

        // ── KTS Crash Report (manual trigger from UI) ─────────────────────
        svr.Post("/api/crash-report", [this](const httplib::Request& req, httplib::Response& res) {
            if (!isAuthenticated(req)) { res.status = 401; return; }
            try {
                auto body = nlohmann::json::parse(req.body);
                sendCrashReport(body);
                res.set_content(R"({"success":true,"message":"Crash report submitted to KTS Technologies Ltd."})", "application/json");
            } catch(...) { res.status = 400; }
        });

        // ── Config info (read-only) ───────────────────────────────────────
        svr.Get("/api/config", [this](const httplib::Request& req, httplib::Response& res) {
            if (!isAuthenticated(req)) { res.status = 401; return; }
            std::ifstream f("farm_config.json");
            if (!f.good()) { res.status = 404; return; }
            std::ostringstream ss; ss << f.rdbuf();
            res.set_content(ss.str(), "application/json");
        });
    }

public:
    static UIManager& getInstance() {
        static UIManager instance;
        return instance;
    }

    void start() {
        // Track connected boards from handshake messages
        MessageBus::getInstance().subscribe("System/NodeHandshake", [this](const Message& msg) {
            std::unique_lock<std::mutex> lock(ui_mutex);
            std::string node_id = msg.payload.value("node_id", "unknown");
            // Update or insert board record
            bool found = false;
            for (auto& b : connected_boards) {
                if (b.value("node_id","") == node_id) {
                    b = msg.payload;
                    b["last_seen"] = std::time(nullptr);
                    found = true; break;
                }
            }
            if (!found) {
                nlohmann::json board = msg.payload;
                board["last_seen"] = std::time(nullptr);
                board["auth_ok"] = true;
                connected_boards.push_back(board);
            }
        });

        // Track alerts (keep last 50)
        MessageBus::getInstance().subscribe("UI/System/Alerts", [this](const Message& msg) {
            std::unique_lock<std::mutex> lock(ui_mutex);
            nlohmann::json alert = msg.payload;
            alert["timestamp"] = std::time(nullptr);
            recent_alerts.insert(recent_alerts.begin(), alert);
            if (recent_alerts.size() > 50) recent_alerts.pop_back();

            // Auto-submit KTS crash report on CRITICAL alerts
            if (msg.payload.value("severity", "") == "CRITICAL") {
                sendCrashReport(msg.payload);
            }
        });

        setupRoutes();

        ui_thread = std::thread([this]() {
            std::cout << "[UIManager] Web Dashboard running on http://localhost:8080" << std::endl;
            svr.listen("0.0.0.0", 8080);
        });
        ui_thread.detach();
    }

    void stop() { svr.stop(); }
};

#endif // UI_MANAGER_HPP
