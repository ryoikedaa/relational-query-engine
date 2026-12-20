#pragma once

#include "rqe/operators.hpp"
#include "rqe/table.hpp"
#include "rqe/types.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace rqe {

struct FilterPred {
  std::string column;
  CompareOp op = CompareOp::Ge;
  Value literal = 0;
};

/// Logical plan used by demo, correctness, and benchmark:
/// scan → optional filter on each side → equijoin → optional projection.
/// Filters and projections sit at the same logical stages for both join algorithms.
struct QueryPlan {
  Table left;
  Table right;
  std::string left_key = "id";
  std::string right_key = "id";
  std::optional<FilterPred> left_filter;
  std::optional<FilterPred> right_filter;
  std::vector<std::string> project_columns;  // empty => keep full join schema
  JoinAlgorithm algorithm = JoinAlgorithm::Hash;
};

[[nodiscard]] inline Table execute(const QueryPlan& plan) {
  Table left = scan(plan.left);
  Table right = scan(plan.right);

  if (plan.left_filter) {
    left = filter(left, plan.left_filter->column, plan.left_filter->op, plan.left_filter->literal);
  }
  if (plan.right_filter) {
    right =
        filter(right, plan.right_filter->column, plan.right_filter->op, plan.right_filter->literal);
  }

  Table joined = equijoin(left, right, plan.left_key, plan.right_key, plan.algorithm);

  if (!plan.project_columns.empty()) {
    return project(joined, plan.project_columns);
  }
  return joined;
}

}  // namespace rqe
