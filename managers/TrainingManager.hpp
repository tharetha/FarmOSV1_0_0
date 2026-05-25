#ifndef TRAINING_MANAGER_HPP
#define TRAINING_MANAGER_HPP

#include <iostream>
#include <string>
#include <thread>
#include <atomic>
#include <vector>
#include "../utils/json.hpp"
#include "../engine/LlmEngine.hpp"
#include "../engine/ModelEngine.hpp"

class TrainingManager {
private:
    std::atomic<bool> is_training{false};
    LlmEngine llm;

public:
    static TrainingManager& getInstance() {
        static TrainingManager instance;
        return instance;
    }

    bool isCurrentlyTraining() const {
        return is_training;
    }

    // Spawns a background thread to autonomously generate data and train
    void startAutonomousTraining(const std::string& scope, const std::string& item_type, ModelEngine* target_model, 
                                 const std::vector<std::string>& hw_inputs = {}, const std::vector<std::string>& hw_outputs = {}) {
        if (is_training) {
            std::cout << "[TrainingManager] Already training a model. Please wait." << std::endl;
            return;
        }

        is_training = true;
        std::cout << "[TrainingManager] Alerting Farmer: Autonomous Learning requested for " << item_type << "..." << std::endl;
        
        std::thread([this, scope, item_type, target_model, hw_inputs, hw_outputs]() {
            std::cout << "\n===========================================================" << std::endl;
            std::cout << " [AUTONOMOUS TRAINING PIPELINE INITIATED] " << std::endl;
            std::cout << " Scope: " << scope << " | Item: " << item_type << std::endl;
            std::cout << "===========================================================\n" << std::endl;

            // 1. Check if Schema exists, if not generate it
            if (!target_model->hasSchema()) {
                std::string schema_json_str = llm.generateArchitectureSchema(scope, item_type, hw_inputs, hw_outputs);
                if (schema_json_str.empty()) {
                    std::cerr << "[TrainingManager] Failed to generate Architecture Schema. Aborting." << std::endl;
                    is_training = false;
                    return;
                }
                
                try {
                    nlohmann::json new_schema = nlohmann::json::parse(schema_json_str);
                    target_model->setSchemaAndInit(new_schema);
                    std::cout << "[TrainingManager] Successfully built new AI Architecture for " << item_type << "." << std::endl;
                } catch(const std::exception& e) {
                    std::cerr << "[TrainingManager] JSON Parsing error on Schema: " << e.what() << std::endl;
                    is_training = false;
                    return;
                }
            }

            // 2. Generate Synthetic Dataset via LLM using the Schema
            std::string dataset_json_str = llm.generateTrainingData(scope, item_type, target_model->getSchema());
            
            if (dataset_json_str.empty()) {
                std::cerr << "[TrainingManager] Failed to generate dataset. Aborting." << std::endl;
                is_training = false;
                return;
            }

            // 3. Parse the JSON dataset
            std::vector<std::vector<float>> X_train;
            std::vector<std::vector<float>> y_train;
            
            try {
                nlohmann::json dataset = nlohmann::json::parse(dataset_json_str);
                for (const auto& sample : dataset) {
                    std::vector<float> x_row;
                    for (const auto& x_val : sample["X"]) {
                        x_row.push_back(x_val.get<float>());
                    }
                    X_train.push_back(x_row);

                    std::vector<float> y_row;
                    for (const auto& y_val : sample["y"]) {
                        y_row.push_back(y_val.get<float>());
                    }
                    y_train.push_back(y_row);
                }
                std::cout << "[TrainingManager] Successfully parsed " << X_train.size() << " samples from LLM." << std::endl;
            } catch(const std::exception& e) {
                std::cerr << "[TrainingManager] JSON Parsing error on LLM dataset: " << e.what() << std::endl;
                is_training = false;
                return;
            }

            // 4. Train the model natively using the dedicated MLP CPU cores
            if (target_model) {
                target_model->trainFromData(X_train, y_train);
            }

            std::cout << "\n===========================================================" << std::endl;
            std::cout << " [AUTONOMOUS TRAINING COMPLETE] " << std::endl;
            std::cout << " The farm can now manage " << item_type << " optimally!" << std::endl;
            std::cout << "===========================================================\n" << std::endl;

            is_training = false;
        }).detach();
    }
};

#endif // TRAINING_MANAGER_HPP
