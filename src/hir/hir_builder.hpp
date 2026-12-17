#pragma once

#include "frontend/ast.hpp"
#include "frontend/semantic.hpp"
#include "hir/hir.hpp"

namespace hir {

// Генератор HIR из типизированного AST. Семантический результат должен быть
// получен для того же program_t: из него берутся типы выражений и объявлений.
translation_unit_t build_translation_unit(
    const frontend::program_t &program,
    const frontend::semantic_result_t &semantic);

} // namespace hir
