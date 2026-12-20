#include "rqe/compare.hpp"
#include "rqe/plan.hpp"
#include "rqe/sqlite_oracle.hpp"
#include "rqe/workload.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

void print_help() {
  std::cout
      << "rqe_benchmark — nested-loop vs hash join timing\n"
      << "\n"
      << "Usage:\n"
      << "  rqe_benchmark [--trials N] [--warmups N] [--smoke] [--output PATH] [--help]\n"
      << "\n"
      << "Headline workload: two 10,000-row tables, uniform keys, no filter.\n"
      << "Timed region: join invocation through materialized output (includes hash build).\n"
      << "Fixture generation, SQLite checks, and formatting are outside the timed region.\n";
}

struct TrialSet {
  std::string algo;
  std::vector<double> samples_ms;
  double median_ms = 0.0;
  double min_ms = 0.0;
  double max_ms = 0.0;
  std::size_t output_rows = 0;
};

double median_of(std::vector<double> v) {
  if (v.empty()) {
    return 0.0;
  }
  std::sort(v.begin(), v.end());
  const std::size_t n = v.size();
  if (n % 2 == 1) {
    return v[n / 2];
  }
  return 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

std::string compiler_id() {
#if defined(__clang__)
  return std::string("AppleClang/Clang ") + __clang_version__;
#elif defined(__GNUC__)
  return std::string("GCC ") + std::to_string(__GNUC__) + "." + std::to_string(__GNUC_MINOR__);
#else
  return "unknown";
#endif
}

}  // namespace

int main(int argc, char** argv) {
  int trials = 20;
  int warmups = 3;
  bool smoke = false;
  std::string output_path = "results/benchmark_results.txt";

  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      print_help();
      return 0;
    }
    if (arg == "--smoke") {
      smoke = true;
      trials = 2;
      warmups = 1;
      continue;
    }
    if (arg == "--trials") {
      if (i + 1 >= argc) {
        std::cerr << "--trials requires N\n";
        return 2;
      }
      trials = std::atoi(argv[++i]);
      continue;
    }
    if (arg == "--warmups") {
      if (i + 1 >= argc) {
        std::cerr << "--warmups requires N\n";
        return 2;
      }
      warmups = std::atoi(argv[++i]);
      continue;
    }
    if (arg == "--output") {
      if (i + 1 >= argc) {
        std::cerr << "--output requires PATH\n";
        return 2;
      }
      output_path = argv[++i];
      continue;
    }
    std::cerr << "unknown argument: " << arg << "\n";
    print_help();
    return 2;
  }

  if (trials < 1) {
    std::cerr << "trials must be >= 1\n";
    return 2;
  }

  rqe::WorkloadConfig cfg = rqe::headline_benchmark_config();
  if (smoke) {
    cfg.left_rows = 200;
    cfg.right_rows = 200;
    cfg.key_domain = 100;
    cfg.seed = 1;
  }

  const rqe::Workload w = rqe::generate_workload(cfg);

  // Correctness before timing.
  for (rqe::JoinAlgorithm algo : {rqe::JoinAlgorithm::NestedLoop, rqe::JoinAlgorithm::Hash}) {
    rqe::QueryPlan plan = rqe::plan_from_workload(w, algo);
    // Headline uses full projection list matching oracle.
    const rqe::OracleCheck check = rqe::check_against_sqlite(plan);
    if (!check.ok) {
      std::cerr << "pre-timing correctness failed for " << rqe::to_string(algo) << ": "
                << check.diff.message << "\n";
      return 1;
    }
  }

  // Alternate/balance order: NLJ, Hash, NLJ, Hash... by running separate trial sets
  // but interleaving single trials would complicate medians; we run warmups then
  // alternate measured trials into two vectors.
  rqe::Table left = rqe::filter(rqe::scan(w.left), w.left_filter.column, w.left_filter.op,
                                w.left_filter.literal);
  rqe::Table right = rqe::scan(w.right);

  TrialSet nlj;
  nlj.algo = "nested_loop";
  TrialSet hash;
  hash.algo = "hash";

  auto timed_once = [&](rqe::JoinAlgorithm algo) {
    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    rqe::Table joined = rqe::equijoin(left, right, "id", "id", algo);
    rqe::Table out = rqe::project(joined, w.project_columns);
    const auto t1 = clock::now();
    return std::make_pair(std::chrono::duration<double, std::milli>(t1 - t0).count(),
                          std::move(out));
  };

  for (int i = 0; i < warmups; ++i) {
    (void)timed_once(rqe::JoinAlgorithm::NestedLoop);
    (void)timed_once(rqe::JoinAlgorithm::Hash);
  }

  rqe::Table last_nlj;
  rqe::Table last_hash;
  for (int i = 0; i < trials; ++i) {
    // Alternate starting algorithm each trial index for balance.
    if (i % 2 == 0) {
      auto [ms, out] = timed_once(rqe::JoinAlgorithm::NestedLoop);
      nlj.samples_ms.push_back(ms);
      last_nlj = std::move(out);
      auto [ms2, out2] = timed_once(rqe::JoinAlgorithm::Hash);
      hash.samples_ms.push_back(ms2);
      last_hash = std::move(out2);
    } else {
      auto [ms, out] = timed_once(rqe::JoinAlgorithm::Hash);
      hash.samples_ms.push_back(ms);
      last_hash = std::move(out);
      auto [ms2, out2] = timed_once(rqe::JoinAlgorithm::NestedLoop);
      nlj.samples_ms.push_back(ms2);
      last_nlj = std::move(out2);
    }
  }

  nlj.output_rows = last_nlj.num_rows();
  hash.output_rows = last_hash.num_rows();
  nlj.median_ms = median_of(nlj.samples_ms);
  hash.median_ms = median_of(hash.samples_ms);
  nlj.min_ms = *std::min_element(nlj.samples_ms.begin(), nlj.samples_ms.end());
  nlj.max_ms = *std::max_element(nlj.samples_ms.begin(), nlj.samples_ms.end());
  hash.min_ms = *std::min_element(hash.samples_ms.begin(), hash.samples_ms.end());
  hash.max_ms = *std::max_element(hash.samples_ms.begin(), hash.samples_ms.end());

  const auto diff = rqe::compare_tables(last_nlj, last_hash);
  if (!diff.equal) {
    std::cerr << "post-timing result mismatch: " << diff.message << "\n";
    return 1;
  }

  const double speedup = (hash.median_ms > 0.0) ? (nlj.median_ms / hash.median_ms) : 0.0;

  std::ostringstream report;
  report << std::setprecision(17);
  report << "Relational Query Engine — join benchmark\n";
  report << "compiler: " << compiler_id() << "\n";
  report << "build_type: " <<
#ifdef NDEBUG
      "Release"
#else
      "Debug"
#endif
         << "\n";
  report << "smoke: " << (smoke ? "true" : "false") << "\n";
  report << "trials: " << trials << " warmups: " << warmups << "\n";
  report << "plan: filter(left.payload < " << w.left_filter.literal << ") -> equijoin(id) -> project\n";
  report << "hash_build_side: right\n";
  report << "left_rows: " << w.left.num_rows() << " right_rows: " << w.right.num_rows() << "\n";
  report << "filtered_left_rows: " << left.num_rows() << "\n";
  report << "key_domain: " << cfg.key_domain
         << " distribution: " << rqe::to_string(cfg.distribution) << "\n";
  report << "seed: " << cfg.seed << " fixture_digest: " << w.digest << "\n";
  report << "output_rows: " << nlj.output_rows << "\n";
  report << "timing_boundary: equijoin+project only (hash build included); excludes fixture gen, "
            "SQLite, I/O, formatting\n";
  report << "nested_loop_median_ms: " << nlj.median_ms << "\n";
  report << "hash_median_ms: " << hash.median_ms << "\n";
  report << "nested_loop_min_ms: " << nlj.min_ms << " nested_loop_max_ms: " << nlj.max_ms << "\n";
  report << "hash_min_ms: " << hash.min_ms << " hash_max_ms: " << hash.max_ms << "\n";
  report << "speedup_nlj_over_hash: " << speedup << "\n";
  report << "nested_loop_samples_ms:";
  for (double s : nlj.samples_ms) {
    report << " " << s;
  }
  report << "\n";
  report << "hash_samples_ms:";
  for (double s : hash.samples_ms) {
    report << " " << s;
  }
  report << "\n";

  std::cout << report.str();

  {
    std::ofstream ofs(output_path);
    if (!ofs) {
      std::cerr << "failed to write " << output_path << "\n";
      return 2;
    }
    ofs << report.str();
    std::cout << "wrote " << output_path << "\n";
  }

  // Stable machine-readable footer for CI smoke format checks.
  std::cout << "FORMAT_OK trials=" << trials << " output_rows=" << nlj.output_rows << "\n";
  return 0;
}
