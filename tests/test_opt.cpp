#include "codegen/codegen_c.hpp"
#include "frontend/parser.hpp"
#include "frontend/semantic.hpp"
#include "hir/hir.hpp"
#include "hir/hir_builder.hpp"
#include "hir/optimizer.hpp"
#include "lir/lir.hpp"
#include "lir/optimizer.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace frontend;

[[noreturn]] void fail(const std::string &message) {
  throw std::runtime_error("opt test failed: " + message);
}

void check(bool condition, const std::string &message) {
  if (!condition) {
    fail(message);
  }
}

std::string read_file(const std::filesystem::path &path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    fail("cannot open " + path.string());
  }
  std::ostringstream contents;
  contents << file.rdbuf();
  return contents.str();
}

std::vector<std::filesystem::path>
program_files(const std::filesystem::path &directory) {
  std::vector<std::filesystem::path> files;
  for (const auto &entry : std::filesystem::directory_iterator(directory)) {
    if (entry.is_regular_file() && entry.path().extension() == ".copt") {
      files.push_back(entry.path());
    }
  }
  std::sort(files.begin(), files.end());
  check(!files.empty(), "no test programs in " + directory.string());
  return files;
}

hir::translation_unit_t build_hir(const std::string &source) {
  const auto program = parse_source(source);
  const semantic_result_t semantic = analyze_program(*program);
  hir::translation_unit_t unit =
      hir::build_translation_unit(*program, semantic);
  hir::validate_translation_unit(unit);
  return unit;
}

bool has_operation(const hir::function_t &function,
                   hir::operation_kind_t kind) {
  return std::any_of(function.operations.begin(), function.operations.end(),
                     [&](const hir::operation_t &operation) {
                       return operation.kind == kind;
                     });
}

void test_constant_folding_and_propagation() {
  const std::string source =
      "fn main() -> i32 {\n"
      "  let a: i32 = 2 + 3 * 4;\n"
      "  let b: i32 = a * 1 + 0;\n"
      "  return b;\n"
      "}\n";
  hir::translation_unit_t unit = build_hir(source);
  const hir::function_t *main = unit.find_function("main");
  check(main != nullptr, "main exists");
  const std::size_t before = main->operations.size();

  const hir::optimization_stats_t stats =
      hir::optimize_translation_unit(unit);
  hir::validate_translation_unit(unit);

  main = unit.find_function("main");
  check(main != nullptr, "main exists after optimization");
  check(main->operations.size() < before,
        "constant folding reduces operation count");
  check(!has_operation(*main, hir::operation_kind_t::add),
        "add operations are folded away");
  check(!has_operation(*main, hir::operation_kind_t::multiply),
        "multiply operations are folded away");
  check(stats.constants_folded > 0, "fold counter is updated");
  check(stats.dead_operations_removed > 0, "dead operations are removed");
}

void test_algebraic_simplification_and_strength_reduction() {
  const std::string source =
      "fn scale(x: i32) -> i32 {\n"
      "  return (x * 8) + 0 + (x >> 0);\n"
      "}\n"
      "fn main() -> i32 { return scale(3); }\n";
  hir::translation_unit_t unit = build_hir(source);
  const hir::optimization_stats_t stats =
      hir::optimize_translation_unit(unit);
  hir::validate_translation_unit(unit);

  const hir::function_t *scale = unit.find_function("scale");
  check(scale != nullptr, "scale exists");
  check(!has_operation(*scale, hir::operation_kind_t::multiply),
        "multiplication by 8 is reduced to a shift");
  check(has_operation(*scale, hir::operation_kind_t::shift_left),
        "shift-left is present after strength reduction");
  check(stats.algebraic_simplified >= 2,
        "algebraic simplifications are counted");
}

void test_constant_branch_and_unreachable_removal() {
  const std::string source =
      "fn choose() -> i32 {\n"
      "  if true {\n"
      "    return 7;\n"
      "  } else {\n"
      "    return 9;\n"
      "  }\n"
      "  return 1;\n"
      "}\n"
      "fn main() -> i32 { return choose(); }\n";
  hir::translation_unit_t unit = build_hir(source);
  const hir::function_t *before = unit.find_function("choose");
  check(before != nullptr, "choose exists before optimization");
  const std::size_t blocks_before = before->cfg.blocks.size();
  const hir::optimization_stats_t stats =
      hir::optimize_translation_unit(unit);
  hir::validate_translation_unit(unit);

  const hir::function_t *choose = unit.find_function("choose");
  check(choose != nullptr, "choose exists");
  check(stats.branches_folded > 0, "constant branch is folded");
  check(stats.unreachable_blocks_removed > 0,
        "unreachable blocks are removed");
  check(!has_operation(*choose, hir::operation_kind_t::branch),
        "no branches remain in choose");
  check(choose->cfg.blocks.size() < blocks_before,
        "unreachable blocks are gone from CFG");
}

void test_escaping_object_is_not_propagated_through_call() {
  const std::string source =
      "fn set(p: ptr i32, v: i32) {\n"
      "  *p = v;\n"
      "}\n"
      "fn main() -> i32 {\n"
      "  let x: i32 = 1;\n"
      "  let y: i32 = x;\n"
      "  set(&x, 5);\n"
      "  return y * 10 + x;\n"
      "}\n";
  hir::translation_unit_t unit = build_hir(source);
  const hir::optimization_stats_t stats =
      hir::optimize_translation_unit(unit);
  hir::validate_translation_unit(unit);

  const hir::function_t *main = unit.find_function("main");
  check(main != nullptr, "main exists");
  const hir::function_t *set = unit.find_function("set");
  check(set != nullptr, "set exists");
  // Обращение к x через указатель должно сохранить адрес и запись:
  // адрес-взятый объект не распространяется как константа.
  check(has_operation(*main, hir::operation_kind_t::address_of),
        "address_of survives in main");
  check(has_operation(*set, hir::operation_kind_t::store),
        "store survives in set");
  (void)stats;
}

void test_lir_register_allocation_and_call_saves() {
  const std::string source =
      "fn twice(x: i32) -> i32 { return x + x; }\n"
      "fn main() -> i32 {\n"
      "  let a: i32 = twice(21);\n"
      "  let b: i32 = twice(20);\n"
      "  return a + b;\n"
      "}\n";
  hir::translation_unit_t unit = build_hir(source);
  hir::optimize_translation_unit(unit);
  hir::validate_translation_unit(unit);

  lir::program_t baseline = lir::lower_program(unit);
  std::size_t baseline_instructions = 0;
  for (lir::function_t &function : baseline.functions) {
    baseline_instructions += function.instructions.size();
    function.save_all_vregs_on_call = true;
  }
  lir::program_t optimized = baseline;
  const lir::optimization_stats_t stats =
      lir::optimize_program(optimized);

  std::size_t optimized_instructions = 0;
  for (const lir::function_t &function : optimized.functions) {
    optimized_instructions += function.instructions.size();
    check(!function.save_all_vregs_on_call,
          "optimized LIR uses precise call save lists");
    for (const lir::instruction_t &instruction : function.instructions) {
      if (instruction.opcode == lir::opcode_t::call) {
        check(instruction.saved_vregs.size() <= function.vregs.size(),
              "call save list is sane");
      }
    }
    check(function.frame_size >= function.argument_area_size,
          "frame remains valid");
  }
  check(stats.dead_instructions_removed >= 0,
        "LIR dead instruction counter is available");
  check(optimized_instructions <= baseline_instructions,
        "LIR optimization does not increase instruction count");
  check(stats.call_saves_after <= stats.call_saves_before,
        "call saves never increase");

  const std::string generated = codegen::generate_c(optimized);
  check(generated.find("VM_MAIN(") != std::string::npos,
        "optimized program still has VM_MAIN");
  check(generated.find("CALL(copt_fn_twice)") != std::string::npos,
        "optimized program keeps the call");
}

void test_all_valid_programs_optimize_and_validate() {
  const std::filesystem::path directory =
      std::filesystem::path(COPT_TEST_PROGRAMS_DIR) / "valid";

  for (const auto &path : program_files(directory)) {
    const std::string source = read_file(path);
    hir::translation_unit_t unit = build_hir(source);
    const hir::optimization_stats_t hir_stats =
        hir::optimize_translation_unit(unit);
    hir::validate_translation_unit(unit);

    lir::program_t baseline = lir::lower_program(unit);
    lir::program_t optimized = lir::lower_program(unit);
    const lir::optimization_stats_t lir_stats =
        lir::optimize_program(optimized);

    check(hir_stats.operations_after <= hir_stats.operations_before,
          path.string() + ": HIR operations increased");
    check(lir_stats.instructions_after <= lir_stats.instructions_before,
          path.string() + ": LIR instructions increased");
    check(lir_stats.frame_bytes_after <= lir_stats.frame_bytes_before,
          path.string() + ": frame increased");
    check(lir_stats.call_saves_after <= lir_stats.call_saves_before,
          path.string() + ": call saves increased");

    const std::string baseline_c = codegen::generate_c(baseline);
    const std::string optimized_c = codegen::generate_c(optimized);
    check(!optimized_c.empty(), path.string() + ": empty optimized C");
    check(optimized_c.size() <= baseline_c.size(),
          path.string() + ": optimized C grew");

    // Повторная оптимизация не должна ломать инварианты HIR.
    const hir::optimization_stats_t second =
        hir::optimize_translation_unit(unit);
    hir::validate_translation_unit(unit);
    check(second.operations_after <= hir_stats.operations_after,
          path.string() + ": second optimization increased operations");
  }
}

} // namespace

int main() {
  try {
    test_constant_folding_and_propagation();
    test_algebraic_simplification_and_strength_reduction();
    test_constant_branch_and_unreachable_removal();
    test_escaping_object_is_not_propagated_through_call();
    test_lir_register_allocation_and_call_saves();
    test_all_valid_programs_optimize_and_validate();
    std::cout << "all optimization tests passed\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
