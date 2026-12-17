#include "lir/lir.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace lir {
namespace {

constexpr std::size_t physical_register_count = 14;

bool is_array(const frontend::sem_type_ptr &type) {
  return type && type->kind == frontend::semantic_type_t::kind_t::array;
}

bool is_pointer(const frontend::sem_type_ptr &type) {
  return type && type->kind == frontend::semantic_type_t::kind_t::pointer;
}

std::uint64_t align_up(std::uint64_t value, std::uint64_t alignment) {
  return (value + alignment - 1) / alignment * alignment;
}

std::uint64_t constant_bits(const hir::constant_t &constant) {
  if (std::holds_alternative<std::uint64_t>(constant.value)) {
    return std::get<std::uint64_t>(constant.value);
  }
  if (std::holds_alternative<bool>(constant.value)) {
    return std::get<bool>(constant.value) ? 1 : 0;
  }
  if (std::holds_alternative<char>(constant.value)) {
    return static_cast<std::uint8_t>(std::get<char>(constant.value));
  }
  return 0;
}

class lowerer_t {
public:
  explicit lowerer_t(const hir::translation_unit_t &unit) : unit_(unit) {}

  program_t lower() {
    program_ = program_t{};
    for (const hir::function_t &function : unit_.functions) {
      if (!function.external) {
        lower_function(function);
      }
    }
    return program_;
  }

private:
  location_t create_vreg() {
    const std::uint32_t id =
        static_cast<std::uint32_t>(function_->vregs.size());
    function_->vregs.push_back(vreg_t{id, std::nullopt, 0});
    return location_t::make_vreg(id);
  }

  location_t allocate_stack(std::uint64_t size) {
    size = std::max<std::uint64_t>(align_up(size, 8), 8);
    const location_t location =
        location_t::make_stack(next_frame_offset_);
    next_frame_offset_ += size;
    return location;
  }

  location_t object_location(hir::object_id_t id) const {
    const auto found = locations_.find(id);
    if (found == locations_.end()) {
      throw std::logic_error("lir: no location for object");
    }
    return found->second;
  }

  location_t result_location(const hir::operation_t &operation) const {
    if (!operation.result) {
      throw std::logic_error("lir: operation has no result");
    }
    const auto found = locations_.find(*operation.result);
    if (found == locations_.end()) {
      throw std::logic_error("lir: no location for result object");
    }
    return found->second;
  }

  global_t &global_for_constant(const hir::constant_t &constant) {
    const std::string type_name =
        frontend::semantic_type_name(constant.type);
    std::string key;
    if (is_pointer(constant.type)) {
      key = "s:" + type_name + ":" + std::get<std::string>(constant.value);
    } else {
      key = "i:" + type_name + ":" + std::to_string(constant_bits(constant));
    }

    const auto found = constant_symbols_.find(key);
    if (found != constant_symbols_.end()) {
      return program_.globals[found->second];
    }

    global_t global;
    global.type = constant.type;
    if (is_pointer(constant.type)) {
      global.kind = global_t::kind_t::string;
      global.name = "copt_str_" + std::to_string(program_.globals.size());
      global.text = std::get<std::string>(constant.value);
    } else {
      global.kind = global_t::kind_t::integer;
      global.name = "copt_const_" + std::to_string(program_.globals.size());
      global.value = constant_bits(constant);
    }

    const std::size_t index = program_.globals.size();
    program_.globals.push_back(std::move(global));
    constant_symbols_.emplace(std::move(key), index);
    return program_.globals.back();
  }

  operand_t operand_for_value(const hir::value_t &value) {
    if (value.kind == hir::value_t::kind_t::object) {
      return operand_t::from_location(object_location(value.object));
    }

    const global_t &global = global_for_constant(value.constant);
    if (global.kind == global_t::kind_t::string) {
      return operand_t::from_global_address(global.name);
    }
    return operand_t::from_global_value(global.name);
  }

  instruction_t &emit(opcode_t opcode) {
    function_->instructions.emplace_back();
    instruction_t &instruction = function_->instructions.back();
    instruction.opcode = opcode;
    return instruction;
  }

  void emit_mov(location_t dest, operand_t source) {
    instruction_t &instruction = emit(opcode_t::mov);
    instruction.dest = dest;
    instruction.args.push_back(std::move(source));
  }

  void emit_binary(opcode_t opcode, location_t dest, operand_t left,
                   operand_t right) {
    instruction_t &instruction = emit(opcode);
    instruction.dest = dest;
    instruction.args.push_back(std::move(left));
    instruction.args.push_back(std::move(right));
  }

  void emit_unary(opcode_t opcode, location_t dest, operand_t value) {
    instruction_t &instruction = emit(opcode);
    instruction.dest = dest;
    instruction.args.push_back(std::move(value));
  }

  void copy_aggregate(location_t dest, location_t source,
                      const frontend::sem_type_ptr &type) {
    if (!is_array(type)) {
      emit_mov(dest, operand_t::from_location(source));
      return;
    }

    const std::uint64_t element_size = size_of_type(type->element);
    for (std::uint64_t index = 0; index < type->array_size; ++index) {
      const std::uint64_t offset = index * element_size;
      location_t dest_element = dest;
      location_t source_element = source;
      if (dest.kind == location_t::kind_t::stack) {
        dest_element.offset += offset;
      }
      if (source.kind == location_t::kind_t::stack) {
        source_element.offset += offset;
      }
      copy_aggregate(dest_element, source_element, type->element);
    }
  }

  frontend::sem_type_ptr value_type(const hir::function_t &function,
                                    const hir::value_t &value) const {
    if (value.kind == hir::value_t::kind_t::object) {
      return function.object(value.object).type;
    }
    return value.constant.type;
  }

  location_t location_with_offset(location_t location,
                                  std::uint64_t offset) const {
    if (location.kind == location_t::kind_t::stack) {
      location.offset += offset;
    }
    return location;
  }

  operand_t add_pointer_offset(operand_t base, std::uint64_t offset) {
    if (offset == 0) {
      return base;
    }
    const location_t temporary = create_vreg();
    emit_binary(opcode_t::add, temporary, base,
                operand_t::from_immediate(offset));
    return operand_t::from_location(temporary);
  }

  void emit_load_array(location_t dest, operand_t pointer,
                       const frontend::sem_type_ptr &type) {
    if (!is_array(type)) {
      instruction_t &instruction = emit(opcode_t::load);
      instruction.dest = dest;
      instruction.args.push_back(std::move(pointer));
      return;
    }

    const std::uint64_t element_size = size_of_type(type->element);
    for (std::uint64_t index = 0; index < type->array_size; ++index) {
      const std::uint64_t offset = index * element_size;
      emit_load_array(location_with_offset(dest, offset),
                      add_pointer_offset(pointer, offset), type->element);
    }
  }

  void emit_store_array(operand_t pointer, location_t source,
                        const frontend::sem_type_ptr &type) {
    if (!is_array(type)) {
      instruction_t &instruction = emit(opcode_t::store);
      instruction.args.push_back(std::move(pointer));
      instruction.args.push_back(operand_t::from_location(source));
      return;
    }

    const std::uint64_t element_size = size_of_type(type->element);
    for (std::uint64_t index = 0; index < type->array_size; ++index) {
      const std::uint64_t offset = index * element_size;
      emit_store_array(add_pointer_offset(pointer, offset),
                       location_with_offset(source, offset), type->element);
    }
  }

  void lower_function(const hir::function_t &function) {    program_.functions.emplace_back();
    function_ = &program_.functions.back();
    function_->name = function.name;
    function_->return_type = function.return_type;
    function_->is_main = function.name == "main";
    function_->argument_count = function.parameters.size();

    locations_.clear();
    address_taken_.clear();
    parameter_indices_.clear();
    next_frame_offset_ = 0;

    for (std::size_t index = 0; index < function.parameters.size(); ++index) {
      parameter_indices_[function.parameters[index]] = index;
    }

    for (const hir::operation_t &operation : function.operations) {
      if (operation.kind == hir::operation_kind_t::address_of) {
        if (operation.args[0] &&
            operation.args[0]->kind == hir::value_t::kind_t::object) {
          address_taken_.insert(operation.args[0]->object);
        }
      }
    }

    function_->argument_area_size =
        function_->is_main ? 0 : function.parameters.size() * 8;
    next_frame_offset_ = function_->argument_area_size;

    function_->parameters.resize(function.parameters.size());

    for (const hir::object_t &object : function.objects) {
      const bool stack =
          is_array(object.type) || address_taken_.count(object.id) != 0;
      const auto parameter = parameter_indices_.find(object.id);

      if (parameter != parameter_indices_.end()) {
        const std::size_t index = parameter->second;
        parameter_t info;
        info.main_register =
            function_->is_main && index < 2 ? static_cast<int>(index) : -1;

        if (function_->is_main) {
          info.source_offset = 0;
          info.location = stack ? allocate_stack(size_of_type(object.type))
                                : create_vreg();
        } else if (stack) {
          info.source_offset = index * 8;
          info.location = location_t::make_stack(index * 8);
        } else {
          info.source_offset = index * 8;
          info.location = create_vreg();
        }

        function_->parameters[index] = info;
        locations_[object.id] = info.location;
        continue;
      }

      if (stack) {
        locations_[object.id] = allocate_stack(size_of_type(object.type));
      } else {
        locations_[object.id] = create_vreg();
      }
    }

    for (const hir::operation_t &operation : function.operations) {
      lower_operation(operation, function);
    }

    // Домашние слоты нужны всем виртуальным регистрам: для «честных»
    // регистров — чтобы сохранять их вокруг вызовов, для остальных — как
    // фактическое место хранения.
    function_->vreg_home_base = next_frame_offset_;
    for (std::size_t index = 0; index < function_->vregs.size(); ++index) {
      vreg_t &vreg = function_->vregs[index];
      vreg.home_offset = next_frame_offset_;
      next_frame_offset_ += 8;
      if (index < physical_register_count) {
        vreg.physical_register = static_cast<std::uint32_t>(index);
      }
    }

    function_->frame_size = next_frame_offset_;
    function_->locals_size =
        function_->frame_size - function_->argument_area_size;
    function_ = nullptr;
  }

  opcode_t binary_opcode(hir::operation_kind_t kind) const {
    switch (kind) {
    case hir::operation_kind_t::add:
      return opcode_t::add;
    case hir::operation_kind_t::subtract:
      return opcode_t::sub;
    case hir::operation_kind_t::multiply:
      return opcode_t::mul;
    case hir::operation_kind_t::divide:
      return opcode_t::div;
    case hir::operation_kind_t::remainder:
      return opcode_t::rem;
    case hir::operation_kind_t::bit_and:
      return opcode_t::bit_and;
    case hir::operation_kind_t::bit_or:
      return opcode_t::bit_or;
    case hir::operation_kind_t::bit_xor:
      return opcode_t::bit_xor;
    case hir::operation_kind_t::shift_left:
      return opcode_t::shift_left;
    case hir::operation_kind_t::shift_right:
      return opcode_t::shift_right;
    case hir::operation_kind_t::equal:
      return opcode_t::cmp_equal;
    case hir::operation_kind_t::not_equal:
      return opcode_t::cmp_not_equal;
    case hir::operation_kind_t::less:
      return opcode_t::cmp_less;
    case hir::operation_kind_t::less_equal:
      return opcode_t::cmp_less_equal;
    case hir::operation_kind_t::greater:
      return opcode_t::cmp_greater;
    case hir::operation_kind_t::greater_equal:
      return opcode_t::cmp_greater_equal;
    case hir::operation_kind_t::logical_and:
      return opcode_t::bit_and;
    case hir::operation_kind_t::logical_or:
      return opcode_t::bit_or;
    default:
      break;
    }
    throw std::logic_error("lir: not a binary operation");
  }

  void lower_operation(const hir::operation_t &operation,
                       const hir::function_t &function) {
    switch (operation.kind) {
    case hir::operation_kind_t::constant: {
      const global_t &global = global_for_constant(operation.constant);
      instruction_t &instruction =
          emit(global.kind == global_t::kind_t::string ? opcode_t::lea_global
                                                       : opcode_t::load_global);
      instruction.dest = result_location(operation);
      instruction.global_symbol = global.name;
      break;
    }

    case hir::operation_kind_t::copy: {
      const location_t dest = result_location(operation);
      const frontend::sem_type_ptr type =
          function.object(*operation.result).type;
      const hir::value_t &source = *operation.args[0];
      if (is_array(type)) {
        if (source.kind != hir::value_t::kind_t::object) {
          throw std::logic_error("lir: array copy from non-object");
        }
        copy_aggregate(dest, object_location(source.object), type);
      } else {
        emit_mov(dest, operand_for_value(source));
      }
      break;
    }

    case hir::operation_kind_t::negate:
      emit_unary(opcode_t::negate, result_location(operation),
                 operand_for_value(*operation.args[0]));
      break;
    case hir::operation_kind_t::bit_not:
      emit_unary(opcode_t::bit_not, result_location(operation),
                 operand_for_value(*operation.args[0]));
      break;
    case hir::operation_kind_t::logical_not:
      emit_unary(opcode_t::logical_not, result_location(operation),
                 operand_for_value(*operation.args[0]));
      break;

    case hir::operation_kind_t::add:
    case hir::operation_kind_t::subtract:
    case hir::operation_kind_t::multiply:
    case hir::operation_kind_t::divide:
    case hir::operation_kind_t::remainder:
    case hir::operation_kind_t::bit_and:
    case hir::operation_kind_t::bit_or:
    case hir::operation_kind_t::bit_xor:
    case hir::operation_kind_t::shift_left:
    case hir::operation_kind_t::shift_right:
    case hir::operation_kind_t::equal:
    case hir::operation_kind_t::not_equal:
    case hir::operation_kind_t::less:
    case hir::operation_kind_t::less_equal:
    case hir::operation_kind_t::greater:
    case hir::operation_kind_t::greater_equal:
    case hir::operation_kind_t::logical_and:
    case hir::operation_kind_t::logical_or:
      emit_binary(binary_opcode(operation.kind), result_location(operation),
                  operand_for_value(*operation.args[0]),
                  operand_for_value(*operation.args[1]));
      break;

    case hir::operation_kind_t::address_of: {
      const hir::value_t &argument = *operation.args[0];
      if (argument.kind != hir::value_t::kind_t::object) {
        throw std::logic_error("lir: address_of requires an object");
      }
      instruction_t &instruction = emit(opcode_t::lea);
      instruction.dest = result_location(operation);
      instruction.args.push_back(
          operand_t::from_location(object_location(argument.object)));
      break;
    }

    case hir::operation_kind_t::load: {
      const frontend::sem_type_ptr type =
          function.object(*operation.result).type;
      const operand_t pointer = operand_for_value(*operation.args[0]);
      if (is_array(type)) {
        emit_load_array(result_location(operation), pointer, type);
      } else {
        instruction_t &instruction = emit(opcode_t::load);
        instruction.dest = result_location(operation);
        instruction.args.push_back(pointer);
      }
      break;
    }

    case hir::operation_kind_t::store: {
      const frontend::sem_type_ptr pointer_type =
          value_type(function, *operation.args[0]);
      if (is_pointer(pointer_type) && is_array(pointer_type->element)) {
        const hir::value_t &source = *operation.args[1];
        if (source.kind != hir::value_t::kind_t::object) {
          throw std::logic_error("lir: array store from non-object");
        }
        emit_store_array(operand_for_value(*operation.args[0]),
                         object_location(source.object),
                         pointer_type->element);
      } else {
        instruction_t &instruction = emit(opcode_t::store);
        instruction.args.push_back(operand_for_value(*operation.args[0]));
        instruction.args.push_back(operand_for_value(*operation.args[1]));
      }
      break;
    }

    case hir::operation_kind_t::element_ptr:
    case hir::operation_kind_t::array_element_ptr: {
      const frontend::sem_type_ptr result_type =
          function.object(*operation.result).type;
      const frontend::sem_type_ptr element_type = result_type->element;
      const std::uint64_t element_size = size_of_type(element_type);

      const operand_t base = operand_for_value(*operation.args[0]);
      const operand_t index = operand_for_value(*operation.args[1]);
      const location_t dest = result_location(operation);

      if (element_size == 1) {
        emit_binary(opcode_t::add, dest, base, index);
      } else {
        const location_t scaled = create_vreg();
        emit_binary(opcode_t::mul, scaled, index,
                    operand_t::from_immediate(element_size));
        emit_binary(opcode_t::add, dest, base,
                    operand_t::from_location(scaled));
      }
      break;
    }

    case hir::operation_kind_t::cast:
      emit_mov(result_location(operation),
               operand_for_value(*operation.args[0]));
      break;

    case hir::operation_kind_t::call: {
      instruction_t &instruction = emit(opcode_t::call);
      instruction.call_name = operation.call_name;
      instruction.args.reserve(operation.variadic_args.size());
      for (const hir::value_t &argument : operation.variadic_args) {
        instruction.args.push_back(operand_for_value(argument));
      }
      if (operation.result) {
        instruction.result = result_location(operation);
      }
      break;
    }

    case hir::operation_kind_t::label: {
      instruction_t &instruction = emit(opcode_t::label);
      instruction.label = "L" + std::to_string(operation.label);
      break;
    }

    case hir::operation_kind_t::jump: {
      instruction_t &instruction = emit(opcode_t::jump);
      instruction.target = "L" + std::to_string(operation.target);
      break;
    }

    case hir::operation_kind_t::branch: {
      instruction_t &instruction = emit(opcode_t::branch);
      instruction.args.push_back(operand_for_value(*operation.args[0]));
      instruction.target = "L" + std::to_string(operation.true_target);
      instruction.false_target =
          "L" + std::to_string(operation.false_target);
      break;
    }

    case hir::operation_kind_t::return_value: {
      instruction_t &instruction = emit(opcode_t::ret);
      instruction.args.push_back(operand_for_value(*operation.args[0]));
      break;
    }

    case hir::operation_kind_t::return_void:
      emit(opcode_t::ret_void);
      break;

    case hir::operation_kind_t::unreachable:
      emit(opcode_t::unreachable);
      break;
    }
  }

  const hir::translation_unit_t &unit_;
  program_t program_;
  function_t *function_ = nullptr;
  std::unordered_map<hir::object_id_t, location_t> locations_;
  std::unordered_map<hir::object_id_t, std::size_t> parameter_indices_;
  std::unordered_set<hir::object_id_t> address_taken_;
  std::unordered_map<std::string, std::size_t> constant_symbols_;
  std::uint64_t next_frame_offset_ = 0;
};

} // namespace

program_t lower_program(const hir::translation_unit_t &unit) {
  return lowerer_t{unit}.lower();
}

} // namespace lir
