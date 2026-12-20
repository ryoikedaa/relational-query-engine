#pragma once

#include "rqe/errors.hpp"
#include "rqe/types.hpp"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace rqe {

/// Named integer columns. Column order defines physical layout of every Row.
class Schema {
 public:
  Schema() = default;
  explicit Schema(std::vector<std::string> columns) : columns_(std::move(columns)) {
    validate_unique_();
  }

  Schema(std::initializer_list<std::string> columns)
      : columns_(columns.begin(), columns.end()) {
    validate_unique_();
  }

  [[nodiscard]] std::size_t size() const { return columns_.size(); }
  [[nodiscard]] bool empty() const { return columns_.empty(); }
  [[nodiscard]] const std::vector<std::string>& columns() const { return columns_; }
  [[nodiscard]] const std::string& name(std::size_t index) const { return columns_.at(index); }

  [[nodiscard]] std::size_t index_of(const std::string& name) const {
    for (std::size_t i = 0; i < columns_.size(); ++i) {
      if (columns_[i] == name) {
        return i;
      }
    }
    throw ValidationError("unknown column '" + name + "' in schema");
  }

  [[nodiscard]] bool has(const std::string& name) const {
    for (const auto& c : columns_) {
      if (c == name) {
        return true;
      }
    }
    return false;
  }

  [[nodiscard]] Schema project(const std::vector<std::string>& names) const {
    std::vector<std::string> out;
    out.reserve(names.size());
    for (const auto& n : names) {
      (void)index_of(n);  // validate
      out.push_back(n);
    }
    return Schema(std::move(out));
  }

  [[nodiscard]] Schema concat_prefixed(const Schema& right, const std::string& left_prefix,
                                       const std::string& right_prefix) const {
    std::vector<std::string> out;
    out.reserve(columns_.size() + right.columns_.size());
    for (const auto& c : columns_) {
      out.push_back(left_prefix + c);
    }
    for (const auto& c : right.columns_) {
      out.push_back(right_prefix + c);
    }
    return Schema(std::move(out));
  }

  [[nodiscard]] bool operator==(const Schema& other) const { return columns_ == other.columns_; }
  [[nodiscard]] bool operator!=(const Schema& other) const { return !(*this == other); }

 private:
  void validate_unique_() const {
    for (std::size_t i = 0; i < columns_.size(); ++i) {
      if (columns_[i].empty()) {
        throw ValidationError("schema column names must be non-empty");
      }
      for (std::size_t j = i + 1; j < columns_.size(); ++j) {
        if (columns_[i] == columns_[j]) {
          throw ValidationError("duplicate column name '" + columns_[i] + "' in schema");
        }
      }
    }
  }

  std::vector<std::string> columns_;
};

}  // namespace rqe
