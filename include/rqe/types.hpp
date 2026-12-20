#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rqe {

/// Signed 64-bit integers only; consistent with SQLite INTEGER affinity used by the oracle.
using Value = std::int64_t;
using Row = std::vector<Value>;

enum class CompareOp {
  Eq,
  Ne,
  Lt,
  Le,
  Gt,
  Ge,
};

enum class JoinAlgorithm {
  NestedLoop,
  Hash,
};

enum class KeyDistribution {
  Uniform,
  Skewed,
};

inline const char* to_string(JoinAlgorithm algo) {
  switch (algo) {
    case JoinAlgorithm::NestedLoop:
      return "nested_loop";
    case JoinAlgorithm::Hash:
      return "hash";
  }
  return "unknown";
}

inline const char* to_string(KeyDistribution dist) {
  switch (dist) {
    case KeyDistribution::Uniform:
      return "uniform";
    case KeyDistribution::Skewed:
      return "skewed";
  }
  return "unknown";
}

inline const char* to_string(CompareOp op) {
  switch (op) {
    case CompareOp::Eq:
      return "=";
    case CompareOp::Ne:
      return "!=";
    case CompareOp::Lt:
      return "<";
    case CompareOp::Le:
      return "<=";
    case CompareOp::Gt:
      return ">";
    case CompareOp::Ge:
      return ">=";
  }
  return "?";
}

}  // namespace rqe
