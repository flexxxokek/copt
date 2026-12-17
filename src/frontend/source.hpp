#pragma once

#include <cstddef>
#include <cstdint>

namespace frontend {

// Позиция в исходном файле. offset используется для точного указания места,
// line/column (обе с единицы) — для сообщений об ошибках.
struct source_location_t {
  std::size_t offset = 0;
  std::uint32_t line = 1;
  std::uint32_t column = 1;
};

// Полуинтервал [begin, end): end указывает на символ сразу после конструкции.
struct source_span_t {
  source_location_t begin;
  source_location_t end;
};

inline source_span_t merge_spans(const source_span_t &first,
                                 const source_span_t &second) {
  return source_span_t{first.begin, second.end};
}

} // namespace frontend
