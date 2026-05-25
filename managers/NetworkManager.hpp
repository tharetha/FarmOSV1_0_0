#ifndef NETWORK_MANAGER_HPP
#define NETWORK_MANAGER_HPP

#include <iostream>
#include <string>
#include <atomic>
#include <thread>
#include <chrono>

#include "../core/MessageBus.hpp"
#include "../utils/json.hpp"

#ifdef ENABLE_MQTT
#include <mqtt/async_client.h>
#endif

class NetworkManager {
private:
    std::string broker_address;
    std::string client_id;
    std::atomic<bool> running{false};

#ifdef ENABLE_MQTT
    mqtt::async_client client;

    // ── Pretty-print helpers ─────────────────────────────────────────────────
    static std::string fval(const nlohmann::json& j, const std::string& key) {
        if (j.contains(key) && !j[key].is_null() && j[key] != -1.0f)
            return j[key].dump();
        return "N/A";
    }

    static void printTelemetrySummary(const nlohmann::json& p) {
        std::string node = p.value("node_id", "?");
        std::string sec  = p.value("section",  "?");
        std::cout << "\n┌─── TELEMETRY ─── Node: " << node << "  Section: " << sec << std::endl;
        std::cout << "│  Temp-1: "    << fval(p,"temperature_1") << "°C"
                  << "   Hum-1: "    << fval(p,"humidity_1")    << "%"
                  << "   Temp-2: "   << fval(p,"temperature_2") << "°C"
                  << "   Hum-2: "    << fval(p,"humidity_2")    << "%" << std::endl;
        std::cout << "│  Water: "     << fval(p,"water_level_cm") << "cm"
                  << "   Bird@Feeder: " << (p.value("bird_at_feeder",false) ? "YES" : "no")
                  << "   Feeder: "   << p.value("feeder_state","?") 
                  << "   Feeds: "    << p.value("feeds_this_session", 0) << std::endl;
        std::cout << "│  Actuators → Vent: " << p.value("vent_flap_pos",0)   << "°"
                  << "  Feeder: "  << p.value("feeder_gate_pos",0) << "°"
                  << "  Valve: "   << p.value("water_valve_pos",0) << "°"
                  << "  Lamp: "    << p.value("lamp_shade_pos",0)  << "°" << std::endl;
        std::cout << "│  Uptime: "    << p.value("uptime_s",0) << "s" << std::endl;
        std::cout << "└──────────────────────────────────────────────────" << std::endl;
    }

    static void printFeedEvent(const nlohmann::json& p) {
        std::cout << "\n╔══ 🐔 FEED EVENT ══════════════════════════════════════╗" << std::endl;
        std::cout << "║  Node    : " << p.value("node_id","?") << std::endl;
        std::cout << "║  Section : " << p.value("section","?") << std::endl;
        std::cout << "║  Total Feeds (session): " << p.value("feed_count_session",0) << std::endl;
        std::cout << "║  Dispense angle: " << p.value("feeder_open_deg",0) << "°"
                  << "  for " << p.value("dispense_ms",0) << "ms" << std::endl;
        std::cout << "╚═══════════════════════════════════════════════════════╝" << std::endl;
    }

    class MqttCallback : public virtual mqtt::callback {
        void connection_lost(const std::string& cause) override {
            std::cerr << "\n[NetworkManager] ⚠  MQTT connection to broker lost!"
                      << (cause.empty() ? "" : " Reason: " + cause) << std::endl;
            std::cerr << "[NetworkManager] Will attempt reconnect..." << std::endl;
        }

        void message_arrived(mqtt::const_message_ptr msg) override {
            const std::string& topic = msg->get_topic();
            try {
                nlohmann::json payload = nlohmann::json::parse(msg->to_string());

                // ── Feed events get their own banner ──────────────────────
                if (topic.find("/FeedEvent") != std::string::npos) {
                    printFeedEvent(payload);
                }
                // ── Telemetry: pretty-print summary ───────────────────────
                else if (topic.find("/Telemetry") != std::string::npos) {
                    printTelemetrySummary(payload);
                }
                // ── Handshakes ────────────────────────────────────────────
                else if (topic == "System/NodeHandshake") {
                    std::cout << "\n[NetworkManager] ↔  Handshake from node: "
                              << payload.value("node_id","?") << " → "
                              << payload.value("scope","?") << "/"
                              << payload.value("section","?") << std::endl;
                }
                // ── Anything else ─────────────────────────────────────────
                else {
                    std::cout << "[NetworkManager] ← " << topic
                              << " : " << msg->to_string() << std::endl;
                }

                // Forward to internal MessageBus regardless
                MessageBus::getInstance().publish(topic, payload);

            } catch (const std::exception& e) {
                std::cerr << "[NetworkManager] Bad JSON on topic " << topic
                          << " : " << e.what() << std::endl;
            }
        }

        void delivery_complete(mqtt::delivery_token_ptr token) override {}
    } cb;
#endif

    NetworkManager() 
#ifdef ENABLE_MQTT
        : broker_address("tcp://localhost:1883"), 
          client_id("FarmOS_Core_Bridge"),
          client(broker_address, client_id)
#endif
    {
    }

public:
    static NetworkManager& getInstance() {
        static NetworkManager instance;
        return instance;
    }

    void start() {
        if (running) return;
        running = true;

#ifdef ENABLE_MQTT
        client.set_callback(cb);
        mqtt::connect_options connOpts;
        connOpts.set_keep_alive_interval(20);
        connOpts.set_clean_session(true);

        try {
            std::cout << "[NetworkManager] Connecting to MQTT broker at " << broker_address << "..." << std::endl;
            mqtt::token_ptr tok = client.connect(connOpts);
            tok->wait();
            std::cout << "[NetworkManager] MQTT Connected." << std::endl;

            // Subscribe to all inbound topics from edge nodes
            client.subscribe("System/NodeHandshake", 1)->wait();
            client.subscribe("Garden/#",  1)->wait();
            client.subscribe("Poultry/#", 1)->wait();

            std::cout << "[NetworkManager] ✓ Connected to MQTT broker at " << broker_address << std::endl;
            std::cout << "[NetworkManager] ✓ Subscribed: System/NodeHandshake, Garden/#, Poultry/#" << std::endl;
            std::cout << "[NetworkManager] ── Listening for edge nodes... ──" << std::endl;

            // Now, bridge outbound commands from internal MessageBus to external MQTT.
            // Any topic ending in /Command will be forwarded to physical nodes.
            MessageBus::getInstance().subscribe("#", [this](const Message& msg) {
                if (msg.topic.size() > 8 && msg.topic.substr(msg.topic.size() - 8) == "/Command") {
                    this->publishExternal(msg.topic, msg.payload);
                }
            });

        } catch (const mqtt::exception& exc) {
            std::cerr << "[NetworkManager] MQTT Exception: " << exc.what() << std::endl;
        }
#else
        std::cout << "[NetworkManager] Started in SIMULATION MODE (ENABLE_MQTT is OFF)." << std::endl;
        // In simulation mode, we just mock the bridging.
        MessageBus::getInstance().subscribe("#", [this](const Message& msg) {
            if (msg.topic.size() > 8 && msg.topic.substr(msg.topic.size() - 8) == "/Command") {
                this->publishExternal(msg.topic, msg.payload);
            }
        });
#endif
    }

    void stop() {
        if (!running) return;
        running = false;

#ifdef ENABLE_MQTT
        try {
            std::cout << "[NetworkManager] Disconnecting MQTT..." << std::endl;
            client.disconnect()->wait();
            std::cout << "[NetworkManager] MQTT Disconnected." << std::endl;
        } catch (const mqtt::exception& exc) {
            std::cerr << "[NetworkManager] MQTT Disconnect Exception: " << exc.what() << std::endl;
        }
#endif
    }

    void publishExternal(const std::string& topic, const nlohmann::json& payload) {
#ifdef ENABLE_MQTT
        try {
            std::string payload_str = payload.dump();
            mqtt::message_ptr pubmsg = mqtt::make_message(topic, payload_str);
            pubmsg->set_qos(1);
            client.publish(pubmsg)->wait();
            // Pretty-print the outbound command
            std::cout << "\n[NetworkManager] → COMMAND SENT to " << topic << std::endl;
            for (auto& [k, v] : payload.items()) {
                std::cout << "   " << k << " = " << v.dump() << std::endl;
            }
        } catch (const mqtt::exception& exc) {
            std::cerr << "[NetworkManager] MQTT Publish Exception: " << exc.what() << std::endl;
        }
#else
        std::cout << "\n[NetworkManager-SIM] → COMMAND (virtual MQTT): " << topic << std::endl;
        for (auto& [k, v] : payload.items()) {
            std::cout << "   " << k << " = " << v.dump() << std::endl;
        }
#endif
    }
};

#endif // NETWORK_MANAGER_HPP
