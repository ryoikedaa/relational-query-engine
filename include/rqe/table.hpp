#pragma once

#include "rqe/errors.hpp"
#include "rqe/schema.hpp"
#include "rqe/types.hpp"

#include <cstddef>
#include <utility>
#include <vector>

namespace rqe {

/// Owned in-memory relation. Rows are copied by operators; Table owns its storage.
/// Intermediate and output rows are materialized (copied), not referenced into parents,
/// so result lifetimes are independent of input tables after each operator returns.
class Table {
 public:
  Table() = default;
  explicit Table(Schema schema) : schema_(std::move(schema)) {}
  Table(Schema schema, std::vector<Row> rows) : schema_(std::move(schema)), rows_(std::move(rows)) {
    validate_rows_();
  }

  [[nodiscard]] const Schema& schema() const { return schema_; }
  [[nodiscard]] std::size_t num_rows() const { return rows_.size(); }
  [[nodiscard]] std::size_t num_cols() const { return schema_.size(); }
  [[nodiscard]] bool empty() const { return rows_.empty(); }

  [[nodiscard]] const std::vector<Row>& rows() const { return rows_; }
  [[nodiscard]] std::vector<Row>& rows() { return rows_; }

  void reserve(std::size_t n) { rows_.reserve(n); }

  void add_row(Row row) {
    if (row.size() != schema_.size()) {
      throw ValidationError("row width " + std::to_string(row.size()) +
                            " does not match schema width " + std::to_string(schema_.size()));
    }
    rows_.push_back(std::move(row));
  }

  [[nodiscard]] Value at(std::size_t row, std::size_t col) const { return rows_.at(row).at(col); }

  [[nodiscard]] Value at(std::size_t row, const std::string& col) const {
    return rows_.at(row).at(schema_.index_of(col));
  }

 private:
  void validate_rows_() const {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
      if (rows_[i].size() != schema_.size()) {
        throw ValidationError("row " + std::to_string(i) + " width " +
                              std::to_string(rows_[i].size()) + " does not match schema width " +
                              std::to_string(schema_.size()));
      }
    }
  }

  Schema schema_;
  std::vector<Row> rows_;
};

}  // namespace rqe
