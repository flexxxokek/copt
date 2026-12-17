#include "codegen/codegen_c.hpp"

#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace codegen {
namespace {

std::string escape_c_string(std::string_view value) {
  std::ostringstream output;
  for (const unsigned char character : value) {
    switch (character) {
    case '\n':
      output << "\\n";
      break;
    case '\r':
      output << "\\r";
      break;
    case '\t':
      output << "\\t";
      break;
    case '\\':
      output << "\\\\";
      break;
    case '"':
      output << "\\\"";
      break;
    default:
      if (character >= 32 && character < 127) {
        output << static_cast<char>(character);
      } else {
        output << '\\' << std::oct << std::setw(3) << std::setfill('0')
               << static_cast<int>(character) << std::dec;
      }
      break;
    }
  }
  return output.str();
}

class codegen_t {
public:
  std::string generate(const lir::program_t &program) {
    output_ << "#include \"pseudo_asm.h\"\n\n";

    for (const lir::global_t &global : program.globals) {
      if (global.kind == lir::global_t::kind_t::string) {
        output_ << "char " << global.name << "[] = \""
                << escape_c_string(global.text) << "\";\n";
      } else {
        output_ << "uint64_t " << global.name << " = 0x" << std::hex
                << global.value << std::dec << ";\n";
      }
    }
    if (!program.globals.empty()) {
      output_ << '\n';
    }

    for (const lir::function_t &function : program.functions) {
      output_ << "void " << function_c_name(function) << "(void);\n";
    }
    if (!program.functions.empty()) {
      output_ << '\n';
    }

    for (const lir::function_t &function : program.functions) {
      emit_function(function);
      output_ << '\n';
    }

    for (const lir::function_t &function : program.functions) {
      if (function.is_main) {
        output_ << "VM_MAIN(" << function_c_name(function) << ")\n";
      }
    }

    return output_.str();
  }

private:
  static std::string function_c_name(const lir::function_t &function) {
    return "copt_fn_" + function.name;
  }

  static std::string call_c_name(const std::string &name) {
    if (name == "printi") {
      return "copt_printi";
    }
    if (name == "prints") {
      return "copt_prints";
    }
    return "copt_fn_" + name;
  }

  std::string register_name(std::uint32_t physical_register) const {
    return "r[" + std::to_string(physical_register + 2) + "]";
  }

  bool is_physical(const lir::function_t &function,
                   const lir::location_t &location) const {
    return location.kind == lir::location_t::kind_t::vreg &&
           function.vregs[location.vreg].physical_register.has_value();
  }

  std::string physical_register(const lir::function_t &function,
                                const lir::location_t &location) const {
    return register_name(
        *function.vregs[location.vreg].physical_register);
  }

  std::uint64_t stack_offset(const lir::function_t &function,
                             const lir::location_t &location) const {
    if (location.kind == lir::location_t::kind_t::stack) {
      return location.offset;
    }
    return function.vregs[location.vreg].home_offset;
  }

  void emit_line(const std::string &text) { output_ << "  " << text << '\n'; }

  void emit_load_stack(const std::string &destination, std::uint64_t offset) {
    emit_line("LEA(r[1], bp, " + std::to_string(offset) + ");");
    emit_line("LOAD(" + destination + ", r[1]);");
  }

  void emit_store_stack(std::uint64_t offset, const std::string &source) {
    const std::string address = source == "r[1]" ? "r[0]" : "r[1]";
    emit_store_stack_with_address(offset, source, address);
  }

  void emit_store_stack_with_address(std::uint64_t offset,
                                     const std::string &source,
                                     const std::string &address) {
    emit_line("LEA(" + address + ", bp, " + std::to_string(offset) + ");");
    emit_line("STORE(" + address + ", " + source + ");");
  }

  std::string read_operand(const lir::function_t &function,
                           const lir::operand_t &operand,
                           const std::string &preferred) {
    switch (operand.kind) {
    case lir::operand_t::kind_t::location:
      if (is_physical(function, operand.location)) {
        return physical_register(function, operand.location);
      }
      emit_load_stack(preferred, stack_offset(function, operand.location));
      return preferred;
    case lir::operand_t::kind_t::immediate:
      emit_line("MOVI(" + preferred + ", " +
                std::to_string(operand.immediate) + ");");
      return preferred;
    case lir::operand_t::kind_t::global_value:
      emit_line("LOAD_GLOBAL(" + preferred + ", " + operand.symbol + ");");
      return preferred;
    case lir::operand_t::kind_t::global_address:
      emit_line("LEA_GLOBAL(" + preferred + ", " + operand.symbol + ");");
      return preferred;
    }
    throw std::logic_error("codegen: invalid operand");
  }

  void write_location(const lir::function_t &function,
                      const lir::location_t &location,
                      const std::string &source) {
    if (is_physical(function, location)) {
      const std::string destination = physical_register(function, location);
      if (destination != source) {
        emit_line("MOV(" + destination + ", " + source + ");");
      }
      return;
    }
    emit_store_stack(stack_offset(function, location), source);
  }

  std::string choose_parameter_scratch(
      const lir::function_t &function) const {
    // Для main в r[0]/r[1] лежат argc/argv. При сохранении параметра в стек
    // нужен адресный регистр, который не затрёт r[0]/r[1] и не совпадёт с
    // физическим регистром другого параметра.
    for (std::uint32_t slot = 0; slot < 14; ++slot) {
      const std::string candidate = register_name(slot);
      bool used = false;
      for (const lir::parameter_t &parameter : function.parameters) {
        if (parameter.main_register >= 0 &&
            is_physical(function, parameter.location) &&
            physical_register(function, parameter.location) == candidate) {
          used = true;
          break;
        }
      }
      if (!used) {
        return candidate;
      }
    }
    return "r[1]";
  }

  void emit_parameter_setup(const lir::function_t &function) {
    const std::string main_scratch = choose_parameter_scratch(function);
    for (std::size_t index = 0; index < function.parameters.size(); ++index) {
      const lir::parameter_t &parameter = function.parameters[index];
      if (parameter.main_register >= 0) {
        const std::string source =
            "r[" + std::to_string(parameter.main_register) + "]";
        if (is_physical(function, parameter.location)) {
          emit_line("MOV(" +
                    physical_register(function, parameter.location) + ", " +
                    source + ");");
        } else {
          emit_store_stack_with_address(
              stack_offset(function, parameter.location), source,
              main_scratch);
        }
        continue;
      }

      if (parameter.location.kind == lir::location_t::kind_t::stack &&
          parameter.location.offset == parameter.source_offset) {
        continue;
      }

      if (is_physical(function, parameter.location)) {
        emit_load_stack(physical_register(function, parameter.location),
                        parameter.source_offset);
      } else {
        emit_load_stack("r[1]", parameter.source_offset);
        emit_store_stack(stack_offset(function, parameter.location), "r[1]");
      }
    }
  }

  void emit_binary(const std::string &macro,
                   const lir::function_t &function,
                   const lir::instruction_t &instruction) {
    const std::string left =
        read_operand(function, instruction.args[0], "r[0]");
    const std::string right = read_operand(
        function, instruction.args[1], left == "r[0]" ? "r[1]" : "r[0]");

    if (is_physical(function, instruction.dest)) {
      emit_line(macro + "(" +
                physical_register(function, instruction.dest) + ", " + left +
                ", " + right + ");");
    } else {
      emit_line(macro + "(r[1], " + left + ", " + right + ");");
      write_location(function, instruction.dest, "r[1]");
    }
  }

  void emit_unary(const std::string &macro,
                  const lir::function_t &function,
                  const lir::instruction_t &instruction) {
    const std::string source =
        read_operand(function, instruction.args[0], "r[0]");
    if (is_physical(function, instruction.dest)) {
      emit_line(macro + "(" +
                physical_register(function, instruction.dest) + ", " + source +
                ");");
    } else {
      emit_line(macro + "(r[1], " + source + ");");
      write_location(function, instruction.dest, "r[1]");
    }
  }

  void emit_call(const lir::function_t &function,
                 const lir::instruction_t &instruction) {
    // В неоптимизированном коде консервативно сохраняем все физические
    // виртуальные регистры. Оптимизированный LIR содержит точный список
    // регистров, живущих после вызова.
    if (function.save_all_vregs_on_call) {
      for (const lir::vreg_t &vreg : function.vregs) {
        if (vreg.physical_register) {
          emit_store_stack(vreg.home_offset,
                           register_name(*vreg.physical_register));
        }
      }
    } else {
      for (const std::uint32_t id : instruction.saved_vregs) {
        if (id >= function.vregs.size()) {
          continue;
        }
        const lir::vreg_t &vreg = function.vregs[id];
        if (vreg.physical_register) {
          emit_store_stack(vreg.home_offset,
                           register_name(*vreg.physical_register));
        }
      }
    }

    // Скрытый аргумент: сохраняем bp вызывающего. Callee восстановит его в
    // VM_RET_FRAME и вернёт sp к началу области аргументов.
    emit_line("PUSH(bp);");

    for (const lir::operand_t &argument : instruction.args) {
      if (argument.kind == lir::operand_t::kind_t::location &&
          is_physical(function, argument.location)) {
        emit_line("PUSH(" + physical_register(function, argument.location) +
                  ");");
      } else {
        const std::string value = read_operand(function, argument, "r[1]");
        emit_line("PUSH(" + value + ");");
      }
    }

    emit_line("CALL(" + call_c_name(instruction.call_name) + ");");

    if (function.save_all_vregs_on_call) {
      for (const lir::vreg_t &vreg : function.vregs) {
        if (vreg.physical_register) {
          emit_load_stack(register_name(*vreg.physical_register),
                          vreg.home_offset);
        }
      }
    } else {
      for (const std::uint32_t id : instruction.saved_vregs) {
        if (id >= function.vregs.size()) {
          continue;
        }
        const lir::vreg_t &vreg = function.vregs[id];
        if (vreg.physical_register) {
          emit_load_stack(register_name(*vreg.physical_register),
                          vreg.home_offset);
        }
      }
    }

    if (instruction.result) {
      if (is_physical(function, *instruction.result)) {
        emit_line("MOV(" + physical_register(function, *instruction.result) +
                  ", r[0]);");
      } else {
        emit_store_stack(stack_offset(function, *instruction.result), "r[0]");
      }
    }
  }

  void emit_instruction(const lir::function_t &function,
                        const lir::instruction_t &instruction) {
    switch (instruction.opcode) {
    case lir::opcode_t::mov: {
      if (is_physical(function, instruction.dest)) {
        const std::string source = read_operand(
            function, instruction.args[0],
            physical_register(function, instruction.dest));
        if (source != physical_register(function, instruction.dest)) {
          emit_line("MOV(" +
                    physical_register(function, instruction.dest) + ", " +
                    source + ");");
        }
      } else {
        const std::string source =
            read_operand(function, instruction.args[0], "r[1]");
        write_location(function, instruction.dest, source);
      }
      return;
    }

    case lir::opcode_t::add:
      emit_binary("ADD", function, instruction);
      return;
    case lir::opcode_t::sub:
      emit_binary("SUB", function, instruction);
      return;
    case lir::opcode_t::mul:
      emit_binary("MUL", function, instruction);
      return;
    case lir::opcode_t::div:
      emit_binary("DIV", function, instruction);
      return;
    case lir::opcode_t::rem:
      emit_binary("REM", function, instruction);
      return;
    case lir::opcode_t::bit_and:
      emit_binary("AND", function, instruction);
      return;
    case lir::opcode_t::bit_or:
      emit_binary("OR", function, instruction);
      return;
    case lir::opcode_t::bit_xor:
      emit_binary("XOR", function, instruction);
      return;
    case lir::opcode_t::shift_left:
      emit_binary("SHL", function, instruction);
      return;
    case lir::opcode_t::shift_right:
      emit_binary("SHR", function, instruction);
      return;
    case lir::opcode_t::cmp_equal:
      emit_binary("CMP_EQ", function, instruction);
      return;
    case lir::opcode_t::cmp_not_equal:
      emit_binary("CMP_NE", function, instruction);
      return;
    case lir::opcode_t::cmp_less:
      emit_binary("CMP_LT", function, instruction);
      return;
    case lir::opcode_t::cmp_less_equal:
      emit_binary("CMP_LE", function, instruction);
      return;
    case lir::opcode_t::cmp_greater:
      emit_binary("CMP_GT", function, instruction);
      return;
    case lir::opcode_t::cmp_greater_equal:
      emit_binary("CMP_GE", function, instruction);
      return;

    case lir::opcode_t::negate:
      emit_unary("NEG", function, instruction);
      return;
    case lir::opcode_t::bit_not:
      emit_unary("NOT", function, instruction);
      return;
    case lir::opcode_t::logical_not:
      emit_unary("LNOT", function, instruction);
      return;

    case lir::opcode_t::lea: {
      const lir::location_t &source = instruction.args[0].location;
      const std::uint64_t offset = stack_offset(function, source);
      if (is_physical(function, instruction.dest)) {
        emit_line("LEA(" + physical_register(function, instruction.dest) +
                  ", bp, " + std::to_string(offset) + ");");
      } else {
        emit_line("LEA(r[1], bp, " + std::to_string(offset) + ");");
        write_location(function, instruction.dest, "r[1]");
      }
      return;
    }

    case lir::opcode_t::load: {
      const std::string address =
          read_operand(function, instruction.args[0], "r[0]");
      const std::string destination =
          is_physical(function, instruction.dest)
              ? physical_register(function, instruction.dest)
              : "r[1]";
      emit_line("LOAD(" + destination + ", " + address + ");");
      if (!is_physical(function, instruction.dest)) {
        write_location(function, instruction.dest, destination);
      }
      return;
    }

    case lir::opcode_t::store: {
      const std::string address =
          read_operand(function, instruction.args[0], "r[0]");
      const std::string value = read_operand(
          function, instruction.args[1],
          address == "r[0]" ? "r[1]" : "r[0]");
      emit_line("STORE(" + address + ", " + value + ");");
      return;
    }

    case lir::opcode_t::load_global: {
      const std::string destination =
          is_physical(function, instruction.dest)
              ? physical_register(function, instruction.dest)
              : "r[1]";
      emit_line("LOAD_GLOBAL(" + destination + ", " +
                instruction.global_symbol + ");");
      if (!is_physical(function, instruction.dest)) {
        write_location(function, instruction.dest, destination);
      }
      return;
    }

    case lir::opcode_t::lea_global: {
      const std::string destination =
          is_physical(function, instruction.dest)
              ? physical_register(function, instruction.dest)
              : "r[1]";
      emit_line("LEA_GLOBAL(" + destination + ", " +
                instruction.global_symbol + ");");
      if (!is_physical(function, instruction.dest)) {
        write_location(function, instruction.dest, destination);
      }
      return;
    }

    case lir::opcode_t::call:
      emit_call(function, instruction);
      return;

    case lir::opcode_t::label:
      emit_line("LABEL(" + instruction.label + ");");
      return;
    case lir::opcode_t::jump:
      emit_line("JMP(" + instruction.target + ");");
      return;
    case lir::opcode_t::branch: {
      const std::string condition =
          read_operand(function, instruction.args[0], "r[0]");
      emit_line("BRANCH(" + condition + ", " + instruction.target + ");");
      emit_line("JMP(" + instruction.false_target + ");");
      return;
    }

    case lir::opcode_t::ret: {
      const std::string value =
          read_operand(function, instruction.args[0], "r[0]");
      if (value != "r[0]") {
        emit_line("MOV(r[0], " + value + ");");
      }
      emit_line(function.is_main ? "VM_RET();" : "VM_RET_FRAME();");
      return;
    }
    case lir::opcode_t::ret_void:
      emit_line(function.is_main ? "VM_RET();" : "VM_RET_FRAME();");
      return;
    case lir::opcode_t::unreachable:
      emit_line("UNREACHABLE();");
      return;
    }
  }

  void emit_function(const lir::function_t &function) {
    output_ << "void " << function_c_name(function) << "(void) {\n";

    if (function.is_main) {
      emit_line("ENTER_MAIN(" + std::to_string(function.locals_size) + ");");
    } else {
      emit_line("ENTER(" + std::to_string(function.argument_count) + ", " +
                std::to_string(function.locals_size) + ");");
    }

    emit_parameter_setup(function);

    for (const lir::instruction_t &instruction : function.instructions) {
      emit_instruction(function, instruction);
    }

    if (function.instructions.empty() ||
        (function.instructions.back().opcode != lir::opcode_t::ret &&
         function.instructions.back().opcode != lir::opcode_t::ret_void &&
         function.instructions.back().opcode != lir::opcode_t::unreachable)) {
      emit_line("VM_RET();");
    }

    output_ << "}\n";
  }

  std::ostringstream output_;
};

} // namespace

std::string generate_c(const lir::program_t &program) {
  return codegen_t{}.generate(program);
}

} // namespace codegen
