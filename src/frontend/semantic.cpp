#include "frontend/semantic.hpp"

#include "frontend/diagnostic.hpp"

#include <sstream>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace frontend {
namespace {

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

sem_type_ptr make_array(sem_type_ptr element, std::uint64_t size) {
  auto type = std::make_shared<semantic_type_t>();
  type->kind = semantic_type_t::kind_t::array;
  type->element = std::move(element);
  type->array_size = size;
  return type;
}

bool is_integer_kind(semantic_type_t::kind_t kind) {
  switch (kind) {
  case semantic_type_t::kind_t::i8:
  case semantic_type_t::kind_t::i16:
  case semantic_type_t::kind_t::i32:
  case semantic_type_t::kind_t::i64:
  case semantic_type_t::kind_t::u8:
  case semantic_type_t::kind_t::u16:
  case semantic_type_t::kind_t::u32:
  case semantic_type_t::kind_t::u64:
    return true;
  default:
    return false;
  }
}

bool is_integer_constant_operator(binary_operator_t op) {
  switch (op) {
  case binary_operator_t::add:
  case binary_operator_t::subtract:
  case binary_operator_t::multiply:
  case binary_operator_t::divide:
  case binary_operator_t::remainder:
  case binary_operator_t::bitwise_and:
  case binary_operator_t::bitwise_or:
  case binary_operator_t::bitwise_xor:
  case binary_operator_t::shift_left:
  case binary_operator_t::shift_right:
    return true;
  default:
    return false;
  }
}

// Выражение целиком состоит из целочисленных литералов. Такое выражение может
// получить тип из контекста, даже если стоит слева от переменной другого
// целого типа (например, 1 + 2 == x: результат должен принять тип x).
bool is_integer_constant_expression(const expr_t &expression) {
  if (dynamic_cast<const integer_literal_expr_t *>(&expression)) {
    return true;
  }

  if (const auto *unary = dynamic_cast<const unary_expr_t *>(&expression)) {
    const bool is_integer_unary =
        unary->op == unary_operator_t::plus ||
        unary->op == unary_operator_t::minus ||
        unary->op == unary_operator_t::bitwise_not;
    return is_integer_unary && is_integer_constant_expression(*unary->operand);
  }

  if (const auto *group = dynamic_cast<const group_expr_t *>(&expression)) {
    return is_integer_constant_expression(*group->inner);
  }

  if (const auto *binary = dynamic_cast<const binary_expr_t *>(&expression)) {
    return is_integer_constant_operator(binary->op) &&
           is_integer_constant_expression(*binary->left) &&
           is_integer_constant_expression(*binary->right);
  }

  return false;
}

} // namespace

bool is_integer_type(const sem_type_ptr &type) {
  return type && is_integer_kind(type->kind);
}

bool is_scalar_type(const sem_type_ptr &type) {
  if (!type) {
    return false;
  }
  return is_integer_type(type) || type->kind == semantic_type_t::kind_t::boolean ||
         type->kind == semantic_type_t::kind_t::character ||
         type->kind == semantic_type_t::kind_t::pointer;
}

bool same_type(const sem_type_ptr &left, const sem_type_ptr &right) {
  if (!left || !right) {
    return left == right;
  }
  if (left->kind != right->kind) {
    return false;
  }

  switch (left->kind) {
  case semantic_type_t::kind_t::pointer:
    return same_type(left->element, right->element);
  case semantic_type_t::kind_t::array:
    return left->array_size == right->array_size &&
           same_type(left->element, right->element);
  default:
    return true;
  }
}

std::string semantic_type_name(const sem_type_ptr &type) {
  if (!type) {
    return "<unknown>";
  }

  switch (type->kind) {
  case semantic_type_t::kind_t::i8:
    return "i8";
  case semantic_type_t::kind_t::i16:
    return "i16";
  case semantic_type_t::kind_t::i32:
    return "i32";
  case semantic_type_t::kind_t::i64:
    return "i64";
  case semantic_type_t::kind_t::u8:
    return "u8";
  case semantic_type_t::kind_t::u16:
    return "u16";
  case semantic_type_t::kind_t::u32:
    return "u32";
  case semantic_type_t::kind_t::u64:
    return "u64";
  case semantic_type_t::kind_t::boolean:
    return "bool";
  case semantic_type_t::kind_t::character:
    return "char";
  case semantic_type_t::kind_t::void_type:
    return "void";
  case semantic_type_t::kind_t::pointer:
    return "ptr " + semantic_type_name(type->element);
  case semantic_type_t::kind_t::array:
    return "[" + semantic_type_name(type->element) + "; " +
           std::to_string(type->array_size) + "]";
  }

  return "<unknown>";
}

namespace {

class semantic_analyzer_t {
public:
  semantic_result_t analyze(const program_t &program) {
    result_ = semantic_result_t{};
    functions_.clear();
    scopes_.clear();
    current_function_ = nullptr;
    loop_depth_ = 0;

    register_builtins();
    collect_functions(program);

    for (const auto &function : program.functions) {
      check_function(*function);
    }

    return result_;
  }

private:
  struct variable_symbol_t {
    sem_type_ptr type;
    source_span_t span;
  };

  struct scope_t {
    std::unordered_map<std::string, variable_symbol_t> variables;
  };

  struct function_symbol_t {
    function_info_t info;
  };

  struct typed_expr_t {
    sem_type_ptr type;
    bool lvalue = false;
  };

  [[noreturn]] void error(source_span_t span, std::string message) const {
    throw frontend_error_t(diagnostic_t{diagnostic_kind_t::semantic,
                                        std::move(message), span});
  }

  sem_type_ptr resolve_type(const type_t &type, bool allow_void) {
    switch (type.kind) {
    case type_t::kind_t::named: {
      const auto &named = static_cast<const named_type_t &>(type);
      if (named.name == "i8") {
        return make_primitive(semantic_type_t::kind_t::i8);
      }
      if (named.name == "i16") {
        return make_primitive(semantic_type_t::kind_t::i16);
      }
      if (named.name == "i32") {
        return make_primitive(semantic_type_t::kind_t::i32);
      }
      if (named.name == "i64") {
        return make_primitive(semantic_type_t::kind_t::i64);
      }
      if (named.name == "u8") {
        return make_primitive(semantic_type_t::kind_t::u8);
      }
      if (named.name == "u16") {
        return make_primitive(semantic_type_t::kind_t::u16);
      }
      if (named.name == "u32") {
        return make_primitive(semantic_type_t::kind_t::u32);
      }
      if (named.name == "u64") {
        return make_primitive(semantic_type_t::kind_t::u64);
      }
      if (named.name == "bool") {
        return make_primitive(semantic_type_t::kind_t::boolean);
      }
      if (named.name == "char") {
        return make_primitive(semantic_type_t::kind_t::character);
      }
      if (named.name == "void") {
        if (!allow_void) {
          error(named.span,
                "'void' is only allowed as a function return type");
        }
        return make_primitive(semantic_type_t::kind_t::void_type);
      }
      if (named.name == "string") {
        // string — псевдоним для ptr char: строковый литерал и argv[i]
        // должны иметь один и тот же тип.
        return make_pointer(
            make_primitive(semantic_type_t::kind_t::character));
      }
      error(named.span, "unknown type '" + named.name + "'");
    }

    case type_t::kind_t::pointer: {
      const auto &pointer = static_cast<const pointer_type_t &>(type);
      return make_pointer(resolve_type(*pointer.pointee, false));
    }

    case type_t::kind_t::array: {
      const auto &array = static_cast<const array_type_t &>(type);
      return make_array(resolve_type(*array.element, false), array.size);
    }
    }

    throw std::logic_error("unreachable type kind");
  }

  void register_builtin(const std::string &name,
                        std::vector<std::string> parameter_names,
                        std::vector<sem_type_ptr> parameter_types,
                        sem_type_ptr return_type) {
    function_info_t info;
    info.name = name;
    info.parameter_names = std::move(parameter_names);
    info.parameter_types = std::move(parameter_types);
    info.return_type = std::move(return_type);
    info.builtin = true;
    result_.functions.push_back(info);
    functions_.emplace(name, function_symbol_t{info});
  }

  void register_builtins() {
    // Минимальный набор встроенных функций, использованный в тестовых
    // программах. Их сигнатуры участвуют в обычной проверке вызовов.
    register_builtin(
        "printi", {"value"},
        {make_primitive(semantic_type_t::kind_t::i32)},
        make_primitive(semantic_type_t::kind_t::void_type));

    register_builtin(
        "prints", {"value"},
        {make_pointer(make_primitive(semantic_type_t::kind_t::character))},
        make_primitive(semantic_type_t::kind_t::void_type));
  }

  void collect_functions(const program_t &program) {
    for (const auto &function : program.functions) {
      if (functions_.count(function->name) != 0) {
        error(function->span,
              "function '" + function->name + "' is already defined");
      }

      function_info_t info;
      info.name = function->name;
      info.span = function->span;
      info.builtin = false;

      std::unordered_set<std::string> parameter_names;
      for (const parameter_t &parameter : function->parameters) {
        if (!parameter_names.insert(parameter.name).second) {
          error(parameter.span,
                "duplicate parameter '" + parameter.name + "'");
        }
        info.parameter_names.push_back(parameter.name);
        info.parameter_types.push_back(
            resolve_type(*parameter.type, false));
      }

      info.return_type = resolve_type(*function->return_type, true);
      result_.function_return_types[function.get()] = info.return_type;
      functions_.emplace(info.name, function_symbol_t{info});
      result_.functions.push_back(std::move(info));
    }
  }

  void check_function(const function_decl_t &function) {
    current_function_ = &functions_.at(function.name).info;
    loop_depth_ = 0;
    push_scope();

    for (std::size_t index = 0; index < function.parameters.size(); ++index) {
      const parameter_t &parameter = function.parameters[index];
      result_.parameter_types[&parameter] =
          current_function_->parameter_types[index];
      declare_variable(parameter.name,
                       current_function_->parameter_types[index],
                       parameter.span);
    }

    check_block(*function.body, false);
    pop_scope();
    current_function_ = nullptr;
  }

  void push_scope() { scopes_.emplace_back(); }
  void pop_scope() { scopes_.pop_back(); }

  bool declared_in_current_scope(const std::string &name) const {
    return !scopes_.empty() &&
           scopes_.back().variables.count(name) != 0;
  }

  const variable_symbol_t *lookup_variable(const std::string &name) const {
    for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
      const auto found = scope->variables.find(name);
      if (found != scope->variables.end()) {
        return &found->second;
      }
    }
    return nullptr;
  }

  void declare_variable(const std::string &name, sem_type_ptr type,
                        source_span_t span) {
    if (declared_in_current_scope(name)) {
      error(span, "variable '" + name + "' is already declared in this scope");
    }

    scopes_.back().variables.emplace(name,
                                     variable_symbol_t{std::move(type), span});

    const variable_symbol_t &symbol = scopes_.back().variables.at(name);
    result_.variables.push_back(variable_info_t{
        name, symbol.type, span,
        current_function_ ? current_function_->name : std::string{},
        scopes_.size()});
  }

  void check_block(const block_stmt_t &block, bool create_scope) {
    if (create_scope) {
      push_scope();
    }
    for (const stmt_ptr &statement : block.statements) {
      check_statement(*statement);
    }
    if (create_scope) {
      pop_scope();
    }
  }

  void require_bool(const typed_expr_t &value, source_span_t span,
                    std::string_view context) const {
    if (!value.type || value.type->kind != semantic_type_t::kind_t::boolean) {
      error(span, std::string(context) + " must have type bool, got " +
                       semantic_type_name(value.type));
    }
  }

  void require_integer(const typed_expr_t &value, source_span_t span,
                       std::string_view context) const {
    if (!is_integer_type(value.type)) {
      error(span, std::string(context) + " must be an integer, got " +
                       semantic_type_name(value.type));
    }
  }

  void check_statement(const stmt_t &statement) {
    if (const auto *block = dynamic_cast<const block_stmt_t *>(&statement)) {
      check_block(*block, true);
      return;
    }

    if (const auto *let = dynamic_cast<const let_stmt_t *>(&statement)) {
      const sem_type_ptr type = resolve_type(*let->type, false);
      result_.declaration_types[let] = type;
      if (declared_in_current_scope(let->name)) {
        error(let->span,
              "variable '" + let->name + "' is already declared in this scope");
      }

      if (let->initializer) {
        const typed_expr_t value = check_expr(*let->initializer, type);
        if (!same_type(value.type, type)) {
          error(let->initializer->span,
                "cannot initialize variable '" + let->name + "' of type " +
                    semantic_type_name(type) + " with value of type " +
                    semantic_type_name(value.type));
        }
      }

      declare_variable(let->name, type, let->span);
      return;
    }

    if (const auto *expression =
            dynamic_cast<const expr_stmt_t *>(&statement)) {
      check_expr(*expression->expression);
      return;
    }

    if (const auto *if_statement =
            dynamic_cast<const if_stmt_t *>(&statement)) {
      const typed_expr_t condition =
          check_expr(*if_statement->condition);
      require_bool(condition, if_statement->condition->span,
                   "if condition");

      check_block(*if_statement->then_branch, true);
      for (const elif_branch_t &branch : if_statement->elif_branches) {
        const typed_expr_t branch_condition = check_expr(*branch.condition);
        require_bool(branch_condition, branch.condition->span,
                     "elif condition");
        check_block(*branch.body, true);
      }
      if (if_statement->else_branch) {
        check_block(*if_statement->else_branch, true);
      }
      return;
    }

    if (const auto *while_statement =
            dynamic_cast<const while_stmt_t *>(&statement)) {
      const typed_expr_t condition =
          check_expr(*while_statement->condition);
      require_bool(condition, while_statement->condition->span,
                   "while condition");
      ++loop_depth_;
      check_block(*while_statement->body, true);
      --loop_depth_;
      return;
    }

    if (const auto *return_statement =
            dynamic_cast<const return_stmt_t *>(&statement)) {
      const sem_type_ptr expected = current_function_->return_type;
      if (expected->kind == semantic_type_t::kind_t::void_type) {
        if (return_statement->value) {
          error(return_statement->span,
                "void function '" + current_function_->name +
                    "' cannot return a value");
        }
        return;
      }

      if (!return_statement->value) {
        error(return_statement->span,
              "function '" + current_function_->name + "' must return a value of type " +
                  semantic_type_name(expected));
      }

      const typed_expr_t value =
          check_expr(*return_statement->value, expected);
      if (!same_type(value.type, expected)) {
        error(return_statement->value->span,
              "cannot return value of type " +
                  semantic_type_name(value.type) + " from function '" +
                  current_function_->name + "' returning " +
                  semantic_type_name(expected));
      }
      return;
    }

    if (dynamic_cast<const break_stmt_t *>(&statement)) {
      if (loop_depth_ == 0) {
        error(statement.span, "'break' outside of a loop");
      }
      return;
    }

    if (dynamic_cast<const continue_stmt_t *>(&statement)) {
      if (loop_depth_ == 0) {
        error(statement.span, "'continue' outside of a loop");
      }
      return;
    }

    error(statement.span, "unsupported statement");
  }

  typed_expr_t check_expr(const expr_t &expression,
                          sem_type_ptr expected = nullptr) {
    const typed_expr_t result = check_expr_impl(expression, expected);
    result_.expression_types[&expression] = result.type;
    result_.expressions.push_back(expression_info_t{expression.span,
                                                    result.type});
    return result;
  }

  typed_expr_t check_expr_impl(const expr_t &expression,
                               const sem_type_ptr &expected) {
    if (const auto *literal =
            dynamic_cast<const integer_literal_expr_t *>(&expression)) {
      (void)literal;
      const sem_type_ptr type =
          is_integer_type(expected)
              ? expected
              : make_primitive(semantic_type_t::kind_t::i32);
      return typed_expr_t{type, false};
    }

    if (dynamic_cast<const char_literal_expr_t *>(&expression)) {
      return typed_expr_t{
          make_primitive(semantic_type_t::kind_t::character), false};
    }

    if (dynamic_cast<const string_literal_expr_t *>(&expression)) {
      return typed_expr_t{
          make_pointer(make_primitive(semantic_type_t::kind_t::character)),
          false};
    }

    if (dynamic_cast<const bool_literal_expr_t *>(&expression)) {
      return typed_expr_t{
          make_primitive(semantic_type_t::kind_t::boolean), false};
    }

    if (const auto *identifier =
            dynamic_cast<const identifier_expr_t *>(&expression)) {
      const variable_symbol_t *symbol = lookup_variable(identifier->name);
      if (!symbol) {
        error(identifier->span,
              "use of undeclared variable '" + identifier->name + "'");
      }
      return typed_expr_t{symbol->type, true};
    }

    if (const auto *unary =
            dynamic_cast<const unary_expr_t *>(&expression)) {
      return check_unary(*unary, expected);
    }

    if (const auto *binary =
            dynamic_cast<const binary_expr_t *>(&expression)) {
      return check_binary(*binary, expected);
    }

    if (const auto *assignment =
            dynamic_cast<const assignment_expr_t *>(&expression)) {
      return check_assignment(*assignment);
    }

    if (const auto *call = dynamic_cast<const call_expr_t *>(&expression)) {
      return check_call(*call);
    }

    if (const auto *index =
            dynamic_cast<const index_expr_t *>(&expression)) {
      return check_index(*index);
    }

    if (const auto *array =
            dynamic_cast<const array_literal_expr_t *>(&expression)) {
      return check_array_literal(*array, expected);
    }

    if (const auto *group =
            dynamic_cast<const group_expr_t *>(&expression)) {
      return check_expr(*group->inner, expected);
    }

    error(expression.span, "unsupported expression");
  }

  typed_expr_t check_unary(const unary_expr_t &unary,
                           const sem_type_ptr &expected) {
    if (unary.op == unary_operator_t::address_of) {
      const typed_expr_t operand = check_expr(*unary.operand);
      if (!operand.lvalue) {
        error(unary.span, "cannot take the address of a non-lvalue");
      }
      return typed_expr_t{make_pointer(operand.type), false};
    }

    if (unary.op == unary_operator_t::dereference) {
      const typed_expr_t operand = check_expr(*unary.operand);
      if (!operand.type ||
          operand.type->kind != semantic_type_t::kind_t::pointer) {
        error(unary.span, "cannot dereference value of type " +
                              semantic_type_name(operand.type));
      }
      return typed_expr_t{operand.type->element, true};
    }

    if (unary.op == unary_operator_t::logical_not) {
      const typed_expr_t operand = check_expr(*unary.operand);
      require_bool(operand, unary.span, "operand of '!'");
      return typed_expr_t{
          make_primitive(semantic_type_t::kind_t::boolean), false};
    }

    const sem_type_ptr operand_expected =
        is_integer_type(expected) ? expected : nullptr;
    const typed_expr_t operand =
        check_expr(*unary.operand, operand_expected);
    require_integer(operand, unary.span, "operand of unary operator");
    return typed_expr_t{operand.type, false};
  }

  typed_expr_t check_binary(const binary_expr_t &binary,
                            const sem_type_ptr &expected) {
    const bool is_arithmetic =
        binary.op == binary_operator_t::add ||
        binary.op == binary_operator_t::subtract ||
        binary.op == binary_operator_t::multiply ||
        binary.op == binary_operator_t::divide ||
        binary.op == binary_operator_t::remainder;
    const bool is_bitwise = binary.op == binary_operator_t::bitwise_and ||
                            binary.op == binary_operator_t::bitwise_or ||
                            binary.op == binary_operator_t::bitwise_xor;
    const bool is_shift = binary.op == binary_operator_t::shift_left ||
                          binary.op == binary_operator_t::shift_right;
    const bool is_relational =
        binary.op == binary_operator_t::less ||
        binary.op == binary_operator_t::less_equal ||
        binary.op == binary_operator_t::greater ||
        binary.op == binary_operator_t::greater_equal;
    const bool is_equality = binary.op == binary_operator_t::equal ||
                             binary.op == binary_operator_t::not_equal;
    const bool is_logical = binary.op == binary_operator_t::logical_and ||
                            binary.op == binary_operator_t::logical_or;

    // Если левая часть — константное целочисленное выражение, а правая — нет,
    // сначала типизируем правую часть и уже её типом наделяем левую.
    const bool prefer_right =
        !is_integer_type(expected) &&
        is_integer_constant_expression(*binary.left) &&
        !is_integer_constant_expression(*binary.right);

    if (is_logical) {
      const typed_expr_t left = check_expr(*binary.left);
      const typed_expr_t right = check_expr(*binary.right);
      require_bool(left, binary.left->span, "left operand of logical operator");
      require_bool(right, binary.right->span,
                   "right operand of logical operator");
      return typed_expr_t{
          make_primitive(semantic_type_t::kind_t::boolean), false};
    }

    if (is_equality) {
      typed_expr_t left;
      typed_expr_t right;
      if (prefer_right) {
        right = check_expr(*binary.right);
        left = check_expr(*binary.left, right.type);
      } else {
        left = check_expr(*binary.left);
        right = check_expr(*binary.right, left.type);
      }
      if (!same_type(left.type, right.type)) {
        error(binary.span,
              "operator '" + to_string(binary.op) +
                  "' requires operands of the same type, got " +
                  semantic_type_name(left.type) + " and " +
                  semantic_type_name(right.type));
      }
      if (!is_scalar_type(left.type)) {
        error(binary.span, "operator '" + to_string(binary.op) +
                              "' cannot be applied to " +
                              semantic_type_name(left.type));
      }
      return typed_expr_t{
          make_primitive(semantic_type_t::kind_t::boolean), false};
    }

    if (is_relational) {
      typed_expr_t left;
      typed_expr_t right;
      if (prefer_right) {
        right = check_expr(*binary.right);
        left = check_expr(*binary.left, right.type);
      } else {
        left = check_expr(*binary.left);
        right = check_expr(*binary.right, left.type);
      }
      require_integer(left, binary.left->span, "left operand of comparison");
      require_integer(right, binary.right->span,
                      "right operand of comparison");
      if (!same_type(left.type, right.type)) {
        error(binary.span,
              "comparison operands must have the same integer type, got " +
                  semantic_type_name(left.type) + " and " +
                  semantic_type_name(right.type));
      }
      return typed_expr_t{
          make_primitive(semantic_type_t::kind_t::boolean), false};
    }

    if (is_shift) {
      typed_expr_t left;
      typed_expr_t right;
      if (prefer_right) {
        right = check_expr(*binary.right);
        left = check_expr(*binary.left, right.type);
      } else {
        const sem_type_ptr left_expected =
            is_integer_type(expected) ? expected : nullptr;
        left = check_expr(*binary.left, left_expected);
        right = check_expr(*binary.right, left.type);
      }
      require_integer(left, binary.left->span, "left operand of shift");
      require_integer(right, binary.right->span, "right operand of shift");
      return typed_expr_t{left.type, false};
    }

    if (is_arithmetic || is_bitwise) {
      typed_expr_t left;
      typed_expr_t right;
      if (prefer_right) {
        right = check_expr(*binary.right);
        left = check_expr(*binary.left, right.type);
      } else {
        const sem_type_ptr left_expected =
            is_integer_type(expected) ? expected : nullptr;
        left = check_expr(*binary.left, left_expected);
        right = check_expr(*binary.right, left.type);
      }
      require_integer(left, binary.left->span,
                      "left operand of arithmetic operator");
      require_integer(right, binary.right->span,
                      "right operand of arithmetic operator");
      if (!same_type(left.type, right.type)) {
        error(binary.span,
              "operator '" + to_string(binary.op) +
                  "' requires operands of the same integer type, got " +
                  semantic_type_name(left.type) + " and " +
                  semantic_type_name(right.type));
      }
      return typed_expr_t{left.type, false};
    }

    error(binary.span, "unsupported binary operator");
  }

  typed_expr_t check_assignment(const assignment_expr_t &assignment) {
    const typed_expr_t target = check_expr(*assignment.target);
    if (!target.lvalue) {
      error(assignment.target->span,
            "left-hand side of assignment is not assignable");
    }

    if (assignment.op == assignment_operator_t::assign) {
      if (target.type->kind == semantic_type_t::kind_t::array) {
        error(assignment.target->span, "arrays cannot be assigned");
      }
      if (target.type->kind == semantic_type_t::kind_t::void_type) {
        error(assignment.target->span, "cannot assign to a void value");
      }

      const typed_expr_t value =
          check_expr(*assignment.value, target.type);
      if (!same_type(value.type, target.type)) {
        error(assignment.span,
              "cannot assign value of type " +
                  semantic_type_name(value.type) + " to target of type " +
                  semantic_type_name(target.type));
      }
      return typed_expr_t{target.type, false};
    }

    require_integer(target, assignment.target->span,
                    "target of compound assignment");
    const typed_expr_t value =
        check_expr(*assignment.value, target.type);
    require_integer(value, assignment.value->span,
                    "value of compound assignment");

    const bool is_shift =
        assignment.op == assignment_operator_t::shift_left_assign ||
        assignment.op == assignment_operator_t::shift_right_assign;
    if (!is_shift && !same_type(value.type, target.type)) {
      error(assignment.span,
            "compound assignment requires operands of the same integer type, got " +
                semantic_type_name(target.type) + " and " +
                semantic_type_name(value.type));
    }

    return typed_expr_t{target.type, false};
  }

  typed_expr_t check_call(const call_expr_t &call) {
    const auto *callee =
        dynamic_cast<const identifier_expr_t *>(call.callee.get());
    if (!callee) {
      error(call.callee->span,
            "only direct calls to named functions are supported");
    }

    if (lookup_variable(callee->name)) {
      error(call.callee->span,
            "called object '" + callee->name + "' is not a function");
    }

    const auto found = functions_.find(callee->name);
    if (found == functions_.end()) {
      error(call.callee->span,
            "unknown function '" + callee->name + "'");
    }

    const function_info_t &function = found->second.info;
    if (call.args.size() != function.parameter_types.size()) {
      const std::size_t expected_count = function.parameter_types.size();
      error(call.span,
            "function '" + function.name + "' expects " +
                std::to_string(expected_count) +
                (expected_count == 1 ? " argument" : " arguments") + ", got " +
                std::to_string(call.args.size()));
    }

    for (std::size_t index = 0; index < call.args.size(); ++index) {
      const typed_expr_t argument =
          check_expr(*call.args[index], function.parameter_types[index]);
      if (!same_type(argument.type, function.parameter_types[index])) {
        error(call.args[index]->span,
              "argument " + std::to_string(index + 1) + " of '" +
                  function.name + "' must have type " +
                  semantic_type_name(function.parameter_types[index]) +
                  ", got " + semantic_type_name(argument.type));
      }
    }

    return typed_expr_t{function.return_type, false};
  }

  typed_expr_t check_index(const index_expr_t &index) {
    const typed_expr_t base = check_expr(*index.base);
    sem_type_ptr element;
    if (base.type->kind == semantic_type_t::kind_t::array ||
        base.type->kind == semantic_type_t::kind_t::pointer) {
      element = base.type->element;
    } else {
      error(index.base->span, "cannot index value of type " +
                                  semantic_type_name(base.type));
    }

    const typed_expr_t subscript = check_expr(*index.index);
    require_integer(subscript, index.index->span, "array index");

    // Элемент указателя — lvalue даже у rvalue-указателя; элемент массива —
    // только если сам массив является lvalue.
    const bool lvalue = base.type->kind == semantic_type_t::kind_t::pointer ||
                        base.lvalue;
    return typed_expr_t{element, lvalue};
  }

  typed_expr_t check_array_literal(const array_literal_expr_t &array,
                                   const sem_type_ptr &expected) {
    if (expected && expected->kind == semantic_type_t::kind_t::array) {
      for (const expr_ptr &element : array.elements) {
        const typed_expr_t value = check_expr(*element, expected->element);
        if (!same_type(value.type, expected->element)) {
          error(element->span,
                "array element must have type " +
                    semantic_type_name(expected->element) + ", got " +
                    semantic_type_name(value.type));
        }
      }
      if (array.elements.size() != expected->array_size) {
        error(array.span,
              "array literal has " + std::to_string(array.elements.size()) +
                  " elements, expected " +
                  std::to_string(expected->array_size));
      }
      return typed_expr_t{expected, false};
    }

    if (array.elements.empty()) {
      error(array.span,
            "cannot infer the element type of an empty array literal");
    }

    // Если все элементы — целочисленные константы, тип по умолчанию i32.
    // Иначе берём первый неконстантный элемент как «якорь» и наделяем его
    // типом остальные элементы: [1, x] корректно для x: u64.
    std::size_t anchor = array.elements.size();
    for (std::size_t index = 0; index < array.elements.size(); ++index) {
      if (!is_integer_constant_expression(*array.elements[index])) {
        anchor = index;
        break;
      }
    }

    sem_type_ptr element_type;
    if (anchor == array.elements.size()) {
      element_type = check_expr(*array.elements.front()).type;
    } else {
      element_type = check_expr(*array.elements[anchor]).type;
      for (std::size_t index = 0; index < array.elements.size(); ++index) {
        if (index == anchor) {
          continue;
        }
        const typed_expr_t value =
            check_expr(*array.elements[index], element_type);
        if (!same_type(value.type, element_type)) {
          error(array.elements[index]->span,
                "array literal elements must have the same type, got " +
                    semantic_type_name(element_type) + " and " +
                    semantic_type_name(value.type));
        }
      }
      return typed_expr_t{make_array(element_type, array.elements.size()),
                          false};
    }

    for (std::size_t index = 1; index < array.elements.size(); ++index) {
      const typed_expr_t value =
          check_expr(*array.elements[index], element_type);
      if (!same_type(value.type, element_type)) {
        error(array.elements[index]->span,
              "array literal elements must have the same type, got " +
                  semantic_type_name(element_type) + " and " +
                  semantic_type_name(value.type));
      }
    }

    return typed_expr_t{
        make_array(element_type, array.elements.size()), false};
  }

  std::vector<scope_t> scopes_;
  std::unordered_map<std::string, function_symbol_t> functions_;
  const function_info_t *current_function_ = nullptr;
  std::size_t loop_depth_ = 0;
  semantic_result_t result_;
};

} // namespace

semantic_result_t analyze_program(const program_t &program) {
  return semantic_analyzer_t{}.analyze(program);
}

std::string format_semantic_result(const semantic_result_t &result) {
  std::ostringstream output;

  output << "Functions:\n";
  for (const function_info_t &function : result.functions) {
    output << "  " << (function.builtin ? "builtin " : "") << "fn "
           << function.name << "(";
    for (std::size_t index = 0; index < function.parameter_types.size();
         ++index) {
      if (index != 0) {
        output << ", ";
      }
      output << function.parameter_names[index] << ": "
             << semantic_type_name(function.parameter_types[index]);
    }
    output << ") -> " << semantic_type_name(function.return_type) << '\n';
  }

  output << "Variables:\n";
  for (const variable_info_t &variable : result.variables) {
    output << "  " << variable.function_name << " [scope "
           << variable.scope_depth << "] " << variable.name << ": "
           << semantic_type_name(variable.type) << " at "
           << variable.span.begin.line << ':' << variable.span.begin.column
           << '\n';
  }

  output << "Expression types:\n";
  for (const expression_info_t &expression : result.expressions) {
    output << "  " << expression.span.begin.line << ':'
           << expression.span.begin.column << " : "
           << semantic_type_name(expression.type) << '\n';
  }

  return output.str();
}

} // namespace frontend
