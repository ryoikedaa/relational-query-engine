#pragma once

#include "rqe/table.hpp"
#include "rqe/types.hpp"

#include <algorithm>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace rqe {

/// Lexicographic order on typed integer tuples.
[[nodiscard]] inline bool row_less(const Row& a, const Row& b) {
  const std::size_t n = std::min(a.size(), b.size());
  for (std::size_t i = 0; i < n; ++i) {
    if (a[i] < b[i]) {
      return true;
    }
    if (a[i] > b[i]) {
      return false;
    }
  }
  return a.size() < b.size();
}

[[nodiscard]] inline std::string format_row(const Row& row) {
  std::ostringstream oss;
  oss << "(";
  for (std::size_t i = 0; i < row.size(); ++i) {
    if (i > 0) {
      oss << ", ";
    }
    oss << row[i];
  }
  oss << ")";
  return oss.str();
}

struct MultisetDiff {
  bool equal = true;
  std::size_t expected_count = 0;
  std::size_t actual_count = 0;
  Row first_mismatch;
  std::size_t expected_multiplicity = 0;
  std::size_t actual_multiplicity = 0;
  std::string message;
};

/// Compare complete projected row contents and multiplicities (order-independent).
[[nodiscard]] inline MultisetDiff compare_multisets(const std::vector<Row>& expected,
                                                    const std::vector<Row>& actual) {
  MultisetDiff diff;
  diff.expected_count = expected.size();
  diff.actual_count = actual.size();

  std::map<Row, std::size_t> exp_counts;
  std::map<Row, std::size_t> act_counts;
  for (const auto& r : expected) {
    ++exp_counts[r];
  }
  for (const auto& r : actual) {
    ++act_counts[r];
  }

  auto report = [&](const Row& row, std::size_t e, std::size_t a, const char* kind) {
    diff.equal = false;
    diff.first_mismatch = row;
    diff.expected_multiplicity = e;
    diff.actual_multiplicity = a;
    std::ostringstream oss;
    oss << kind << " tuple " << format_row(row) << " (expected multiplicity " << e
        << ", actual " << a << ")";
    diff.message = oss.str();
  };

  for (const auto& [row, e] : exp_counts) {
    const std::size_t a = act_counts.count(row) ? act_counts[row] : 0;
    if (a != e) {
      report(row, e, a, a < e ? "missing/under-counted" : "extra/over-counted");
      return diff;
    }
  }
  for (const auto& [row, a] : act_counts) {
    if (!exp_counts.count(row)) {
      report(row, 0, a, "extra");
      return diff;
    }
  }

  diff.equal = true;
  diff.message = "multisets equal";
  return diff;
}

[[nodiscard]] inline MultisetDiff compare_tables(const Table& expected, const Table& actual) {
  if (expected.schema() != actual.schema()) {
    MultisetDiff diff;
    diff.equal = false;
    diff.expected_count = expected.num_rows();
    diff.actual_count = actual.num_rows();
    diff.message = "schema mismatch between expected and actual results";
    return diff;
  }
  return compare_multisets(expected.rows(), actual.rows());
}

}  // namespace rqe
