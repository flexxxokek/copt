#include "hir/hir.hpp"

#include "frontend/diagnostic.hpp"

#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace hir {
namespace {

[[noreturn]] void error(frontend::source_span_t span, std::string message) {
  throw frontend::frontend_error_t(frontend::diagnostic_t{
      frontend::diagnostic_kind_t::hir, std::move(message), span});
}

const frontend::sem_type_ptr &require_type(const frontend::sem_type_ptr &type,
                                           frontend::source_span_t span,
                                           std::string_view what) {
  if (!type) {
    error(span, std::string(what) + " has no type");
  }
  return type;
}

bool is_pointer(const frontend::sem_type_ptr &type) {
  return type && type->kind == frontend::semantic_type_t::kind_t::pointer;
}

bool is_array(const frontend::sem_type_ptr &type) {
  return type && type->kind == frontend::semantic_type_t::kind_t::array;
}

bool is_bool(const frontend::sem_type_ptr &type) {
  return type && type->kind == frontend::semantic_type_t::kind_t::boolean;
}

bool is_void(const frontend::sem_type_ptr &type) {
  return type && type->kind == frontend::semantic_type_t::kind_t::void_type;
}

frontend::sem_type_ptr make_bool_type() {
  auto type = std::make_shared<frontend::semantic_type_t>();
  type->kind = frontend::semantic_type_t::kind_t::boolean;
  return type;
}

void require_same(const frontend::sem_type_ptr &left,
                  const frontend::sem_type_ptr &right,
                  frontend::source_span_t span, std::string_view what) {
  if (!frontend::same_type(left, right)) {
    error(span, std::string(what) + ": expected " +
                    frontend::semantic_type_name(left) + ", got " +
                    frontend::semantic_type_name(right));
  }
}

const object_t &require_object(const function_t &function, object_id_t id,
                               frontend::source_span_t span) {
  if (id >= function.objects.size()) {
    error(span, "object id " + std::to_string(id) + " is out of range");
  }
  return function.object(id);
}

const label_t &require_label(const function_t &function, label_id_t id,
                             frontend::source_span_t span) {
  if (id >= function.labels.size()) {
    error(span, "label id " + std::to_string(id) + " is out of range");
  }
  return function.label(id);
}

void validate_constant(const constant_t &constant,
                       frontend::source_span_t span) {
  const auto &type = require_type(constant.type, span, "constant");
  switch (type->kind) {
  case frontend::semantic_type_t::kind_t::i8:
  case frontend::semantic_type_t::kind_t::i16:
  case frontend::semantic_type_t::kind_t::i32:
  case frontend::semantic_type_t::kind_t::i64:
  case frontend::semantic_type_t::kind_t::u8:
  case frontend::semantic_type_t::kind_t::u16:
  case frontend::semantic_type_t::kind_t::u32:
  case frontend::semantic_type_t::kind_t::u64:
    if (!std::holds_alternative<std::uint64_t>(constant.value)) {
      error(span, "integer constant has a non-integer payload");
    }
    break;
  case frontend::semantic_type_t::kind_t::boolean:
    if (!std::holds_alternative<bool>(constant.value)) {
      error(span, "bool constant has a non-bool payload");
    }
    break;
  case frontend::semantic_type_t::kind_t::character:
    if (!std::holds_alternative<char>(constant.value)) {
      error(span, "char constant has a non-char payload");
    }
    break;
  case frontend::semantic_type_t::kind_t::pointer:
    if (!std::holds_alternative<std::string>(constant.value)) {
      error(span, "pointer constant is only supported for string literals");
    }
    break;
  default:
    error(span, "constant has unsupported type " +
                    frontend::semantic_type_name(type));
  }
}

class validator_t {
public:
  explicit validator_t(const translation_unit_t &unit) : unit_(unit) {}

  void validate() {
    std::unordered_set<std::string> function_names;
    for (const function_t &function : unit_.functions) {
      if (!function_names.insert(function.name).second) {
        error(function.span,
              "duplicate function '" + function.name + "' in HIR");
      }
      validate_function(function);
    }

    for (const object_t &global : unit_.global_objects) {
      require_type(global.type, global.span, "global object");
      if (global.kind != object_kind_t::global) {
        error(global.span, "global object has wrong kind");
      }
    }
  }

private:
  const object_t &checked_object(const function_t &function, object_id_t id,
                                 frontend::source_span_t span) const {
    return require_object(function, id, span);
  }

  frontend::sem_type_ptr check_value(const function_t &function,
                                     const value_t &value,
                                     frontend::source_span_t span,
                                     const std::unordered_set<object_id_t>
                                         &defined_temporaries,
                                     const frontend::sem_type_ptr &expected =
                                         nullptr) const {
    frontend::sem_type_ptr result;
    if (value.kind == value_t::kind_t::constant) {
      validate_constant(value.constant, span);
      result = value.constant.type;
    } else {
      const object_t &object =
          checked_object(function, value.object, span);
      require_type(object.type, span, "operand object");
      if (object.kind == object_kind_t::temporary &&
          defined_temporaries.count(value.object) == 0) {
        error(span, "temporary object '" + object.name +
                        "' is used before its definition");
      }
      result = object.type;
    }

    if (expected && !frontend::same_type(result, expected)) {
      error(span, "operand has type " + frontend::semantic_type_name(result) +
                      ", expected " + frontend::semantic_type_name(expected));
    }
    return result;
  }

  const value_t &required_arg(const operation_t &operation, std::size_t index,
                              frontend::source_span_t span) const {
    if (index >= operation.args.size() || !operation.args[index]) {
      error(span, "operation '" + std::string(operation_kind_name(operation.kind)) +
                      "' is missing argument " + std::to_string(index + 1));
    }
    return *operation.args[index];
  }

  void require_no_result(const operation_t &operation,
                         frontend::source_span_t span) const {
    if (operation.result) {
      error(span, "operation '" + std::string(operation_kind_name(operation.kind)) +
                      "' must not have a result");
    }
  }

  void define_result(const function_t &function, const operation_t &operation,
                     frontend::source_span_t span,
                     std::unordered_set<object_id_t> &defined_temporaries,
                     const frontend::sem_type_ptr &expected_type) const {
    if (!operation.result) {
      error(span, "operation '" + std::string(operation_kind_name(operation.kind)) +
                      "' requires a result");
    }
    const object_t &object =
        checked_object(function, *operation.result, span);
    require_type(object.type, span, "result object");
    if (expected_type) {
      require_same(expected_type, object.type, span,
                   "result type does not match operation");
    }
    if (object.kind == object_kind_t::temporary) {
      if (!defined_temporaries.insert(*operation.result).second) {
        error(span, "temporary object '" + object.name +
                        "' is defined more than once");
      }
    }
  }

  void validate_function(const function_t &function) const {
    require_type(function.return_type, function.span,
                 "function return type");

    if (function.external) {
      for (const frontend::sem_type_ptr &parameter : function.parameter_types) {
        require_type(parameter, function.span, "external parameter");
      }
      return;
    }

    if (function.parameters.size() != function.parameter_types.size()) {
      error(function.span,
            "parameter object list and parameter type list have different sizes");
    }

    std::unordered_set<std::string> object_names;
    for (std::size_t index = 0; index < function.objects.size(); ++index) {
      const object_t &object = function.objects[index];
      if (object.id != index) {
        error(object.span, "object ids must be contiguous");
      }
      require_type(object.type, object.span, "object");
      if (!object_names.insert(object.name).second) {
        error(object.span, "duplicate object name '" + object.name + "'");
      }
    }

    std::unordered_set<label_id_t> label_ids;
    std::unordered_set<std::string> label_names;
    for (std::size_t index = 0; index < function.labels.size(); ++index) {
      const label_t &label = function.labels[index];
      if (label.id != index) {
        error(label.span, "label ids must be contiguous");
      }
      if (!label_ids.insert(label.id).second) {
        error(label.span, "duplicate label id");
      }
      if (!label_names.insert(label.name).second) {
        error(label.span, "duplicate label name '" + label.name + "'");
      }
    }

    for (std::size_t index = 0; index < function.parameters.size(); ++index) {
      const object_t &parameter =
          checked_object(function, function.parameters[index], function.span);
      if (parameter.kind != object_kind_t::parameter) {
        error(parameter.span, "function parameter object has wrong kind");
      }
      require_same(function.parameter_types[index], parameter.type,
                   parameter.span, "parameter type mismatch");
    }

    std::unordered_set<object_id_t> defined_temporaries;
    for (std::size_t index = 0; index < function.operations.size(); ++index) {
      validate_operation(function, function.operations[index],
                         defined_temporaries);
    }

    validate_cfg(function);
  }

  void validate_operation(const function_t &function,
                          const operation_t &operation,
                          std::unordered_set<object_id_t> &defined_temporaries)
      const {
    const frontend::source_span_t span = operation.span;

    const auto result_type = [&]() -> frontend::sem_type_ptr {
      if (!operation.result) {
        error(span, "operation '" +
                        std::string(operation_kind_name(operation.kind)) +
                        "' requires a result");
      }
      return checked_object(function, *operation.result, span).type;
    };

    const auto arg_type = [&](std::size_t index) {
      return check_value(function, required_arg(operation, index, span), span,
                         defined_temporaries);
    };

    const auto define = [&](const frontend::sem_type_ptr &expected) {
      define_result(function, operation, span, defined_temporaries, expected);
    };

    switch (operation.kind) {
    case operation_kind_t::constant: {
      validate_constant(operation.constant, span);
      define(operation.constant.type);
      break;
    }

    case operation_kind_t::copy: {
      const auto type = arg_type(0);
      define(type);
      break;
    }

    case operation_kind_t::negate:
    case operation_kind_t::bit_not: {
      const auto type = arg_type(0);
      if (!frontend::is_integer_type(type)) {
        error(span, "unary arithmetic requires an integer operand, got " +
                        frontend::semantic_type_name(type));
      }
      define(type);
      break;
    }

    case operation_kind_t::logical_not: {
      const auto type = arg_type(0);
      if (!is_bool(type)) {
        error(span, "logical_not requires bool, got " +
                        frontend::semantic_type_name(type));
      }
      define(make_bool_type());
      break;
    }

    case operation_kind_t::add:
    case operation_kind_t::subtract:
    case operation_kind_t::multiply:
    case operation_kind_t::divide:
    case operation_kind_t::remainder:
    case operation_kind_t::bit_and:
    case operation_kind_t::bit_or:
    case operation_kind_t::bit_xor:
    case operation_kind_t::shift_left:
    case operation_kind_t::shift_right: {
      const auto left = arg_type(0);
      const auto right = arg_type(1);
      if (!frontend::is_integer_type(left) ||
          !frontend::is_integer_type(right)) {
        error(span, "arithmetic/bitwise operation requires integer operands");
      }
      if (operation.kind != operation_kind_t::shift_left &&
          operation.kind != operation_kind_t::shift_right) {
        require_same(left, right, span,
                     "arithmetic operands must have the same type");
      }
      define(left);
      break;
    }

    case operation_kind_t::equal:
    case operation_kind_t::not_equal: {
      const auto left = arg_type(0);
      const auto right = arg_type(1);
      require_same(left, right, span, "equality operands must have the same type");
      if (!frontend::is_scalar_type(left)) {
        error(span, "equality requires scalar operands, got " +
                        frontend::semantic_type_name(left));
      }
      define(make_bool_type());
      break;
    }

    case operation_kind_t::less:
    case operation_kind_t::less_equal:
    case operation_kind_t::greater:
    case operation_kind_t::greater_equal: {
      const auto left = arg_type(0);
      const auto right = arg_type(1);
      if (!frontend::is_integer_type(left) ||
          !frontend::is_integer_type(right)) {
        error(span, "comparison requires integer operands");
      }
      require_same(left, right, span,
                   "comparison operands must have the same type");
      define(make_bool_type());
      break;
    }

    case operation_kind_t::logical_and:
    case operation_kind_t::logical_or: {
      const auto left = arg_type(0);
      const auto right = arg_type(1);
      if (!is_bool(left) || !is_bool(right)) {
        error(span, "logical operation requires bool operands");
      }
      define(make_bool_type());
      break;
    }

    case operation_kind_t::address_of: {
      const value_t &argument = required_arg(operation, 0, span);
      if (argument.kind != value_t::kind_t::object) {
        error(span, "address_of requires an object operand");
      }
      const object_t &object =
          checked_object(function, argument.object, span);
      auto pointer = std::make_shared<frontend::semantic_type_t>();
      pointer->kind = frontend::semantic_type_t::kind_t::pointer;
      pointer->element = object.type;
      define(pointer);
      break;
    }

    case operation_kind_t::load: {
      const auto pointer = arg_type(0);
      if (!is_pointer(pointer)) {
        error(span, "load requires a pointer operand");
      }
      define(pointer->element);
      break;
    }

    case operation_kind_t::store: {
      require_no_result(operation, span);
      const auto pointer = arg_type(0);
      if (!is_pointer(pointer)) {
        error(span, "store requires a pointer as its first argument");
      }
      const auto value = arg_type(1);
      require_same(pointer->element, value, span,
                   "store value type must match pointee type");
      break;
    }

    case operation_kind_t::element_ptr: {
      const auto pointer = arg_type(0);
      const auto index = arg_type(1);
      if (!is_pointer(pointer)) {
        error(span, "element_ptr requires a pointer base");
      }
      if (!frontend::is_integer_type(index)) {
        error(span, "element_ptr index must be an integer");
      }
      define(pointer);
      break;
    }

    case operation_kind_t::array_element_ptr: {
      const auto base = arg_type(0);
      const auto index = arg_type(1);
      if (!frontend::is_integer_type(index)) {
        error(span, "array_element_ptr index must be an integer");
      }

      frontend::sem_type_ptr element;
      if (is_array(base)) {
        element = base->element;
      } else if (is_pointer(base) && is_array(base->element)) {
        element = base->element->element;
      } else {
        error(span, "array_element_ptr requires an array or pointer-to-array base");
      }

      auto pointer = std::make_shared<frontend::semantic_type_t>();
      pointer->kind = frontend::semantic_type_t::kind_t::pointer;
      pointer->element = element;
      define(pointer);
      break;
    }

    case operation_kind_t::cast: {
      const auto source = arg_type(0);
      if (is_void(source)) {
        error(span, "cast from void is not allowed");
      }
      const auto target = result_type();
      if (is_void(target)) {
        error(span, "cast to void is not allowed");
      }
      // Приведение разрешено между скалярами и указателями; конкретные
      // ограничения появятся на этапе кодогенерации.
      if (!frontend::is_scalar_type(source) &&
          !is_array(source) && !is_void(source)) {
        error(span, "unsupported cast source type " +
                        frontend::semantic_type_name(source));
      }
      define(nullptr);
      break;
    }

    case operation_kind_t::call: {
      const function_t *callee = unit_.find_function(operation.call_name);
      if (!callee) {
        error(span, "call to unknown function '" + operation.call_name + "'");
      }
      if (operation.variadic_args.size() !=
          callee->parameter_types.size()) {
        error(span, "call to '" + callee->name + "' expects " +
                        std::to_string(callee->parameter_types.size()) +
                        " arguments, got " +
                        std::to_string(operation.variadic_args.size()));
      }
      for (std::size_t index = 0; index < operation.variadic_args.size();
           ++index) {
        check_value(function, operation.variadic_args[index], span,
                    defined_temporaries, callee->parameter_types[index]);
      }

      if (is_void(callee->return_type)) {
        if (operation.result) {
          error(span, "void function '" + callee->name +
                          "' cannot have a result");
        }
      } else if (operation.result) {
        const object_t &result =
            checked_object(function, *operation.result, span);
        require_same(callee->return_type, result.type, span,
                     "call result type mismatch");
        if (result.kind == object_kind_t::temporary) {
          if (!defined_temporaries.insert(*operation.result).second) {
            error(span, "temporary object '" + result.name +
                            "' is defined more than once");
          }
        }
      }
      break;
    }

    case operation_kind_t::label: {
      require_no_result(operation, span);
      require_label(function, operation.label, span);
      break;
    }

    case operation_kind_t::jump: {
      require_no_result(operation, span);
      require_label(function, operation.target, span);
      break;
    }

    case operation_kind_t::branch: {
      require_no_result(operation, span);
      const auto condition = arg_type(0);
      if (!is_bool(condition)) {
        error(span, "branch condition must be bool, got " +
                        frontend::semantic_type_name(condition));
      }
      require_label(function, operation.true_target, span);
      require_label(function, operation.false_target, span);
      break;
    }

    case operation_kind_t::return_value: {
      require_no_result(operation, span);
      if (is_void(function.return_type)) {
        error(span, "void function cannot return a value");
      }
      const auto value = arg_type(0);
      require_same(function.return_type, value, span,
                   "return value type mismatch");
      break;
    }

    case operation_kind_t::return_void: {
      require_no_result(operation, span);
      if (!is_void(function.return_type)) {
        error(span, "non-void function cannot use return_void");
      }
      break;
    }

    case operation_kind_t::unreachable:
      require_no_result(operation, span);
      break;
    }
  }

  void validate_cfg(const function_t &function) const {
    const cfg_t &cfg = function.cfg;
    if (cfg.blocks.empty()) {
      error(function.span, "function has no CFG");
    }

    std::vector<bool> seen(function.operations.size(), false);
    for (const basic_block_t &block : cfg.blocks) {
      if (block.operations.empty()) {
        error(function.span, "empty basic block");
      }
      if (cfg.label_to_block.count(block.label) == 0) {
        error(function.span, "basic block label is missing in the label map");
      }

      std::size_t previous = 0;
      for (std::size_t index = 0; index < block.operations.size(); ++index) {
        const std::size_t operation_index = block.operations[index];
        if (operation_index >= function.operations.size()) {
          error(function.span, "basic block refers to an invalid operation");
        }
        if (index != 0 && operation_index <= previous) {
          error(function.span, "basic block operations are not ordered");
        }
        if (seen[operation_index]) {
          error(function.span, "operation belongs to more than one basic block");
        }
        seen[operation_index] = true;
        previous = operation_index;
      }

      const operation_t &first = function.operations[block.operations.front()];
      if (first.kind != operation_kind_t::label ||
          first.label != block.label) {
        error(first.span, "basic block does not start with its label");
      }

      const operation_t &last = function.operations[block.operations.back()];
      if (!is_terminator(last.kind)) {
        error(last.span, "basic block does not end with a terminator");
      }

      std::vector<label_id_t> expected;
      switch (last.kind) {
      case operation_kind_t::jump:
        expected.push_back(last.target);
        break;
      case operation_kind_t::branch:
        expected.push_back(last.true_target);
        expected.push_back(last.false_target);
        break;
      case operation_kind_t::return_value:
      case operation_kind_t::return_void:
      case operation_kind_t::unreachable:
        break;
      default:
        error(last.span, "basic block ends with a non-terminator");
      }

      if (expected != block.successors) {
        error(last.span, "basic block successors do not match its terminator");
      }
      for (const label_id_t successor : block.successors) {
        if (function.cfg.label_to_block.count(successor) == 0) {
          error(last.span, "successor label is not in the CFG");
        }
      }
    }

    for (std::size_t index = 0; index < seen.size(); ++index) {
      if (!seen[index]) {
        error(function.operations[index].span,
              "operation is not assigned to any basic block");
      }
    }
  }

  const translation_unit_t &unit_;
};

} // namespace

void validate_translation_unit(const translation_unit_t &unit) {
  validator_t{unit}.validate();
}

} // namespace hir
