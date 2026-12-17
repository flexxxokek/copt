#include "hir/optimizer.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace hir {
namespace {

using frontend::semantic_type_t;
using frontend::sem_type_ptr;

bool is_integer(const sem_type_ptr &type) {
  return frontend::is_integer_type(type);
}

bool is_bool(const sem_type_ptr &type) {
  return type && type->kind == semantic_type_t::kind_t::boolean;
}

bool is_char(const sem_type_ptr &type) {
  return type && type->kind == semantic_type_t::kind_t::character;
}

std::optional<std::uint64_t> constant_bits(const constant_t &constant) {
  if (std::holds_alternative<std::uint64_t>(constant.value)) {
    return std::get<std::uint64_t>(constant.value);
  }
  if (std::holds_alternative<bool>(constant.value)) {
    return std::get<bool>(constant.value) ? 1ULL : 0ULL;
  }
  if (std::holds_alternative<char>(constant.value)) {
    return static_cast<std::uint64_t>(
        static_cast<unsigned char>(std::get<char>(constant.value)));
  }
  return std::nullopt;
}

constant_t make_constant(const sem_type_ptr &type, std::uint64_t bits) {
  constant_t constant;
  constant.type = type;
  if (is_bool(type)) {
    constant.value = bits != 0;
  } else if (is_char(type)) {
    constant.value = static_cast<char>(static_cast<unsigned char>(bits));
  } else {
    constant.value = bits;
  }
  return constant;
}

sem_type_ptr make_i32_type() {
  auto type = std::make_shared<semantic_type_t>();
  type->kind = semantic_type_t::kind_t::i32;
  return type;
}

bool value_equal(const value_t &left, const value_t &right) {
  if (left.kind != right.kind) {
    return false;
  }
  if (left.kind == value_t::kind_t::object) {
    return left.object == right.object;
  }
  if (!frontend::same_type(left.constant.type, right.constant.type)) {
    return false;
  }
  const auto left_bits = constant_bits(left.constant);
  const auto right_bits = constant_bits(right.constant);
  return left_bits && right_bits && *left_bits == *right_bits;
}

bool is_pure_operation(operation_kind_t kind) {
  switch (kind) {
  case operation_kind_t::constant:
  case operation_kind_t::copy:
  case operation_kind_t::negate:
  case operation_kind_t::bit_not:
  case operation_kind_t::logical_not:
  case operation_kind_t::add:
  case operation_kind_t::subtract:
  case operation_kind_t::multiply:
  case operation_kind_t::divide:
  case operation_kind_t::remainder:
  case operation_kind_t::bit_and:
  case operation_kind_t::bit_or:
  case operation_kind_t::bit_xor:
  case operation_kind_t::shift_left:
  case operation_kind_t::shift_right:
  case operation_kind_t::equal:
  case operation_kind_t::not_equal:
  case operation_kind_t::less:
  case operation_kind_t::less_equal:
  case operation_kind_t::greater:
  case operation_kind_t::greater_equal:
  case operation_kind_t::logical_and:
  case operation_kind_t::logical_or:
  case operation_kind_t::address_of:
  case operation_kind_t::load:
  case operation_kind_t::element_ptr:
  case operation_kind_t::array_element_ptr:
  case operation_kind_t::cast:
    return true;
  default:
    return false;
  }
}

bool is_power_of_two(std::uint64_t value) {
  return value != 0 && (value & (value - 1)) == 0;
}

unsigned log2_power_of_two(std::uint64_t value) {
  unsigned shift = 0;
  while ((value >> 1) != 0) {
    value >>= 1;
    ++shift;
  }
  return shift;
}

using env_t = std::unordered_map<object_id_t, value_t>;

value_t resolve_value(const value_t &input, const env_t &env) {
  value_t value = input;
  std::size_t guard = 0;
  while (value.kind == value_t::kind_t::object &&
         guard++ < env.size() + 1) {
    const auto found = env.find(value.object);
    if (found == env.end()) {
      break;
    }
    value = found->second;
  }
  return value;
}

void invalidate_object(env_t &env, object_id_t object) {
  env.erase(object);
  for (auto it = env.begin(); it != env.end();) {
    if (it->second.kind == value_t::kind_t::object &&
        it->second.object == object) {
      it = env.erase(it);
    } else {
      ++it;
    }
  }
}

void invalidate_escaping(env_t &env,
                         const std::unordered_set<object_id_t> &escaping) {
  for (auto it = env.begin(); it != env.end();) {
    const bool key_escapes = escaping.count(it->first) != 0;
    const bool value_escapes =
        it->second.kind == value_t::kind_t::object &&
        escaping.count(it->second.object) != 0;
    if (key_escapes || value_escapes) {
      it = env.erase(it);
    } else {
      ++it;
    }
  }
}

std::optional<std::uint64_t>
evaluate_operation(const operation_t &operation,
                   const std::vector<std::uint64_t> &operands) {
  const auto unary = [&](auto &&fn) -> std::optional<std::uint64_t> {
    return fn(operands[0]);
  };
  const auto binary = [&](auto &&fn) -> std::optional<std::uint64_t> {
    return fn(operands[0], operands[1]);
  };

  switch (operation.kind) {
  case operation_kind_t::negate:
    return unary([](std::uint64_t a) { return 0ULL - a; });
  case operation_kind_t::bit_not:
    return unary([](std::uint64_t a) { return ~a; });
  case operation_kind_t::logical_not:
    return unary([](std::uint64_t a) { return a == 0 ? 1ULL : 0ULL; });
  case operation_kind_t::add:
    return binary([](std::uint64_t a, std::uint64_t b) { return a + b; });
  case operation_kind_t::subtract:
    return binary([](std::uint64_t a, std::uint64_t b) { return a - b; });
  case operation_kind_t::multiply:
    return binary([](std::uint64_t a, std::uint64_t b) { return a * b; });
  case operation_kind_t::divide:
    return binary([](std::uint64_t a, std::uint64_t b)
                      -> std::optional<std::uint64_t> {
      if (b == 0) {
        return std::nullopt;
      }
      return a / b;
    });
  case operation_kind_t::remainder:
    return binary([](std::uint64_t a, std::uint64_t b)
                      -> std::optional<std::uint64_t> {
      if (b == 0) {
        return std::nullopt;
      }
      return a % b;
    });
  case operation_kind_t::bit_and:
    return binary([](std::uint64_t a, std::uint64_t b) { return a & b; });
  case operation_kind_t::bit_or:
    return binary([](std::uint64_t a, std::uint64_t b) { return a | b; });
  case operation_kind_t::bit_xor:
    return binary([](std::uint64_t a, std::uint64_t b) { return a ^ b; });
  case operation_kind_t::shift_left:
    return binary([](std::uint64_t a, std::uint64_t b)
                      -> std::optional<std::uint64_t> {
      if (b >= 64) {
        return std::nullopt;
      }
      return a << b;
    });
  case operation_kind_t::shift_right:
    return binary([](std::uint64_t a, std::uint64_t b)
                      -> std::optional<std::uint64_t> {
      if (b >= 64) {
        return std::nullopt;
      }
      return a >> b;
    });
  case operation_kind_t::equal:
    return binary(
        [](std::uint64_t a, std::uint64_t b) { return a == b ? 1ULL : 0ULL; });
  case operation_kind_t::not_equal:
    return binary(
        [](std::uint64_t a, std::uint64_t b) { return a != b ? 1ULL : 0ULL; });
  case operation_kind_t::less:
    return binary(
        [](std::uint64_t a, std::uint64_t b) { return a < b ? 1ULL : 0ULL; });
  case operation_kind_t::less_equal:
    return binary(
        [](std::uint64_t a, std::uint64_t b) { return a <= b ? 1ULL : 0ULL; });
  case operation_kind_t::greater:
    return binary(
        [](std::uint64_t a, std::uint64_t b) { return a > b ? 1ULL : 0ULL; });
  case operation_kind_t::greater_equal:
    return binary(
        [](std::uint64_t a, std::uint64_t b) { return a >= b ? 1ULL : 0ULL; });
  case operation_kind_t::logical_and:
    return binary([](std::uint64_t a, std::uint64_t b)
                      { return (a != 0 && b != 0) ? 1ULL : 0ULL; });
  case operation_kind_t::logical_or:
    return binary([](std::uint64_t a, std::uint64_t b)
                      { return (a != 0 || b != 0) ? 1ULL : 0ULL; });
  default:
    return std::nullopt;
  }
}

struct function_pass_t {
  function_t &function;
  optimization_stats_t &stats;
  std::unordered_set<object_id_t> escaping;

  function_pass_t(function_t &target, optimization_stats_t &pass_stats)
      : function(target), stats(pass_stats) {}

  void collect_escaping() {
    escaping.clear();
    for (const operation_t &operation : function.operations) {
      if (operation.kind == operation_kind_t::address_of &&
          operation.args[0] &&
          operation.args[0]->kind == value_t::kind_t::object) {
        escaping.insert(operation.args[0]->object);
      }
    }
  }

  void rewrite_operation_values(operation_t &operation, const env_t &env,
                                bool &changed) {
    for (auto &argument : operation.args) {
      if (!argument) {
        continue;
      }
      const value_t resolved = resolve_value(*argument, env);
      if (!value_equal(*argument, resolved)) {
        *argument = resolved;
        if (resolved.kind == value_t::kind_t::object) {
          ++stats.copies_propagated;
        } else {
          ++stats.constants_propagated;
        }
        changed = true;
      }
    }
    for (value_t &argument : operation.variadic_args) {
      const value_t resolved = resolve_value(argument, env);
      if (!value_equal(argument, resolved)) {
        argument = resolved;
        if (resolved.kind == value_t::kind_t::object) {
          ++stats.copies_propagated;
        } else {
          ++stats.constants_propagated;
        }
        changed = true;
      }
    }
  }

  void replace_with_constant(operation_t &operation,
                             const constant_t &constant, env_t &env,
                             bool &changed) {
    operation.kind = operation_kind_t::constant;
    operation.constant = constant;
    for (auto &argument : operation.args) {
      argument.reset();
    }
    operation.variadic_args.clear();
    operation.label = invalid_label_id;
    operation.target = invalid_label_id;
    operation.true_target = invalid_label_id;
    operation.false_target = invalid_label_id;
    operation.call_name.clear();
    ++stats.constants_folded;
    changed = true;

    if (operation.result && !escaping.count(*operation.result)) {
      invalidate_object(env, *operation.result);
      env[*operation.result] = value_t::from_constant(constant);
    }
  }

  void replace_with_value(operation_t &operation, const value_t &value,
                          env_t &env, bool &changed) {
    operation.kind = operation_kind_t::copy;
    for (auto &argument : operation.args) {
      argument.reset();
    }
    operation.args[0] = value;
    operation.variadic_args.clear();
    operation.label = invalid_label_id;
    operation.target = invalid_label_id;
    operation.true_target = invalid_label_id;
    operation.false_target = invalid_label_id;
    operation.call_name.clear();
    ++stats.algebraic_simplified;
    changed = true;

    if (operation.result && !escaping.count(*operation.result)) {
      invalidate_object(env, *operation.result);
      env[*operation.result] = value;
    }
  }

  std::optional<value_t>
  simplify_operation(const operation_t &operation,
                     const sem_type_ptr &result_type) {
    const auto &args = operation.args;
    const value_t *left = args[0] ? &*args[0] : nullptr;
    const value_t *right = args[1] ? &*args[1] : nullptr;
    const auto left_bits =
        left && left->kind == value_t::kind_t::constant
            ? constant_bits(left->constant)
            : std::nullopt;
    const auto right_bits =
        right && right->kind == value_t::kind_t::constant
            ? constant_bits(right->constant)
            : std::nullopt;

    const auto zero = [&]() {
      return value_t::from_constant(make_constant(result_type, 0));
    };
    const auto one = [&]() {
      return value_t::from_constant(make_constant(result_type, 1));
    };

    switch (operation.kind) {
    case operation_kind_t::copy:
    case operation_kind_t::constant:
      return std::nullopt;

    case operation_kind_t::add:
      if (right_bits && *right_bits == 0) {
        return *left;
      }
      if (left_bits && *left_bits == 0) {
        return *right;
      }
      break;

    case operation_kind_t::subtract:
      if (right_bits && *right_bits == 0) {
        return *left;
      }
      if (left && right && value_equal(*left, *right) &&
          is_integer(result_type)) {
        return zero();
      }
      break;

    case operation_kind_t::multiply:
      if ((left_bits && *left_bits == 0) ||
          (right_bits && *right_bits == 0)) {
        return zero();
      }
      if (right_bits && *right_bits == 1) {
        return *left;
      }
      if (left_bits && *left_bits == 1) {
        return *right;
      }
      break;

    case operation_kind_t::divide:
      if (right_bits && *right_bits == 1) {
        return *left;
      }
      break;

    case operation_kind_t::remainder:
      if (right_bits && *right_bits == 1) {
        return zero();
      }
      if (left && right && value_equal(*left, *right)) {
        return zero();
      }
      break;

    case operation_kind_t::bit_and:
      if (left_bits && *left_bits == 0) {
        return zero();
      }
      if (right_bits && *right_bits == 0) {
        return zero();
      }
      if (left_bits && *left_bits == ~std::uint64_t{0}) {
        return *right;
      }
      if (right_bits && *right_bits == ~std::uint64_t{0}) {
        return *left;
      }
      if (left && right && value_equal(*left, *right)) {
        return *left;
      }
      break;

    case operation_kind_t::bit_or:
      if (right_bits && *right_bits == 0) {
        return *left;
      }
      if (left_bits && *left_bits == 0) {
        return *right;
      }
      if (left && right && value_equal(*left, *right)) {
        return *left;
      }
      break;

    case operation_kind_t::bit_xor:
      if (right_bits && *right_bits == 0) {
        return *left;
      }
      if (left_bits && *left_bits == 0) {
        return *right;
      }
      if (left && right && value_equal(*left, *right)) {
        return zero();
      }
      break;

    case operation_kind_t::shift_left:
    case operation_kind_t::shift_right:
      if (right_bits && *right_bits == 0) {
        return *left;
      }
      break;

    case operation_kind_t::equal:
    case operation_kind_t::less_equal:
    case operation_kind_t::greater_equal:
      if (left && right && value_equal(*left, *right)) {
        return one();
      }
      break;

    case operation_kind_t::not_equal:
    case operation_kind_t::less:
    case operation_kind_t::greater:
      if (left && right && value_equal(*left, *right)) {
        return zero();
      }
      break;

    case operation_kind_t::logical_and:
      if ((right_bits && *right_bits == 0) ||
          (left_bits && *left_bits == 0)) {
        return zero();
      }
      if (right_bits && *right_bits != 0) {
        return *left;
      }
      if (left_bits && *left_bits != 0) {
        return *right;
      }
      if (left && right && value_equal(*left, *right)) {
        return *left;
      }
      break;

    case operation_kind_t::logical_or:
      if ((right_bits && *right_bits != 0) ||
          (left_bits && *left_bits != 0)) {
        return one();
      }
      if (right_bits && *right_bits == 0) {
        return *left;
      }
      if (left_bits && *left_bits == 0) {
        return *right;
      }
      if (left && right && value_equal(*left, *right)) {
        return *left;
      }
      break;

    default:
      break;
    }
    return std::nullopt;
  }

  bool try_strength_reduction(operation_t &operation) {
    if (!operation.result) {
      return false;
    }
    const sem_type_ptr result_type = function.object(*operation.result).type;
    if (!is_integer(result_type)) {
      return false;
    }

    if (operation.kind == operation_kind_t::multiply) {
      value_t *left = operation.args[0] ? &*operation.args[0] : nullptr;
      value_t *right = operation.args[1] ? &*operation.args[1] : nullptr;
      if (!left || !right) {
        return false;
      }
      std::optional<std::uint64_t> bits;
      if (right->kind == value_t::kind_t::constant) {
        bits = constant_bits(right->constant);
      } else if (left->kind == value_t::kind_t::constant) {
        bits = constant_bits(left->constant);
        if (bits) {
          std::swap(*left, *right);
        }
      }
      if (!bits || *bits <= 1 || !is_power_of_two(*bits)) {
        return false;
      }
      const unsigned shift = log2_power_of_two(*bits);
      if (shift >= 64) {
        return false;
      }
      operation.kind = operation_kind_t::shift_left;
      operation.args[1] =
          value_t::from_constant(make_constant(make_i32_type(), shift));
      ++stats.algebraic_simplified;
      return true;
    }

    if (operation.kind == operation_kind_t::divide ||
        operation.kind == operation_kind_t::remainder) {
      value_t *right = operation.args[1] ? &*operation.args[1] : nullptr;
      if (!right || right->kind != value_t::kind_t::constant) {
        return false;
      }
      const auto bits = constant_bits(right->constant);
      if (!bits || *bits <= 1 || !is_power_of_two(*bits)) {
        return false;
      }
      const unsigned shift = log2_power_of_two(*bits);
      if (shift >= 64) {
        return false;
      }
      if (operation.kind == operation_kind_t::divide) {
        operation.kind = operation_kind_t::shift_right;
        operation.args[1] =
            value_t::from_constant(make_constant(make_i32_type(), shift));
      } else {
        operation.kind = operation_kind_t::bit_and;
        operation.args[1] =
            value_t::from_constant(make_constant(result_type, *bits - 1));
      }
      ++stats.algebraic_simplified;
      return true;
    }

    return false;
  }

  bool fold_and_propagate() {
    collect_escaping();
    bool changed = false;

    for (const basic_block_t &block : function.cfg.blocks) {
      env_t env;

      for (const std::size_t index : block.operations) {
        if (index >= function.operations.size()) {
          continue;
        }
        operation_t &operation = function.operations[index];

        rewrite_operation_values(operation, env, changed);

        if (operation.result) {
          invalidate_object(env, *operation.result);
        }

        switch (operation.kind) {
        case operation_kind_t::constant: {
          if (operation.result && !escaping.count(*operation.result)) {
            env[*operation.result] =
                value_t::from_constant(operation.constant);
          }
          break;
        }

        case operation_kind_t::copy: {
          if (operation.args[0] && operation.result &&
              !escaping.count(*operation.result)) {
            env[*operation.result] = *operation.args[0];
          }
          break;
        }

        case operation_kind_t::negate:
        case operation_kind_t::bit_not:
        case operation_kind_t::logical_not:
        case operation_kind_t::add:
        case operation_kind_t::subtract:
        case operation_kind_t::multiply:
        case operation_kind_t::divide:
        case operation_kind_t::remainder:
        case operation_kind_t::bit_and:
        case operation_kind_t::bit_or:
        case operation_kind_t::bit_xor:
        case operation_kind_t::shift_left:
        case operation_kind_t::shift_right:
        case operation_kind_t::equal:
        case operation_kind_t::not_equal:
        case operation_kind_t::less:
        case operation_kind_t::less_equal:
        case operation_kind_t::greater:
        case operation_kind_t::greater_equal:
        case operation_kind_t::logical_and:
        case operation_kind_t::logical_or: {
          if (!operation.result) {
            break;
          }
          const sem_type_ptr result_type =
              function.object(*operation.result).type;

          const std::size_t arity =
              (operation.kind == operation_kind_t::negate ||
               operation.kind == operation_kind_t::bit_not ||
               operation.kind == operation_kind_t::logical_not)
                  ? 1
                  : 2;
          std::vector<std::uint64_t> operand_bits;
          bool all_constant = true;
          for (std::size_t position = 0; position < arity; ++position) {
            if (!operation.args[position] ||
                operation.args[position]->kind !=
                    value_t::kind_t::constant) {
              all_constant = false;
              break;
            }
            const auto bits =
                constant_bits(operation.args[position]->constant);
            if (!bits) {
              all_constant = false;
              break;
            }
            operand_bits.push_back(*bits);
          }

          if (all_constant) {
            const auto result = evaluate_operation(operation, operand_bits);
            if (result) {
              replace_with_constant(
                  operation, make_constant(result_type, *result), env,
                  changed);
              break;
            }
          }

          if (const auto simplified =
                  simplify_operation(operation, result_type)) {
            replace_with_value(operation, *simplified, env, changed);
            break;
          }

          if (try_strength_reduction(operation)) {
            changed = true;
          }
          break;
        }

        case operation_kind_t::address_of: {
          if (operation.args[0] &&
              operation.args[0]->kind == value_t::kind_t::object) {
            const object_id_t object = operation.args[0]->object;
            escaping.insert(object);
            invalidate_object(env, object);
          }
          break;
        }

        case operation_kind_t::store:
        case operation_kind_t::call: {
          invalidate_escaping(env, escaping);
          break;
        }

        case operation_kind_t::branch: {
          if (operation.args[0] &&
              operation.args[0]->kind == value_t::kind_t::constant) {
            const auto bits = constant_bits(operation.args[0]->constant);
            if (bits) {
              const label_id_t target =
                  *bits != 0 ? operation.true_target
                             : operation.false_target;
              operation.kind = operation_kind_t::jump;
              operation.args[0].reset();
              operation.target = target;
              operation.true_target = invalid_label_id;
              operation.false_target = invalid_label_id;
              ++stats.branches_folded;
              changed = true;
            }
          } else if (operation.true_target == operation.false_target) {
            operation.kind = operation_kind_t::jump;
            operation.args[0].reset();
            operation.target = operation.true_target;
            operation.true_target = invalid_label_id;
            operation.false_target = invalid_label_id;
            ++stats.branches_folded;
            changed = true;
          }
          break;
        }

        default:
          break;
        }
      }
    }

    return changed;
  }

  bool remove_unreachable() {
    if (function.cfg.blocks.empty()) {
      return false;
    }

    std::unordered_map<label_id_t, std::size_t> block_by_label;
    for (std::size_t index = 0; index < function.cfg.blocks.size(); ++index) {
      block_by_label[function.cfg.blocks[index].label] = index;
    }

    std::vector<bool> reachable(function.cfg.blocks.size(), false);
    std::vector<label_id_t> worklist;
    worklist.push_back(function.cfg.blocks.front().label);
    reachable.front() = true;

    while (!worklist.empty()) {
      const label_id_t label = worklist.back();
      worklist.pop_back();
      const auto found = block_by_label.find(label);
      if (found == block_by_label.end()) {
        continue;
      }
      const basic_block_t &block = function.cfg.blocks[found->second];
      for (const label_id_t successor : block.successors) {
        const auto next = block_by_label.find(successor);
        if (next == block_by_label.end() || reachable[next->second]) {
          continue;
        }
        reachable[next->second] = true;
        worklist.push_back(successor);
      }
    }

    bool has_unreachable = false;
    for (std::size_t block_index = 0;
         block_index < function.cfg.blocks.size(); ++block_index) {
      if (!reachable[block_index]) {
        has_unreachable = true;
        ++stats.unreachable_blocks_removed;
      }
    }
    if (!has_unreachable) {
      return false;
    }

    std::vector<operation_t> kept;
    kept.reserve(function.operations.size());
    for (std::size_t block_index = 0;
         block_index < function.cfg.blocks.size(); ++block_index) {
      if (!reachable[block_index]) {
        continue;
      }
      for (const std::size_t operation_index :
           function.cfg.blocks[block_index].operations) {
        kept.push_back(std::move(function.operations[operation_index]));
      }
    }
    function.operations = std::move(kept);
    return true;
  }

  bool remove_dead_code() {
    bool any_change = false;
    for (;;) {
      std::vector<bool> used(function.objects.size(), false);
      for (const operation_t &operation : function.operations) {
        for (const auto &argument : operation.args) {
          if (argument && argument->kind == value_t::kind_t::object) {
            used[argument->object] = true;
          }
        }
        for (const value_t &argument : operation.variadic_args) {
          if (argument.kind == value_t::kind_t::object) {
            used[argument.object] = true;
          }
        }
      }

      bool has_dead = false;
      for (const operation_t &operation : function.operations) {
        if (operation.result && is_pure_operation(operation.kind) &&
            !used[*operation.result]) {
          has_dead = true;
          break;
        }
      }
      if (!has_dead) {
        break;
      }

      std::vector<operation_t> kept;
      kept.reserve(function.operations.size());
      for (operation_t &operation : function.operations) {
        if (operation.result && is_pure_operation(operation.kind) &&
            !used[*operation.result]) {
          ++stats.dead_operations_removed;
          continue;
        }
        kept.push_back(std::move(operation));
      }
      any_change = true;
      function.operations = std::move(kept);
    }
    return any_change;
  }

  void compact_objects() {
    const std::size_t old_count = function.objects.size();
    std::vector<bool> used(old_count, false);
    for (const object_id_t parameter : function.parameters) {
      if (parameter >= old_count) {
        return;
      }
      used[parameter] = true;
    }
    for (const operation_t &operation : function.operations) {
      if (operation.result) {
        if (*operation.result >= old_count) {
          return;
        }
        used[*operation.result] = true;
      }
      for (const auto &argument : operation.args) {
        if (argument && argument->kind == value_t::kind_t::object) {
          if (argument->object >= old_count) {
            return;
          }
          used[argument->object] = true;
        }
      }
      for (const value_t &argument : operation.variadic_args) {
        if (argument.kind == value_t::kind_t::object) {
          if (argument.object >= old_count) {
            return;
          }
          used[argument.object] = true;
        }
      }
    }

    std::vector<object_id_t> remap(old_count, invalid_object_id);
    std::vector<object_t> compacted;
    compacted.reserve(old_count);
    for (std::size_t index = 0; index < old_count; ++index) {
      if (!used[index]) {
        continue;
      }
      object_t object = function.objects[index];
      const object_id_t new_id = static_cast<object_id_t>(compacted.size());
      remap[index] = new_id;
      object.id = new_id;
      compacted.push_back(std::move(object));
    }

    for (object_id_t &parameter : function.parameters) {
      parameter = remap[parameter];
    }
    for (operation_t &operation : function.operations) {
      if (operation.result) {
        operation.result = remap[*operation.result];
      }
      for (auto &argument : operation.args) {
        if (argument && argument->kind == value_t::kind_t::object) {
          argument->object = remap[argument->object];
        }
      }
      for (value_t &argument : operation.variadic_args) {
        if (argument.kind == value_t::kind_t::object) {
          argument.object = remap[argument.object];
        }
      }
    }

    stats.objects_removed += old_count - compacted.size();
    function.objects = std::move(compacted);
  }

  void run() {
    if (function.external) {
      return;
    }

    for (int iteration = 0; iteration < 64; ++iteration) {
      bool changed = false;

      if (fold_and_propagate()) {
        changed = true;
        build_cfg(function);
      }
      if (remove_unreachable()) {
        changed = true;
        build_cfg(function);
      }
      if (remove_dead_code()) {
        changed = true;
        build_cfg(function);
      }

      if (!changed) {
        break;
      }
    }

    compact_objects();
  }
};

std::size_t count_operations(const translation_unit_t &unit) {
  std::size_t total = 0;
  for (const function_t &function : unit.functions) {
    if (!function.external) {
      total += function.operations.size();
    }
  }
  return total;
}

std::size_t count_objects(const translation_unit_t &unit) {
  std::size_t total = 0;
  for (const function_t &function : unit.functions) {
    if (!function.external) {
      total += function.objects.size();
    }
  }
  return total;
}

std::size_t count_blocks(const translation_unit_t &unit) {
  std::size_t total = 0;
  for (const function_t &function : unit.functions) {
    if (!function.external) {
      total += function.cfg.blocks.size();
    }
  }
  return total;
}

} // namespace

optimization_stats_t optimize_translation_unit(translation_unit_t &unit) {
  optimization_stats_t stats;
  stats.operations_before = count_operations(unit);
  stats.objects_before = count_objects(unit);
  stats.blocks_before = count_blocks(unit);

  for (function_t &function : unit.functions) {
    function_pass_t pass(function, stats);
    pass.run();
  }

  stats.operations_after = count_operations(unit);
  stats.objects_after = count_objects(unit);
  stats.blocks_after = count_blocks(unit);
  return stats;
}

} // namespace hir
