#ifndef MODEL_ENGINE_HPP
#define MODEL_ENGINE_HPP

#include <iostream>
#include <vector>
#include <string>
#include "../ml/Models/NonLinearModel/mlp.hpp"
#include "../utils/json.hpp"

#include <fstream>

class ModelEngine {
private:
    mlp::mlp* model = nullptr;
    std::string scope;
    std::string item_type;
    bool needs_training = false;
    nlohmann::json schema;
    bool has_schema = false;

public:
    ModelEngine(const std::string& scope_name, const std::string& item) : scope(scope_name), item_type(item) {
        std::string schema_file = "models/" + scope + "_" + item_type + "_schema.json";
        std::ifstream file(schema_file);
        
        if (file.is_open()) {
            file >> schema;
            has_schema = true;
            initModelFromSchema();
            
            std::string weights_file = "models/" + scope + "_" + item_type + "_weights.json";
            if (model->load(weights_file)) {
                std::cout << "[ModelEngine] Initialized with saved weights for " << scope << " - " << item_type << std::endl;
            } else {
                std::cout << "[ModelEngine] Weights not found for " << scope << " - " << item_type << ". Needs training!" << std::endl;
                needs_training = true;
            }
        } else {
            std::cout << "[ModelEngine] Schema not found for " << scope << " - " << item_type << ". Needs full architecture design!" << std::endl;
            needs_training = true;
        }
    }

    void initModelFromSchema() {
        if (!has_schema || !schema.contains("mlp_structure")) return;
        
        auto structure = schema["mlp_structure"].get<std::vector<int>>();
        if (structure.size() < 2) return;
        
        if (model) delete model;
        
        // Build the mlp dynamically
        int num_layers = structure.size();
        int input_nodes = structure.front();
        int output_nodes = structure.back();
        int hidden_nodes = structure[1]; // simplified: assumes uniform hidden layers for the mlp constructor
        
        model = new mlp::mlp(num_layers, input_nodes, hidden_nodes, "relu", output_nodes, "relu");
        model->setup(structure, output_nodes);
    }

    void setSchemaAndInit(const nlohmann::json& new_schema) {
        schema = new_schema;
        has_schema = true;
        initModelFromSchema();
        std::string schema_file = "models/" + scope + "_" + item_type + "_schema.json";
        std::ofstream file(schema_file);
        file << schema.dump(4);
    }

    bool requiresTraining() const {
        return needs_training;
    }

    const nlohmann::json& getSchema() const {
        return schema;
    }

    bool hasSchema() const {
        return has_schema;
    }

    void trainFromData(const std::vector<std::vector<float>>& X, const std::vector<std::vector<float>>& y) {
        if (!model) return;
        std::cout << "[ModelEngine] Starting MLP Training (" << X.size() << " samples)..." << std::endl;
        model->fit(X, y, 100, 0.01f);
        std::string weights_file = "models/" + scope + "_" + item_type + "_weights.json";
        model->save(weights_file);
        needs_training = false;
        std::cout << "[ModelEngine] Training complete and weights saved." << std::endl;
    }

    ~ModelEngine() {
        if (model) delete model;
    }

    nlohmann::json predictOptimization(int age_days, const nlohmann::json& telemetry) {
        nlohmann::json actuation;
        if (!model || !has_schema || needs_training) return actuation;

        std::vector<float> input;
        
        // Dynamically build input vector
        for (const auto& key : schema["inputs"]) {
            std::string k = key.get<std::string>();
            if (k == "age_days") {
                input.push_back(static_cast<float>(age_days));
            } else {
                input.push_back(telemetry.value(k, 0.0f));
            }
        }

        std::vector<float> pred = model->predict(input);

        // Dynamically build actuation payload
        int idx = 0;
        for (const auto& key : schema["outputs"]) {
            std::string k = key.get<std::string>();
            if (idx < pred.size() && pred[idx] > 10.0f) { // Threshold logic
                // Simple heuristic to build meaningful actuation JSON
                if (k.find("duration") != std::string::npos) {
                    actuation[k] = static_cast<int>(pred[idx]);
                    if (k.find("water") != std::string::npos) actuation["valve_state"] = "OPEN";
                } else if (k.find("speed") != std::string::npos) {
                    actuation[k] = static_cast<int>(pred[idx]);
                    if (k.find("fan") != std::string::npos) actuation["fan_state"] = "ON";
                } else {
                    actuation[k] = pred[idx];
                }
            }
            idx++;
        }
        
        if (!actuation.empty()) actuation["priority"] = "NORMAL";

        return actuation;
    }
};

#endif // MODEL_ENGINE_HPP
