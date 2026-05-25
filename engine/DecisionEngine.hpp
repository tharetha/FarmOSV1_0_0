#ifndef DECISION_ENGINE_HPP
#define DECISION_ENGINE_HPP

#include <iostream>
#include <string>
#include <memory>
#include <thread>

#include "SafetyManager.hpp"
#include "ModelEngine.hpp"
#include "LlmEngine.hpp"
#include "../utils/json.hpp"
#include "../core/MessageBus.hpp"
#include "../managers/TrainingManager.hpp"

class DecisionEngine {
private:
    std::string scope;
    std::string section;
    std::string item_type;
    int age_days;

    SafetyManager safety_manager;
    std::unique_ptr<ModelEngine> model_engine;
    std::unique_ptr<LlmEngine> llm_engine;

    // A simple counter to trigger LLM analysis occasionally, not every tick
    int tick_counter = 0;

    std::vector<std::string> hw_inputs;
    std::vector<std::string> hw_outputs;

public:
    DecisionEngine(const std::string& scope_name, const std::string& section_name, const std::string& item, int age,
                   const std::vector<std::string>& inputs = {}, const std::vector<std::string>& outputs = {})
        : scope(scope_name), section(section_name), item_type(item), age_days(age), hw_inputs(inputs), hw_outputs(outputs) {
        
        // 1. Initialize Safety Manager
        safety_manager.loadRules("safety_rules.json");

        // 2. Initialize Model Engine
        model_engine = std::make_unique<ModelEngine>(scope, item_type);

        // 3. Initialize LLM Engine
        llm_engine = std::make_unique<LlmEngine>();

        std::cout << "[DecisionEngine] Pipeline initialized for " << scope << "/" << section << std::endl;

        // 4. Check for missing weights and trigger autonomous training
        if (model_engine->requiresTraining()) {
            TrainingManager::getInstance().startAutonomousTraining(scope, item_type, model_engine.get(), hw_inputs, hw_outputs);
        }
    }

    void evaluateTelemetry(const std::string& node_id, const nlohmann::json& telemetry) {
        std::string command_topic = scope + "/" + section + "/" + node_id + "/Command";
        
        // ---------------------------------------------------------
        // STAGE 1: SAFETY CHECK (Hard Rules)
        // ---------------------------------------------------------
        DecisionResult safety_result = safety_manager.evaluate(item_type, age_days, telemetry);
        
        if (safety_result.is_override) {
            std::cout << "\n[DecisionEngine] !!! SAFETY OVERRIDE TRIGGERED !!!" << std::endl;
            std::cout << "[DecisionEngine] Reason: " << safety_result.reason << std::endl;
            
            // Publish emergency override with CRITICAL priority
            MessageBus::getInstance().publish(command_topic, safety_result.actuation_command, MessagePriority::CRITICAL);
            
            // Send anomaly to LLM asynchronously
            nlohmann::json llm_context = telemetry;
            llm_context["anomaly"] = safety_result.reason;
            
            std::thread([this, llm_context]() {
                std::string advice = llm_engine->analyzeAnomaly(scope, item_type, llm_context);
                std::cout << "\n[LLM STRATEGY ADVICE] " << advice << std::endl;
            }).detach();
            
            return; // Skip ML optimization because we are in an emergency
        }

        // ---------------------------------------------------------
        // STAGE 2: LOCAL ML OPTIMIZATION (Soft Rules)
        // ---------------------------------------------------------
        if (TrainingManager::getInstance().isCurrentlyTraining()) {
            std::cout << "[DecisionEngine] Skipping ML Optimization (Model is currently training autonomously)..." << std::endl;
        } else {
            nlohmann::json ml_actuation = model_engine->predictOptimization(age_days, telemetry);
            
            if (!ml_actuation.empty()) {
                std::cout << "[DecisionEngine] ML Model predicted optimal actuation." << std::endl;
                MessageBus::getInstance().publish(command_topic, ml_actuation);
            } else {
                std::cout << "[DecisionEngine] ML Model: Environment optimal. No actuation needed." << std::endl;
            }
        }

        // ---------------------------------------------------------
        // STAGE 3: LLM STRATEGIC REVIEW
        // ---------------------------------------------------------
        tick_counter++;
        if (tick_counter % 10 == 0) { // E.g., every 10 telemetry events
            std::cout << "[DecisionEngine] Scheduled LLM Strategy Review..." << std::endl;
            nlohmann::json llm_context = telemetry;
            std::thread([this, llm_context]() {
                std::string advice = llm_engine->analyzeAnomaly(scope, item_type, llm_context);
                std::cout << "\n[LLM STRATEGY ADVICE] " << advice << std::endl;
            }).detach();
        }
    }
};

#endif // DECISION_ENGINE_HPP
