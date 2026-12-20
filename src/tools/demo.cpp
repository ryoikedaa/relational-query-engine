#include "rqe/compare.hpp"
#include "rqe/plan.hpp"
#include "rqe/table.hpp"
#include "rqe/types.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

void print_help() {
  std::cout
      << "rqe_demo — small end-to-end demonstration of the relational query engine\n"
      << "\n"
      << "Usage:\n"
      << "  rqe_demo [--algo nested_loop|hash] [--help]\n"
      << "\n"
      << "Shows identical projected rows (including repeated keys) from the chosen\n"
      << "join algorithm on a tiny hand-built many-to-many example, then runs the\n"
      << "other algorithm and prints both results for visual comparison.\n";
}

void print_table(const std::string& title, const rqe::Table& t) {
  std::cout << title << " (" << t.num_rows() << " rows)\n";
  for (const auto& name : t.schema().columns()) {
    std::cout << name << '\t';
  }
  std::cout << '\n';
  for (const auto& row : t.rows()) {
    for (rqe::Value v : row) {
      std::cout << v << '\t';
    }
    std::cout << '\n';
  }
  std::cout << '\n';
}

rqe::JoinAlgorithm parse_algo(const std::string& s) {
  if (s == "nested_loop" || s == "nlj") {
    return rqe::JoinAlgorithm::NestedLoop;
  }
  if (s == "hash") {
    return rqe::JoinAlgorithm::Hash;
  }
  throw std::runtime_error("unknown --algo value: " + s);
}

}  // namespace

int main(int argc, char** argv) {
  rqe::JoinAlgorithm primary = rqe::JoinAlgorithm::Hash;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      print_help();
      return 0;
    }
    if (arg == "--algo") {
      if (i + 1 >= argc) {
        std::cerr << "--algo requires nested_loop|hash\n";
        return 2;
      }
      try {
        primary = parse_algo(argv[++i]);
      } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 2;
      }
      continue;
    }
    std::cerr << "unknown argument: " << arg << "\n";
    print_help();
    return 2;
  }

  // Hand-built many-to-many: left has two rows with id=7, right has two with id=7.
  rqe::Table left(rqe::Schema({"id", "payload"}),
                  {rqe::Row{7, 100}, rqe::Row{7, 101}, rqe::Row{8, 200}});
  rqe::Table right(rqe::Schema({"id", "payload"}),
                   {rqe::Row{7, 300}, rqe::Row{7, 301}, rqe::Row{9, 400}});

  auto run = [&](rqe::JoinAlgorithm algo) {
    rqe::QueryPlan plan;
    plan.left = left;
    plan.right = right;
    plan.left_key = "id";
    plan.right_key = "id";
    plan.left_filter = rqe::FilterPred{"payload", rqe::CompareOp::Ge, 100};
    plan.project_columns = {"l_id", "l_payload", "r_id", "r_payload"};
    plan.algorithm = algo;
    return rqe::execute(plan);
  };

  std::cout << "Relational Query Engine demo\n";
  std::cout << "Plan: scan → filter(left.payload >= 100) → equijoin(id) → project\n";
  std::cout << "Build side for hash join: RIGHT table (documented default).\n\n";

  print_table("Left input", left);
  print_table("Right input", right);

  const rqe::JoinAlgorithm other = (primary == rqe::JoinAlgorithm::Hash)
                                       ? rqe::JoinAlgorithm::NestedLoop
                                       : rqe::JoinAlgorithm::Hash;

  const rqe::Table a = run(primary);
  const rqe::Table b = run(other);
  print_table(std::string("Result (") + rqe::to_string(primary) + ")", a);
  print_table(std::string("Result (") + rqe::to_string(other) + ")", b);

  const auto diff = rqe::compare_tables(a, b);
  if (!diff.equal) {
    std::cerr << "demo mismatch between algorithms: " << diff.message << '\n';
    return 1;
  }
  std::cout << "Both algorithms produced the same multiset (" << a.num_rows()
            << " rows), including repeated join keys.\n";
  return 0;
}
