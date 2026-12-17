#pragma once

#include "frontend/ast.hpp"
#include "frontend/token.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace frontend {

// Рекурсивный спуск по потоку токенов. Парсер не хранит ссылку на исходный
// текст: все сообщения строятся по токенам, а строку для диагностики добавляет
// вызывающая сторона.
class parser_t {
public:
  explicit parser_t(std::vector<token_t> tokens);

  std::unique_ptr<program_t> parse_program();

private:
  const token_t &peek(std::size_t ahead = 0) const;
  const token_t &previous() const;
  const token_t &advance();
  bool check(token_kind_t kind) const;
  bool match(token_kind_t kind);
  const token_t &expect(token_kind_t kind, std::string_view description);

  [[noreturn]] void error(std::string message) const;
  [[noreturn]] void error_at(source_span_t span, std::string message) const;

  std::unique_ptr<function_decl_t> parse_function();
  type_ptr parse_type();
  block_ptr parse_block();
  stmt_ptr parse_statement();
  std::unique_ptr<if_stmt_t> parse_if_statement();

  expr_ptr parse_expression();
  expr_ptr parse_assignment();
  expr_ptr parse_binary_expression(int minimum_precedence);
  expr_ptr parse_unary_expression();
  expr_ptr parse_postfix_expression();
  expr_ptr parse_primary_expression();

  std::uint64_t parse_integer_value(const token_t &token) const;

  std::vector<token_t> tokens_;
  std::size_t position_ = 0;
};

// Удобная обёртка для тестов и CLI: лексический анализ + синтаксический анализ.
std::unique_ptr<program_t> parse_source(std::string_view source);

} // namespace frontend
