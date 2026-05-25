#ifndef MESSAGE_BUS_HPP
#define MESSAGE_BUS_HPP

#include <iostream>
#include <vector>
#include <queue>
#include <map>
#include <thread>
#include <functional>
#include <string>
#include <atomic>
#include <mutex>
#include <algorithm>
#include <condition_variable>
#include "../utils/json.hpp"

enum class MessagePriority {
    LOW = 0,
    NORMAL = 1,
    HIGH = 2,
    CRITICAL = 3
};

struct Message {
    std::string topic;
    nlohmann::json payload;
    MessagePriority priority;

    Message(const std::string& t, const nlohmann::json& p, MessagePriority prio = MessagePriority::NORMAL) 
        : topic(t), payload(p), priority(prio) {}

    // priority_queue puts largest element at top. So we want lower priority enum value to be "less than" higher.
    bool operator<(const Message& other) const {
        return static_cast<int>(priority) < static_cast<int>(other.priority);
    }
};

using MessageCallback = std::function<void(const Message&)>;

class MessageBus {
private:
    std::map<std::string, std::vector<MessageCallback>> subscribers;
    std::priority_queue<Message> msg_queue;
    std::mutex bus_mutex;
    std::condition_variable cv;
    std::atomic<bool> running{false};
    std::thread worker_thread;

    MessageBus() {}

    void workerLoop() {
        while (running) {
            Message msg("", nlohmann::json{});
            {
                std::unique_lock<std::mutex> lock(bus_mutex);
                cv.wait(lock, [this]() { return !msg_queue.empty() || !running; });
                
                if (!running && msg_queue.empty()) {
                    break;
                }

                msg = msg_queue.top();
                msg_queue.pop();
            }

            // Dispatch message to subscribers
            // In a more advanced implementation, we would handle wildcard matching here (e.g. Garden/#)
            // For now, exact topic match + prefix match
            std::vector<MessageCallback> callbacks_to_invoke;
            {
                std::unique_lock<std::mutex> lock(bus_mutex);
                for (const auto& pair : subscribers) {
                    const std::string& sub_topic = pair.first;
                    // Exact match or prefix match if topic ends with wildcard (simple implementation)
                    bool match = false;
                    if (sub_topic.back() == '#' || sub_topic.back() == '*') {
                        std::string prefix = sub_topic.substr(0, sub_topic.length() - 1);
                        if (msg.topic.find(prefix) == 0) match = true;
                    } else if (msg.topic == sub_topic) {
                        match = true;
                    }

                    if (match) {
                        for (const auto& cb : pair.second) {
                            callbacks_to_invoke.push_back(cb);
                        }
                    }
                }
            }

            for (const auto& cb : callbacks_to_invoke) {
                cb(msg);
            }
        }
    }

public:
    static MessageBus& getInstance() {
        static MessageBus instance;
        return instance;
    }

    void start() {
        if (!running) {
            running = true;
            worker_thread = std::thread(&MessageBus::workerLoop, this);
            std::cout << "[MessageBus] Started." << std::endl;
        }
    }

    void stop() {
        if (running) {
            running = false;
            cv.notify_all();
            if (worker_thread.joinable()) {
                worker_thread.join();
            }
            std::cout << "[MessageBus] Stopped." << std::endl;
        }
    }

    void publish(const std::string& topic, const nlohmann::json& payload, MessagePriority priority = MessagePriority::NORMAL) {
        std::unique_lock<std::mutex> lock(bus_mutex);
        msg_queue.emplace(topic, payload, priority);
        cv.notify_one();
    }

    void subscribe(const std::string& topic, MessageCallback callback) {
        std::unique_lock<std::mutex> lock(bus_mutex);
        subscribers[topic].push_back(callback);
    }
};

#endif // MESSAGE_BUS_HPP
