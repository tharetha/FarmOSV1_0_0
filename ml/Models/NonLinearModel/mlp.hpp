// synchronous mlp with threaded matrix multiplications

# include <vector>
# include <thread> 
# include <mutex>
# include <atomic>
# include <cmath>
# include <cstdlib>
# include <ctime>
# include <iostream>
# include <stdexcept>
# include <fstream>
# include "../../../utils/json.hpp"


namespace mlp{
  struct neuron{
    std::vector<float> weights;
    float bias;
    float output;
    std::vector<float> weights_grad;
    float bias_grad;

    // Optimizer State
    std::vector<float> m_weights;
    std::vector<float> v_weights;
    float m_bias;
    float v_bias;

    neuron(int feature_count){
      for (int i=0; i < feature_count; i++){
        this->weights.push_back(static_cast<float>(std::rand() % 100) / 100.0f - 0.5f);
        this->weights_grad.push_back(0.0f);
        this->m_weights.push_back(0.0f);
        this->v_weights.push_back(0.0f);
      }
      this->bias = static_cast<float>(std::rand() % 100) / 100.0f - 0.5f;
      this->bias_grad = 0.0f;
      this->m_bias = 0.0f;
      this->v_bias = 0.0f;
    }
  };

  struct layer{
    std::vector<neuron> neurons;
    layer(int size, int feature_size){
      for (int i=0; i < size; i++){
        struct neuron n(feature_size);
        this->neurons.push_back(n);
      }
    }
  };

  // activation functions
  float relu(float x){
    return std::max(0.0f, x);
  }

  float relu_derivative(float x){
    return x > 0 ? 1.0f : 0.0f;
  }

  float sigmoid(float x){
    return 1.0f / (1.0f + std::exp(-x));
  }

  float sigmoid_derivative(float x){
    return x * (1.0f - x);
  }

  float tanh(float x){
    return std::tanh(x);
  }

  float tanh_derivative(float x){
    return 1.0f - x * x;
  }

  float softmax(float x){
    return std::exp(x) / std::exp(x);
  }

  float softmax_derivative(float x){
    return x * (1.0f - x);
  }

  class mlp{
    private:
      std::vector<layer> layers;
      int num_layers;

      // neuron count
      int hidden_layer_count;
      int input_layer_count;
      int output_layer_count;

      // activation
      std::string activation;
      std::string output_activation;
      
    public:
      mlp(int layers, int input_layer, int hidden_layer, std::string activation, int output_layer, std::string output_activation){
        this->num_layers = layers;
        this->input_layer_count = input_layer;
        this->hidden_layer_count = hidden_layer;
        this->output_layer_count = output_layer;
        this->activation = activation;
        this->output_activation = output_activation;
      }

      void setup(std::vector<int> featuredimensions, int y_size){
        int prev_layer_size = featuredimensions[0];
        
        // input layer
        struct layer input(this->input_layer_count, prev_layer_size);
        this->layers.push_back(input);
        prev_layer_size = this->input_layer_count;
        
        // hidden layers
        for (int i=1; i < this->num_layers - 1; i++){
          struct layer hidden(this->hidden_layer_count, prev_layer_size);
          this->layers.push_back(hidden);
          prev_layer_size = this->hidden_layer_count;
        }
        
        // output layer
        struct layer output(this->output_layer_count, prev_layer_size);
        this->layers.push_back(output);
      }

      typedef float (*ActivationFunc)(float);

      // swicth activation
      ActivationFunc get_activation(std::string activation){
        if (activation == "relu")
          return &relu;
        if (activation == "sigmoid")
          return &sigmoid;
        if (activation == "tanh")
          return &tanh;
        if (activation == "softmax")
          return &softmax;
        return &relu;
      }
      
      ActivationFunc get_derivative(std::string activation){
        if (activation == "relu")
          return &relu_derivative;
        if (activation == "sigmoid")
          return &sigmoid_derivative;
        if (activation == "tanh")
          return &tanh_derivative;
        if (activation == "softmax")
          return &softmax_derivative;
        return &relu_derivative;
      }

      // feed forward
      // void feed_forward(std::vector<std::vector<float>> x){
      //   for (int i=0; i < this->num_layers; i++){
      //     for (int j=0; j < this->layers[i].neurons.size(); j++){
      //       float sum = 0.0f;
      //       for (int k=0; k < this->layers[i].neurons[j].weights.size(); k++){
      //         sum += this->layers[i].neurons[j].weights[k] * x[j][k];
      //       }
      //       sum += this->layers[i].neurons[j].bias;
      //       this->layers[i].neurons[j].output = this->get_activation(this->activation)(sum);
      //     }
      //   }
      // }

      // train function
      void fit(std::vector<std::vector<float>> x, std::vector<std::vector<float>> y, 
               int epochs, float learning_rate, std::string optimizer = "adam", 
               float tolerance = 1e-6f, int patience = 5){
        
        float previous_loss = 1e9f;
        int patience_counter = 0;
        int t_step = 0; // global timestep for Adam

        for (int e = 0; e <= epochs; e++){
          float epoch_loss = 0.0f;

          // answer_vector will store the activations for each layer, for each input in the batch.
          // dimensions: [input_index][layer_index][neuron_index]
          std::vector<std::vector<std::vector<float>>> answer_vector(x.size());

          // Pre-allocate dimensions for the answer vector to avoid race conditions later
          for (size_t i = 0; i < x.size(); i++) {
              // input layer is layer 0
              answer_vector[i].push_back(std::vector<float>(this->input_layer_count, 0.0f));
              
              // subsequent layers
              for (size_t l = 0; l < this->layers.size(); l++){
                answer_vector[i].push_back(std::vector<float>(this->layers[l].neurons.size(), 0.0f));
              }
          }

          // batch = number of available threads - 2 (we leave the two threads for the os and core processes)
          int hw_concurrency = std::thread::hardware_concurrency();
          int num_threads = (hw_concurrency > 2) ? hw_concurrency - 2 : 1;

          for (size_t i = 0; i < x.size(); i += num_threads){
            
            // 1. Thread-Local Storage for Gradients (per mini-batch)
            // Dimensions: [thread_idx][layer_idx][neuron_idx][weight_idx]
            std::vector<std::vector<std::vector<std::vector<float>>>> thread_weight_grads(num_threads);
            std::vector<std::vector<std::vector<float>>> thread_bias_grads(num_threads);
            std::vector<float> thread_loss(num_threads, 0.0f);

            for (int t = 0; t < num_threads; t++) {
                for (size_t l = 0; l < this->layers.size(); l++) {
                    std::vector<std::vector<float>> layer_w_grads(this->layers[l].neurons.size());
                    std::vector<float> layer_b_grads(this->layers[l].neurons.size(), 0.0f);
                    for (size_t j = 0; j < this->layers[l].neurons.size(); j++) {
                        layer_w_grads[j] = std::vector<float>(this->layers[l].neurons[j].weights.size(), 0.0f);
                    }
                    thread_weight_grads[t].push_back(layer_w_grads);
                    thread_bias_grads[t].push_back(layer_b_grads);
                }
            }

            // The lambda defines the work for ONE thread.
            auto process_input = [&](int input_idx, int thread_idx) {
                if (input_idx >= x.size()) return;

                // --- FORWARD PASS ---
                for (size_t k = 0; k < x[input_idx].size() && k < answer_vector[input_idx][0].size(); k++) {
                    answer_vector[input_idx][0][k] = x[input_idx][k];
                }

                std::vector<float> current_activations = x[input_idx];

                for (size_t l = 0; l < this->layers.size(); l++) {
                    int num_neurons = this->layers[l].neurons.size();
                    std::vector<float> next_activations(num_neurons, 0.0f);
                    
                    // Matrix Multiplication for this layer
                    for (int j = 0; j < num_neurons; j++) {
                        float sum = 0.0f;
                        for (size_t k = 0; k < current_activations.size(); k++) {
                            sum += this->layers[l].neurons[j].weights[k] * current_activations[k];
                        }
                        sum += this->layers[l].neurons[j].bias;
                        
                        // Apply activation function
                        if (l == this->layers.size() - 1) {
                            next_activations[j] = this->get_activation(this->output_activation)(sum);
                        } else {
                            next_activations[j] = this->get_activation(this->activation)(sum);
                        }
                    }
                    
                    // Store the activations for backpropagation
                    answer_vector[input_idx][l + 1] = next_activations;
                    current_activations = next_activations; 
                }

                // --- BACKWARD PASS ---
                int L = this->layers.size();
                std::vector<std::vector<float>> deltas(L);
                
                // Output Layer Deltas
                deltas[L - 1].resize(this->layers[L - 1].neurons.size(), 0.0f);
                for (size_t j = 0; j < this->layers[L - 1].neurons.size(); j++) {
                    float prediction = answer_vector[input_idx][L][j];
                    float target = (j < y[input_idx].size()) ? y[input_idx][j] : 0.0f;
                    float error = prediction - target;
                    
                    // Track loss
                    if (this->output_activation == "softmax" || this->output_activation == "cross_entropy") {
                        // For cross-entropy with softmax, derivative simplifies to (pred - target)
                        deltas[L - 1][j] = error; 
                        thread_loss[thread_idx] += -target * std::log(prediction + 1e-9f); // Cross-entropy loss
                    } else {
                        // MSE
                        float deriv = this->get_derivative(this->output_activation)(prediction);
                        deltas[L - 1][j] = error * deriv;
                        thread_loss[thread_idx] += error * error; // MSE loss
                    }
                }

                // Hidden Layers Deltas
                for (int l = L - 2; l >= 0; l--) {
                    deltas[l].resize(this->layers[l].neurons.size(), 0.0f);
                    for (size_t j = 0; j < this->layers[l].neurons.size(); j++) {
                        float error = 0.0f;
                        // Sum over neurons in the NEXT layer
                        for (size_t k = 0; k < this->layers[l + 1].neurons.size(); k++) {
                            error += deltas[l + 1][k] * this->layers[l + 1].neurons[k].weights[j];
                        }
                        float output = answer_vector[input_idx][l + 1][j];
                        float deriv = this->get_derivative(this->activation)(output);
                        deltas[l][j] = error * deriv;
                    }
                }

                // Accumulate Gradients for this Thread
                for (size_t l = 0; l < L; l++) {
                    for (size_t j = 0; j < this->layers[l].neurons.size(); j++) {
                        thread_bias_grads[thread_idx][l][j] += deltas[l][j];
                        for (size_t k = 0; k < this->layers[l].neurons[j].weights.size(); k++) {
                            float input_val = answer_vector[input_idx][l][k];
                            thread_weight_grads[thread_idx][l][j][k] += deltas[l][j] * input_val;
                        }
                    }
                }
            };

            // Create a vector to hold our active threads
            std::vector<std::thread> active_threads;

            // Spawn the threads! Each thread gets a different input index and its thread_idx
            for (int t = 0; t < num_threads; t++) {
                if (i + t < x.size()) {
                    active_threads.push_back(std::thread(process_input, i + t, t));
                }
            }

            // Wait for all threads in this batch to finish
            for (auto& t : active_threads) {
                if (t.joinable()) {
                    t.join();
                }
            }

            // --- SYNCHRONOUS WEIGHT UPDATE (Mini-Batch SGD / Adam) ---
            t_step++;
            float beta1 = 0.9f;
            float beta2 = 0.999f;
            float epsilon = 1e-8f;

            // Sum all thread-local gradients and apply them to the actual weights
            for (size_t l = 0; l < this->layers.size(); l++) {
                for (size_t j = 0; j < this->layers[l].neurons.size(); j++) {
                    float total_b_grad = 0.0f;
                    std::vector<float> total_w_grad(this->layers[l].neurons[j].weights.size(), 0.0f);
                    
                    for (int t = 0; t < num_threads; t++) {
                        if (i + t >= x.size()) continue; // Skip unused threads for the final partial batch
                        
                        total_b_grad += thread_bias_grads[t][l][j];
                        for (size_t k = 0; k < total_w_grad.size(); k++) {
                            total_w_grad[k] += thread_weight_grads[t][l][j][k];
                        }
                    }
                    
                    // Average the gradients
                    int active_threads_in_batch = std::min(num_threads, (int)(x.size() - i));
                    total_b_grad /= active_threads_in_batch;
                    for (size_t k = 0; k < total_w_grad.size(); k++) {
                        total_w_grad[k] /= active_threads_in_batch;
                    }

                    if (optimizer == "adam") {
                        // Adam Optimizer Bias
                        this->layers[l].neurons[j].m_bias = beta1 * this->layers[l].neurons[j].m_bias + (1.0f - beta1) * total_b_grad;
                        this->layers[l].neurons[j].v_bias = beta2 * this->layers[l].neurons[j].v_bias + (1.0f - beta2) * (total_b_grad * total_b_grad);
                        
                        float m_hat_b = this->layers[l].neurons[j].m_bias / (1.0f - std::pow(beta1, t_step));
                        float v_hat_b = this->layers[l].neurons[j].v_bias / (1.0f - std::pow(beta2, t_step));
                        this->layers[l].neurons[j].bias -= learning_rate * m_hat_b / (std::sqrt(v_hat_b) + epsilon);

                        // Adam Optimizer Weights
                        for (size_t k = 0; k < total_w_grad.size(); k++) {
                            this->layers[l].neurons[j].m_weights[k] = beta1 * this->layers[l].neurons[j].m_weights[k] + (1.0f - beta1) * total_w_grad[k];
                            this->layers[l].neurons[j].v_weights[k] = beta2 * this->layers[l].neurons[j].v_weights[k] + (1.0f - beta2) * (total_w_grad[k] * total_w_grad[k]);
                            
                            float m_hat_w = this->layers[l].neurons[j].m_weights[k] / (1.0f - std::pow(beta1, t_step));
                            float v_hat_w = this->layers[l].neurons[j].v_weights[k] / (1.0f - std::pow(beta2, t_step));
                            this->layers[l].neurons[j].weights[k] -= learning_rate * m_hat_w / (std::sqrt(v_hat_w) + epsilon);
                        }
                    } else {
                        // Standard SGD
                        this->layers[l].neurons[j].bias -= learning_rate * total_b_grad;
                        for (size_t k = 0; k < total_w_grad.size(); k++) {
                            this->layers[l].neurons[j].weights[k] -= learning_rate * total_w_grad[k];
                        }
                    }
                }
            }

            // Accumulate mini-batch loss
            for (int t = 0; t < num_threads; t++) {
                if (i + t < x.size()) {
                    epoch_loss += thread_loss[t];
                }
            }
          }
          
          epoch_loss /= x.size();
          
          if (e % 10 == 0 || e == epochs) {
              std::cout << "Epoch " << e << "/" << epochs << " - Loss: " << epoch_loss << std::endl;
          }

          // Early Stopping Check
          if (std::abs(previous_loss - epoch_loss) < tolerance) {
              patience_counter++;
              if (patience_counter >= patience) {
                  std::cout << "Convergence reached at epoch " << e << "! Loss improvement is less than " << tolerance << " for " << patience << " consecutive epochs." << std::endl;
                  break;
              }
          } else {
              patience_counter = 0; // Reset patience if improvement is significant
          }
          previous_loss = epoch_loss;
        }
      }

      void print_params() {
          for (size_t l = 0; l < this->layers.size(); l++) {
              std::cout << "--- Layer " << l << " ---" << std::endl;
              for (size_t j = 0; j < this->layers[l].neurons.size(); j++) {
                  std::cout << "  Neuron " << j << " Bias: " << this->layers[l].neurons[j].bias << " Weights: [";
                  for (size_t k = 0; k < this->layers[l].neurons[j].weights.size(); k++) {
                      std::cout << this->layers[l].neurons[j].weights[k];
                      if (k < this->layers[l].neurons[j].weights.size() - 1) std::cout << ", ";
                  }
                  std::cout << "]" << std::endl;
              }
          }
      }

      int count_parameters() {
          int total = 0;
          for (size_t l = 0; l < this->layers.size(); l++) {
              for (size_t j = 0; j < this->layers[l].neurons.size(); j++) {
                  total += this->layers[l].neurons[j].weights.size(); // weights
                  total += 1; // bias
              }
          }
          return total;
      }

      std::vector<float> predict(std::vector<float> input) {
          std::vector<float> current_activations = input;

          for (size_t l = 0; l < this->layers.size(); l++) {
              int num_neurons = this->layers[l].neurons.size();
              std::vector<float> next_activations(num_neurons, 0.0f);
              
              for (int j = 0; j < num_neurons; j++) {
                  float sum = 0.0f;
                  for (size_t k = 0; k < current_activations.size(); k++) {
                      sum += this->layers[l].neurons[j].weights[k] * current_activations[k];
                  }
                  sum += this->layers[l].neurons[j].bias;
                  
                  if (l == this->layers.size() - 1) {
                      next_activations[j] = this->get_activation(this->output_activation)(sum);
                  } else {
                      next_activations[j] = this->get_activation(this->activation)(sum);
                  }
              }
              current_activations = next_activations; 
          }
          return current_activations;
      }

      void save(const std::string& filename) {
          nlohmann::json model_data;
          model_data["num_layers"] = this->num_layers;
          model_data["input_layer_count"] = this->input_layer_count;
          model_data["hidden_layer_count"] = this->hidden_layer_count;
          model_data["output_layer_count"] = this->output_layer_count;
          model_data["activation"] = this->activation;
          model_data["output_activation"] = this->output_activation;

          nlohmann::json layers_json = nlohmann::json::array();
          for (size_t l = 0; l < this->layers.size(); l++) {
              nlohmann::json layer_json;
              nlohmann::json neurons_json = nlohmann::json::array();
              for (size_t j = 0; j < this->layers[l].neurons.size(); j++) {
                  nlohmann::json neuron_json;
                  neuron_json["bias"] = this->layers[l].neurons[j].bias;
                  nlohmann::json weights_json = nlohmann::json::array();
                  for (size_t k = 0; k < this->layers[l].neurons[j].weights.size(); k++) {
                      weights_json.push_back(this->layers[l].neurons[j].weights[k]);
                  }
                  neuron_json["weights"] = weights_json;
                  neurons_json.push_back(neuron_json);
              }
              layer_json["neurons"] = neurons_json;
              layers_json.push_back(layer_json);
          }
          model_data["layers"] = layers_json;

          std::ofstream file(filename);
          if (file.is_open()) {
              file << model_data.dump(4);
              file.close();
              std::cout << "Model successfully saved to " << filename << std::endl;
          } else {
              std::cerr << "Unable to open file for saving model: " << filename << std::endl;
          }
      }

      bool load(const std::string& filename) {
          std::ifstream file(filename);
          if (!file.is_open()) {
              std::cerr << "Unable to open file for loading model: " << filename << std::endl;
              return false;
          }

          nlohmann::json model_data;
          try {
              file >> model_data;
          } catch(const std::exception& e) {
              std::cerr << "Failed to parse model file " << filename << ": " << e.what() << std::endl;
              return false;
          }

          if (this->num_layers != model_data["num_layers"] ||
              this->input_layer_count != model_data["input_layer_count"] ||
              this->hidden_layer_count != model_data["hidden_layer_count"] ||
              this->output_layer_count != model_data["output_layer_count"]) {
              std::cerr << "Model architecture mismatch! Cannot load weights." << std::endl;
              return false;
          }

          const auto& layers_json = model_data["layers"];
          for (size_t l = 0; l < layers_json.size(); l++) {
              const auto& neurons_json = layers_json[l]["neurons"];
              for (size_t j = 0; j < neurons_json.size(); j++) {
                  this->layers[l].neurons[j].bias = neurons_json[j]["bias"];
                  const auto& weights_json = neurons_json[j]["weights"];
                  for (size_t k = 0; k < weights_json.size(); k++) {
                      this->layers[l].neurons[j].weights[k] = weights_json[k];
                  }
              }
          }
          std::cout << "Model weights successfully loaded from " << filename << std::endl;
          return true;
      }

      void evaluate(std::vector<std::vector<float>> X_test, std::vector<std::vector<float>> y_test) {
          float total_loss = 0.0f;
          int correct_predictions = 0;
          
          bool is_classification = (this->output_activation == "softmax" || this->output_activation == "sigmoid");

          for (size_t i = 0; i < X_test.size(); i++) {
              std::vector<float> pred = this->predict(X_test[i]);
              
              // Calculate loss depending on output activation
              for (size_t j = 0; j < pred.size(); j++) {
                  float target = (j < y_test[i].size()) ? y_test[i][j] : 0.0f;
                  if (this->output_activation == "softmax" || this->output_activation == "cross_entropy") {
                      total_loss += -target * std::log(pred[j] + 1e-9f);
                  } else {
                      total_loss += std::pow(pred[j] - target, 2);
                  }
              }

              if (is_classification) {
                  int pred_class = 0;
                  float max_val = pred[0];
                  for (size_t j = 1; j < pred.size(); j++) {
                      if (pred[j] > max_val) {
                          max_val = pred[j];
                          pred_class = j;
                      }
                  }
                  
                  int true_class = 0;
                  max_val = y_test[i][0];
                  for (size_t j = 1; j < y_test[i].size(); j++) {
                      if (y_test[i][j] > max_val) {
                          max_val = y_test[i][j];
                          true_class = j;
                      }
                  }
                  
                  if (pred_class == true_class) {
                      correct_predictions++;
                  }
              }
          }
          
          std::cout << "\n--- Evaluation Metrics ---" << std::endl;
          std::cout << "Test Loss: " << (total_loss / X_test.size()) << std::endl;
          
          if (is_classification) {
              float accuracy = (float)correct_predictions / X_test.size() * 100.0f;
              std::cout << "Task Type: Classification" << std::endl;
              std::cout << "Accuracy: " << accuracy << "%" << std::endl;
          } else {
              std::cout << "Task Type: Regression (Loss is Mean Squared Error)" << std::endl;
          }
      }
  };   
}