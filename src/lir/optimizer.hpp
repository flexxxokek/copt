#pragma once

#include "lir/lir.hpp"

#include <cstddef>

namespace lir {

struct optimization_stats_t {
  std::size_t instructions_before = 0;
  std::size_t instructions_after = 0;
  std::size_t dead_instructions_removed = 0;
  std::size_t frame_bytes_before = 0;
  std::size_t frame_bytes_after = 0;
  std::size_t home_slots_before = 0;
  std::size_t home_slots_after = 0;
  std::size_t call_saves_before = 0;
  std::size_t call_saves_after = 0;
  std::size_t physical_vregs = 0;
  std::size_t spilled_vregs = 0;
};

// Оптимизирует LIR: удаляет мёртвые инструкции, распределяет физические
// регистры по частоте использования, сохраняет вокруг вызовов только живые
// регистры и перекладывает домашние слоты (spill/save) кадра.
optimization_stats_t optimize_program(program_t &program);

} // namespace lir
