#include "rqe/compare.hpp"
#include "rqe/operators.hpp"
#include "rqe/plan.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

int failures = 0;

void expect(bool cond, const std::string& msg) {
  if (!cond) {
    std::cerr << "FAIL: " << msg << "\n";
    ++failures;
  } else {
    std::cout << "PASS: " << msg << "\n";
  }
}

}  // namespace

int main() {
  using namespace rqe;

  {
    Table t(Schema({"id", "x"}), {Row{1, 10}, Row{2, 20}, Row{3, 30}});
    Table f = filter(t, "x", CompareOp::Ge, 20);
    expect(f.num_rows() == 2, "filter keeps matching rows");
  }

  {
    Table t(Schema({"id", "x"}), {Row{1, 10}, Row{1, 11}});
    Table p = project(t, {"id"});
    expect(p.num_rows() == 2, "projection preserves duplicate rows");
    expect(p.schema().columns() == std::vector<std::string>{"id"}, "projection schema");
  }

  {
    Table left(Schema({"id", "a"}), {Row{1, 10}, Row{1, 11}});
    Table right(Schema({"id", "b"}), {Row{1, 20}, Row{1, 21}});
    Table nlj = nested_loop_join(left, right, "id", "id");
    Table hj = hash_join(left, right, "id", "id");
    expect(nlj.num_rows() == 4, "nested loop many-to-many cardinality");
    expect(compare_tables(nlj, hj).equal, "hash matches nested loop multiset");
  }

  {
    try {
      Table t(Schema({"id"}));
      (void)t.schema().index_of("missing");
      expect(false, "missing column should throw");
    } catch (const ValidationError&) {
      expect(true, "missing column throws ValidationError");
    }
  }

  return failures == 0 ? 0 : 1;
}
