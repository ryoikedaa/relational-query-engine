#pragma once

#include <stdexcept>
#include <string>

namespace rqe {

class QueryError : public std::runtime_error {
 public:
  explicit QueryError(const std::string& message) : std::runtime_error(message) {}
};

class ValidationError : public QueryError {
 public:
  explicit ValidationError(const std::string& message) : QueryError(message) {}
};

class ConfigError : public QueryError {
 public:
  explicit ConfigError(const std::string& message) : QueryError(message) {}
};

}  // namespace rqe
