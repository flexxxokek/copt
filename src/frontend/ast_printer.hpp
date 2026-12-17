#pragma once

#include "frontend/ast.hpp"

#include <string>

namespace frontend {

// Текстовая печать AST. Дерево печатается с отступами; этот же формат
// используется в тестах, чтобы проверять структуру разбора без привязки к
// бинарному представлению.
std::string print_ast(const program_t &program);

} // namespace frontend
