#pragma once

#include "rqe/errors.hpp"
#include "rqe/table.hpp"
#include "rqe/types.hpp"

#include <cstddef>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rqe {

inline bool apply_compare(Value left, CompareOp op, Value right) {
  switch (op) {
    case CompareOp::Eq:
      return left == right;
    case CompareOp::Ne:
      return left != right;
    case CompareOp::Lt:
      return left < right;
    case CompareOp::Le:
      return left <= right;
    case CompareOp::Gt:
      return left > right;
    case CompareOp::Ge:
      return left >= right;
  }
  return false;
}

/// Full table scan: copies input rows into a new Table with the same schema.
[[nodiscard]] inline Table scan(const Table& input) {
  return Table(input.schema(), input.rows());
}

/// Keep rows where column `column` satisfies `op` against `literal`.
[[nodiscard]] inline Table filter(const Table& input, const std::string& column, CompareOp op,
                                  Value literal) {
  const std::size_t idx = input.schema().index_of(column);
  Table out(input.schema());
  out.reserve(input.num_rows());
  for (const auto& row : input.rows()) {
    if (apply_compare(row[idx], op, literal)) {
      out.add_row(row);
    }
  }
  return out;
}

/// Project named columns. Duplicate names in `columns` are rejected by Schema.
/// Projection can still emit duplicate *rows* when distinct input rows share the
/// selected column values (tested explicitly in the correctness suite).
[[nodiscard]] inline Table project(const Table& input, const std::vector<std::string>& columns) {
  if (columns.empty()) {
    throw ValidationError("projection requires at least one column");
  }
  Schema out_schema = input.schema().project(columns);
  std::vector<std::size_t> indices;
  indices.reserve(columns.size());
  for (const auto& name : columns) {
    indices.push_back(input.schema().index_of(name));
  }

  Table out(std::move(out_schema));
  out.reserve(input.num_rows());
  for (const auto& row : input.rows()) {
    Row projected;
    projected.reserve(indices.size());
    for (std::size_t idx : indices) {
      projected.push_back(row[idx]);
    }
    out.add_row(std::move(projected));
  }
  return out;
}

inline void append_concat_row(Row& dest, const Row& left, const Row& right) {
  dest.clear();
  dest.reserve(left.size() + right.size());
  dest.insert(dest.end(), left.begin(), left.end());
  dest.insert(dest.end(), right.begin(), right.end());
}

[[nodiscard]] inline Schema join_schema(const Schema& left, const Schema& right,
                                        const std::string& left_prefix = "l_",
                                        const std::string& right_prefix = "r_") {
  return left.concat_prefixed(right, left_prefix, right_prefix);
}

/// Inner nested-loop equijoin on left[left_key] == right[right_key].
/// Output schema is left columns prefixed with `l_` then right with `r_`.
/// Preserves many-to-many multiplicities; output order follows left-outer then right-inner loops.
[[nodiscard]] inline Table nested_loop_join(const Table& left, const Table& right,
                                            const std::string& left_key,
                                            const std::string& right_key) {
  const std::size_t li = left.schema().index_of(left_key);
  const std::size_t ri = right.schema().index_of(right_key);
  Table out(join_schema(left.schema(), right.schema()));
  out.reserve(left.num_rows());  // lower bound; may grow

  Row combined;
  for (const auto& lrow : left.rows()) {
    for (const auto& rrow : right.rows()) {
      if (lrow[li] == rrow[ri]) {
        append_concat_row(combined, lrow, rrow);
        out.add_row(combined);
      }
    }
  }
  return out;
}

/// Inner hash equijoin. Build side is always the **right** input: every right row is
/// inserted into a multimap keyed by right_key, then left rows probe. Matching pairs
/// emit in left-probe order, and within a key bucket in build-insertion order.
/// Hash-table construction is part of every timed trial in the benchmark.
[[nodiscard]] inline Table hash_join(const Table& left, const Table& right,
                                     const std::string& left_key, const std::string& right_key) {
  const std::size_t li = left.schema().index_of(left_key);
  const std::size_t ri = right.schema().index_of(right_key);

  std::unordered_map<Value, std::vector<const Row*>> buckets;
  buckets.reserve(right.num_rows() * 2 + 1);
  for (const auto& rrow : right.rows()) {
    buckets[rrow[ri]].push_back(&rrow);
  }

  Table out(join_schema(left.schema(), right.schema()));
  out.reserve(left.num_rows());

  Row combined;
  for (const auto& lrow : left.rows()) {
    const auto it = buckets.find(lrow[li]);
    if (it == buckets.end()) {
      continue;
    }
    for (const Row* rrow : it->second) {
      append_concat_row(combined, lrow, *rrow);
      out.add_row(combined);
    }
  }
  return out;
}

[[nodiscard]] inline Table equijoin(const Table& left, const Table& right,
                                    const std::string& left_key, const std::string& right_key,
                                    JoinAlgorithm algo) {
  switch (algo) {
    case JoinAlgorithm::NestedLoop:
      return nested_loop_join(left, right, left_key, right_key);
    case JoinAlgorithm::Hash:
      return hash_join(left, right, left_key, right_key);
  }
  throw ValidationError("unknown join algorithm");
}

}  // namespace rqe
