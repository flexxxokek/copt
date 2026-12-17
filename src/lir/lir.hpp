#pragma once

#include "frontend/semantic.hpp"
#include "hir/hir.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lir {

// Низкоуровневое представление: объекты уже разложены по виртуальным регистрам
// или слотам кадра, а сложные операции раскрыты в простые инструкции.
struct location_t {
  enum class kind_t { vreg, stack };

  kind_t kind = kind_t::vreg;
  std::uint32_t vreg = 0;
  std::uint64_t offset = 0;

  static location_t make_vreg(std::uint32_t id) {
    location_t location;
    location.kind = kind_t::vreg;
    location.vreg = id;
    return location;
  }

  static location_t make_stack(std::uint64_t offset) {
    location_t location;
    location.kind = kind_t::stack;
    location.offset = offset;
    return location;
  }
};

struct operand_t {
  enum class kind_t { location, immediate, global_value, global_address };

  kind_t kind = kind_t::location;
  location_t location;
  std::uint64_t immediate = 0;
  std::string symbol;

  static operand_t from_location(location_t location) {
    operand_t operand;
    operand.kind = kind_t::location;
    operand.location = location;
    return operand;
  }

  static operand_t from_immediate(std::uint64_t immediate) {
    operand_t operand;
    operand.kind = kind_t::immediate;
    operand.immediate = immediate;
    return operand;
  }

  static operand_t from_global_value(std::string symbol) {
    operand_t operand;
    operand.kind = kind_t::global_value;
    operand.symbol = std::move(symbol);
    return operand;
  }

  static operand_t from_global_address(std::string symbol) {
    operand_t operand;
    operand.kind = kind_t::global_address;
    operand.symbol = std::move(symbol);
    return operand;
  }
};

enum class opcode_t {
  mov,
  add,
  sub,
  mul,
  div,
  rem,
  bit_and,
  bit_or,
  bit_xor,
  shift_left,
  shift_right,
  negate,
  bit_not,
  logical_not,
  cmp_equal,
  cmp_not_equal,
  cmp_less,
  cmp_less_equal,
  cmp_greater,
  cmp_greater_equal,
  lea,
  load,
  store,
  load_global,
  lea_global,
  call,
  label,
  jump,
  branch,
  ret,
  ret_void,
  unreachable
};

std::string_view opcode_name(opcode_t opcode);

struct instruction_t {
  opcode_t opcode = opcode_t::unreachable;
  location_t dest;
  std::vector<operand_t> args;
  std::string label;       // label
  std::string target;      // jump / branch true
  std::string false_target; // branch false
  std::string call_name;
  std::string global_symbol;
  std::optional<location_t> result;
  // Для оптимизированных функций: какие физические vreg сохранять вокруг
  // этого вызова. Пустой список означает, что сохранять нечего.
  std::vector<std::uint32_t> saved_vregs;
};

struct vreg_t {
  std::uint32_t id = 0;
  std::optional<std::uint32_t> physical_register;
  std::uint64_t home_offset = 0;
};

struct parameter_t {
  location_t location;
  std::uint64_t source_offset = 0;
  int main_register = -1; // r[0]/r[1] для main; -1 — аргумент из стека
};

struct function_t {
  std::string name;
  frontend::sem_type_ptr return_type;
  bool is_main = false;
  std::size_t argument_count = 0;
  std::vector<vreg_t> vregs;
  std::vector<parameter_t> parameters;
  std::vector<instruction_t> instructions;
  std::uint64_t argument_area_size = 0;
  std::uint64_t frame_size = 0;
  std::uint64_t locals_size = 0;
  // Начало области домашних слотов vreg'ов (после стека объектов).
  std::uint64_t vreg_home_base = 0;
  // В неоптимизированном коде сохраняются все физические регистры; после
  // оптимизации используется instruction.saved_vregs.
  bool save_all_vregs_on_call = true;

  bool has_physical_register(std::uint32_t id) const {
    return id < vregs.size() && vregs[id].physical_register.has_value();
  }
};

struct global_t {
  enum class kind_t { integer, string };

  kind_t kind = kind_t::integer;
  std::string name;
  frontend::sem_type_ptr type;
  std::uint64_t value = 0;
  std::string text;
};

struct program_t {
  std::vector<global_t> globals;
  std::vector<function_t> functions;
};

// HIR -> LIR: размещение объектов, раскрытие сложных операций, назначение
// физических регистров и слотов кадра.
program_t lower_program(const hir::translation_unit_t &unit);

std::uint64_t size_of_type(const frontend::sem_type_ptr &type);

std::string print_program(const program_t &program);

} // namespace lir
