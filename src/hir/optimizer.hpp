#pragma once

#include "hir/hir.hpp"

#include <cstddef>

namespace hir {

struct optimization_stats_t {
  std::size_t operations_before = 0;
  std::size_t operations_after = 0;
  std::size_t objects_before = 0;
  std::size_t objects_after = 0;
  std::size_t blocks_before = 0;
  std::size_t blocks_after = 0;

  std::size_t constants_folded = 0;
  std::size_t algebraic_simplified = 0;
  std::size_t branches_folded = 0;
  std::size_t constants_propagated = 0;
  std::size_t copies_propagated = 0;
  std::size_t dead_operations_removed = 0;
  std::size_t unreachable_blocks_removed = 0;
  std::size_t objects_removed = 0;
};

// Оптимизирует HIR: сворачивание и распространение констант, локальное
// распространение копий, алгебраические упрощения, strength reduction,
// удаление недостижимых блоков, мёртвого кода и неиспользуемых объектов.
optimization_stats_t
optimize_translation_unit(translation_unit_t &unit);

} // namespace hir
