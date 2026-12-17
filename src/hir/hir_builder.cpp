#include "hir/hir_builder.hpp"

#include "frontend/diagnostic.hpp"

#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace hir {
namespace {

frontend::sem_type_ptr make_primitive(
    frontend::semantic_type_t::kind_t kind) {
  auto type = std::make_shared<frontend::semantic_type_t>();
  type->kind = kind;
  return type;
}

frontend::sem_type_ptr make_pointer(frontend::sem_type_ptr pointee) {
  auto type = std::make_shared<frontend::semantic_type_t>();
  type->kind = frontend::semantic_type_t::kind_t::pointer;
  type->element = std::move(pointee);
  return type;
}

bool is_array(const frontend::sem_type_ptr &type) {
  return type && type->kind == frontend::semantic_type_t::kind_t::array;
}

bool is_pointer(const frontend::sem_type_ptr &type) {
  return type && type->kind == frontend::semantic_type_t::kind_t::pointer;
}

bool is_void(const frontend::sem_type_ptr &type) {
  return type && type->kind == frontend::semantic_type_t::kind_t::void_type;
}

operation_kind_t binary_operation_kind(frontend::binary_operator_t op) {
  switch (op) {
  case frontend::binary_operator_t::add:
    return operation_kind_t::add;
  case frontend::binary_operator_t::subtract:
    return operation_kind_t::subtract;
  case frontend::binary_operator_t::multiply:
    return operation_kind_t::multiply;
  case frontend::binary_operator_t::divide:
    return operation_kind_t::divide;
  case frontend::binary_operator_t::remainder:
    return operation_kind_t::remainder;
  case frontend::binary_operator_t::bitwise_and:
    return operation_kind_t::bit_and;
  case frontend::binary_operator_t::bitwise_or:
    return operation_kind_t::bit_or;
  case frontend::binary_operator_t::bitwise_xor:
    return operation_kind_t::bit_xor;
  case frontend::binary_operator_t::shift_left:
    return operation_kind_t::shift_left;
  case frontend::binary_operator_t::shift_right:
    return operation_kind_t::shift_right;
  case frontend::binary_operator_t::equal:
    return operation_kind_t::equal;
  case frontend::binary_operator_t::not_equal:
    return operation_kind_t::not_equal;
  case frontend::binary_operator_t::less:
    return operation_kind_t::less;
  case frontend::binary_operator_t::less_equal:
    return operation_kind_t::less_equal;
  case frontend::binary_operator_t::greater:
    return operation_kind_t::greater;
  case frontend::binary_operator_t::greater_equal:
    return operation_kind_t::greater_equal;
  case frontend::binary_operator_t::logical_and:
    return operation_kind_t::logical_and;
  case frontend::binary_operator_t::logical_or:
    return operation_kind_t::logical_or;
  }
  throw std::logic_error("hir: unknown binary operator");
}

operation_kind_t assignment_operation_kind(
    frontend::assignment_operator_t op) {
  switch (op) {
  case frontend::assignment_operator_t::add_assign:
    return operation_kind_t::add;
  case frontend::assignment_operator_t::subtract_assign:
    return operation_kind_t::subtract;
  case frontend::assignment_operator_t::multiply_assign:
    return operation_kind_t::multiply;
  case frontend::assignment_operator_t::divide_assign:
    return operation_kind_t::divide;
  case frontend::assignment_operator_t::remainder_assign:
    return operation_kind_t::remainder;
  case frontend::assignment_operator_t::bitwise_and_assign:
    return operation_kind_t::bit_and;
  case frontend::assignment_operator_t::bitwise_or_assign:
    return operation_kind_t::bit_or;
  case frontend::assignment_operator_t::bitwise_xor_assign:
    return operation_kind_t::bit_xor;
  case frontend::assignment_operator_t::shift_left_assign:
    return operation_kind_t::shift_left;
  case frontend::assignment_operator_t::shift_right_assign:
    return operation_kind_t::shift_right;
  case frontend::assignment_operator_t::assign:
    break;
  }
  throw std::logic_error("hir: assignment is not a compound assignment");
}

} // namespace

class hir_builder_t {
public:
  explicit hir_builder_t(const frontend::semantic_result_t &semantic)
      : semantic_(semantic) {}

  translation_unit_t build(const frontend::program_t &program) {
    unit_ = translation_unit_t{};
    add_external_functions();
    for (const auto &function : program.functions) {
      build_function(*function);
    }
    return unit_;
  }

private:
  struct lvalue_t {
    bool is_object = false;
    object_id_t object = invalid_object_id;
    value_t address;
    frontend::sem_type_ptr type;
  };

  struct loop_t {
    label_id_t continue_label = invalid_label_id;
    label_id_t break_label = invalid_label_id;
  };

  [[noreturn]] void fail(frontend::source_span_t span,
                         std::string message) const {
    throw frontend::frontend_error_t(frontend::diagnostic_t{
        frontend::diagnostic_kind_t::hir, std::move(message), span});
  }

  const frontend::function_info_t &
  function_info(const std::string &name) const {
    for (const frontend::function_info_t &info : semantic_.functions) {
      if (info.name == name) {
        return info;
      }
    }
    throw std::logic_error("hir: missing semantic function info for " + name);
  }

  frontend::sem_type_ptr expression_type(const frontend::expr_t &expression) const {
    const auto found = semantic_.expression_types.find(&expression);
    if (found == semantic_.expression_types.end()) {
      throw std::logic_error("hir: expression has no semantic type");
    }
    return found->second;
  }

  frontend::sem_type_ptr declaration_type(
      const frontend::let_stmt_t &declaration) const {
    const auto found = semantic_.declaration_types.find(&declaration);
    if (found == semantic_.declaration_types.end()) {
      throw std::logic_error("hir: let declaration has no semantic type");
    }
    return found->second;
  }

  frontend::sem_type_ptr parameter_type(
      const frontend::parameter_t &parameter) const {
    const auto found = semantic_.parameter_types.find(&parameter);
    if (found == semantic_.parameter_types.end()) {
      throw std::logic_error("hir: parameter has no semantic type");
    }
    return found->second;
  }

  frontend::sem_type_ptr function_return_type(
      const frontend::function_decl_t &function) const {
    const auto found =
        semantic_.function_return_types.find(&function);
    if (found == semantic_.function_return_types.end()) {
      throw std::logic_error("hir: function has no semantic return type");
    }
    return found->second;
  }

  void add_external_functions() {
    for (const frontend::function_info_t &info : semantic_.functions) {
      if (!info.builtin) {
        continue;
      }
      function_t function;
      function.name = info.name;
      function.return_type = info.return_type;
      function.parameter_types = info.parameter_types;
      function.external = true;
      unit_.functions.push_back(std::move(function));
    }
  }

  void reset_function_state() {
    scopes_.clear();
    used_names_.clear();
    used_labels_.clear();
    loops_.clear();
    temp_counter_ = 0;
  }

  void build_function(const frontend::function_decl_t &declaration) {
    const frontend::function_info_t &info =
        function_info(declaration.name);

    function_t &function = unit_.functions.emplace_back();
    function.name = declaration.name;
    function.return_type = function_return_type(declaration);
    function.parameter_types = info.parameter_types;
    function.span = declaration.span;

    function_ = &function;
    reset_function_state();
    push_scope();

    for (std::size_t index = 0; index < declaration.parameters.size();
         ++index) {
      const frontend::parameter_t &parameter = declaration.parameters[index];
      const object_id_t id = function.add_object(
          unique_name(parameter.name), parameter_type(parameter),
          object_kind_t::parameter, parameter.span);
      function.parameters.push_back(id);
      declare(parameter.name, id);
    }

    const label_id_t entry = make_label("entry", declaration.span);
    emit_label(entry, declaration.span);
    gen_block(*declaration.body, false);

    if (!last_is_terminator()) {
      if (is_void(function.return_type)) {
        emit_return_void(declaration.span);
      } else {
        emit_unreachable(declaration.span);
      }
    }

    pop_scope();
    build_cfg(function);
    function_ = nullptr;
  }

  // ----------------------------- names ------------------------------------

  std::string unique_name(std::string base) {
    if (used_names_.insert(base).second) {
      return base;
    }
    for (std::size_t suffix = 1;; ++suffix) {
      std::string candidate = base + "." + std::to_string(suffix);
      if (used_names_.insert(candidate).second) {
        return candidate;
      }
    }
  }

  std::string unique_label(std::string base) {
    if (used_labels_.insert(base).second) {
      return base;
    }
    for (std::size_t suffix = 1;; ++suffix) {
      std::string candidate = base + "." + std::to_string(suffix);
      if (used_labels_.insert(candidate).second) {
        return candidate;
      }
    }
  }

  object_id_t make_temporary(frontend::sem_type_ptr type,
                             frontend::source_span_t span) {
    const std::string name =
        unique_name("t" + std::to_string(temp_counter_++));
    // Массив — это область памяти, а не скалярное значение. Для материализации
    // литералов массивов и результатов-массивов используем скрытый локальный
    // объект: его адрес можно брать и в него можно записывать элементы.
    const object_kind_t kind =
        is_array(type) ? object_kind_t::local : object_kind_t::temporary;
    return function_->add_object(std::move(name), std::move(type), kind, span);
  }

  label_id_t make_label(const std::string &base,
                        frontend::source_span_t span) {
    return function_->create_label(unique_label(base), span);
  }

  // ---------------------------- scopes ------------------------------------

  void push_scope() { scopes_.emplace_back(); }
  void pop_scope() { scopes_.pop_back(); }

  void declare(const std::string &name, object_id_t object) {
    scopes_.back()[name] = object;
  }

  object_id_t lookup(const std::string &name,
                     frontend::source_span_t span) const {
    for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
      const auto found = scope->find(name);
      if (found != scope->end()) {
        return found->second;
      }
    }
    fail(span, "HIR: use of unknown variable '" + name + "'");
  }

  // --------------------------- operations ---------------------------------

  operation_t &push(operation_kind_t kind, frontend::source_span_t span) {
    function_->operations.emplace_back();
    operation_t &operation = function_->operations.back();
    operation.kind = kind;
    operation.span = span;
    return operation;
  }

  bool last_is_terminator() const {
    return !function_->operations.empty() &&
           is_terminator(function_->operations.back().kind);
  }

  value_t emit_constant(const constant_t &constant,
                        frontend::source_span_t span) {
    const object_id_t result =
        make_temporary(constant.type, span);
    operation_t &operation = push(operation_kind_t::constant, span);
    operation.result = result;
    operation.constant = constant;
    return value_t::object_ref(result);
  }

  value_t emit_constant_integer(std::uint64_t value,
                                frontend::source_span_t span) {
    constant_t constant;
    constant.type = make_primitive(frontend::semantic_type_t::kind_t::i32);
    constant.value = value;
    return emit_constant(constant, span);
  }

  value_t emit_unary(operation_kind_t kind, const value_t &operand,
                     frontend::sem_type_ptr type,
                     frontend::source_span_t span) {
    const object_id_t result = make_temporary(type, span);
    operation_t &operation = push(kind, span);
    operation.result = result;
    operation.args[0] = operand;
    return value_t::object_ref(result);
  }

  value_t emit_binary(operation_kind_t kind, const value_t &left,
                      const value_t &right, frontend::sem_type_ptr type,
                      frontend::source_span_t span) {
    const object_id_t result = make_temporary(type, span);
    operation_t &operation = push(kind, span);
    operation.result = result;
    operation.args[0] = left;
    operation.args[1] = right;
    return value_t::object_ref(result);
  }

  value_t emit_address_of(object_id_t object,
                          frontend::source_span_t span) {
    const frontend::sem_type_ptr pointer =
        make_pointer(function_->object(object).type);
    const object_id_t result = make_temporary(pointer, span);
    operation_t &operation = push(operation_kind_t::address_of, span);
    operation.result = result;
    operation.args[0] = value_t::object_ref(object);
    return value_t::object_ref(result);
  }

  value_t emit_load(const value_t &pointer, frontend::sem_type_ptr type,
                    frontend::source_span_t span) {
    const object_id_t result = make_temporary(type, span);
    operation_t &operation = push(operation_kind_t::load, span);
    operation.result = result;
    operation.args[0] = pointer;
    return value_t::object_ref(result);
  }

  void emit_store(const value_t &pointer, const value_t &value,
                  frontend::source_span_t span) {
    operation_t &operation = push(operation_kind_t::store, span);
    operation.args[0] = pointer;
    operation.args[1] = value;
  }

  value_t emit_element_ptr(operation_kind_t kind, const value_t &base,
                           const value_t &index,
                           frontend::sem_type_ptr result_type,
                           frontend::source_span_t span) {
    const object_id_t result = make_temporary(result_type, span);
    operation_t &operation = push(kind, span);
    operation.result = result;
    operation.args[0] = base;
    operation.args[1] = index;
    return value_t::object_ref(result);
  }

  void emit_copy(object_id_t target, const value_t &value,
                 frontend::source_span_t span) {
    operation_t &operation = push(operation_kind_t::copy, span);
    operation.result = target;
    operation.args[0] = value;
  }

  std::optional<value_t> emit_call(const frontend::call_expr_t &call) {
    const auto *callee =
        dynamic_cast<const frontend::identifier_expr_t *>(call.callee.get());
    if (!callee) {
      fail(call.callee->span,
           "HIR: only direct calls to named functions are supported");
    }

    std::vector<value_t> arguments;
    arguments.reserve(call.args.size());
    for (const frontend::expr_ptr &argument : call.args) {
      arguments.push_back(gen_expr(*argument));
    }

    const frontend::sem_type_ptr result_type = expression_type(call);
    operation_t &operation = push(operation_kind_t::call, call.span);
    operation.call_name = callee->name;
    operation.variadic_args = std::move(arguments);

    if (is_void(result_type)) {
      return std::nullopt;
    }

    const object_id_t result = make_temporary(result_type, call.span);
    operation.result = result;
    return value_t::object_ref(result);
  }

  void emit_label(label_id_t label, frontend::source_span_t span) {
    operation_t &operation = push(operation_kind_t::label, span);
    operation.label = label;
  }

  void emit_jump(label_id_t target, frontend::source_span_t span) {
    operation_t &operation = push(operation_kind_t::jump, span);
    operation.target = target;
  }

  void emit_jump_if_needed(label_id_t target,
                           frontend::source_span_t span) {
    if (!last_is_terminator()) {
      emit_jump(target, span);
    }
  }

  void emit_branch(const value_t &condition, label_id_t true_target,
                   label_id_t false_target, frontend::source_span_t span) {
    operation_t &operation = push(operation_kind_t::branch, span);
    operation.args[0] = condition;
    operation.true_target = true_target;
    operation.false_target = false_target;
  }

  void emit_return_void(frontend::source_span_t span) {
    push(operation_kind_t::return_void, span);
  }

  void emit_return_value(const value_t &value,
                         frontend::source_span_t span) {
    operation_t &operation = push(operation_kind_t::return_value, span);
    operation.args[0] = value;
  }

  void emit_unreachable(frontend::source_span_t span) {
    push(operation_kind_t::unreachable, span);
  }

  // --------------------------- statements ---------------------------------

  void gen_block(const frontend::block_stmt_t &block, bool create_scope) {
    if (create_scope) {
      push_scope();
    }
    for (const frontend::stmt_ptr &statement : block.statements) {
      gen_statement(*statement);
    }
    if (create_scope) {
      pop_scope();
    }
  }

  void gen_statement(const frontend::stmt_t &statement) {
    if (const auto *block =
            dynamic_cast<const frontend::block_stmt_t *>(&statement)) {
      gen_block(*block, true);
      return;
    }

    if (const auto *declaration =
            dynamic_cast<const frontend::let_stmt_t *>(&statement)) {
      gen_let(*declaration);
      return;
    }

    if (const auto *expression =
            dynamic_cast<const frontend::expr_stmt_t *>(&statement)) {
      gen_expr_statement(*expression->expression);
      return;
    }

    if (const auto *if_statement =
            dynamic_cast<const frontend::if_stmt_t *>(&statement)) {
      gen_if(*if_statement);
      return;
    }

    if (const auto *while_statement =
            dynamic_cast<const frontend::while_stmt_t *>(&statement)) {
      gen_while(*while_statement);
      return;
    }

    if (const auto *return_statement =
            dynamic_cast<const frontend::return_stmt_t *>(&statement)) {
      if (return_statement->value) {
        const value_t value = gen_expr(*return_statement->value);
        emit_return_value(value, return_statement->span);
      } else {
        emit_return_void(return_statement->span);
      }
      return;
    }

    if (dynamic_cast<const frontend::break_stmt_t *>(&statement)) {
      if (loops_.empty()) {
        fail(statement.span, "HIR: break outside of a loop");
      }
      emit_jump(loops_.back().break_label, statement.span);
      return;
    }

    if (dynamic_cast<const frontend::continue_stmt_t *>(&statement)) {
      if (loops_.empty()) {
        fail(statement.span, "HIR: continue outside of a loop");
      }
      emit_jump(loops_.back().continue_label, statement.span);
      return;
    }

    fail(statement.span, "HIR: unsupported statement");
  }

  void gen_let(const frontend::let_stmt_t &declaration) {
    const frontend::sem_type_ptr type = declaration_type(declaration);

    if (declaration.initializer) {
      if (is_array(type)) {
        if (const auto *literal =
                dynamic_cast<const frontend::array_literal_expr_t *>(
                    declaration.initializer.get())) {
          std::vector<value_t> values = gen_array_values(*literal);
          const object_id_t object = declare_local(declaration);
          initialize_array(object, type, values, declaration.span);
          return;
        }
      }

      const value_t value = gen_expr(*declaration.initializer);
      const object_id_t object = declare_local(declaration);
      emit_copy(object, value, declaration.span);
      return;
    }

    (void)declare_local(declaration);
  }

  object_id_t declare_local(const frontend::let_stmt_t &declaration) {
    const frontend::sem_type_ptr type = declaration_type(declaration);
    const object_id_t object = function_->add_object(
        unique_name(declaration.name), type, object_kind_t::local,
        declaration.span);
    declare(declaration.name, object);
    return object;
  }

  void gen_if(const frontend::if_stmt_t &statement) {
    const label_id_t end = make_label("if_end", statement.span);
    const label_id_t then_label = make_label("if_then", statement.span);
    const bool has_alternative =
        !statement.elif_branches.empty() || statement.else_branch != nullptr;
    const label_id_t else_label =
        has_alternative ? make_label("if_else", statement.span) : end;

    const value_t condition = gen_expr(*statement.condition);
    emit_branch(condition, then_label, else_label, statement.condition->span);

    emit_label(then_label, statement.then_branch->span);
    gen_block(*statement.then_branch, true);
    emit_jump_if_needed(end, statement.then_branch->span);

    label_id_t current_else = else_label;
    for (std::size_t index = 0; index < statement.elif_branches.size();
         ++index) {
      const frontend::elif_branch_t &branch = statement.elif_branches[index];
      emit_label(current_else, branch.span);

      const bool has_next =
          index + 1 < statement.elif_branches.size() ||
          statement.else_branch != nullptr;
      const label_id_t next_else =
          has_next ? make_label("elif_else", branch.span) : end;
      const label_id_t branch_then = make_label("elif_then", branch.span);

      const value_t branch_condition = gen_expr(*branch.condition);
      emit_branch(branch_condition, branch_then, next_else,
                  branch.condition->span);

      emit_label(branch_then, branch.body->span);
      gen_block(*branch.body, true);
      emit_jump_if_needed(end, branch.body->span);
      current_else = next_else;
    }

    if (statement.else_branch) {
      emit_label(current_else, statement.else_branch->span);
      gen_block(*statement.else_branch, true);
      emit_jump_if_needed(end, statement.else_branch->span);
    }

    emit_label(end, statement.span);
  }

  void gen_while(const frontend::while_stmt_t &statement) {
    const label_id_t condition_label =
        make_label("while_cond", statement.span);
    const label_id_t body_label = make_label("while_body", statement.span);
    const label_id_t end_label = make_label("while_end", statement.span);

    emit_jump(condition_label, statement.span);
    emit_label(condition_label, statement.condition->span);
    const value_t condition = gen_expr(*statement.condition);
    emit_branch(condition, body_label, end_label,
                statement.condition->span);

    emit_label(body_label, statement.body->span);
    loops_.push_back(loop_t{condition_label, end_label});
    gen_block(*statement.body, true);
    loops_.pop_back();
    emit_jump_if_needed(condition_label, statement.body->span);

    emit_label(end_label, statement.span);
  }

  void gen_expr_statement(const frontend::expr_t &expression) {
    if (const auto *call =
            dynamic_cast<const frontend::call_expr_t *>(&expression)) {
      (void)emit_call(*call);
      return;
    }

    if (is_void(expression_type(expression))) {
      fail(expression.span,
           "HIR: void expression is only supported as a call statement");
    }
    (void)gen_expr(expression);
  }

  // --------------------------- expressions --------------------------------

  std::vector<value_t>
  gen_array_values(const frontend::array_literal_expr_t &literal) {
    std::vector<value_t> values;
    values.reserve(literal.elements.size());
    for (const frontend::expr_ptr &element : literal.elements) {
      values.push_back(gen_expr(*element));
    }
    return values;
  }

  void initialize_array(object_id_t object, frontend::sem_type_ptr type,
                        const std::vector<value_t> &values,
                        frontend::source_span_t span) {
    if (!is_array(type)) {
      fail(span, "HIR: array initializer used for non-array type");
    }
    if (values.size() != type->array_size) {
      fail(span, "HIR: array initializer size does not match array type");
    }

    const frontend::sem_type_ptr element_pointer =
        make_pointer(type->element);
    for (std::size_t index = 0; index < values.size(); ++index) {
      const value_t address = emit_address_of(object, span);
      const value_t subscript =
          emit_constant_integer(static_cast<std::uint64_t>(index), span);
      const value_t element_address = emit_element_ptr(
          operation_kind_t::array_element_ptr, address, subscript,
          element_pointer, span);
      emit_store(element_address, values[index], span);
    }
  }

  value_t gen_array_literal(const frontend::array_literal_expr_t &literal) {
    std::vector<value_t> values = gen_array_values(literal);
    const frontend::sem_type_ptr type = expression_type(literal);
    const object_id_t object = make_temporary(type, literal.span);
    initialize_array(object, type, values, literal.span);
    return value_t::object_ref(object);
  }

  value_t gen_expr(const frontend::expr_t &expression) {
    if (const auto *integer =
            dynamic_cast<const frontend::integer_literal_expr_t *>(
                &expression)) {
      constant_t constant;
      constant.type = expression_type(expression);
      constant.value = integer->value;
      return emit_constant(constant, expression.span);
    }

    if (const auto *character =
            dynamic_cast<const frontend::char_literal_expr_t *>(&expression)) {
      constant_t constant;
      constant.type = expression_type(expression);
      constant.value = character->value;
      return emit_constant(constant, expression.span);
    }

    if (const auto *boolean =
            dynamic_cast<const frontend::bool_literal_expr_t *>(&expression)) {
      constant_t constant;
      constant.type = expression_type(expression);
      constant.value = boolean->value;
      return emit_constant(constant, expression.span);
    }

    if (const auto *string =
            dynamic_cast<const frontend::string_literal_expr_t *>(&expression)) {
      constant_t constant;
      constant.type = expression_type(expression);
      constant.value = string->value;
      return emit_constant(constant, expression.span);
    }

    if (const auto *identifier =
            dynamic_cast<const frontend::identifier_expr_t *>(&expression)) {
      return value_t::object_ref(lookup(identifier->name, expression.span));
    }

    if (const auto *unary =
            dynamic_cast<const frontend::unary_expr_t *>(&expression)) {
      return gen_unary(*unary);
    }

    if (const auto *binary =
            dynamic_cast<const frontend::binary_expr_t *>(&expression)) {
      return gen_binary(*binary);
    }

    if (const auto *assignment =
            dynamic_cast<const frontend::assignment_expr_t *>(&expression)) {
      return gen_assignment(*assignment);
    }

    if (const auto *call =
            dynamic_cast<const frontend::call_expr_t *>(&expression)) {
      const std::optional<value_t> result = emit_call(*call);
      if (!result) {
        fail(expression.span,
             "HIR: void call used as a value");
      }
      return *result;
    }

    if (const auto *index =
            dynamic_cast<const frontend::index_expr_t *>(&expression)) {
      const lvalue_t value = gen_lvalue(*index);
      return read_lvalue(value, expression.span);
    }

    if (const auto *array =
            dynamic_cast<const frontend::array_literal_expr_t *>(&expression)) {
      return gen_array_literal(*array);
    }

    if (const auto *group =
            dynamic_cast<const frontend::group_expr_t *>(&expression)) {
      return gen_expr(*group->inner);
    }

    fail(expression.span, "HIR: unsupported expression");
  }

  value_t gen_unary(const frontend::unary_expr_t &unary) {
    if (unary.op == frontend::unary_operator_t::address_of) {
      const lvalue_t value = gen_lvalue(*unary.operand);
      return address_of_lvalue(value, unary.span);
    }

    if (unary.op == frontend::unary_operator_t::dereference) {
      const value_t pointer = gen_expr(*unary.operand);
      return emit_load(pointer, expression_type(unary), unary.span);
    }

    const value_t operand = gen_expr(*unary.operand);
    switch (unary.op) {
    case frontend::unary_operator_t::plus:
      return operand;
    case frontend::unary_operator_t::minus:
      return emit_unary(operation_kind_t::negate, operand,
                        expression_type(unary), unary.span);
    case frontend::unary_operator_t::bitwise_not:
      return emit_unary(operation_kind_t::bit_not, operand,
                        expression_type(unary), unary.span);
    case frontend::unary_operator_t::logical_not:
      return emit_unary(operation_kind_t::logical_not, operand,
                        expression_type(unary), unary.span);
    default:
      break;
    }
    fail(unary.span, "HIR: unsupported unary operator");
  }

  value_t gen_binary(const frontend::binary_expr_t &binary) {
    const value_t left = gen_expr(*binary.left);
    const value_t right = gen_expr(*binary.right);
    return emit_binary(binary_operation_kind(binary.op), left, right,
                       expression_type(binary), binary.span);
  }

  value_t gen_assignment(const frontend::assignment_expr_t &assignment) {
    const lvalue_t target = gen_lvalue(*assignment.target);

    if (assignment.op == frontend::assignment_operator_t::assign) {
      const value_t value = gen_expr(*assignment.value);
      write_lvalue(target, value, assignment.span);
      return value;
    }

    const value_t current = read_lvalue(target, assignment.target->span);
    const value_t value = gen_expr(*assignment.value);
    const value_t result =
        emit_binary(assignment_operation_kind(assignment.op), current, value,
                    expression_type(assignment), assignment.span);
    write_lvalue(target, result, assignment.span);
    return result;
  }

  lvalue_t gen_lvalue(const frontend::expr_t &expression) {
    if (const auto *identifier =
            dynamic_cast<const frontend::identifier_expr_t *>(&expression)) {
      lvalue_t value;
      value.is_object = true;
      value.object = lookup(identifier->name, expression.span);
      value.type = expression_type(expression);
      return value;
    }

    if (const auto *group =
            dynamic_cast<const frontend::group_expr_t *>(&expression)) {
      return gen_lvalue(*group->inner);
    }

    if (const auto *unary =
            dynamic_cast<const frontend::unary_expr_t *>(&expression)) {
      if (unary->op != frontend::unary_operator_t::dereference) {
        fail(expression.span, "HIR: expression is not an lvalue");
      }
      lvalue_t value;
      value.is_object = false;
      value.address = gen_expr(*unary->operand);
      value.type = expression_type(expression);
      return value;
    }

    if (const auto *index =
            dynamic_cast<const frontend::index_expr_t *>(&expression)) {
      const frontend::sem_type_ptr base_type =
          expression_type(*index->base);

      if (is_array(base_type)) {
        const lvalue_t base = gen_lvalue(*index->base);
        const value_t base_address =
            address_of_lvalue(base, index->base->span);
        const value_t subscript = gen_expr(*index->index);
        const frontend::sem_type_ptr result_type =
            make_pointer(expression_type(expression));
        const value_t address =
            emit_element_ptr(operation_kind_t::array_element_ptr,
                             base_address, subscript, result_type,
                             expression.span);
        lvalue_t value;
        value.is_object = false;
        value.address = address;
        value.type = expression_type(expression);
        return value;
      }

      if (is_pointer(base_type)) {
        const value_t base = gen_expr(*index->base);
        const value_t subscript = gen_expr(*index->index);
        const frontend::sem_type_ptr result_type =
            make_pointer(expression_type(expression));
        const value_t address =
            emit_element_ptr(operation_kind_t::element_ptr, base, subscript,
                             result_type, expression.span);
        lvalue_t value;
        value.is_object = false;
        value.address = address;
        value.type = expression_type(expression);
        return value;
      }

      fail(index->base->span,
           "HIR: cannot index a value of type " +
               frontend::semantic_type_name(base_type));
    }

    if (const auto *array =
            dynamic_cast<const frontend::array_literal_expr_t *>(&expression)) {
      // Литерал массива не является lvalue в языке, но для удобства
      // индексирования материализуем его в автоматический объект.
      const value_t materialized = gen_array_literal(*array);
      lvalue_t value;
      value.is_object = true;
      value.object = materialized.object;
      value.type = expression_type(expression);
      return value;
    }

    fail(expression.span, "HIR: expression is not an lvalue");
  }

  value_t address_of_lvalue(const lvalue_t &value,
                            frontend::source_span_t span) {
    if (value.is_object) {
      return emit_address_of(value.object, span);
    }
    return value.address;
  }

  value_t read_lvalue(const lvalue_t &value,
                      frontend::source_span_t span) {
    if (value.is_object) {
      return value_t::object_ref(value.object);
    }
    return emit_load(value.address, value.type, span);
  }

  void write_lvalue(const lvalue_t &value, const value_t &source,
                    frontend::source_span_t span) {
    if (value.is_object) {
      emit_copy(value.object, source, span);
      return;
    }
    emit_store(value.address, source, span);
  }

  // ----------------------------- state ------------------------------------

  const frontend::semantic_result_t &semantic_;
  translation_unit_t unit_;
  function_t *function_ = nullptr;
  std::vector<std::unordered_map<std::string, object_id_t>> scopes_;
  std::vector<loop_t> loops_;
  std::unordered_set<std::string> used_names_;
  std::unordered_set<std::string> used_labels_;
  std::size_t temp_counter_ = 0;
};

translation_unit_t build_translation_unit(
    const frontend::program_t &program,
    const frontend::semantic_result_t &semantic) {
  return hir_builder_t{semantic}.build(program);
}

} // namespace hir
