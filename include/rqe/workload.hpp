#pragma once

#include "rqe/errors.hpp"
#include "rqe/plan.hpp"
#include "rqe/table.hpp"
#include "rqe/types.hpp"

#include <cstdint>
#include <random>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace rqe {

struct WorkloadConfig {
  std::uint64_t seed = 1;
  std::size_t left_rows = 100;
  std::size_t right_rows = 100;
  /// Domain size for join keys. Smaller domain => higher fan-out / match rate.
  std::size_t key_domain = 100;
  KeyDistribution distribution = KeyDistribution::Uniform;
  /// For Skewed: this fraction of rows land on hot key 0.
  double hot_key_share = 0.2;
  /// Filter on left.payload: keep rows with payload < threshold.
  /// Threshold is chosen from target_selectivity * payload_span (payload in [0, payload_span)).
  double target_selectivity = 1.0;
  std::int64_t payload_span = 1000;
  /// Soft caps to keep laptop runs reproducible.
  std::size_t max_input_rows = 50000;
  std::size_t max_output_rows_hint = 5'000'000;
};

struct Workload {
  WorkloadConfig config;
  Table left;
  Table right;
  FilterPred left_filter;
  std::vector<std::string> project_columns{"l_id", "l_payload", "r_id", "r_payload"};
  double realized_left_selectivity = 0.0;
  std::size_t filtered_left_rows = 0;
  std::string digest;
};

[[nodiscard]] inline Value sample_key(std::mt19937_64& rng, const WorkloadConfig& cfg) {
  if (cfg.key_domain == 0) {
    throw ConfigError("key_domain must be > 0");
  }
  if (cfg.distribution == KeyDistribution::Uniform) {
    std::uniform_int_distribution<std::int64_t> dist(0, static_cast<std::int64_t>(cfg.key_domain) - 1);
    return dist(rng);
  }
  std::bernoulli_distribution hot(cfg.hot_key_share);
  if (hot(rng)) {
    return 0;
  }
  if (cfg.key_domain == 1) {
    return 0;
  }
  std::uniform_int_distribution<std::int64_t> dist(1, static_cast<std::int64_t>(cfg.key_domain) - 1);
  return dist(rng);
}

[[nodiscard]] inline Table make_side(std::mt19937_64& rng, const WorkloadConfig& cfg,
                                     std::size_t n, const std::string& id_name,
                                     const std::string& payload_name) {
  Schema schema({id_name, payload_name});
  Table t(std::move(schema));
  t.reserve(n);
  std::uniform_int_distribution<std::int64_t> payload_dist(0, cfg.payload_span - 1);
  for (std::size_t i = 0; i < n; ++i) {
    t.add_row(Row{sample_key(rng, cfg), payload_dist(rng)});
  }
  return t;
}

[[nodiscard]] inline std::string workload_digest(const Workload& w) {
  // Simple FNV-ish mix over config + first/last few values for fixture identity.
  std::uint64_t h = 14695981039346656037ull;
  auto mix = [&](std::uint64_t v) {
    h ^= v;
    h *= 1099511628211ull;
  };
  mix(w.config.seed);
  mix(w.config.left_rows);
  mix(w.config.right_rows);
  mix(w.config.key_domain);
  mix(static_cast<std::uint64_t>(w.config.distribution));
  mix(static_cast<std::uint64_t>(w.config.target_selectivity * 1000.0));
  mix(w.left.num_rows());
  mix(w.right.num_rows());
  if (!w.left.empty()) {
    mix(static_cast<std::uint64_t>(w.left.at(0, 0)));
    mix(static_cast<std::uint64_t>(w.left.at(w.left.num_rows() - 1, 1)));
  }
  if (!w.right.empty()) {
    mix(static_cast<std::uint64_t>(w.right.at(0, 0)));
    mix(static_cast<std::uint64_t>(w.right.at(w.right.num_rows() - 1, 1)));
  }
  std::ostringstream oss;
  oss << std::hex << h;
  return oss.str();
}

[[nodiscard]] inline Workload generate_workload(WorkloadConfig cfg) {
  if (cfg.left_rows > cfg.max_input_rows || cfg.right_rows > cfg.max_input_rows) {
    throw ConfigError("input row count exceeds max_input_rows=" + std::to_string(cfg.max_input_rows));
  }
  if (cfg.payload_span <= 0) {
    throw ConfigError("payload_span must be > 0");
  }
  if (cfg.target_selectivity < 0.0 || cfg.target_selectivity > 1.0) {
    throw ConfigError("target_selectivity must be in [0, 1]");
  }
  if (cfg.hot_key_share < 0.0 || cfg.hot_key_share > 1.0) {
    throw ConfigError("hot_key_share must be in [0, 1]");
  }
  if (cfg.key_domain == 0) {
    throw ConfigError("key_domain must be > 0");
  }

  // Bound expected fan-out roughly: n_l * n_r / domain (uniform) can explode under skew.
  const double rough =
      static_cast<double>(cfg.left_rows) * static_cast<double>(cfg.right_rows) /
      static_cast<double>(std::max<std::size_t>(cfg.key_domain, 1));
  if (rough > static_cast<double>(cfg.max_output_rows_hint) * 2.0) {
    throw ConfigError(
        "estimated output cardinality too large for this config; increase key_domain or reduce "
        "row counts");
  }

  std::mt19937_64 rng(cfg.seed);
  Workload w;
  w.config = cfg;
  w.left = make_side(rng, cfg, cfg.left_rows, "id", "payload");
  w.right = make_side(rng, cfg, cfg.right_rows, "id", "payload");

  const Value threshold =
      static_cast<Value>(cfg.target_selectivity * static_cast<double>(cfg.payload_span));
  w.left_filter = FilterPred{"payload", CompareOp::Lt, threshold};

  std::size_t kept = 0;
  const std::size_t payload_idx = w.left.schema().index_of("payload");
  for (const auto& row : w.left.rows()) {
    if (row[payload_idx] < threshold) {
      ++kept;
    }
  }
  w.filtered_left_rows = kept;
  w.realized_left_selectivity =
      cfg.left_rows == 0 ? 0.0 : static_cast<double>(kept) / static_cast<double>(cfg.left_rows);
  w.digest = workload_digest(w);
  return w;
}

[[nodiscard]] inline QueryPlan plan_from_workload(const Workload& w, JoinAlgorithm algo) {
  QueryPlan plan;
  plan.left = w.left;
  plan.right = w.right;
  plan.left_key = "id";
  plan.right_key = "id";
  plan.left_filter = w.left_filter;
  plan.right_filter = std::nullopt;
  plan.project_columns = w.project_columns;
  plan.algorithm = algo;
  return plan;
}

struct MatrixCell {
  std::size_t size = 0;
  double selectivity = 0.0;
  KeyDistribution distribution = KeyDistribution::Uniform;
  std::uint64_t seed = 0;
};

/// 24 distinct workloads: 4 sizes × 3 selectivities × 2 distributions.
[[nodiscard]] inline std::vector<MatrixCell> sqlite_matrix_cells() {
  const std::vector<std::size_t> sizes{100, 500, 1000, 2000};
  const std::vector<double> selectivities{0.25, 0.5, 1.0};
  const std::vector<KeyDistribution> dists{KeyDistribution::Uniform, KeyDistribution::Skewed};

  std::vector<MatrixCell> cells;
  cells.reserve(24);
  std::uint64_t seed = 42;
  for (std::size_t size : sizes) {
    for (double sel : selectivities) {
      for (KeyDistribution dist : dists) {
        MatrixCell cell;
        cell.size = size;
        cell.selectivity = sel;
        cell.distribution = dist;
        cell.seed = seed++;
        cells.push_back(cell);
      }
    }
  }
  return cells;
}

[[nodiscard]] inline WorkloadConfig config_from_cell(const MatrixCell& cell) {
  WorkloadConfig cfg;
  cfg.seed = cell.seed;
  cfg.left_rows = cell.size;
  cfg.right_rows = cell.size;
  // Keep join fan-out laptop-friendly: domain grows with size; skew uses hot_key_share.
  cfg.key_domain = std::max<std::size_t>(cell.size / 2, 10);
  cfg.distribution = cell.distribution;
  cfg.hot_key_share = 0.2;
  cfg.target_selectivity = cell.selectivity;
  cfg.payload_span = 1000;
  return cfg;
}

[[nodiscard]] inline WorkloadConfig headline_benchmark_config() {
  WorkloadConfig cfg;
  cfg.seed = 20260314;
  cfg.left_rows = 10000;
  cfg.right_rows = 10000;
  cfg.key_domain = 5000;  // moderate match rate under uniform keys
  cfg.distribution = KeyDistribution::Uniform;
  cfg.target_selectivity = 1.0;  // no filter for headline join timing
  cfg.payload_span = 1000;
  return cfg;
}

}  // namespace rqe
