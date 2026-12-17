#include "codegen/codegen_c.hpp"
#include "frontend/parser.hpp"
#include "frontend/semantic.hpp"
#include "hir/hir.hpp"
#include "hir/hir_builder.hpp"
#include "lir/lir.hpp"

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
  throw std::runtime_error("lir test failed: " + message);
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

lir::program_t lower_source(const std::string &source) {
  const auto program = parse_source(source);
  const semantic_result_t semantic = analyze_program(*program);
  const hir::translation_unit_t unit =
      hir::build_translation_unit(*program, semantic);
  hir::validate_translation_unit(unit);
  return lir::lower_program(unit);
}

void test_valid_programs_lower_and_codegen() {
  const std::filesystem::path directory =
      std::filesystem::path(COPT_TEST_PROGRAMS_DIR) / "valid";

  for (const auto &path : program_files(directory)) {
    const std::string source = read_file(path);
    const lir::program_t program = lower_source(source);
    check(!program.functions.empty(),
          path.string() + ": no LIR functions");

    const std::string generated = codegen::generate_c(program);
    check(generated.find("#include \"pseudo_asm.h\"") != std::string::npos,
          path.string() + ": missing pseudo_asm.h include");
    check(generated.find("VM_MAIN(") != std::string::npos,
          path.string() + ": missing VM_MAIN wrapper");
    check(generated.find("void copt_fn_") != std::string::npos,
          path.string() + ": no generated functions");
    check(generated.find("(void)") != std::string::npos,
          path.string() + ": generated functions must have no arguments");

    for (const lir::function_t &function : program.functions) {
      if (function.is_main) {
        check(generated.find("ENTER_MAIN(") != std::string::npos,
              path.string() + ": main has no ENTER_MAIN");
      }
      check(!function.instructions.empty(),
            path.string() + ": empty LIR function");
      check(function.frame_size >= function.argument_area_size,
            path.string() + ": invalid frame size");
    }
  }
}

void test_register_and_stack_placement() {
  const std::string source =
      "fn main() -> i32 {\n"
      "  let value: i32 = 1;\n"
      "  let pointer: ptr i32 = &value;\n"
      "  return *pointer;\n"
      "}\n";

  const lir::program_t program = lower_source(source);
  const lir::function_t *main = nullptr;
  for (const lir::function_t &function : program.functions) {
    if (function.is_main) {
      main = &function;
    }
  }
  check(main != nullptr, "main is present");
  check(!main->vregs.empty(), "scalar objects use virtual registers");
  check(main->vregs.front().physical_register.has_value(),
        "first virtual register is assigned to a physical register");

  const std::string lir_text = lir::print_program(program);
  check(lir_text.find("-> r[") != std::string::npos,
        "LIR dump contains physical registers");
  check(lir_text.find("lea") != std::string::npos,
        "address-taken object is materialized through lea");

  const std::string generated = codegen::generate_c(program);
  check(generated.find("LEA(") != std::string::npos,
        "generated C uses LEA");
  check(generated.find("ENTER_MAIN(") != std::string::npos,
        "main uses ENTER_MAIN");
}

void test_calls_and_constants() {
  const std::string source =
      "fn twice(x: i32) -> i32 {\n"
      "  return x + x;\n"
      "}\n"
      "fn main() -> i32 {\n"
      "  let value: i32 = twice(21);\n"
      "  return value;\n"
      "}\n";

  const lir::program_t program = lower_source(source);
  const std::string generated = codegen::generate_c(program);
  check(generated.find("CALL(copt_fn_twice)") != std::string::npos,
        "call by name is generated");
  check(generated.find("PUSH(bp);") != std::string::npos,
        "caller saves bp for callee");
  check(generated.find("VM_RET_FRAME();") != std::string::npos,
        "non-main function restores frame");
  check(generated.find("copt_const_") != std::string::npos,
        "constants are global objects");
  check(generated.find("LOAD_GLOBAL(") != std::string::npos,
        "constants are read through pseudo-asm macros");
}

} // namespace

int main() {
  try {
    test_valid_programs_lower_and_codegen();
    test_register_and_stack_placement();
    test_calls_and_constants();
    std::cout << "all LIR tests passed\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
