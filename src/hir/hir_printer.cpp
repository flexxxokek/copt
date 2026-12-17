#include "hir/hir.hpp"

#include <sstream>
#include <string_view>

namespace hir {
namespace {

std::string_view object_kind_name(object_kind_t kind) {
  switch (kind) {
  case object_kind_t::local:
    return "local";
  case object_kind_t::parameter:
    return "parameter";
  case object_kind_t::temporary:
    return "temporary";
  case object_kind_t::global:
    return "global";
  }
  return "unknown";
}

std::string escape_string(std::string_view value) {
  std::ostringstream result;
  result << '"';
  for (const char character : value) {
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
    case '"':
      result << "\\\"";
      break;
    default:
      result << character;
      break;
    }
  }
  result << '"';
  return result.str();
}

std::string constant_to_string(const constant_t &constant) {
  if (std::holds_alternative<bool>(constant.value)) {
    return std::get<bool>(constant.value) ? "true" : "false";
  }
  if (std::holds_alternative<char>(constant.value)) {
    const char character = std::get<char>(constant.value);
    if (character == '\n') {
      return "'\\n'";
    }
    if (character == '\t') {
      return "'\\t'";
    }
    if (character == '\\') {
      return "'\\\\'";
    }
    if (character == '\'') {
      return "'\\''";
    }
    return std::string("'") + character + "'";
  }
  if (std::holds_alternative<std::string>(constant.value)) {
    return escape_string(std::get<std::string>(constant.value));
  }
  return std::to_string(std::get<std::uint64_t>(constant.value));
}

class printer_t {
public:
  std::string print(const translation_unit_t &unit) {
    output_ << "translation unit\n";
    for (const object_t &global : unit.global_objects) {
      output_ << "  global " << global.name << " : "
              << frontend::semantic_type_name(global.type) << '\n';
    }
    for (const function_t &function : unit.functions) {
      print_function(function);
    }
    return output_.str();
  }

private:
  void print_function(const function_t &function) {
    output_ << "  " << (function.external ? "external " : "") << "fn "
            << function.name << '(';
    for (std::size_t index = 0; index < function.parameter_types.size();
         ++index) {
      if (index != 0) {
        output_ << ", ";
      }
      output_ << frontend::semantic_type_name(function.parameter_types[index]);
    }
    output_ << ") -> "
            << frontend::semantic_type_name(function.return_type) << '\n';

    if (function.external) {
      return;
    }

    output_ << "    objects:\n";
    for (const object_t &object : function.objects) {
      output_ << "      %" << object.id << " " << object.name << " : "
              << frontend::semantic_type_name(object.type) << " ["
              << object_kind_name(object.kind) << "]\n";
    }

    output_ << "    operations:\n";
    for (std::size_t index = 0; index < function.operations.size(); ++index) {
      const operation_t &operation = function.operations[index];
      output_ << "      " << index << ": ";
      print_operation(function, operation);
      output_ << '\n';
    }

    output_ << "    cfg:\n";
    for (const basic_block_t &block : function.cfg.blocks) {
      output_ << "      " << function.label(block.label).name << " [";
      if (!block.operations.empty()) {
        output_ << block.operations.front() << ".."
                << block.operations.back();
      }
      output_ << ']';
      for (const label_id_t successor : block.successors) {
        output_ << " -> " << function.label(successor).name;
      }
      output_ << '\n';
    }
  }

  std::string value_to_string(const function_t &function,
                              const value_t &value) const {
    if (value.kind == value_t::kind_t::constant) {
      return "const " + constant_to_string(value.constant);
    }
    const object_t &object = function.object(value.object);
    return "%" + std::to_string(value.object) + "(" + object.name + ")";
  }

  void print_operation(const function_t &function,
                       const operation_t &operation) {
    switch (operation.kind) {
    case operation_kind_t::label:
      output_ << function.label(operation.label).name << ':';
      return;
    case operation_kind_t::jump:
      output_ << "jump " << function.label(operation.target).name;
      return;
    case operation_kind_t::branch:
      output_ << "branch " << value_to_string(function, *operation.args[0])
              << ", " << function.label(operation.true_target).name << ", "
              << function.label(operation.false_target).name;
      return;
    case operation_kind_t::return_void:
      output_ << "return_void";
      return;
    case operation_kind_t::return_value:
      output_ << "return " << value_to_string(function, *operation.args[0]);
      return;
    case operation_kind_t::unreachable:
      output_ << "unreachable";
      return;
    case operation_kind_t::constant:
      output_ << '%' << *operation.result << " = const "
              << constant_to_string(operation.constant) << " : "
              << frontend::semantic_type_name(operation.constant.type);
      return;
    case operation_kind_t::call:
      output_ << "call " << operation.call_name << '(';
      for (std::size_t index = 0; index < operation.variadic_args.size();
           ++index) {
        if (index != 0) {
          output_ << ", ";
        }
        output_ << value_to_string(function, operation.variadic_args[index]);
      }
      output_ << ')';
      if (operation.result) {
        output_ << " -> %" << *operation.result;
      }
      return;
    default:
      break;
    }

    if (operation.result) {
      output_ << '%' << *operation.result << " = ";
    }
    output_ << operation_kind_name(operation.kind);

    for (const std::optional<value_t> &argument : operation.args) {
      if (!argument) {
        continue;
      }
      output_ << ' ' << value_to_string(function, *argument);
    }
  }

  std::ostringstream output_;
};

} // namespace

std::string print_translation_unit(const translation_unit_t &unit) {
  return printer_t{}.print(unit);
}

} // namespace hir
