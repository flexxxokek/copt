#pragma once

#include "lir/lir.hpp"

#include <string>

namespace codegen {

// Кодогенерация LIR в C-файл, который использует pseudo_asm.h и компилируется
// chibicc. Все функции имеют сигнатуру void f(void), аргументы передаются
// через регистры/память, операции выражаются макросами псевдоассемблера.
std::string generate_c(const lir::program_t &program);

} // namespace codegen
