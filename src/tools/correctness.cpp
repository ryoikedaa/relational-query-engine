#include "rqe/compare.hpp"
#include "rqe/plan.hpp"
#include "rqe/sqlite_oracle.hpp"
#include "rqe/workload.hpp"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

void print_help() {
  std::cout
      << "rqe_correctness — SQLite oracle matrix + targeted edge tests\n"
      << "\n"
      << "Usage:\n"
      << "  rqe_correctness [--matrix-only] [--targeted-only] [--json PATH] [--help]\n"
      << "\n"
      << "Validates nested-loop and hash joins against an independent in-memory SQLite\n"
      << "reference on 24 synthetic workloads, plus targeted edge cases.\n"
      << "Exit status is nonzero on any mismatch.\n";
}

struct ScenarioResult {
  std::string name;
  std::string algo;
  bool ok = false;
  std::size_t output_rows = 0;
  std::string detail;
};

void print_scenario(const ScenarioResult& r) {
  std::cout << (r.ok ? "PASS" : "FAIL") << "  " << r.name << "  algo=" << r.algo
            << "  rows=" << r.output_rows;
  if (!r.ok) {
    std::cout << "  " << r.detail;
  }
  std::cout << '\n';
}

ScenarioResult check_expected(const std::string& name, const std::string& algo,
                              const rqe::Table& expected, const rqe::Table& got) {
  ScenarioResult r;
  r.name = name;
  r.algo = algo;
  const rqe::MultisetDiff diff = rqe::compare_tables(expected, got);
  r.ok = diff.equal;
  r.output_rows = got.num_rows();
  if (!r.ok) {
    r.detail = diff.message;
  }
  return r;
}

ScenarioResult check_plan(const std::string& name, rqe::QueryPlan plan, rqe::JoinAlgorithm algo) {
  plan.algorithm = algo;
  ScenarioResult r;
  r.name = name;
  r.algo = rqe::to_string(algo);
  try {
    const rqe::OracleCheck check = rqe::check_against_sqlite(plan);
    r.ok = check.ok;
    r.output_rows = check.engine_rows;
    if (!check.ok) {
      std::ostringstream oss;
      oss << check.diff.message << " (oracle_rows=" << check.oracle_rows
          << ", engine_rows=" << check.engine_rows << ")";
      r.detail = oss.str();
    }
  } catch (const std::exception& ex) {
    r.ok = false;
    r.detail = ex.what();
  }
  return r;
}

std::vector<ScenarioResult> run_matrix() {
  std::vector<ScenarioResult> out;
  const auto cells = rqe::sqlite_matrix_cells();
  for (const auto& cell : cells) {
    const rqe::WorkloadConfig cfg = rqe::config_from_cell(cell);
    const rqe::Workload w = rqe::generate_workload(cfg);
    std::ostringstream name;
    name << "matrix size=" << cell.size << " sel=" << cell.selectivity
         << " dist=" << rqe::to_string(cell.distribution) << " seed=" << cell.seed
         << " realized_sel=" << w.realized_left_selectivity << " digest=" << w.digest;

    for (rqe::JoinAlgorithm algo : {rqe::JoinAlgorithm::NestedLoop, rqe::JoinAlgorithm::Hash}) {
      rqe::QueryPlan plan = rqe::plan_from_workload(w, algo);
      ScenarioResult r = check_plan(name.str(), plan, algo);
      // Attach cardinality context on success path too via detail empty.
      out.push_back(std::move(r));
    }
  }
  return out;
}

std::vector<ScenarioResult> run_targeted() {
  std::vector<ScenarioResult> out;

  auto both = [&](const std::string& name, rqe::QueryPlan plan) {
    out.push_back(check_plan(name, plan, rqe::JoinAlgorithm::NestedLoop));
    out.push_back(check_plan(name, plan, rqe::JoinAlgorithm::Hash));
  };

  // Empty tables
  {
    rqe::QueryPlan plan;
    plan.left = rqe::Table(rqe::Schema({"id", "payload"}));
    plan.right = rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{1, 2}});
    plan.project_columns = {"l_id", "l_payload", "r_id", "r_payload"};
    both("edge_empty_left", plan);
  }
  {
    rqe::QueryPlan plan;
    plan.left = rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{1, 2}});
    plan.right = rqe::Table(rqe::Schema({"id", "payload"}));
    plan.project_columns = {"l_id", "l_payload", "r_id", "r_payload"};
    both("edge_empty_right", plan);
  }

  // No matches
  {
    rqe::QueryPlan plan;
    plan.left = rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{1, 10}, rqe::Row{2, 20}});
    plan.right = rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{3, 30}, rqe::Row{4, 40}});
    plan.project_columns = {"l_id", "l_payload", "r_id", "r_payload"};
    both("edge_no_matches", plan);
  }

  // Unmatched keys each side
  {
    rqe::QueryPlan plan;
    plan.left = rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{1, 10}, rqe::Row{2, 20}});
    plan.right = rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{2, 30}, rqe::Row{3, 40}});
    plan.project_columns = {"l_id", "l_payload", "r_id", "r_payload"};
    both("edge_partial_match", plan);
  }

  // Many-to-many
  {
    rqe::QueryPlan plan;
    plan.left = rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{1, 10}, rqe::Row{1, 11}});
    plan.right = rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{1, 20}, rqe::Row{1, 21}});
    plan.project_columns = {"l_id", "l_payload", "r_id", "r_payload"};
    both("edge_many_to_many", plan);
  }

  // Duplicates surviving projection (project only join key)
  {
    rqe::QueryPlan plan;
    plan.left = rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{5, 1}, rqe::Row{5, 2}});
    plan.right = rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{5, 3}, rqe::Row{5, 4}});
    plan.project_columns = {"l_id", "r_id"};
    both("edge_projection_duplicates", plan);
  }

  // Filter boundaries: payload < 0 keeps nothing; payload < 1000 keeps all for span 1000 samples in [0,999]
  {
    rqe::QueryPlan plan;
    plan.left = rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{1, 0}, rqe::Row{1, 999}});
    plan.right = rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{1, 50}});
    plan.left_filter = rqe::FilterPred{"payload", rqe::CompareOp::Lt, 0};
    plan.project_columns = {"l_id", "l_payload", "r_id", "r_payload"};
    both("edge_filter_none", plan);
  }
  {
    rqe::QueryPlan plan;
    plan.left = rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{1, 0}, rqe::Row{1, 999}});
    plan.right = rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{1, 50}});
    plan.left_filter = rqe::FilterPred{"payload", rqe::CompareOp::Lt, 1000};
    plan.project_columns = {"l_id", "l_payload", "r_id", "r_payload"};
    both("edge_filter_all", plan);
  }

  // Right-side filter: engine keeps matching right rows; oracle must apply the same predicate.
  {
    rqe::QueryPlan plan;
    plan.left = rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{1, 10}, rqe::Row{2, 20}});
    plan.right =
        rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{1, 5}, rqe::Row{1, 50}, rqe::Row{2, 7}});
    plan.right_filter = rqe::FilterPred{"payload", rqe::CompareOp::Ge, 10};
    plan.project_columns = {"l_id", "l_payload", "r_id", "r_payload"};
    both("edge_right_filter", plan);
  }
  {
    // Distinguishes a missing left predicate, which would also emit (1, 10, 1, 50),
    // from a missing right predicate, which would also emit (2, 20, 2, 7).
    rqe::QueryPlan plan;
    plan.left = rqe::Table(rqe::Schema({"id", "payload"}), {rqe::Row{1, 10}, rqe::Row{2, 20}});
    plan.right = rqe::Table(rqe::Schema({"id", "payload"}),
                            {rqe::Row{1, 5}, rqe::Row{1, 50}, rqe::Row{2, 7}, rqe::Row{2, 40}});
    plan.left_filter = rqe::FilterPred{"payload", rqe::CompareOp::Ge, 15};
    plan.right_filter = rqe::FilterPred{"payload", rqe::CompareOp::Ge, 10};
    plan.project_columns = {"l_id", "l_payload", "r_id", "r_payload"};
    const rqe::Table expected(rqe::Schema({"l_id", "l_payload", "r_id", "r_payload"}),
                              {rqe::Row{2, 20, 2, 40}});
    try {
      out.push_back(check_expected("edge_both_side_filters", "sqlite", expected,
                                   rqe::sqlite_execute_reference(plan)));
    } catch (const std::exception& ex) {
      ScenarioResult r;
      r.name = "edge_both_side_filters";
      r.algo = "sqlite";
      r.ok = false;
      r.detail = ex.what();
      out.push_back(std::move(r));
    }
    for (rqe::JoinAlgorithm algo : {rqe::JoinAlgorithm::NestedLoop, rqe::JoinAlgorithm::Hash}) {
      plan.algorithm = algo;
      try {
        out.push_back(check_expected("edge_both_side_filters", rqe::to_string(algo), expected,
                                     rqe::execute(plan)));
      } catch (const std::exception& ex) {
        ScenarioResult r;
        r.name = "edge_both_side_filters";
        r.algo = rqe::to_string(algo);
        r.ok = false;
        r.detail = ex.what();
        out.push_back(std::move(r));
      }
    }
    both("edge_both_side_filters", plan);
  }

  // Hand-written exact expected rows/multiplicities
  {
    rqe::Table left(rqe::Schema({"id", "payload"}), {rqe::Row{1, 10}, rqe::Row{2, 20}});
    rqe::Table right(rqe::Schema({"id", "payload"}), {rqe::Row{1, 30}, rqe::Row{1, 31}});
    rqe::Table expected(rqe::Schema({"l_id", "l_payload", "r_id", "r_payload"}),
                        {rqe::Row{1, 10, 1, 30}, rqe::Row{1, 10, 1, 31}});
    for (rqe::JoinAlgorithm algo : {rqe::JoinAlgorithm::NestedLoop, rqe::JoinAlgorithm::Hash}) {
      rqe::QueryPlan plan;
      plan.left = left;
      plan.right = right;
      plan.project_columns = {"l_id", "l_payload", "r_id", "r_payload"};
      plan.algorithm = algo;
      ScenarioResult r;
      r.name = "edge_handwritten_exact";
      r.algo = rqe::to_string(algo);
      try {
        const rqe::Table got = rqe::execute(plan);
        const rqe::MultisetDiff diff = rqe::compare_tables(expected, got);
        r.ok = diff.equal;
        r.output_rows = got.num_rows();
        if (!r.ok) {
          r.detail = diff.message;
        }
      } catch (const std::exception& ex) {
        r.ok = false;
        r.detail = ex.what();
      }
      out.push_back(std::move(r));
    }
  }

  // Invalid inputs must fail clearly
  {
    ScenarioResult r;
    r.name = "edge_invalid_column";
    r.algo = "n/a";
    try {
      rqe::Table t(rqe::Schema({"id", "payload"}), {rqe::Row{1, 2}});
      (void)rqe::filter(t, "nope", rqe::CompareOp::Eq, 1);
      r.ok = false;
      r.detail = "expected ValidationError";
    } catch (const rqe::ValidationError&) {
      r.ok = true;
      r.detail = "rejected unknown column";
    } catch (const std::exception& ex) {
      r.ok = false;
      r.detail = ex.what();
    }
    out.push_back(std::move(r));
  }
  {
    ScenarioResult r;
    r.name = "edge_malformed_row";
    r.algo = "n/a";
    try {
      rqe::Table t(rqe::Schema({"id", "payload"}));
      t.add_row(rqe::Row{1});
      r.ok = false;
      r.detail = "expected ValidationError";
    } catch (const rqe::ValidationError&) {
      r.ok = true;
      r.detail = "rejected malformed row";
    } catch (const std::exception& ex) {
      r.ok = false;
      r.detail = ex.what();
    }
    out.push_back(std::move(r));
  }

  // Oracle self-check: sabotaged multiset must be flagged
  {
    ScenarioResult r;
    r.name = "oracle_self_check_missing_duplicate";
    r.algo = "n/a";
    r.ok = rqe::oracle_self_check_detects_missing_duplicate();
    if (!r.ok) {
      r.detail = "comparator failed to flag dropped duplicate";
    }
    out.push_back(std::move(r));
  }

  return out;
}

std::string escape_json(const std::string& s) {
  std::string out;
  for (char c : s) {
    if (c == '"' || c == '\\') {
      out.push_back('\\');
    }
    if (c == '\n') {
      out += "\\n";
      continue;
    }
    out.push_back(c);
  }
  return out;
}

void write_json(const std::string& path, const std::vector<ScenarioResult>& results) {
  std::ofstream ofs(path);
  if (!ofs) {
    throw std::runtime_error("failed to write " + path);
  }
  ofs << "{\n  \"scenarios\": [\n";
  for (std::size_t i = 0; i < results.size(); ++i) {
    const auto& r = results[i];
    ofs << "    {\"name\":\"" << escape_json(r.name) << "\",\"algo\":\"" << r.algo
        << "\",\"ok\":" << (r.ok ? "true" : "false") << ",\"output_rows\":" << r.output_rows
        << ",\"detail\":\"" << escape_json(r.detail) << "\"}";
    if (i + 1 < results.size()) {
      ofs << ",";
    }
    ofs << "\n";
  }
  ofs << "  ]\n}\n";
}

}  // namespace

int main(int argc, char** argv) {
  bool matrix_only = false;
  bool targeted_only = false;
  std::string json_path;

  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      print_help();
      return 0;
    }
    if (arg == "--matrix-only") {
      matrix_only = true;
      continue;
    }
    if (arg == "--targeted-only") {
      targeted_only = true;
      continue;
    }
    if (arg == "--json") {
      if (i + 1 >= argc) {
        std::cerr << "--json requires a path\n";
        return 2;
      }
      json_path = argv[++i];
      continue;
    }
    std::cerr << "unknown argument: " << arg << "\n";
    print_help();
    return 2;
  }

  std::vector<ScenarioResult> results;
  if (!targeted_only) {
    std::cout << "=== SQLite matrix (24 workloads × 2 algorithms) ===\n";
    auto matrix = run_matrix();
    for (const auto& r : matrix) {
      print_scenario(r);
    }
    results.insert(results.end(), matrix.begin(), matrix.end());
  }
  if (!matrix_only) {
    std::cout << "=== Targeted edge tests ===\n";
    auto targeted = run_targeted();
    for (const auto& r : targeted) {
      print_scenario(r);
    }
    results.insert(results.end(), targeted.begin(), targeted.end());
  }

  std::size_t pass = 0;
  std::size_t fail = 0;
  std::size_t nlj_fail = 0;
  std::size_t hash_fail = 0;
  for (const auto& r : results) {
    if (r.ok) {
      ++pass;
    } else {
      ++fail;
      if (r.algo == "nested_loop") {
        ++nlj_fail;
      }
      if (r.algo == "hash") {
        ++hash_fail;
      }
    }
  }

  std::cout << "=== Summary ===\n";
  std::cout << "pass=" << pass << " fail=" << fail << " nested_loop_fail=" << nlj_fail
            << " hash_fail=" << hash_fail << " total=" << results.size() << "\n";

  if (!json_path.empty()) {
    try {
      write_json(json_path, results);
      std::cout << "wrote " << json_path << "\n";
    } catch (const std::exception& ex) {
      std::cerr << ex.what() << "\n";
      return 2;
    }
  }

  return fail == 0 ? 0 : 1;
}
