#pragma once

#include "rqe/compare.hpp"
#include "rqe/errors.hpp"
#include "rqe/plan.hpp"
#include "rqe/table.hpp"
#include "rqe/types.hpp"

#include <sqlite3.h>

#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace rqe {

class SqliteConn {
 public:
  SqliteConn() {
    if (sqlite3_open(":memory:", &db_) != SQLITE_OK) {
      throw QueryError("failed to open in-memory SQLite database");
    }
  }

  ~SqliteConn() {
    if (db_) {
      sqlite3_close(db_);
      db_ = nullptr;
    }
  }

  SqliteConn(const SqliteConn&) = delete;
  SqliteConn& operator=(const SqliteConn&) = delete;

  [[nodiscard]] sqlite3* get() const { return db_; }

  void exec(const std::string& sql) const {
    char* err = nullptr;
    if (sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &err) != SQLITE_OK) {
      std::string msg = err ? err : "sqlite exec failed";
      sqlite3_free(err);
      throw QueryError(msg);
    }
  }

 private:
  sqlite3* db_ = nullptr;
};

inline void bind_i64(sqlite3_stmt* stmt, int index, Value v) {
  if (sqlite3_bind_int64(stmt, index, v) != SQLITE_OK) {
    throw QueryError("sqlite bind failed");
  }
}

/// Load identical synthetic rows into a fresh in-memory SQLite DB and run a
/// parameterized reference query matching the logical plan (filter + equijoin + project).
[[nodiscard]] inline Table sqlite_execute_reference(const QueryPlan& plan) {
  if (plan.left.schema().size() != 2 || plan.right.schema().size() != 2) {
    throw ValidationError("sqlite oracle expects left/right schemas (id, payload)");
  }
  if (plan.left_key != "id" || plan.right_key != "id") {
    throw ValidationError("sqlite oracle currently supports join keys named 'id'");
  }

  SqliteConn db;
  db.exec("PRAGMA temp_store=MEMORY;");
  db.exec("BEGIN;");
  db.exec("CREATE TABLE left_t(id INTEGER NOT NULL, payload INTEGER NOT NULL);");
  db.exec("CREATE TABLE right_t(id INTEGER NOT NULL, payload INTEGER NOT NULL);");

  sqlite3_stmt* insert_left = nullptr;
  sqlite3_stmt* insert_right = nullptr;
  if (sqlite3_prepare_v2(db.get(), "INSERT INTO left_t(id, payload) VALUES(?1, ?2);", -1,
                         &insert_left, nullptr) != SQLITE_OK) {
    throw QueryError("prepare insert left failed");
  }
  if (sqlite3_prepare_v2(db.get(), "INSERT INTO right_t(id, payload) VALUES(?1, ?2);", -1,
                         &insert_right, nullptr) != SQLITE_OK) {
    sqlite3_finalize(insert_left);
    throw QueryError("prepare insert right failed");
  }

  for (const auto& row : plan.left.rows()) {
    sqlite3_reset(insert_left);
    sqlite3_clear_bindings(insert_left);
    bind_i64(insert_left, 1, row[0]);
    bind_i64(insert_left, 2, row[1]);
    if (sqlite3_step(insert_left) != SQLITE_DONE) {
      sqlite3_finalize(insert_left);
      sqlite3_finalize(insert_right);
      throw QueryError("insert left failed");
    }
  }
  for (const auto& row : plan.right.rows()) {
    sqlite3_reset(insert_right);
    sqlite3_clear_bindings(insert_right);
    bind_i64(insert_right, 1, row[0]);
    bind_i64(insert_right, 2, row[1]);
    if (sqlite3_step(insert_right) != SQLITE_DONE) {
      sqlite3_finalize(insert_left);
      sqlite3_finalize(insert_right);
      throw QueryError("insert right failed");
    }
  }
  sqlite3_finalize(insert_left);
  sqlite3_finalize(insert_right);
  db.exec("COMMIT;");

  // Mirror plan: optional payload filters on each side, equijoin on id,
  // project l_id,l_payload,r_id,r_payload. Filters are independent SQL predicates.
  std::string sql =
      "SELECT l.id AS l_id, l.payload AS l_payload, r.id AS r_id, r.payload AS r_payload "
      "FROM left_t AS l INNER JOIN right_t AS r ON l.id = r.id";
  std::vector<Value> params;
  auto append_payload_filter = [&](const FilterPred& pred, const char* alias, const char* side) {
    if (pred.column != "payload") {
      throw ValidationError(std::string("sqlite oracle supports ") + side +
                            " filter on payload only");
    }
    sql += params.empty() ? " WHERE " : " AND ";
    sql += alias;
    sql += ".payload ";
    sql += to_string(pred.op);
    sql += " ?";
    sql += std::to_string(params.size() + 1);
    params.push_back(pred.literal);
  };
  if (plan.left_filter) {
    append_payload_filter(*plan.left_filter, "l", "left");
  }
  if (plan.right_filter) {
    append_payload_filter(*plan.right_filter, "r", "right");
  }
  sql += ";";

  sqlite3_stmt* query = nullptr;
  if (sqlite3_prepare_v2(db.get(), sql.c_str(), -1, &query, nullptr) != SQLITE_OK) {
    throw QueryError(std::string("prepare reference query failed: ") + sqlite3_errmsg(db.get()));
  }
  for (std::size_t i = 0; i < params.size(); ++i) {
    bind_i64(query, static_cast<int>(i + 1), params[i]);
  }

  Schema out_schema({"l_id", "l_payload", "r_id", "r_payload"});
  Table out(std::move(out_schema));
  while (true) {
    const int rc = sqlite3_step(query);
    if (rc == SQLITE_DONE) {
      break;
    }
    if (rc != SQLITE_ROW) {
      sqlite3_finalize(query);
      throw QueryError("sqlite step failed on reference query");
    }
    Row row;
    row.reserve(4);
    for (int c = 0; c < 4; ++c) {
      row.push_back(sqlite3_column_int64(query, c));
    }
    out.add_row(std::move(row));
  }
  sqlite3_finalize(query);

  if (!plan.project_columns.empty() && plan.project_columns != out.schema().columns()) {
    // Engine may project a subset; re-project oracle output the same way.
    return project(out, plan.project_columns);
  }
  return out;
}

struct OracleCheck {
  bool ok = false;
  MultisetDiff diff;
  std::size_t engine_rows = 0;
  std::size_t oracle_rows = 0;
};

[[nodiscard]] inline OracleCheck check_against_sqlite(const QueryPlan& plan) {
  Table engine = execute(plan);
  Table oracle = sqlite_execute_reference(plan);
  OracleCheck check;
  check.engine_rows = engine.num_rows();
  check.oracle_rows = oracle.num_rows();
  check.diff = compare_tables(oracle, engine);
  check.ok = check.diff.equal;
  return check;
}

/// Deliberately drop one duplicate from a known many-to-many result and confirm the
/// comparator flags it. Does not change the engine.
[[nodiscard]] inline bool oracle_self_check_detects_missing_duplicate() {
  // left: two rows with id=1; right: two rows with id=1 => 4 join rows before project.
  Table left(Schema({"id", "payload"}), {Row{1, 10}, Row{1, 11}});
  Table right(Schema({"id", "payload"}), {Row{1, 20}, Row{1, 21}});
  QueryPlan plan;
  plan.left = left;
  plan.right = right;
  plan.left_key = "id";
  plan.right_key = "id";
  plan.project_columns = {"l_id", "l_payload", "r_id", "r_payload"};
  plan.algorithm = JoinAlgorithm::NestedLoop;

  Table correct = execute(plan);
  if (correct.num_rows() != 4) {
    return false;
  }
  Table expected = sqlite_execute_reference(plan);
  Table sabotaged = correct;
  // Drop one duplicate occurrence of the first row value if present twice, else erase last.
  if (!sabotaged.rows().empty()) {
    sabotaged.rows().pop_back();
  }
  const MultisetDiff diff = compare_tables(expected, sabotaged);
  return !diff.equal;
}

}  // namespace rqe
