#include "frontend/diagnostic.hpp"
#include "frontend/parser.hpp"
#include "frontend/semantic.hpp"
#include "hir/hir.hpp"
#include "hir/hir_builder.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace frontend;

[[noreturn]] void fail(const std::string &message) {
  throw std::runtime_error("hir test failed: " + message);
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

sem_type_ptr make_primitive(semantic_type_t::kind_t kind) {
  auto type = std::make_shared<semantic_type_t>();
  type->kind = kind;
  return type;
}

sem_type_ptr make_pointer(sem_type_ptr pointee) {
  auto type = std::make_shared<semantic_type_t>();
  type->kind = semantic_type_t::kind_t::pointer;
  type->element = std::move(pointee);
  return type;
}

hir::operation_t make_label(hir::label_id_t label_id) {
  hir::operation_t operation;
  operation.kind = hir::operation_kind_t::label;
  operation.label = label_id;
  return operation;
}

hir::operation_t make_jump(hir::label_id_t target) {
  hir::operation_t operation;
  operation.kind = hir::operation_kind_t::jump;
  operation.target = target;
  return operation;
}

hir::function_t make_minimal_function() {
  hir::function_t function;
  function.name = "main";
  function.return_type =
      make_primitive(semantic_type_t::kind_t::i32);
  function.span = {};

  const hir::object_id_t result =
      function.add_object("result", function.return_type,
                          hir::object_kind_t::temporary);
  const hir::label_id_t entry = function.create_label("entry");

  function.operations.push_back(make_label(entry));

  hir::operation_t constant;
  constant.kind = hir::operation_kind_t::constant;
  constant.result = result;
  constant.constant.type =
      make_primitive(semantic_type_t::kind_t::i32);
  constant.constant.value = std::uint64_t{42};
  function.operations.push_back(constant);

  hir::operation_t ret;
  ret.kind = hir::operation_kind_t::return_value;
  ret.args[0] = hir::value_t::object_ref(result);
  function.operations.push_back(ret);

  hir::build_cfg(function);
  return function;
}

template <typename Function>
void expect_hir_error(Function &&function, const std::string &label) {
  try {
    function();
  } catch (const frontend_error_t &error) {
    check(error.diagnostic().kind == diagnostic_kind_t::hir,
          label + ": expected a hir diagnostic");
    check(!error.diagnostic().message.empty(),
          label + ": diagnostic message is empty");
    return;
  }
  fail(label + ": expected a HIR error");
}

void test_valid_programs_generate_hir() {
  const std::filesystem::path directory =
      std::filesystem::path(COPT_TEST_PROGRAMS_DIR) / "valid";

  for (const auto &path : program_files(directory)) {
    const std::string source = read_file(path);
    const auto program = parse_source(source);
    const semantic_result_t semantic = analyze_program(*program);
    const hir::translation_unit_t unit =
        hir::build_translation_unit(*program, semantic);

    hir::validate_translation_unit(unit);
    check(!unit.functions.empty(), path.string() + ": no HIR functions");

    bool has_user_function = false;
    for (const hir::function_t &function : unit.functions) {
      if (function.external) {
        continue;
      }
      has_user_function = true;
      check(!function.cfg.blocks.empty(),
            path.string() + ": function has no CFG");
      check(!function.operations.empty(),
            path.string() + ": function has no operations");

      for (const hir::basic_block_t &block : function.cfg.blocks) {
        check(!block.operations.empty(),
              path.string() + ": empty CFG block");
        const hir::operation_t &first =
            function.operations[block.operations.front()];
        const hir::operation_t &last =
            function.operations[block.operations.back()];
        check(first.kind == hir::operation_kind_t::label,
              path.string() + ": block does not start with a label");
        check(hir::is_terminator(last.kind),
              path.string() + ": block does not end with a terminator");
      }
    }
    check(has_user_function,
          path.string() + ": no user functions in HIR");
  }
}

void test_hir_structure_for_expression() {
  const std::string source =
      "fn main() -> i32 {\n"
      "  let x: i32 = 1 + 2;\n"
      "  return x;\n"
      "}\n";
  const auto program = parse_source(source);
  const semantic_result_t semantic = analyze_program(*program);
  const hir::translation_unit_t unit =
      hir::build_translation_unit(*program, semantic);
  hir::validate_translation_unit(unit);

  const hir::function_t *main = unit.find_function("main");
  check(main != nullptr, "main function exists");
  check(!main->objects.empty(), "main has objects");
  check(!main->operations.empty(), "main has operations");

  const auto has_operation = [&](hir::operation_kind_t kind) {
    return std::any_of(main->operations.begin(), main->operations.end(),
                       [&](const hir::operation_t &operation) {
                         return operation.kind == kind;
                       });
  };

  check(has_operation(hir::operation_kind_t::constant), "constant op");
  check(has_operation(hir::operation_kind_t::add), "add op");
  check(has_operation(hir::operation_kind_t::copy), "copy op");
  check(has_operation(hir::operation_kind_t::return_value), "return op");
  check(!main->cfg.blocks.empty(), "CFG is built");
}

void test_cfg_branch_successors() {
  const std::filesystem::path path =
      std::filesystem::path(COPT_TEST_PROGRAMS_DIR) / "valid" /
      "control_flow.copt";
  const std::string source = read_file(path);
  const auto program = parse_source(source);
  const semantic_result_t semantic = analyze_program(*program);
  const hir::translation_unit_t unit =
      hir::build_translation_unit(*program, semantic);
  hir::validate_translation_unit(unit);

  const hir::function_t *main = unit.find_function("main");
  check(main != nullptr, "main function exists");

  bool found_branch_block = false;
  for (const hir::basic_block_t &block : main->cfg.blocks) {
    const hir::operation_t &last =
        main->operations[block.operations.back()];
    if (last.kind == hir::operation_kind_t::branch) {
      found_branch_block = true;
      check(block.successors.size() == 2,
            "branch block has two successors");
    }
  }
  check(found_branch_block, "control flow contains a branch");
  check(main->cfg.blocks.size() > 1, "control flow has multiple blocks");
}

void test_cfg_inserts_label_after_jump() {
  hir::function_t function;
  function.name = "cfg_test";
  function.return_type =
      make_primitive(semantic_type_t::kind_t::i32);
  const hir::object_id_t value = function.add_object(
      "value", function.return_type, hir::object_kind_t::temporary);
  const hir::label_id_t entry = function.create_label("entry");

  function.operations.push_back(make_label(entry));
  function.operations.push_back(make_jump(entry));

  hir::operation_t constant;
  constant.kind = hir::operation_kind_t::constant;
  constant.result = value;
  constant.constant.type =
      make_primitive(semantic_type_t::kind_t::i32);
  constant.constant.value = std::uint64_t{1};
  function.operations.push_back(constant);

  hir::build_cfg(function);

  check(function.operations.size() >= 5,
        "label and terminator were inserted");
  check(function.cfg.blocks.size() == 2,
        "jump splits function into two blocks");
  const hir::basic_block_t &second = function.cfg.blocks.back();
  check(function.operations[second.operations.front()].kind ==
            hir::operation_kind_t::label,
        "second block starts with an inserted label");
  check(function.operations[second.operations.back()].kind ==
            hir::operation_kind_t::unreachable,
        "second block ends with a terminator");
}

void test_validator_rejects_type_error() {
  hir::translation_unit_t unit;
  unit.functions.push_back(make_minimal_function());
  hir::validate_translation_unit(unit);

  hir::function_t broken = make_minimal_function();
  for (hir::operation_t &operation : broken.operations) {
    if (operation.kind == hir::operation_kind_t::return_value) {
      broken.object(operation.args[0]->object).type =
          make_primitive(semantic_type_t::kind_t::boolean);
    }
  }
  unit.functions.clear();
  unit.functions.push_back(std::move(broken));

  expect_hir_error(
      [&] { hir::validate_translation_unit(unit); },
      "return type mismatch");
}

void test_validator_rejects_use_before_definition() {
  hir::function_t function;
  function.name = "main";
  function.return_type =
      make_primitive(semantic_type_t::kind_t::i32);
  const hir::object_id_t value = function.add_object(
      "value", function.return_type, hir::object_kind_t::temporary);
  const hir::label_id_t entry = function.create_label("entry");

  function.operations.push_back(make_label(entry));
  hir::operation_t ret;
  ret.kind = hir::operation_kind_t::return_value;
  ret.args[0] = hir::value_t::object_ref(value);
  function.operations.push_back(ret);
  hir::build_cfg(function);

  hir::translation_unit_t unit;
  unit.functions.push_back(std::move(function));

  expect_hir_error(
      [&] { hir::validate_translation_unit(unit); },
      "use before definition");
}

void test_printer_contains_cfg() {
  hir::translation_unit_t unit;
  unit.functions.push_back(make_minimal_function());
  const std::string printed = hir::print_translation_unit(unit);
  check(printed.find("fn main") != std::string::npos, "function in HIR text");
  check(printed.find("cfg:") != std::string::npos, "CFG in HIR text");
  check(printed.find("return") != std::string::npos, "return in HIR text");
}

} // namespace

int main() {
  try {
    test_valid_programs_generate_hir();
    test_hir_structure_for_expression();
    test_cfg_branch_successors();
    test_cfg_inserts_label_after_jump();
    test_validator_rejects_type_error();
    test_validator_rejects_use_before_definition();
    test_printer_contains_cfg();

    std::cout << "all HIR tests passed\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
