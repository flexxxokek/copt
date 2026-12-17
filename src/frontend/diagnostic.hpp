#pragma once

#include "source.hpp"

#include <stdexcept>
#include <string>
#include <string_view>

namespace frontend {

enum class diagnostic_kind_t { lexical, syntax, semantic, hir };

// Единое описание ошибки фронтенда. Семантических ошибок на этом этапе нет,
// поэтому вид ограничен лексикой и синтаксисом.
struct diagnostic_t {
  diagnostic_kind_t kind = diagnostic_kind_t::syntax;
  std::string message;
  source_span_t span;
};

// Исключение, которое бросают лексер и парсер. Используется исключение, а не
// «код возврата», чтобы не протаскивать проверки через каждый вызов рекурсивного
// спуска: при первой ошибке разбор прекращается, а CLI печатает диагностику.
class frontend_error_t : public std::runtime_error {
public:
  explicit frontend_error_t(diagnostic_t diagnostic)
      : std::runtime_error(diagnostic.message), diagnostic_(std::move(diagnostic)) {
  }

  const diagnostic_t &diagnostic() const noexcept { return diagnostic_; }

private:
  diagnostic_t diagnostic_;
};

// Форматирует ошибку в стиле компиляторов:
//   file:line:column: lexical error: ...
//   <строка источника>
//        ^
std::string format_diagnostic(std::string_view source, std::string_view filename,
                              const diagnostic_t &diagnostic);

} // namespace frontend
