#include "hir/hir.hpp"

#include <stdexcept>
#include <string>
#include <utility>

namespace hir {
namespace {

operation_t make_label_operation(label_id_t id,
                                 frontend::source_span_t span) {
  operation_t operation;
  operation.kind = operation_kind_t::label;
  operation.label = id;
  operation.span = span;
  return operation;
}

operation_t make_jump_operation(label_id_t target,
                                frontend::source_span_t span) {
  operation_t operation;
  operation.kind = operation_kind_t::jump;
  operation.target = target;
  operation.span = span;
  return operation;
}

operation_t make_unreachable_operation(frontend::source_span_t span) {
  operation_t operation;
  operation.kind = operation_kind_t::unreachable;
  operation.span = span;
  return operation;
}

} // namespace

void build_cfg(function_t &function) {
  if (function.external) {
    function.cfg = cfg_t{};
    return;
  }

  const frontend::source_span_t function_span = function.span;

  if (function.operations.empty() ||
      function.operations.front().kind != operation_kind_t::label) {
    const label_id_t entry =
        function.create_label("L_entry", function_span);
    function.operations.insert(function.operations.begin(),
                               make_label_operation(entry, function_span));
  }

  // 1. После каждого перехода должна начинаться новая метка.
  for (std::size_t index = 0; index < function.operations.size(); ++index) {
    const operation_t &operation = function.operations[index];
    if (!is_terminator(operation.kind)) {
      continue;
    }
    if (index + 1 >= function.operations.size()) {
      continue;
    }
    if (function.operations[index + 1].kind == operation_kind_t::label) {
      continue;
    }

    const label_id_t label_id = function.create_label(
        "L_cfg_" + std::to_string(function.labels.size()), operation.span);
    function.operations.insert(
        function.operations.begin() + static_cast<std::ptrdiff_t>(index + 1),
        make_label_operation(label_id, operation.span));
    ++index; // только что вставленная метка уже обработана
  }

  // 2. Между двумя метками не должно быть «пустого» блока без перехода.
  for (std::size_t index = 1; index < function.operations.size(); ++index) {
    if (function.operations[index].kind != operation_kind_t::label ||
        function.operations[index - 1].kind != operation_kind_t::label) {
      continue;
    }

    const label_id_t target = function.operations[index].label;
    function.operations.insert(
        function.operations.begin() + static_cast<std::ptrdiff_t>(index),
        make_jump_operation(target, function.operations[index].span));
    ++index;
  }

  // 3. Последний блок тоже должен заканчиваться переходом.
  if (!is_terminator(function.operations.back().kind)) {
    function.operations.push_back(
        make_unreachable_operation(function.operations.back().span));
  }

  // 4. Нарезка на базовые блоки.
  function.cfg = cfg_t{};
  std::optional<std::size_t> current_block;

  for (std::size_t index = 0; index < function.operations.size(); ++index) {
    const operation_t &operation = function.operations[index];

    if (operation.kind == operation_kind_t::label) {
      basic_block_t block;
      block.label = operation.label;
      block.operations.push_back(index);
      function.cfg.label_to_block[operation.label] =
          function.cfg.blocks.size();
      function.cfg.blocks.push_back(std::move(block));
      current_block = function.cfg.blocks.size() - 1;
      continue;
    }

    if (!current_block) {
      throw std::logic_error("hir: operation outside of a basic block");
    }

    function.cfg.blocks[*current_block].operations.push_back(index);
    if (is_terminator(operation.kind)) {
      current_block.reset();
    }
  }

  // 5. Второй проход: рёбра по меткам переходов.
  for (basic_block_t &block : function.cfg.blocks) {
    if (block.operations.empty()) {
      continue;
    }

    const operation_t &last =
        function.operations[block.operations.back()];
    const auto add_successor = [&](label_id_t label_id) {
      if (function.cfg.label_to_block.count(label_id) == 0) {
        throw std::logic_error("hir: jump to unknown label");
      }
      block.successors.push_back(label_id);
    };

    switch (last.kind) {
    case operation_kind_t::jump:
      add_successor(last.target);
      break;
    case operation_kind_t::branch:
      add_successor(last.true_target);
      add_successor(last.false_target);
      break;
    case operation_kind_t::return_value:
    case operation_kind_t::return_void:
    case operation_kind_t::unreachable:
      break;
    default:
      throw std::logic_error("hir: basic block does not end with a terminator");
    }
  }
}

} // namespace hir
