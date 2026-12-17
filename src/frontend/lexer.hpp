#pragma once

#include "frontend/diagnostic.hpp"
#include "frontend/token.hpp"

#include <cstddef>
#include <string_view>
#include <vector>

namespace frontend {

// Лексер работает за один проход по исходному тексту. Результат всегда
// заканчивается токеном end_of_file, что упрощает парсер.
class lexer_t {
public:
  explicit lexer_t(std::string_view source);

  std::vector<token_t> tokenize();

private:
  bool at_end() const noexcept;
  char peek(std::size_t ahead = 0) const noexcept;
  char advance();
  bool match(char expected);
  bool match(std::string_view expected);

  source_location_t location() const noexcept { return location_; }
  source_span_t span_from(source_location_t begin) const noexcept {
    return source_span_t{begin, location_};
  }

  void skip_whitespace_and_comments();
  token_t make_token(token_kind_t kind, source_location_t begin,
                     std::string text = {}, std::string value = {}) const;

  token_t lex_identifier_or_keyword();
  token_t lex_number();
  token_t lex_string();
  token_t lex_char();
  token_t lex_operator();

  char decode_escape(source_location_t literal_begin);
  [[noreturn]] void error(source_location_t begin, std::string message) const;

  std::string_view source_;
  std::size_t offset_ = 0;
  source_location_t location_;
};

} // namespace frontend
