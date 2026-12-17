#pragma once

#include "frontend/ast.hpp"
#include "frontend/source.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace frontend {

// Семантический тип не зависит от синтаксического представления: алиасы уже
// развёрнуты, а массивы и указатели описаны структурно. Объекты неизменяемы,
// поэтому ими можно безопасно делиться через shared_ptr<const>.
struct semantic_type_t {
  enum class kind_t {
    i8,
    i16,
    i32,
    i64,
    u8,
    u16,
    u32,
    u64,
    boolean,
    character,
    void_type,
    pointer,
    array
  };

  kind_t kind = kind_t::i32;
  std::shared_ptr<const semantic_type_t> element; // pointee или элемент массива
  std::uint64_t array_size = 0;
};

using sem_type_ptr = std::shared_ptr<const semantic_type_t>;

bool is_integer_type(const sem_type_ptr &type);
bool is_scalar_type(const sem_type_ptr &type);
bool same_type(const sem_type_ptr &left, const sem_type_ptr &right);
std::string semantic_type_name(const sem_type_ptr &type);

struct function_info_t {
  std::string name;
  std::vector<std::string> parameter_names;
  std::vector<sem_type_ptr> parameter_types;
  sem_type_ptr return_type;
  source_span_t span;
  bool builtin = false;
};

struct variable_info_t {
  std::string name;
  sem_type_ptr type;
  source_span_t span;
  std::string function_name;
  std::size_t scope_depth = 0;
};

// Тип каждого выражения (временного значения). Хранится и по указателю на узел
// AST, и в порядке обхода — для детерминированной печати.
struct expression_info_t {
  source_span_t span;
  sem_type_ptr type;
};

struct semantic_result_t {
  std::vector<function_info_t> functions;
  std::vector<variable_info_t> variables;
  std::vector<expression_info_t> expressions;
  std::unordered_map<const expr_t *, sem_type_ptr> expression_types;

  // Типы объявлений нужны следующему этапу (HIR), чтобы не разрешать типы
  // повторно: для каждого let и параметра уже известен семантический тип.
  std::unordered_map<const let_stmt_t *, sem_type_ptr> declaration_types;
  std::unordered_map<const parameter_t *, sem_type_ptr> parameter_types;
  std::unordered_map<const function_decl_t *, sem_type_ptr>
      function_return_types;
};

// Выполняет семантический анализ. При ошибке бросает frontend_error_t с
// diagnostic_kind_t::semantic. Указатели в expression_types валидны, пока жив
// AST, переданный в analyze_program.
semantic_result_t analyze_program(const program_t &program);

// Человекочитаемая сводка: сигнатуры, переменные и типы выражений.
std::string format_semantic_result(const semantic_result_t &result);

} // namespace frontend
