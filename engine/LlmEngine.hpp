#ifndef LLM_ENGINE_HPP
#define LLM_ENGINE_HPP

#include <iostream>
#include <string>
#include <vector>
#include <memory>
#include <cstdio>
#include "../utils/json.hpp"

#ifdef ENABLE_OPENSSL
#define CPPHTTPLIB_OPENSSL_SUPPORT
#ifdef _WIN32
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include "../utils/httplib.h"
#endif

class LlmEngine {
private:
    std::string api_key;
    std::string api_endpoint = "generativelanguage.googleapis.com";
    std::string api_path = "/v1beta/models/gemini-pro:generateContent?key=";

    // A simple method to execute a shell command and capture stdout
    std::string execCurl(const std::string& url, const std::string& json_payload) {
        std::string result;
        // Escape quotes for Windows CMD/PowerShell if needed, but a simple file dump is safer.
        // We will dump the payload to a temp file and tell curl to read from it.
        std::string tmp_file = "temp_llm_payload.json";
        std::ofstream out(tmp_file);
        out << json_payload;
        out.close();

        std::string cmd = "curl -s -X POST -H \"Content-Type: application/json\" -d @" + tmp_file + " \"" + url + "\"";
        
        // Windows uses _popen, Linux uses popen
#ifdef _WIN32
        FILE* pipe = _popen(cmd.c_str(), "r");
#else
        FILE* pipe = popen(cmd.c_str(), "r");
#endif
        if (!pipe) return "ERROR";
        
        char buffer[128];
        while (fgets(buffer, sizeof(buffer), pipe) != nullptr) {
            result += buffer;
        }
#ifdef _WIN32
        _pclose(pipe);
#else
        pclose(pipe);
#endif
        std::remove(tmp_file.c_str());
        return result;
    }

public:
    LlmEngine() {
        // Load API key from environment variable or config
        const char* key_env = std::getenv("GEMINI_API_KEY");
        if (key_env) {
            api_key = key_env;
        } else {
            api_key = "YOUR_API_KEY_HERE";
            std::cerr << "[LlmEngine] WARNING: GEMINI_API_KEY not found. LLM calls will fail." << std::endl;
        }
    }

    std::string analyzeAnomaly(const std::string& scope, const std::string& item_type, const nlohmann::json& telemetry) {
        std::cout << "[LlmEngine] Sending telemetry anomaly to Gemini for " << scope << ":" << item_type << "..." << std::endl;

        std::string prompt = "You are FarmOS, an AI orchestrator for an agricultural system. "
                             "We detected an anomaly or need strategic advice for a " + item_type + " in the " + scope + ". "
                             "Current telemetry data: " + telemetry.dump() + ". "
                             "Please provide a very short, 1-sentence strategic recommendation on how to adjust environment parameters.";

        nlohmann::json request_body = {
            {"contents", {
                {
                    {"parts", {
                        {{"text", prompt}}
                    }}
                }
            }}
        };

        std::string url = "https://" + api_endpoint + api_path + api_key;
        std::string response_str;

#ifdef ENABLE_OPENSSL
        httplib::SSLClient cli(api_endpoint.c_str());
        cli.set_connection_timeout(10);
        cli.set_read_timeout(10);

        std::string path = api_path + api_key;
        auto res = cli.Post(path.c_str(), request_body.dump(), "application/json");

        if (res && res->status == 200) {
            response_str = res->body;
        } else {
            std::cerr << "[LlmEngine] HTTP Request Failed. Status: " << (res ? res->status : -1) << std::endl;
            return "Unable to reach LLM API.";
        }
#else
        // Fallback to curl if OpenSSL is not compiled into the C++ binary
        response_str = execCurl(url, request_body.dump());
#endif

        try {
            nlohmann::json response_json = nlohmann::json::parse(response_str);
            if (response_json.contains("candidates") && response_json["candidates"].size() > 0) {
                return response_json["candidates"][0]["content"]["parts"][0]["text"].get<std::string>();
            } else {
                return "LLM returned an empty or error response.";
            }
        } catch (...) {
            return "Failed to parse LLM response.";
        }
    }

    std::string generateArchitectureSchema(const std::string& scope, const std::string& item_type, 
                                           const std::vector<std::string>& hw_inputs = {}, const std::vector<std::string>& hw_outputs = {}) {
        std::cout << "[LlmEngine] Requesting autonomous architecture schema for: " << scope << " - " << item_type << "..." << std::endl;

        std::string input_str = hw_inputs.empty() ? "[\"age_days\", \"temperature\", \"moisture\"]" : nlohmann::json(hw_inputs).dump();
        std::string output_str = hw_outputs.empty() ? "[\"water_valve_duration\", \"fan_speed\"]" : nlohmann::json(hw_outputs).dump();

        std::string prompt = "You are an expert agricultural AI architect. I am setting up an Edge AI node for a '" + item_type + "' in a '" + scope + "' environment. "
                             "The connected hardware has inputs: " + input_str + " and outputs: " + output_str + ". "
                             "Design the optimal neural network architecture using EXACTLY those inputs and outputs. Output ONLY valid JSON, exactly like this format: "
                             "{ \"inputs\": " + input_str + ", \"outputs\": " + output_str + ", \"mlp_structure\": [3, 32, 32, 2] }. "
                             "Ensure the first element in 'mlp_structure' matches the size of 'inputs', and the last matches the size of 'outputs'.";

        return sendLlmRequest(prompt);
    }

    std::string generateTrainingData(const std::string& scope, const std::string& item_type, const nlohmann::json& schema) {
        std::cout << "[LlmEngine] Requesting autonomous synthetic dataset for: " << item_type << "..." << std::endl;

        std::string prompt = "You are an expert agricultural AI. Provide a diverse synthetic dataset of 50 samples to train a neural network for " + item_type + " in a " + scope + " environment. "
                             "The schema is: Inputs = " + schema["inputs"].dump() + ", Outputs = " + schema["outputs"].dump() + ". "
                             "Output ONLY valid JSON. The JSON must be an array of objects, each containing an 'X' array (matching inputs length) and a 'y' array (matching outputs length). "
                             "Do not include any markdown formatting, only the raw JSON array.";

        return sendLlmRequest(prompt);
    }

    std::string generateTroubleshootingSteps(const nlohmann::json& error_json) {
        std::cout << "[LlmEngine] Generating actionable troubleshooting steps for error..." << std::endl;
        std::string prompt = "You are an expert agricultural systems engineer. A system failure occurred. "
                             "Error details: " + error_json.dump() + ". "
                             "Provide 3 short, highly actionable steps the farmer can take to fix this problem physically or on the software dashboard. "
                             "Do NOT use markdown. Just output plain text separated by newlines.";
        
        nlohmann::json request_body = {
            {"contents", {
                {
                    {"parts", {
                        {{"text", prompt}}
                    }}
                }
            }}
        };
        
        std::string url = "https://" + api_endpoint + api_path + api_key;
        std::string response_str;

#ifdef ENABLE_OPENSSL
        httplib::SSLClient cli(api_endpoint.c_str());
        cli.set_connection_timeout(10);
        cli.set_read_timeout(10);
        auto res = cli.Post((api_path + api_key).c_str(), request_body.dump(), "application/json");
        if (res && res->status == 200) response_str = res->body;
#else
        response_str = execCurl(url, request_body.dump());
#endif

        try {
            nlohmann::json response_json = nlohmann::json::parse(response_str);
            if (response_json.contains("candidates") && response_json["candidates"].size() > 0) {
                return response_json["candidates"][0]["content"]["parts"][0]["text"].get<std::string>();
            }
        } catch (...) {}
        return "1. Check physical wiring.\n2. Verify power supply.\n3. Reboot the specific node.";
    }

private:
    std::string sendLlmRequest(const std::string& prompt) {
        nlohmann::json request_body = {
            {"contents", {
                {
                    {"parts", {
                        {{"text", prompt}}
                    }}
                }
            }},
            {"generationConfig", {
                {"responseMimeType", "application/json"}
            }}
        };

        std::string url = "https://" + api_endpoint + api_path + api_key;
        std::string response_str;

#ifdef ENABLE_OPENSSL
        httplib::SSLClient cli(api_endpoint.c_str());
        cli.set_connection_timeout(60);
        cli.set_read_timeout(60);

        std::string path = api_path + api_key;
        auto res = cli.Post(path.c_str(), request_body.dump(), "application/json");

        if (res && res->status == 200) {
            response_str = res->body;
        } else {
            std::cerr << "[LlmEngine] HTTP Request Failed. Status: " << (res ? res->status : -1) << std::endl;
            return "";
        }
#else
        response_str = execCurl(url, request_body.dump());
#endif

        try {
            nlohmann::json response_json = nlohmann::json::parse(response_str);
            if (response_json.contains("candidates") && response_json["candidates"].size() > 0) {
                return response_json["candidates"][0]["content"]["parts"][0]["text"].get<std::string>();
            }
        } catch (...) {
            std::cerr << "[LlmEngine] Failed to parse JSON dataset." << std::endl;
        }
        return "";
    }
};

#endif // LLM_ENGINE_HPP
