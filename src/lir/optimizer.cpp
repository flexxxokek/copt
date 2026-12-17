#include "lir/optimizer.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace lir {
namespace {

constexpr std::size_t physical_register_count = 14;

bool has_destination(opcode_t opcode) {
  switch (opcode) {
  case opcode_t::mov:
  case opcode_t::add:
  case opcode_t::sub:
  case opcode_t::mul:
  case opcode_t::div:
  case opcode_t::rem:
  case opcode_t::bit_and:
  case opcode_t::bit_or:
  case opcode_t::bit_xor:
  case opcode_t::shift_left:
  case opcode_t::shift_right:
  case opcode_t::negate:
  case opcode_t::bit_not:
  case opcode_t::logical_not:
  case opcode_t::cmp_equal:
  case opcode_t::cmp_not_equal:
  case opcode_t::cmp_less:
  case opcode_t::cmp_less_equal:
  case opcode_t::cmp_greater:
  case opcode_t::cmp_greater_equal:
  case opcode_t::lea:
  case opcode_t::load:
  case opcode_t::load_global:
  case opcode_t::lea_global:
    return true;
  default:
    return false;
  }
}

bool is_pure(opcode_t opcode) {
  switch (opcode) {
  case opcode_t::store:
  case opcode_t::call:
  case opcode_t::label:
  case opcode_t::jump:
  case opcode_t::branch:
  case opcode_t::ret:
  case opcode_t::ret_void:
  case opcode_t::unreachable:
    return false;
  default:
    return true;
  }
}

std::optional<std::uint32_t> location_vreg(const location_t &location) {
  if (location.kind == location_t::kind_t::vreg) {
    return location.vreg;
  }
  return std::nullopt;
}

std::optional<std::uint32_t> operand_vreg(const operand_t &operand) {
  if (operand.kind == operand_t::kind_t::location) {
    return location_vreg(operand.location);
  }
  return std::nullopt;
}

std::vector<std::uint32_t> instruction_uses(const instruction_t &instruction) {
  std::vector<std::uint32_t> uses;
  for (const operand_t &argument : instruction.args) {
    if (const auto id = operand_vreg(argument)) {
      uses.push_back(*id);
    }
  }
  return uses;
}

std::optional<std::uint32_t> instruction_def(const instruction_t &instruction) {
  if (instruction.opcode == opcode_t::call) {
    if (instruction.result) {
      return location_vreg(*instruction.result);
    }
    return std::nullopt;
  }
  if (has_destination(instruction.opcode)) {
    return location_vreg(instruction.dest);
  }
  return std::nullopt;
}

struct liveness_t {
  std::vector<std::set<std::uint32_t>> live_in;
  std::vector<std::set<std::uint32_t>> live_out;
};

liveness_t compute_liveness(const function_t &function) {
  const std::size_t count = function.instructions.size();
  liveness_t result;
  result.live_in.resize(count);
  result.live_out.resize(count);

  std::unordered_map<std::string, std::size_t> label_indices;
  for (std::size_t index = 0; index < count; ++index) {
    const instruction_t &instruction = function.instructions[index];
    if (instruction.opcode == opcode_t::label) {
      label_indices[instruction.label] = index;
    }
  }

  std::vector<std::vector<std::size_t>> successors(count);
  for (std::size_t index = 0; index < count; ++index) {
    const instruction_t &instruction = function.instructions[index];
    const auto add_label = [&](const std::string &name) {
      const auto found = label_indices.find(name);
      if (found != label_indices.end()) {
        successors[index].push_back(found->second);
      }
    };

    switch (instruction.opcode) {
    case opcode_t::jump:
      add_label(instruction.target);
      break;
    case opcode_t::branch:
      add_label(instruction.target);
      add_label(instruction.false_target);
      break;
    case opcode_t::ret:
    case opcode_t::ret_void:
    case opcode_t::unreachable:
      break;
    default:
      if (index + 1 < count) {
        successors[index].push_back(index + 1);
      }
      break;
    }
    std::sort(successors[index].begin(), successors[index].end());
    successors[index].erase(
        std::unique(successors[index].begin(), successors[index].end()),
        successors[index].end());
  }

  bool changed = true;
  while (changed) {
    changed = false;
    for (std::size_t reverse = count; reverse > 0; --reverse) {
      const std::size_t index = reverse - 1;

      std::set<std::uint32_t> out;
      for (const std::size_t successor : successors[index]) {
        out.insert(result.live_in[successor].begin(),
                   result.live_in[successor].end());
      }
      if (out != result.live_out[index]) {
        result.live_out[index] = std::move(out);
        changed = true;
      }

      std::set<std::uint32_t> in = result.live_out[index];
      if (const auto def = instruction_def(function.instructions[index])) {
        in.erase(*def);
      }
      for (const std::uint32_t use :
           instruction_uses(function.instructions[index])) {
        in.insert(use);
      }
      if (in != result.live_in[index]) {
        result.live_in[index] = std::move(in);
        changed = true;
      }
    }
  }

  return result;
}

void remove_dead_instructions(function_t &function,
                              optimization_stats_t &stats) {
  for (;;) {
    const liveness_t liveness = compute_liveness(function);
    std::vector<bool> remove(function.instructions.size(), false);
    std::size_t removed = 0;

    for (std::size_t index = 0; index < function.instructions.size(); ++index) {
      const instruction_t &instruction = function.instructions[index];
      if (!is_pure(instruction.opcode) || !has_destination(instruction.opcode)) {
        continue;
      }
      if (instruction.dest.kind != location_t::kind_t::vreg) {
        continue;
      }
      if (liveness.live_out[index].count(instruction.dest.vreg) == 0) {
        remove[index] = true;
        ++removed;
      }
    }

    if (removed == 0) {
      break;
    }

    std::vector<instruction_t> kept;
    kept.reserve(function.instructions.size() - removed);
    for (std::size_t index = 0; index < function.instructions.size(); ++index) {
      if (!remove[index]) {
        kept.push_back(std::move(function.instructions[index]));
      }
    }
    function.instructions = std::move(kept);
    stats.dead_instructions_removed += removed;
  }
}

void optimize_function(function_t &function, optimization_stats_t &stats) {
  stats.instructions_before += function.instructions.size();
  stats.frame_bytes_before += function.frame_size;
  stats.home_slots_before += function.vregs.size();

  std::size_t call_count = 0;
  for (const instruction_t &instruction : function.instructions) {
    if (instruction.opcode == opcode_t::call) {
      ++call_count;
    }
  }
  stats.call_saves_before += call_count * std::min(
      physical_register_count, function.vregs.size());

  remove_dead_instructions(function, stats);

  const liveness_t liveness = compute_liveness(function);

  // Частота использования vreg'ов: чтения и записи в инструкциях.
  std::vector<std::size_t> scores(function.vregs.size(), 0);
  for (const instruction_t &instruction : function.instructions) {
    for (const std::uint32_t use : instruction_uses(instruction)) {
      if (use < scores.size()) {
        ++scores[use];
      }
    }
    if (const auto def = instruction_def(instruction)) {
      if (*def < scores.size()) {
        ++scores[*def];
      }
    }
  }

  // Выбираем до 14 самых часто используемых vreg'ов под физические регистры.
  std::vector<std::uint32_t> order(function.vregs.size());
  for (std::size_t index = 0; index < order.size(); ++index) {
    order[index] = static_cast<std::uint32_t>(index);
  }
  std::stable_sort(order.begin(), order.end(),
                   [&](std::uint32_t left, std::uint32_t right) {
                     if (scores[left] != scores[right]) {
                       return scores[left] > scores[right];
                     }
                     return left < right;
                   });

  for (vreg_t &vreg : function.vregs) {
    vreg.physical_register.reset();
  }

  std::size_t assigned = 0;
  for (const std::uint32_t id : order) {
    if (assigned >= physical_register_count || scores[id] == 0) {
      break;
    }
    function.vregs[id].physical_register =
        static_cast<std::uint32_t>(assigned);
    ++assigned;
  }

  function.save_all_vregs_on_call = false;
  std::unordered_set<std::uint32_t> live_across_call;

  for (std::size_t index = 0; index < function.instructions.size(); ++index) {
    instruction_t &instruction = function.instructions[index];
    if (instruction.opcode != opcode_t::call) {
      continue;
    }

    std::set<std::uint32_t> live = liveness.live_out[index];
    if (const auto result = instruction_def(instruction)) {
      live.erase(*result);
    }

    instruction.saved_vregs.clear();
    for (const std::uint32_t id : live) {
      if (id >= function.vregs.size() ||
          !function.vregs[id].physical_register.has_value()) {
        continue;
      }
      instruction.saved_vregs.push_back(id);
      live_across_call.insert(id);
      ++stats.call_saves_after;
    }
    std::sort(instruction.saved_vregs.begin(),
              instruction.saved_vregs.end());
  }

  // Перекладываем домашние слоты: памяти требуют spill-регистры и
  // физические регистры, живущие через вызовы.
  std::uint64_t next_offset = function.vreg_home_base;
  for (vreg_t &vreg : function.vregs) {
    const bool need_home = !vreg.physical_register.has_value() ||
                           live_across_call.count(vreg.id) != 0;
    if (need_home) {
      vreg.home_offset = next_offset;
      next_offset += 8;
      ++stats.home_slots_after;
    } else {
      vreg.home_offset = 0;
    }
    if (vreg.physical_register) {
      ++stats.physical_vregs;
    } else {
      ++stats.spilled_vregs;
    }
  }

  function.frame_size = next_offset;
  function.locals_size =
      next_offset >= function.argument_area_size
          ? next_offset - function.argument_area_size
          : 0;
  stats.instructions_after += function.instructions.size();
  stats.frame_bytes_after += function.frame_size;
}

} // namespace

optimization_stats_t optimize_program(program_t &program) {
  optimization_stats_t stats;
  for (function_t &function : program.functions) {
    optimize_function(function, stats);
  }
  return stats;
}

} // namespace lir
