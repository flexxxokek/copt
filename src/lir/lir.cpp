#include "lir/lir.hpp"

#include <sstream>

namespace lir {

std::string_view opcode_name(opcode_t opcode) {
  switch (opcode) {
  case opcode_t::mov:
    return "mov";
  case opcode_t::add:
    return "add";
  case opcode_t::sub:
    return "sub";
  case opcode_t::mul:
    return "mul";
  case opcode_t::div:
    return "div";
  case opcode_t::rem:
    return "rem";
  case opcode_t::bit_and:
    return "and";
  case opcode_t::bit_or:
    return "or";
  case opcode_t::bit_xor:
    return "xor";
  case opcode_t::shift_left:
    return "shl";
  case opcode_t::shift_right:
    return "shr";
  case opcode_t::negate:
    return "neg";
  case opcode_t::bit_not:
    return "not";
  case opcode_t::logical_not:
    return "lnot";
  case opcode_t::cmp_equal:
    return "cmp_eq";
  case opcode_t::cmp_not_equal:
    return "cmp_ne";
  case opcode_t::cmp_less:
    return "cmp_lt";
  case opcode_t::cmp_less_equal:
    return "cmp_le";
  case opcode_t::cmp_greater:
    return "cmp_gt";
  case opcode_t::cmp_greater_equal:
    return "cmp_ge";
  case opcode_t::lea:
    return "lea";
  case opcode_t::load:
    return "load";
  case opcode_t::store:
    return "store";
  case opcode_t::load_global:
    return "load_global";
  case opcode_t::lea_global:
    return "lea_global";
  case opcode_t::call:
    return "call";
  case opcode_t::label:
    return "label";
  case opcode_t::jump:
    return "jump";
  case opcode_t::branch:
    return "branch";
  case opcode_t::ret:
    return "ret";
  case opcode_t::ret_void:
    return "ret_void";
  case opcode_t::unreachable:
    return "unreachable";
  }
  return "unknown";
}

std::uint64_t size_of_type(const frontend::sem_type_ptr &type) {
  if (!type) {
    return 0;
  }
  switch (type->kind) {
  case frontend::semantic_type_t::kind_t::i8:
  case frontend::semantic_type_t::kind_t::i16:
  case frontend::semantic_type_t::kind_t::i32:
  case frontend::semantic_type_t::kind_t::i64:
  case frontend::semantic_type_t::kind_t::u8:
  case frontend::semantic_type_t::kind_t::u16:
  case frontend::semantic_type_t::kind_t::u32:
  case frontend::semantic_type_t::kind_t::u64:
  case frontend::semantic_type_t::kind_t::boolean:
  case frontend::semantic_type_t::kind_t::character:
  case frontend::semantic_type_t::kind_t::pointer:
    return 8;
  case frontend::semantic_type_t::kind_t::array:
    return type->array_size * size_of_type(type->element);
  case frontend::semantic_type_t::kind_t::void_type:
    return 0;
  }
  return 0;
}

namespace {

std::string location_to_string(const location_t &location) {
  if (location.kind == location_t::kind_t::vreg) {
    return "v" + std::to_string(location.vreg);
  }
  return "[bp+" + std::to_string(location.offset) + "]";
}

std::string operand_to_string(const operand_t &operand) {
  switch (operand.kind) {
  case operand_t::kind_t::location:
    return location_to_string(operand.location);
  case operand_t::kind_t::immediate:
    return std::to_string(operand.immediate);
  case operand_t::kind_t::global_value:
    return "value(" + operand.symbol + ")";
  case operand_t::kind_t::global_address:
    return "address(" + operand.symbol + ")";
  }
  return "?";
}

} // namespace

std::string print_program(const program_t &program) {
  std::ostringstream output;

  for (const global_t &global : program.globals) {
    output << (global.kind == global_t::kind_t::string ? "string " : "global ")
           << global.name << " : "
           << frontend::semantic_type_name(global.type) << '\n';
  }

  for (const function_t &function : program.functions) {
    output << "fn " << function.name << " frame=" << function.frame_size
           << " args=" << function.argument_count << '\n';
    for (const vreg_t &vreg : function.vregs) {
      output << "  v" << vreg.id << " -> ";
      if (vreg.physical_register) {
        output << "r[" << (2 + *vreg.physical_register) << "] home=";
      } else {
        output << "stack home=";
      }
      output << vreg.home_offset << '\n';
    }
    for (const instruction_t &instruction : function.instructions) {
      output << "  " << opcode_name(instruction.opcode);
      if (instruction.opcode == opcode_t::label) {
        output << ' ' << instruction.label;
      } else if (instruction.opcode == opcode_t::jump) {
        output << ' ' << instruction.target;
      } else if (instruction.opcode == opcode_t::branch) {
        output << ' ' << instruction.target << " / "
               << instruction.false_target;
      } else if (instruction.opcode == opcode_t::call) {
        output << ' ' << instruction.call_name << '(';
        for (std::size_t index = 0; index < instruction.args.size(); ++index) {
          if (index != 0) {
            output << ", ";
          }
          output << operand_to_string(instruction.args[index]);
        }
        output << ')';
        if (instruction.result) {
          output << " -> " << location_to_string(*instruction.result);
        }
      } else {
        if (instruction.opcode != opcode_t::store &&
            instruction.opcode != opcode_t::ret &&
            instruction.opcode != opcode_t::ret_void &&
            instruction.opcode != opcode_t::unreachable) {
          output << ' ' << location_to_string(instruction.dest);
        }
        for (const operand_t &argument : instruction.args) {
          output << ' ' << operand_to_string(argument);
        }
        if (instruction.opcode == opcode_t::load_global ||
            instruction.opcode == opcode_t::lea_global) {
          output << ' ' << instruction.global_symbol;
        }
      }
      output << '\n';
    }
  }

  return output.str();
}

} // namespace lir
