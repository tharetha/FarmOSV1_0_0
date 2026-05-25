// DATA_MANIP.cpp
// Handles: dataset creation, CSV loading, normalization, missing values,
//          encoding, shuffling, and train/test splitting.
// All matrices are  std::vector<std::vector<float>>  (rows x cols).
// Labels / target vectors are  std::vector<float>.

#include <vector>
#include <string>
#include <iostream>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <random>
#include <stdexcept>
#include <cmath>
#include <map>
#include <limits>

namespace DataManip {

  // ─────────────────────────────────────────────
  //  SECTION 1 — DATASET CREATION / LOADING
  // ─────────────────────────────────────────────

  /**
   * generate_dataset
   * Creates a synthetic dataset of `n_samples` rows and `n_features` columns.
   * Each feature value is drawn uniformly from [low, high].
   *
   * Returns: {X, y}
   *   X  →  (n_samples x n_features) feature matrix
   *   y  →  (n_samples)              target vector (random floats in [low,high])
   *
   * Example:
   *   auto [X, y] = DataManip::generate_dataset(200, 3, 0.0f, 10.0f);
   */
  std::pair<std::vector<std::vector<float>>, std::vector<float>>
  generate_dataset(int n_samples, int n_features,
                   float low = 0.0f, float high = 1.0f,
                   unsigned int seed = 42) {

    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> dist(low, high);

    std::vector<std::vector<float>> X(n_samples, std::vector<float>(n_features));
    std::vector<float> y(n_samples);

    for (int i = 0; i < n_samples; i++) {
      for (int j = 0; j < n_features; j++)
        X[i][j] = dist(rng);
      y[i] = dist(rng);
    }

    return {X, y};
  }


  /**
   * load_csv
   * Reads a CSV file where the LAST column is the label/target.
   * Skips the header row if `has_header` is true.
   * Non-numeric label values are label-encoded automatically.
   *
   * Returns: {X, y}
   *   X  →  feature matrix  (all columns except last)
   *   y  →  target vector   (last column, float-cast)
   *
   * Example:
   *   auto [X, y] = DataManip::load_csv("data/iris.csv", true);
   */
  std::pair<std::vector<std::vector<float>>, std::vector<float>>
  load_csv(const std::string& filepath, bool has_header = true) {

    std::ifstream file(filepath);
    if (!file.is_open())
      throw std::runtime_error("load_csv: cannot open file: " + filepath);

    std::vector<std::vector<float>> X;
    std::vector<float> y;
    std::map<std::string, float> label_map;
    float label_counter = 0.0f;

    std::string line;
    if (has_header) std::getline(file, line); // skip header

    while (std::getline(file, line)) {
      if (line.empty()) continue;

      std::stringstream ss(line);
      std::string token;
      std::vector<float> row;

      while (std::getline(ss, token, ',')) {
        try {
          row.push_back(std::stof(token));
        } catch (...) {
          // non-numeric → label-encode
          if (label_map.find(token) == label_map.end())
            label_map[token] = label_counter++;
          row.push_back(label_map[token]);
        }
      }

      if (row.empty()) continue;

      y.push_back(row.back());
      row.pop_back();
      X.push_back(row);
    }

    return {X, y};
  }


  // ─────────────────────────────────────────────
  //  SECTION 2 — MISSING VALUE HANDLING
  // ─────────────────────────────────────────────

  /**
   * fill_missing
   * Replaces a sentinel value (default NaN or a chosen float) with the
   * column mean across all non-missing rows.
   *
   * `missing_val` — the placeholder representing a missing entry
   *                 (use std::numeric_limits<float>::quiet_NaN() for NaN,
   *                  or any agreed sentinel like -9999.0f)
   *
   * Modifies X in-place.
   *
   * Example:
   *   DataManip::fill_missing(X, -1.0f);   // -1 means "missing"
   */
  void fill_missing(std::vector<std::vector<float>>& X,
                    float missing_val = std::numeric_limits<float>::quiet_NaN()) {

    if (X.empty()) return;
    size_t n_rows = X.size();
    size_t n_cols = X[0].size();

    auto is_missing = [&](float v) -> bool {
      if (std::isnan(missing_val))
        return std::isnan(v);
      return (v == missing_val);
    };

    for (size_t col = 0; col < n_cols; col++) {
      float sum = 0.0f;
      int count = 0;

      for (size_t row = 0; row < n_rows; row++) {
        if (!is_missing(X[row][col])) {
          sum += X[row][col];
          count++;
        }
      }

      float col_mean = (count > 0) ? sum / count : 0.0f;

      for (size_t row = 0; row < n_rows; row++)
        if (is_missing(X[row][col]))
          X[row][col] = col_mean;
    }
  }


  /**
   * drop_missing_rows
   * Removes any row that contains the sentinel missing value.
   * Also removes the corresponding entry from y.
   *
   * Example:
   *   DataManip::drop_missing_rows(X, y, -1.0f);
   */
  void drop_missing_rows(std::vector<std::vector<float>>& X,
                         std::vector<float>& y,
                         float missing_val = std::numeric_limits<float>::quiet_NaN()) {

    auto is_missing = [&](float v) -> bool {
      if (std::isnan(missing_val)) return std::isnan(v);
      return (v == missing_val);
    };

    std::vector<std::vector<float>> clean_X;
    std::vector<float> clean_y;

    for (size_t i = 0; i < X.size(); i++) {
      bool has_missing = false;
      for (float val : X[i])
        if (is_missing(val)) { has_missing = true; break; }

      if (!has_missing) {
        clean_X.push_back(X[i]);
        if (i < y.size()) clean_y.push_back(y[i]);
      }
    }

    X = clean_X;
    y = clean_y;
  }


  // ─────────────────────────────────────────────
  //  SECTION 3 — NORMALIZATION / SCALING
  // ─────────────────────────────────────────────

  /**
   * min_max_scale
   * Scales each feature column to [0, 1].
   * Modifies X in-place. Returns {mins, maxs} per column so you can
   * apply the same scale to test data.
   *
   * Example:
   *   auto [mins, maxs] = DataManip::min_max_scale(X_train);
   *   DataManip::apply_min_max_scale(X_test, mins, maxs);
   */
  std::pair<std::vector<float>, std::vector<float>>
  min_max_scale(std::vector<std::vector<float>>& X) {

    if (X.empty()) return {{}, {}};
    size_t n_cols = X[0].size();

    std::vector<float> mins(n_cols,  std::numeric_limits<float>::max());
    std::vector<float> maxs(n_cols, -std::numeric_limits<float>::max());

    for (auto& row : X)
      for (size_t j = 0; j < n_cols; j++) {
        if (row[j] < mins[j]) mins[j] = row[j];
        if (row[j] > maxs[j]) maxs[j] = row[j];
      }

    for (auto& row : X)
      for (size_t j = 0; j < n_cols; j++) {
        float range = maxs[j] - mins[j];
        row[j] = (range > 1e-8f) ? (row[j] - mins[j]) / range : 0.0f;
      }

    return {mins, maxs};
  }

  /**
   * apply_min_max_scale
   * Applies previously computed mins/maxs to new data (e.g. test set).
   *
   * Example:
   *   DataManip::apply_min_max_scale(X_test, mins, maxs);
   */
  void apply_min_max_scale(std::vector<std::vector<float>>& X,
                           const std::vector<float>& mins,
                           const std::vector<float>& maxs) {
    for (auto& row : X)
      for (size_t j = 0; j < row.size(); j++) {
        float range = maxs[j] - mins[j];
        row[j] = (range > 1e-8f) ? (row[j] - mins[j]) / range : 0.0f;
      }
  }


  /**
   * z_score_normalize
   * Standardizes each feature column to mean=0, std=1.
   * Modifies X in-place. Returns {means, stds} for reuse on test data.
   *
   * Example:
   *   auto [means, stds] = DataManip::z_score_normalize(X_train);
   *   DataManip::apply_z_score(X_test, means, stds);
   */
  std::pair<std::vector<float>, std::vector<float>>
  z_score_normalize(std::vector<std::vector<float>>& X) {

    if (X.empty()) return {{}, {}};
    size_t n_rows = X.size();
    size_t n_cols = X[0].size();

    std::vector<float> means(n_cols, 0.0f);
    std::vector<float> stds(n_cols, 0.0f);

    // compute means
    for (auto& row : X)
      for (size_t j = 0; j < n_cols; j++)
        means[j] += row[j];
    for (auto& m : means) m /= n_rows;

    // compute stds
    for (auto& row : X)
      for (size_t j = 0; j < n_cols; j++)
        stds[j] += std::pow(row[j] - means[j], 2);
    for (auto& s : stds) s = std::sqrt(s / n_rows);

    // apply
    for (auto& row : X)
      for (size_t j = 0; j < n_cols; j++)
        row[j] = (stds[j] > 1e-8f) ? (row[j] - means[j]) / stds[j] : 0.0f;

    return {means, stds};
  }

  /**
   * apply_z_score
   * Applies pre-computed means/stds to a new dataset (e.g. test set).
   *
   * Example:
   *   DataManip::apply_z_score(X_test, means, stds);
   */
  void apply_z_score(std::vector<std::vector<float>>& X,
                     const std::vector<float>& means,
                     const std::vector<float>& stds) {
    for (auto& row : X)
      for (size_t j = 0; j < row.size(); j++)
        row[j] = (stds[j] > 1e-8f) ? (row[j] - means[j]) / stds[j] : 0.0f;
  }


  // ─────────────────────────────────────────────
  //  SECTION 4 — ENCODING
  // ─────────────────────────────────────────────

  /**
   * one_hot_encode
   * One-hot encodes a single categorical feature column (integer values).
   * Replaces the original column with `n_classes` new binary columns.
   *
   * `col_index`  — which column of X to encode
   * `n_classes`  — number of unique classes (0 … n_classes-1)
   *
   * Returns a new matrix with the encoded column expanded.
   *
   * Example:
   *   // X has a "species" column at index 2 with 3 classes
   *   X = DataManip::one_hot_encode(X, 2, 3);
   */
  std::vector<std::vector<float>>
  one_hot_encode(const std::vector<std::vector<float>>& X,
                 int col_index, int n_classes) {

    std::vector<std::vector<float>> result;
    result.reserve(X.size());

    for (const auto& row : X) {
      std::vector<float> new_row;
      for (int j = 0; j < (int)row.size(); j++) {
        if (j == col_index) {
          // insert n_classes binary columns
          std::vector<float> ohe(n_classes, 0.0f);
          int cls = static_cast<int>(row[j]);
          if (cls >= 0 && cls < n_classes)
            ohe[cls] = 1.0f;
          new_row.insert(new_row.end(), ohe.begin(), ohe.end());
        } else {
          new_row.push_back(row[j]);
        }
      }
      result.push_back(new_row);
    }

    return result;
  }


  /**
   * label_encode
   * Maps string labels in a raw column to integer float indices.
   * Returns a float vector of encoded labels and the learned mapping.
   *
   * Example:
   *   std::vector<std::string> raw = {"cat","dog","cat","bird"};
   *   auto [encoded, mapping] = DataManip::label_encode(raw);
   *   // encoded = {0, 1, 0, 2}
   */
  std::pair<std::vector<float>, std::map<std::string, float>>
  label_encode(const std::vector<std::string>& labels) {

    std::map<std::string, float> mapping;
    float idx = 0.0f;

    for (const auto& lbl : labels)
      if (mapping.find(lbl) == mapping.end())
        mapping[lbl] = idx++;

    std::vector<float> encoded;
    encoded.reserve(labels.size());
    for (const auto& lbl : labels)
      encoded.push_back(mapping[lbl]);

    return {encoded, mapping};
  }


  // ─────────────────────────────────────────────
  //  SECTION 5 — SHUFFLING
  // ─────────────────────────────────────────────

  /**
   * shuffle
   * Shuffles rows of X and corresponding entries of y together
   * (so X[i] always stays paired with y[i]).
   * Modifies both in-place.
   *
   * Example:
   *   DataManip::shuffle(X, y, 42);
   */
  void shuffle(std::vector<std::vector<float>>& X,
               std::vector<float>& y,
               unsigned int seed = 42) {

    if (X.size() != y.size())
      throw std::invalid_argument("shuffle: X and y must have the same number of rows.");

    std::mt19937 rng(seed);
    size_t n = X.size();

    for (size_t i = n - 1; i > 0; i--) {
      std::uniform_int_distribution<size_t> dist(0, i);
      size_t j = dist(rng);
      std::swap(X[i], X[j]);
      std::swap(y[i], y[j]);
    }
  }


  // ─────────────────────────────────────────────
  //  SECTION 6 — TRAIN / TEST SPLIT
  // ─────────────────────────────────────────────

  /**
   * DataSplit — simple struct to hold the four split arrays.
   */
  struct DataSplit {
    std::vector<std::vector<float>> X_train;
    std::vector<std::vector<float>> X_test;
    std::vector<float>              y_train;
    std::vector<float>              y_test;
  };

  /**
   * train_test_split
   * Splits X and y into training and test sets.
   * `test_ratio` — fraction of data to reserve for testing (e.g. 0.2 = 20%)
   * `do_shuffle` — whether to shuffle before splitting
   *
   * Returns a DataSplit struct with X_train, X_test, y_train, y_test.
   *
   * Example:
   *   auto split = DataManip::train_test_split(X, y, 0.2f, true, 42);
   *   // use split.X_train, split.y_train, split.X_test, split.y_test
   */
  DataSplit train_test_split(std::vector<std::vector<float>> X,
                             std::vector<float>              y,
                             float        test_ratio  = 0.2f,
                             bool         do_shuffle  = true,
                             unsigned int seed        = 42) {

    if (X.size() != y.size())
      throw std::invalid_argument("train_test_split: X and y size mismatch.");

    if (do_shuffle)
      DataManip::shuffle(X, y, seed);

    size_t n       = X.size();
    size_t n_test  = static_cast<size_t>(n * test_ratio);
    size_t n_train = n - n_test;

    DataSplit split;

    split.X_train.assign(X.begin(), X.begin() + n_train);
    split.X_test .assign(X.begin() + n_train, X.end());
    split.y_train.assign(y.begin(), y.begin() + n_train);
    split.y_test .assign(y.begin() + n_train, y.end());

    return split;
  }


  // ─────────────────────────────────────────────
  //  SECTION 7 — UTILITY / INSPECTION
  // ─────────────────────────────────────────────

  /**
   * print_matrix
   * Prints the first `max_rows` rows of a matrix to stdout.
   *
   * Example:
   *   DataManip::print_matrix(X, 5);
   */
  void print_matrix(const std::vector<std::vector<float>>& X,
                    int max_rows = 10,
                    const std::string& label = "Matrix") {

    std::cout << label << " (" << X.size() << " x "
              << (X.empty() ? 0 : X[0].size()) << ")\n";

    int rows_to_show = std::min((int)X.size(), max_rows);
    for (int i = 0; i < rows_to_show; i++) {
      std::cout << "  [";
      for (size_t j = 0; j < X[i].size(); j++) {
        std::cout << X[i][j];
        if (j + 1 < X[i].size()) std::cout << ", ";
      }
      std::cout << "]\n";
    }

    if ((int)X.size() > max_rows)
      std::cout << "  ... (" << X.size() - max_rows << " more rows)\n";
    std::cout << std::endl;
  }

  /**
   * print_vector
   * Prints the first `max_items` entries of a float vector.
   *
   * Example:
   *   DataManip::print_vector(y, 10, "y_train");
   */
  void print_vector(const std::vector<float>& v,
                    int max_items = 10,
                    const std::string& label = "Vector") {

    std::cout << label << " (size=" << v.size() << "): [";
    int items = std::min((int)v.size(), max_items);
    for (int i = 0; i < items; i++) {
      std::cout << v[i];
      if (i + 1 < items) std::cout << ", ";
    }
    if ((int)v.size() > max_items) std::cout << ", ...";
    std::cout << "]\n" << std::endl;
  }

} // namespace DataManip
