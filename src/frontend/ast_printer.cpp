#include "frontend/ast_printer.hpp"

#include <iomanip>
#include <sstream>
#include <string_view>

namespace frontend {
namespace {

std::string escape_string(std::string_view value, char quote) {
  std::ostringstream result;
  result << quote;
  for (const unsigned char character : value) {
    switch (character) {
    case '\n':
      result << "\\n";
      break;
    case '\t':
      result << "\\t";
      break;
    case '\r':
      result << "\\r";
      break;
    case '\\':
      result << "\\\\";
      break;
    case '\0':
      result << "\\0";
      break;
    default:
      if (character == static_cast<unsigned char>(quote)) {
        result << '\\' << quote;
      } else if (character >= 32 && character < 127) {
        result << character;
      } else {
        result << "\\x" << std::hex << std::setw(2) << std::setfill('0')
               << static_cast<int>(character) << std::dec;
      }
      break;
    }
  }
  result << quote;
  return result.str();
}

class printer_t final : public ast_visitor_t {
public:
  std::string print(const program_t &program) {
    program.accept(*this);
    return output_.str();
  }

  void visit(const program_t &node) override {
    line("Program");
    indent();
    for (const auto &function : node.functions) {
      function->accept(*this);
    }
    dedent();
  }

  void visit(const function_decl_t &node) override {
    line("FunctionDecl " + node.name);
    indent();
    line("ReturnType: " + type_to_string(*node.return_type));
    for (const parameter_t &parameter : node.parameters) {
      line("Param " + parameter.name + ": " +
           type_to_string(*parameter.type));
    }
    line("Body");
    indent();
    node.body->accept(*this);
    dedent();
    dedent();
  }

  void visit(const block_stmt_t &node) override {
    line("Block");
    indent();
    for (const stmt_ptr &statement : node.statements) {
      statement->accept(*this);
    }
    dedent();
  }

  void visit(const let_stmt_t &node) override {
    line("LetStmt " + node.name + ": " + type_to_string(*node.type));
    if (node.initializer) {
      indent();
      line("Initializer");
      indent();
      node.initializer->accept(*this);
      dedent();
      dedent();
    }
  }

  void visit(const expr_stmt_t &node) override {
    line("ExprStmt");
    indent();
    node.expression->accept(*this);
    dedent();
  }

  void visit(const if_stmt_t &node) override {
    line("IfStmt");
    indent();
    line("Condition");
    indent();
    node.condition->accept(*this);
    dedent();

    line("Then");
    indent();
    node.then_branch->accept(*this);
    dedent();

    for (const elif_branch_t &branch : node.elif_branches) {
      line("Elif");
      indent();
      line("Condition");
      indent();
      branch.condition->accept(*this);
      dedent();
      line("Then");
      indent();
      branch.body->accept(*this);
      dedent();
      dedent();
    }

    if (node.else_branch) {
      line("Else");
      indent();
      node.else_branch->accept(*this);
      dedent();
    }
    dedent();
  }

  void visit(const while_stmt_t &node) override {
    line("WhileStmt");
    indent();
    line("Condition");
    indent();
    node.condition->accept(*this);
    dedent();
    line("Body");
    indent();
    node.body->accept(*this);
    dedent();
    dedent();
  }

  void visit(const return_stmt_t &node) override {
    line("ReturnStmt");
    if (node.value) {
      indent();
      node.value->accept(*this);
      dedent();
    }
  }

  void visit(const break_stmt_t &) override { line("BreakStmt"); }
  void visit(const continue_stmt_t &) override { line("ContinueStmt"); }

  void visit(const integer_literal_expr_t &node) override {
    line("IntLiteral " + std::to_string(node.value));
  }

  void visit(const char_literal_expr_t &node) override {
    line("CharLiteral " + escape_string(std::string(1, node.value), '\''));
  }

  void visit(const string_literal_expr_t &node) override {
    line("StringLiteral " + escape_string(node.value, '"'));
  }

  void visit(const bool_literal_expr_t &node) override {
    line(std::string("BoolLiteral ") + (node.value ? "true" : "false"));
  }

  void visit(const identifier_expr_t &node) override {
    line("Identifier " + node.name);
  }

  void visit(const unary_expr_t &node) override {
    line("UnaryExpr " + to_string(node.op));
    indent();
    node.operand->accept(*this);
    dedent();
  }

  void visit(const binary_expr_t &node) override {
    line("BinaryExpr " + to_string(node.op));
    indent();
    line("Left");
    indent();
    node.left->accept(*this);
    dedent();
    line("Right");
    indent();
    node.right->accept(*this);
    dedent();
    dedent();
  }

  void visit(const assignment_expr_t &node) override {
    line("AssignExpr " + to_string(node.op));
    indent();
    line("Target");
    indent();
    node.target->accept(*this);
    dedent();
    line("Value");
    indent();
    node.value->accept(*this);
    dedent();
    dedent();
  }

  void visit(const call_expr_t &node) override {
    line("CallExpr");
    indent();
    line("Callee");
    indent();
    node.callee->accept(*this);
    dedent();
    for (const expr_ptr &argument : node.args) {
      line("Argument");
      indent();
      argument->accept(*this);
      dedent();
    }
    dedent();
  }

  void visit(const index_expr_t &node) override {
    line("IndexExpr");
    indent();
    line("Base");
    indent();
    node.base->accept(*this);
    dedent();
    line("Index");
    indent();
    node.index->accept(*this);
    dedent();
    dedent();
  }

  void visit(const array_literal_expr_t &node) override {
    line("ArrayLiteral");
    indent();
    for (const expr_ptr &element : node.elements) {
      line("Element");
      indent();
      element->accept(*this);
      dedent();
    }
    dedent();
  }

  void visit(const group_expr_t &node) override {
    line("GroupExpr");
    indent();
    node.inner->accept(*this);
    dedent();
  }

private:
  void line(std::string_view text) {
    output_ << std::string(static_cast<std::size_t>(indent_) * 2, ' ') << text
            << '\n';
  }

  void indent() { ++indent_; }
  void dedent() { --indent_; }

  std::ostringstream output_;
  int indent_ = 0;
};

} // namespace

std::string print_ast(const program_t &program) {
  return printer_t{}.print(program);
}

} // namespace frontend
