#pragma once

#include "source.hpp"

#include <string>
#include <string_view>

namespace frontend {

// Все лексемы языка. Ключевые слова выделены отдельно, чтобы парсер не сравнивал
// строки: классификация выполняется один раз в лексере.
enum class token_kind_t {
  end_of_file,
  identifier,
  integer_literal,
  string_literal,
  char_literal,

  keyword_fn,
  keyword_let,
  keyword_if,
  keyword_elif,
  keyword_else,
  keyword_while,
  keyword_return,
  keyword_break,
  keyword_continue,
  keyword_true,
  keyword_false,
  keyword_ptr,

  left_paren,
  right_paren,
  left_brace,
  right_brace,
  left_bracket,
  right_bracket,

  semicolon,
  comma,
  colon,
  dot,
  arrow,

  plus,
  minus,
  star,
  slash,
  percent,
  ampersand,
  pipe,
  caret,
  tilde,
  bang,

  assign,
  equal,
  not_equal,
  less,
  less_equal,
  greater,
  greater_equal,
  shift_left,
  shift_right,
  logical_and,
  logical_or,

  plus_assign,
  minus_assign,
  star_assign,
  slash_assign,
  percent_assign,
  ampersand_assign,
  pipe_assign,
  caret_assign,
  shift_left_assign,
  shift_right_assign
};

struct token_t {
  token_kind_t kind = token_kind_t::end_of_file;
  // Исходная лексема. Для строк и символов здесь сохраняются кавычки, чтобы
  // диагностика показывала текст программы без искажений.
  std::string text;
  // Декодированное значение строкового или символьного литерала. Для остальных
  // лексем пусто.
  std::string value;
  source_span_t span;
};

std::string_view token_kind_name(token_kind_t kind);

} // namespace frontend
