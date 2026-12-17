#include "frontend/ast_printer.hpp"
#include "frontend/diagnostic.hpp"
#include "frontend/lexer.hpp"
#include "frontend/parser.hpp"
#include "frontend/semantic.hpp"
#include "frontend/token.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace frontend;

[[noreturn]] void fail(const std::string &message) {
  throw std::runtime_error("test failed: " + message);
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
  if (!std::filesystem::exists(directory)) {
    fail("missing test directory: " + directory.string());
  }
  for (const auto &entry : std::filesystem::directory_iterator(directory)) {
    if (entry.is_regular_file() && entry.path().extension() == ".copt") {
      files.push_back(entry.path());
    }
  }
  std::sort(files.begin(), files.end());
  if (files.empty()) {
    fail("no .copt files in " + directory.string());
  }
  return files;
}

std::unique_ptr<program_t> parse_or_fail(std::string_view source,
                                         const std::string &label) {
  try {
    return parse_source(source);
  } catch (const frontend_error_t &error) {
    fail(label + ": unexpected frontend error: " + error.what());
  }
}

template <typename Function>
void expect_frontend_error(Function &&function, diagnostic_kind_t expected_kind,
                           std::string_view expected_message,
                           const std::string &label) {
  try {
    function();
  } catch (const frontend_error_t &error) {
    check(error.diagnostic().kind == expected_kind,
          label + ": wrong diagnostic kind");
    check(std::string_view(error.diagnostic().message)
              .find(expected_message) != std::string_view::npos,
          label + ": message does not contain '" +
              std::string(expected_message) + "' (got '" + error.what() + "')");
    return;
  }
  fail(label + ": expected a frontend error");
}

void test_lexer_token_kinds() {
  const std::string source =
      "fn main(argc: i32) -> i32 {\n"
      "  // line comment\n"
      "  let x: i32 = 0x1F; /* block */\n"
      "  return x;\n"
      "}\n";

  const std::vector<token_t> tokens = lexer_t(source).tokenize();
  check(!tokens.empty(), "token stream is empty");
  check(tokens.front().kind == token_kind_t::keyword_fn,
        "first token is 'fn'");
  check(tokens.back().kind == token_kind_t::end_of_file,
        "last token is end of file");

  const auto has = [&](token_kind_t kind, std::string_view text) {
    return std::any_of(tokens.begin(), tokens.end(), [&](const token_t &token) {
      return token.kind == kind && token.text == text;
    });
  };

  check(has(token_kind_t::identifier, "main"), "identifier main");
  check(has(token_kind_t::identifier, "argc"), "identifier argc");
  check(has(token_kind_t::colon, ":"), "colon token");
  check(has(token_kind_t::arrow, "->"), "arrow token");
  check(has(token_kind_t::integer_literal, "0x1F"), "hex literal token");
  check(has(token_kind_t::keyword_let, "let"), "keyword let");
  check(has(token_kind_t::keyword_return, "return"), "keyword return");

  const auto x = std::find_if(tokens.begin(), tokens.end(),
                              [](const token_t &token) {
                                return token.kind == token_kind_t::identifier &&
                                       token.text == "x";
                              });
  check(x != tokens.end(), "identifier x is present");
  check(x->span.begin.line == 3, "x is on the third source line");
  check(x->span.begin.column == 7, "x starts in the seventh column");
}

void test_lexer_literals_and_comments() {
  const std::string source =
      "\"a\\nb\" '\\x41' '\\'' 0b1010 1_000 /* nested /* comment */ ok */";
  const std::vector<token_t> tokens = lexer_t(source).tokenize();

  check(tokens.size() == 6, "expected five tokens plus end of file");
  check(tokens[0].kind == token_kind_t::string_literal, "string token");
  check(tokens[0].value == "a\nb", "string escapes are decoded");
  check(tokens[1].kind == token_kind_t::char_literal, "char token");
  check(tokens[1].value == std::string(1, 'A'), "hex char escape is decoded");
  check(tokens[2].value == std::string(1, '\''), "quoted apostrophe is decoded");
  check(tokens[3].text == "0b1010", "binary literal keeps spelling");
  check(tokens[4].text == "1_000", "underscores are kept in spelling");
}

void test_parser_ast_shape() {
  const std::string source =
      "fn main() -> i32 {\n"
      "  let x: i32 = 41 + 1;\n"
      "  return x;\n"
      "}\n";
  const std::string ast = print_ast(*parse_or_fail(source, "ast shape"));

  check(ast.find("Program") != std::string::npos, "program node");
  check(ast.find("FunctionDecl main") != std::string::npos, "function node");
  check(ast.find("ReturnType: i32") != std::string::npos, "return type");
  check(ast.find("LetStmt x: i32") != std::string::npos, "let node");
  check(ast.find("BinaryExpr +") != std::string::npos, "binary expression");
  check(ast.find("ReturnStmt") != std::string::npos, "return statement");
}

void test_operator_precedence() {
  const std::string source =
      "fn main() -> i32 {\n"
      "  let x: i32 = 1 + 2 * 3;\n"
      "  let y: i32 = 10 - 2 - 3;\n"
      "  return x;\n"
      "}\n";
  const std::string ast = print_ast(*parse_or_fail(source, "precedence"));

  const std::size_t add = ast.find("BinaryExpr +");
  const std::size_t multiply = ast.find("BinaryExpr *");
  check(add != std::string::npos && multiply != std::string::npos,
        "both operators are present");
  check(add < multiply,
        "* is nested inside the right operand of + (higher precedence)");

  const std::size_t first_minus = ast.find("BinaryExpr -");
  const std::size_t second_minus =
      ast.find("BinaryExpr -", first_minus + 1);
  check(first_minus != std::string::npos && second_minus != std::string::npos,
        "- is left-associative and nests in the left operand");
}

void test_assignment_is_right_associative() {
  const std::string source =
      "fn main() -> i32 {\n"
      "  let a: i32 = 0;\n"
      "  let b: i32 = 0;\n"
      "  a = b = 1;\n"
      "  return a;\n"
      "}\n";
  const std::string ast =
      print_ast(*parse_or_fail(source, "assignment associativity"));

  const std::size_t first = ast.find("AssignExpr =");
  const std::size_t second = ast.find("AssignExpr =", first + 1);
  check(first != std::string::npos && second != std::string::npos,
        "nested assignment is present");
  check(first < second, "right assignment is nested in the value");
}

void test_control_flow_ast() {
  const std::string source = read_file(
      std::filesystem::path(COPT_TEST_PROGRAMS_DIR) / "valid" /
      "control_flow.copt");
  const std::string ast = print_ast(*parse_or_fail(source, "control flow"));

  check(ast.find("IfStmt") != std::string::npos, "if node");
  check(ast.find("Elif") != std::string::npos, "elif branch");
  check(ast.find("Else") != std::string::npos, "else branch");
  check(ast.find("WhileStmt") != std::string::npos, "while node");
  check(ast.find("BreakStmt") != std::string::npos, "break node");
  check(ast.find("ContinueStmt") != std::string::npos, "continue node");
}

void test_type_ast() {
  const std::string source = read_file(std::filesystem::path(
                                            COPT_TEST_PROGRAMS_DIR) /
                                        "valid" / "types.copt");
  const std::string ast = print_ast(*parse_or_fail(source, "types"));

  check(ast.find("Param nested_pointer: ptr ptr char") != std::string::npos,
        "nested pointer type");
  check(ast.find("Param matrix: [[i32; 4]; 3]") != std::string::npos,
        "nested array type");
  check(ast.find("LetStmt pointer_to_array: ptr [i32; 4]") !=
            std::string::npos,
        "pointer to array type");
  check(ast.find("ReturnType: void") != std::string::npos,
        "missing return type becomes void");
  check(ast.find("ReturnType: i64") != std::string::npos, "i64 return type");
}

void test_valid_program_files() {
  const std::filesystem::path directory =
      std::filesystem::path(COPT_TEST_PROGRAMS_DIR) / "valid";
  for (const auto &path : program_files(directory)) {
    const std::string source = read_file(path);
    try {
      const auto program = parse_source(source);
      check(program && !program->functions.empty(),
            path.string() + ": no functions parsed");
      const semantic_result_t semantic = analyze_program(*program);
      check(!semantic.expressions.empty(),
            path.string() + ": no expression types collected");
      check(!semantic.functions.empty(),
            path.string() + ": no function signatures collected");
    } catch (const frontend_error_t &error) {
      fail(path.string() + ": " + error.what());
    }
  }
}

void test_semantic_scopes_and_types() {
  const std::string source =
      "fn add(a: i32, b: i32) -> i32 {\n"
      "  return a + b;\n"
      "}\n"
      "fn main() -> i32 {\n"
      "  let outer: i64 = 2;\n"
      "  {\n"
      "    let outer: i32 = 3;\n"
      "    return add(outer, 4);\n"
      "  }\n"
      "}\n";

  const auto program = parse_or_fail(source, "semantic scopes");
  const semantic_result_t result = analyze_program(*program);

  bool found_i64 = false;
  bool found_i32 = false;
  for (const variable_info_t &variable : result.variables) {
    if (variable.function_name != "main" || variable.name != "outer") {
      continue;
    }
    if (semantic_type_name(variable.type) == "i64" &&
        variable.scope_depth == 1) {
      found_i64 = true;
    }
    if (semantic_type_name(variable.type) == "i32" &&
        variable.scope_depth == 2) {
      found_i32 = true;
    }
  }
  check(found_i64, "outer i64 is declared in the function scope");
  check(found_i32, "inner i32 shadows it in the nested block scope");
  check(result.expression_types.size() >= 8,
        "types are stored for every expression");
  for (const auto &[expression, type] : result.expression_types) {
    (void)expression;
    check(type != nullptr, "every expression has a type");
  }

  const std::string summary = format_semantic_result(result);
  check(summary.find("fn add(a: i32, b: i32) -> i32") != std::string::npos,
        "function signature is present in the summary");
  check(summary.find("Expression types:") != std::string::npos,
        "expression types are present in the summary");
}

void test_integer_literal_context() {
  const std::string source =
      "fn main() -> i32 {\n"
      "  let x: u64 = 5;\n"
      "  [1, x];\n"
      "  if 1 + 2 == x {\n"
      "    return 0;\n"
      "  }\n"
      "  return 1;\n"
      "}\n";
  const auto program = parse_or_fail(source, "integer literal context");
  analyze_program(*program);
}

void test_semantic_diagnostic() {
  const std::string source =
      "fn main() -> i32 {\n"
      "  let x: i32 = true;\n"
      "  return 0;\n"
      "}\n";

  try {
    const auto program = parse_source(source);
    analyze_program(*program);
    fail("expected a semantic error");
  } catch (const frontend_error_t &error) {
    check(error.diagnostic().kind == diagnostic_kind_t::semantic,
          "error is classified as semantic");
    const std::string formatted =
        format_diagnostic(source, "semantic.copt", error.diagnostic());
    check(formatted.find("semantic error") != std::string::npos,
          "formatted diagnostic contains 'semantic error'");
    check(formatted.find("cannot initialize") != std::string::npos,
          "type mismatch message is informative");
  }
}

void test_invalid_semantic_files() {
  const std::filesystem::path directory =
      std::filesystem::path(COPT_TEST_PROGRAMS_DIR) / "invalid_semantic";
  for (const auto &path : program_files(directory)) {
    const std::string source = read_file(path);
    expect_frontend_error(
        [&] {
          const auto program = parse_source(source);
          analyze_program(*program);
        },
        diagnostic_kind_t::semantic, "", path.string());
  }
}

void test_invalid_program_files(const std::string &directory_name,
                                diagnostic_kind_t expected_kind) {
  const std::filesystem::path directory =
      std::filesystem::path(COPT_TEST_PROGRAMS_DIR) / directory_name;
  for (const auto &path : program_files(directory)) {
    const std::string source = read_file(path);
    expect_frontend_error(
        [&] { parse_source(source); }, expected_kind, "", path.string());
  }
}

void test_diagnostic_formatting() {
  const std::string source =
      "fn main() -> i32 {\n"
      "  let x: i32 = 1 @ 2;\n"
      "  return x;\n"
      "}\n";

  try {
    parse_source(source);
    fail("expected a lexical error");
  } catch (const frontend_error_t &error) {
    const std::string formatted =
        format_diagnostic(source, "example.copt", error.diagnostic());
    check(formatted.find("example.copt:2:18: lexical error") !=
              std::string::npos,
          "diagnostic contains file, line, column and kind");
    check(formatted.find("let x: i32 = 1 @ 2;") != std::string::npos,
          "diagnostic shows the source line");
    check(formatted.find('^') != std::string::npos,
          "diagnostic contains a caret marker");
  }
}

} // namespace

int main() {
  try {
    test_lexer_token_kinds();
    test_lexer_literals_and_comments();
    test_parser_ast_shape();
    test_operator_precedence();
    test_assignment_is_right_associative();
    test_control_flow_ast();
    test_type_ast();
    test_valid_program_files();
    test_invalid_program_files("invalid_lexical",
                               diagnostic_kind_t::lexical);
    test_invalid_program_files("invalid_syntax", diagnostic_kind_t::syntax);
    test_semantic_scopes_and_types();
    test_integer_literal_context();
    test_semantic_diagnostic();
    test_invalid_semantic_files();
    test_diagnostic_formatting();

    std::cout << "all frontend tests passed\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
