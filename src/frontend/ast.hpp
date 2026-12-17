#pragma once

#include "frontend/source.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace frontend {

// ------------------------------- Типы --------------------------------------

struct type_t;
using type_ptr = std::unique_ptr<type_t>;

struct type_t {
  enum class kind_t { named, pointer, array };

  type_t(kind_t kind, source_span_t span) : kind(kind), span(span) {}
  virtual ~type_t() = default;

  kind_t kind;
  source_span_t span;
};

// Именованный тип: i8/ui8/.../i64/u64, bool, char, void и имена структур.
// Семантическая проверка существования типа — задача следующего этапа, поэтому
// синтаксический анализ принимает любой идентификатор.
struct named_type_t : type_t {
  named_type_t(source_span_t span, std::string name)
      : type_t(kind_t::named, span), name(std::move(name)) {}

  std::string name;
};

// ptr T — указатель на произвольный тип-подложку.
struct pointer_type_t : type_t {
  pointer_type_t(source_span_t span, type_ptr pointee)
      : type_t(kind_t::pointer, span), pointee(std::move(pointee)) {}

  type_ptr pointee;
};

// [T; N] — массив фиксированной длины. Размер обязан быть целочисленным
// литералом: вычисление константных выражений появится на этапе семантики.
struct array_type_t : type_t {
  array_type_t(source_span_t span, type_ptr element, std::uint64_t size)
      : type_t(kind_t::array, span), element(std::move(element)), size(size) {}

  type_ptr element;
  std::uint64_t size;
};

// ---------------------------- Выражения ------------------------------------

enum class unary_operator_t {
  plus,
  minus,
  logical_not,
  bitwise_not,
  address_of,
  dereference
};

enum class binary_operator_t {
  add,
  subtract,
  multiply,
  divide,
  remainder,
  bitwise_and,
  bitwise_or,
  bitwise_xor,
  shift_left,
  shift_right,
  equal,
  not_equal,
  less,
  less_equal,
  greater,
  greater_equal,
  logical_and,
  logical_or
};

std::string to_string(unary_operator_t op);
std::string to_string(binary_operator_t op);

enum class assignment_operator_t {
  assign,
  add_assign,
  subtract_assign,
  multiply_assign,
  divide_assign,
  remainder_assign,
  bitwise_and_assign,
  bitwise_or_assign,
  bitwise_xor_assign,
  shift_left_assign,
  shift_right_assign
};

struct expr_t;
struct stmt_t;
struct ast_visitor_t;

using expr_ptr = std::unique_ptr<expr_t>;
using stmt_ptr = std::unique_ptr<stmt_t>;

struct expr_t {
  explicit expr_t(source_span_t span) : span(span) {}
  virtual ~expr_t() = default;
  virtual void accept(ast_visitor_t &visitor) const = 0;

  source_span_t span;
};

struct integer_literal_expr_t : expr_t {
  integer_literal_expr_t(source_span_t span, std::uint64_t value,
                         std::string spelling)
      : expr_t(span), value(value), spelling(std::move(spelling)) {}

  void accept(ast_visitor_t &visitor) const override;

  std::uint64_t value;
  std::string spelling;
};

struct char_literal_expr_t : expr_t {
  char_literal_expr_t(source_span_t span, char value)
      : expr_t(span), value(value) {}

  void accept(ast_visitor_t &visitor) const override;

  char value;
};

struct string_literal_expr_t : expr_t {
  string_literal_expr_t(source_span_t span, std::string value)
      : expr_t(span), value(std::move(value)) {}

  void accept(ast_visitor_t &visitor) const override;

  std::string value;
};

struct bool_literal_expr_t : expr_t {
  bool_literal_expr_t(source_span_t span, bool value)
      : expr_t(span), value(value) {}

  void accept(ast_visitor_t &visitor) const override;

  bool value;
};

struct identifier_expr_t : expr_t {
  identifier_expr_t(source_span_t span, std::string name)
      : expr_t(span), name(std::move(name)) {}

  void accept(ast_visitor_t &visitor) const override;

  std::string name;
};

struct unary_expr_t : expr_t {
  unary_expr_t(source_span_t span, unary_operator_t op, expr_ptr operand)
      : expr_t(span), op(op), operand(std::move(operand)) {}

  void accept(ast_visitor_t &visitor) const override;

  unary_operator_t op;
  expr_ptr operand;
};

struct binary_expr_t : expr_t {
  binary_expr_t(source_span_t span, binary_operator_t op, expr_ptr left,
                expr_ptr right)
      : expr_t(span), op(op), left(std::move(left)), right(std::move(right)) {}

  void accept(ast_visitor_t &visitor) const override;

  binary_operator_t op;
  expr_ptr left;
  expr_ptr right;
};

struct assignment_expr_t : expr_t {
  assignment_expr_t(source_span_t span, assignment_operator_t op,
                    expr_ptr target, expr_ptr value)
      : expr_t(span), op(op), target(std::move(target)),
        value(std::move(value)) {}

  void accept(ast_visitor_t &visitor) const override;

  assignment_operator_t op;
  expr_ptr target;
  expr_ptr value;
};

std::string to_string(assignment_operator_t op);
std::string type_to_string(const type_t &type);

struct call_expr_t : expr_t {
  call_expr_t(source_span_t span, expr_ptr callee, std::vector<expr_ptr> args)
      : expr_t(span), callee(std::move(callee)), args(std::move(args)) {}

  void accept(ast_visitor_t &visitor) const override;

  expr_ptr callee;
  std::vector<expr_ptr> args;
};

struct index_expr_t : expr_t {
  index_expr_t(source_span_t span, expr_ptr base, expr_ptr index)
      : expr_t(span), base(std::move(base)), index(std::move(index)) {}

  void accept(ast_visitor_t &visitor) const override;

  expr_ptr base;
  expr_ptr index;
};

struct array_literal_expr_t : expr_t {
  array_literal_expr_t(source_span_t span, std::vector<expr_ptr> elements)
      : expr_t(span), elements(std::move(elements)) {}

  void accept(ast_visitor_t &visitor) const override;

  std::vector<expr_ptr> elements;
};

// Скобки сохраняются в AST отдельным узлом, чтобы печать дерева не теряла
// исходную группировку. На семантику они не влияют.
struct group_expr_t : expr_t {
  group_expr_t(source_span_t span, expr_ptr inner)
      : expr_t(span), inner(std::move(inner)) {}

  void accept(ast_visitor_t &visitor) const override;

  expr_ptr inner;
};

// ----------------------------- Операторы -----------------------------------

struct block_stmt_t;
using block_ptr = std::unique_ptr<block_stmt_t>;

struct stmt_t {
  explicit stmt_t(source_span_t span) : span(span) {}
  virtual ~stmt_t() = default;
  virtual void accept(ast_visitor_t &visitor) const = 0;

  source_span_t span;
};

struct block_stmt_t : stmt_t {
  block_stmt_t(source_span_t span, std::vector<stmt_ptr> statements)
      : stmt_t(span), statements(std::move(statements)) {}

  void accept(ast_visitor_t &visitor) const override;

  std::vector<stmt_ptr> statements;
};

struct let_stmt_t : stmt_t {
  let_stmt_t(source_span_t span, std::string name, type_ptr type,
             expr_ptr initializer)
      : stmt_t(span), name(std::move(name)), type(std::move(type)),
        initializer(std::move(initializer)) {}

  void accept(ast_visitor_t &visitor) const override;

  std::string name;
  type_ptr type;
  expr_ptr initializer; // nullptr, если переменная объявлена без значения
};

struct expr_stmt_t : stmt_t {
  expr_stmt_t(source_span_t span, expr_ptr expression)
      : stmt_t(span), expression(std::move(expression)) {}

  void accept(ast_visitor_t &visitor) const override;

  expr_ptr expression;
};

struct elif_branch_t {
  source_span_t span;
  expr_ptr condition;
  block_ptr body;
};

struct if_stmt_t : stmt_t {
  if_stmt_t(source_span_t span, expr_ptr condition, block_ptr then_branch)
      : stmt_t(span), condition(std::move(condition)),
        then_branch(std::move(then_branch)) {}

  void accept(ast_visitor_t &visitor) const override;

  expr_ptr condition;
  block_ptr then_branch;
  std::vector<elif_branch_t> elif_branches;
  block_ptr else_branch; // nullptr, если ветки else нет
};

struct while_stmt_t : stmt_t {
  while_stmt_t(source_span_t span, expr_ptr condition, block_ptr body)
      : stmt_t(span), condition(std::move(condition)), body(std::move(body)) {}

  void accept(ast_visitor_t &visitor) const override;

  expr_ptr condition;
  block_ptr body;
};

struct return_stmt_t : stmt_t {
  return_stmt_t(source_span_t span, expr_ptr value)
      : stmt_t(span), value(std::move(value)) {}

  void accept(ast_visitor_t &visitor) const override;

  expr_ptr value; // nullptr для "return;"
};

struct break_stmt_t : stmt_t {
  using stmt_t::stmt_t;
  void accept(ast_visitor_t &visitor) const override;
};

struct continue_stmt_t : stmt_t {
  using stmt_t::stmt_t;
  void accept(ast_visitor_t &visitor) const override;
};

// ----------------------------- Объявления ----------------------------------

struct parameter_t {
  source_span_t span;
  std::string name;
  type_ptr type;
};

struct function_decl_t {
  source_span_t span;
  std::string name;
  std::vector<parameter_t> parameters;
  type_ptr return_type;
  block_ptr body;

  void accept(ast_visitor_t &visitor) const;
};

struct program_t {
  source_span_t span;
  std::vector<std::unique_ptr<function_decl_t>> functions;

  void accept(ast_visitor_t &visitor) const;
};

// ------------------------------- Visitor -----------------------------------

struct ast_visitor_t {
  virtual ~ast_visitor_t() = default;

  virtual void visit(const program_t &node) = 0;
  virtual void visit(const function_decl_t &node) = 0;

  virtual void visit(const block_stmt_t &node) = 0;
  virtual void visit(const let_stmt_t &node) = 0;
  virtual void visit(const expr_stmt_t &node) = 0;
  virtual void visit(const if_stmt_t &node) = 0;
  virtual void visit(const while_stmt_t &node) = 0;
  virtual void visit(const return_stmt_t &node) = 0;
  virtual void visit(const break_stmt_t &node) = 0;
  virtual void visit(const continue_stmt_t &node) = 0;

  virtual void visit(const integer_literal_expr_t &node) = 0;
  virtual void visit(const char_literal_expr_t &node) = 0;
  virtual void visit(const string_literal_expr_t &node) = 0;
  virtual void visit(const bool_literal_expr_t &node) = 0;
  virtual void visit(const identifier_expr_t &node) = 0;
  virtual void visit(const unary_expr_t &node) = 0;
  virtual void visit(const binary_expr_t &node) = 0;
  virtual void visit(const assignment_expr_t &node) = 0;
  virtual void visit(const call_expr_t &node) = 0;
  virtual void visit(const index_expr_t &node) = 0;
  virtual void visit(const array_literal_expr_t &node) = 0;
  virtual void visit(const group_expr_t &node) = 0;
};

// Определения accept вынесены после полного объявления visitor.
inline void integer_literal_expr_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void char_literal_expr_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void string_literal_expr_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void bool_literal_expr_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void identifier_expr_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void unary_expr_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void binary_expr_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void assignment_expr_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void call_expr_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void index_expr_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void array_literal_expr_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void group_expr_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}

inline void block_stmt_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void let_stmt_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void expr_stmt_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void if_stmt_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void while_stmt_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void return_stmt_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void break_stmt_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}
inline void continue_stmt_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}

inline void function_decl_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}

inline void program_t::accept(ast_visitor_t &visitor) const {
  visitor.visit(*this);
}

} // namespace frontend
