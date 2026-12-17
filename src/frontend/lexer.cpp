#include "frontend/lexer.hpp"

#include <cctype>
#include <unordered_map>
#include <utility>

namespace frontend {
namespace {

bool is_identifier_start(char character) {
  const auto value = static_cast<unsigned char>(character);
  return std::isalpha(value) != 0 || character == '_';
}

bool is_identifier_continue(char character) {
  const auto value = static_cast<unsigned char>(character);
  return std::isalnum(value) != 0 || character == '_';
}

bool is_decimal_digit(char character) {
  return character >= '0' && character <= '9';
}

bool is_binary_digit(char character) {
  return character == '0' || character == '1';
}

bool is_hex_digit(char character) {
  const auto value = static_cast<unsigned char>(character);
  return std::isxdigit(value) != 0;
}

int hex_digit_value(char character) {
  if (character >= '0' && character <= '9') {
    return character - '0';
  }
  if (character >= 'a' && character <= 'f') {
    return character - 'a' + 10;
  }
  return character - 'A' + 10;
}

const std::unordered_map<std::string, token_kind_t> &keywords() {
  static const std::unordered_map<std::string, token_kind_t> table{
      {"fn", token_kind_t::keyword_fn},
      {"let", token_kind_t::keyword_let},
      {"if", token_kind_t::keyword_if},
      {"elif", token_kind_t::keyword_elif},
      {"else", token_kind_t::keyword_else},
      {"while", token_kind_t::keyword_while},
      {"return", token_kind_t::keyword_return},
      {"break", token_kind_t::keyword_break},
      {"continue", token_kind_t::keyword_continue},
      {"true", token_kind_t::keyword_true},
      {"false", token_kind_t::keyword_false},
      {"ptr", token_kind_t::keyword_ptr},
  };
  return table;
}

} // namespace

lexer_t::lexer_t(std::string_view source) : source_(source) {}

bool lexer_t::at_end() const noexcept { return offset_ >= source_.size(); }

char lexer_t::peek(std::size_t ahead) const noexcept {
  if (offset_ + ahead >= source_.size()) {
    return '\0';
  }
  return source_[offset_ + ahead];
}

char lexer_t::advance() {
  if (at_end()) {
    return '\0';
  }

  const char character = source_[offset_++];
  location_.offset = offset_;
  if (character == '\n') {
    ++location_.line;
    location_.column = 1;
  } else if (character == '\r' && peek() != '\n') {
    // Одиночный \r тоже считается переводом строки; в CRLF строку увеличит \n.
    ++location_.line;
    location_.column = 1;
  } else {
    ++location_.column;
  }
  return character;
}

bool lexer_t::match(char expected) {
  if (peek() != expected) {
    return false;
  }
  advance();
  return true;
}

bool lexer_t::match(std::string_view expected) {
  if (source_.substr(offset_, expected.size()) != expected) {
    return false;
  }
  for (std::size_t i = 0; i < expected.size(); ++i) {
    advance();
  }
  return true;
}

token_t lexer_t::make_token(token_kind_t kind, source_location_t begin,
                            std::string text, std::string value) const {
  return token_t{kind, std::move(text), std::move(value),
                 source_span_t{begin, location_}};
}

void lexer_t::error(source_location_t begin, std::string message) const {
  throw frontend_error_t(diagnostic_t{
      diagnostic_kind_t::lexical, std::move(message),
      source_span_t{begin, location_}});
}

void lexer_t::skip_whitespace_and_comments() {
  while (!at_end()) {
    const char character = peek();
    if (character == ' ' || character == '\t' || character == '\n' ||
        character == '\r' || character == '\f' || character == '\v') {
      advance();
      continue;
    }

    if (character == '/' && peek(1) == '/') {
      advance();
      advance();
      while (!at_end() && peek() != '\n' && peek() != '\r') {
        advance();
      }
      continue;
    }

    if (character == '/' && peek(1) == '*') {
      const source_location_t begin = location();
      advance();
      advance();
      // Блочные комментарии вложенные, как в Rust: это позволяет закомментировать
      // фрагмент, внутри которого уже есть /* ... */.
      std::size_t depth = 1;
      while (depth > 0) {
        if (at_end()) {
          error(begin, "unterminated block comment");
        }
        if (peek() == '/' && peek(1) == '*') {
          advance();
          advance();
          ++depth;
        } else if (peek() == '*' && peek(1) == '/') {
          advance();
          advance();
          --depth;
        } else {
          advance();
        }
      }
      continue;
    }

    break;
  }
}

std::vector<token_t> lexer_t::tokenize() {
  std::vector<token_t> tokens;

  while (true) {
    skip_whitespace_and_comments();
    if (at_end()) {
      const source_location_t finish = location();
      tokens.push_back(token_t{token_kind_t::end_of_file, {}, {},
                               source_span_t{finish, finish}});
      return tokens;
    }

    const char character = peek();
    if (is_identifier_start(character)) {
      tokens.push_back(lex_identifier_or_keyword());
    } else if (is_decimal_digit(character)) {
      tokens.push_back(lex_number());
    } else if (character == '"') {
      tokens.push_back(lex_string());
    } else if (character == '\'') {
      tokens.push_back(lex_char());
    } else {
      tokens.push_back(lex_operator());
    }
  }
}

token_t lexer_t::lex_identifier_or_keyword() {
  const source_location_t begin = location();
  std::string text;
  while (!at_end() && is_identifier_continue(peek())) {
    text.push_back(advance());
  }

  const auto keyword = keywords().find(text);
  const token_kind_t kind =
      keyword == keywords().end() ? token_kind_t::identifier : keyword->second;
  return make_token(kind, begin, std::move(text));
}

token_t lexer_t::lex_number() {
  const source_location_t begin = location();
  std::string text;
  std::size_t digit_count = 0;
  bool last_was_underscore = false;

  const auto consume_digits = [&](bool (*is_digit)(char), const char *base_name) {
    while (!at_end()) {
      const char character = peek();
      if (is_digit(character)) {
        text.push_back(advance());
        ++digit_count;
        last_was_underscore = false;
      } else if (character == '_') {
        text.push_back(advance());
        last_was_underscore = true;
      } else {
        break;
      }
    }

    if (digit_count == 0) {
      error(begin, std::string("expected ") + base_name + " digits");
    }
    if (last_was_underscore) {
      error(begin, "numeric literal cannot end with '_'");
    }
    if (is_identifier_continue(peek())) {
      error(begin, std::string("invalid character in ") + base_name +
                       " literal");
    }
  };

  if (peek() == '0' && (peek(1) == 'x' || peek(1) == 'X')) {
    text.push_back(advance());
    text.push_back(advance());
    consume_digits(is_hex_digit, "hexadecimal");
  } else if (peek() == '0' && (peek(1) == 'b' || peek(1) == 'B')) {
    text.push_back(advance());
    text.push_back(advance());
    consume_digits(is_binary_digit, "binary");
  } else {
    consume_digits(is_decimal_digit, "decimal");
  }

  return make_token(token_kind_t::integer_literal, begin, std::move(text));
}

char lexer_t::decode_escape(source_location_t literal_begin) {
  if (at_end()) {
    error(literal_begin, "unterminated escape sequence");
  }

  const char escaped = advance();
  switch (escaped) {
  case 'n':
    return '\n';
  case 't':
    return '\t';
  case 'r':
    return '\r';
  case '0':
    return '\0';
  case '\\':
    return '\\';
  case '\'':
    return '\'';
  case '"':
    return '"';
  case 'a':
    return '\a';
  case 'b':
    return '\b';
  case 'f':
    return '\f';
  case 'v':
    return '\v';
  case 'x': {
    if (at_end() || !is_hex_digit(peek()) || !is_hex_digit(peek(1))) {
      error(literal_begin, "expected two hexadecimal digits after '\\x'");
    }
    const int high = hex_digit_value(advance());
    const int low = hex_digit_value(advance());
    return static_cast<char>(high * 16 + low);
  }
  default:
    error(literal_begin, std::string("unknown escape sequence '\\") + escaped +
                             "'");
  }
}

token_t lexer_t::lex_string() {
  const source_location_t begin = location();
  advance(); // "

  std::string value;
  while (!at_end() && peek() != '"') {
    if (peek() == '\\') {
      advance();
      value.push_back(decode_escape(begin));
    } else {
      value.push_back(advance());
    }
  }

  if (at_end()) {
    error(begin, "unterminated string literal");
  }
  advance(); // closing "

  const std::string text =
      std::string(source_.substr(begin.offset, offset_ - begin.offset));
  return make_token(token_kind_t::string_literal, begin, text,
                    std::move(value));
}

token_t lexer_t::lex_char() {
  const source_location_t begin = location();
  advance(); // '

  if (at_end() || peek() == '\n' || peek() == '\r') {
    error(begin, "unterminated character literal");
  }

  char value = '\0';
  if (peek() == '\\') {
    advance();
    value = decode_escape(begin);
  } else if (peek() == '\'') {
    error(begin, "empty character literal");
  } else {
    value = advance();
  }

  if (peek() != '\'') {
    error(begin, "character literal must contain exactly one character");
  }
  advance(); // closing '

  const std::string text =
      std::string(source_.substr(begin.offset, offset_ - begin.offset));
  return make_token(token_kind_t::char_literal, begin, text,
                    std::string(1, value));
}

token_t lexer_t::lex_operator() {
  const source_location_t begin = location();

  // Многосимвольные операторы проверяются от длинных к коротким, иначе,
  // например, "<<" было бы разобрано как два "<".
  struct operator_entry_t {
    std::string_view text;
    token_kind_t kind;
  };
  static constexpr operator_entry_t operators[] = {
      {"<<=", token_kind_t::shift_left_assign},
      {">>=", token_kind_t::shift_right_assign},
      {"->", token_kind_t::arrow},
      {"==", token_kind_t::equal},
      {"!=", token_kind_t::not_equal},
      {"<=", token_kind_t::less_equal},
      {">=", token_kind_t::greater_equal},
      {"&&", token_kind_t::logical_and},
      {"||", token_kind_t::logical_or},
      {"<<", token_kind_t::shift_left},
      {">>", token_kind_t::shift_right},
      {"+=", token_kind_t::plus_assign},
      {"-=", token_kind_t::minus_assign},
      {"*=", token_kind_t::star_assign},
      {"/=", token_kind_t::slash_assign},
      {"%=", token_kind_t::percent_assign},
      {"&=", token_kind_t::ampersand_assign},
      {"|=", token_kind_t::pipe_assign},
      {"^=", token_kind_t::caret_assign},
  };

  for (const operator_entry_t &entry : operators) {
    if (match(entry.text)) {
      return make_token(entry.kind, begin,
                        std::string(entry.text));
    }
  }

  const char character = advance();
  const auto single = [&](token_kind_t kind) {
    return make_token(kind, begin, std::string(1, character));
  };

  switch (character) {
  case '(':
    return single(token_kind_t::left_paren);
  case ')':
    return single(token_kind_t::right_paren);
  case '{':
    return single(token_kind_t::left_brace);
  case '}':
    return single(token_kind_t::right_brace);
  case '[':
    return single(token_kind_t::left_bracket);
  case ']':
    return single(token_kind_t::right_bracket);
  case ';':
    return single(token_kind_t::semicolon);
  case ',':
    return single(token_kind_t::comma);
  case ':':
    return single(token_kind_t::colon);
  case '.':
    return single(token_kind_t::dot);
  case '+':
    return single(token_kind_t::plus);
  case '-':
    return single(token_kind_t::minus);
  case '*':
    return single(token_kind_t::star);
  case '/':
    return single(token_kind_t::slash);
  case '%':
    return single(token_kind_t::percent);
  case '&':
    return single(token_kind_t::ampersand);
  case '|':
    return single(token_kind_t::pipe);
  case '^':
    return single(token_kind_t::caret);
  case '~':
    return single(token_kind_t::tilde);
  case '!':
    return single(token_kind_t::bang);
  case '=':
    return single(token_kind_t::assign);
  case '<':
    return single(token_kind_t::less);
  case '>':
    return single(token_kind_t::greater);
  default:
    error(begin, std::string("unexpected character '") + character + "'");
  }
}

} // namespace frontend
