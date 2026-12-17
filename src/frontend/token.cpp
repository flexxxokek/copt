#include "frontend/token.hpp"

namespace frontend {

std::string_view token_kind_name(token_kind_t kind) {
  switch (kind) {
  case token_kind_t::end_of_file:
    return "end of file";
  case token_kind_t::identifier:
    return "identifier";
  case token_kind_t::integer_literal:
    return "integer literal";
  case token_kind_t::string_literal:
    return "string literal";
  case token_kind_t::char_literal:
    return "char literal";

  case token_kind_t::keyword_fn:
    return "fn";
  case token_kind_t::keyword_let:
    return "let";
  case token_kind_t::keyword_if:
    return "if";
  case token_kind_t::keyword_elif:
    return "elif";
  case token_kind_t::keyword_else:
    return "else";
  case token_kind_t::keyword_while:
    return "while";
  case token_kind_t::keyword_return:
    return "return";
  case token_kind_t::keyword_break:
    return "break";
  case token_kind_t::keyword_continue:
    return "continue";
  case token_kind_t::keyword_true:
    return "true";
  case token_kind_t::keyword_false:
    return "false";
  case token_kind_t::keyword_ptr:
    return "ptr";

  case token_kind_t::left_paren:
    return "(";
  case token_kind_t::right_paren:
    return ")";
  case token_kind_t::left_brace:
    return "{";
  case token_kind_t::right_brace:
    return "}";
  case token_kind_t::left_bracket:
    return "[";
  case token_kind_t::right_bracket:
    return "]";

  case token_kind_t::semicolon:
    return ";";
  case token_kind_t::comma:
    return ",";
  case token_kind_t::colon:
    return ":";
  case token_kind_t::dot:
    return ".";
  case token_kind_t::arrow:
    return "->";

  case token_kind_t::plus:
    return "+";
  case token_kind_t::minus:
    return "-";
  case token_kind_t::star:
    return "*";
  case token_kind_t::slash:
    return "/";
  case token_kind_t::percent:
    return "%";
  case token_kind_t::ampersand:
    return "&";
  case token_kind_t::pipe:
    return "|";
  case token_kind_t::caret:
    return "^";
  case token_kind_t::tilde:
    return "~";
  case token_kind_t::bang:
    return "!";

  case token_kind_t::assign:
    return "=";
  case token_kind_t::equal:
    return "==";
  case token_kind_t::not_equal:
    return "!=";
  case token_kind_t::less:
    return "<";
  case token_kind_t::less_equal:
    return "<=";
  case token_kind_t::greater:
    return ">";
  case token_kind_t::greater_equal:
    return ">=";
  case token_kind_t::shift_left:
    return "<<";
  case token_kind_t::shift_right:
    return ">>";
  case token_kind_t::logical_and:
    return "&&";
  case token_kind_t::logical_or:
    return "||";

  case token_kind_t::plus_assign:
    return "+=";
  case token_kind_t::minus_assign:
    return "-=";
  case token_kind_t::star_assign:
    return "*=";
  case token_kind_t::slash_assign:
    return "/=";
  case token_kind_t::percent_assign:
    return "%=";
  case token_kind_t::ampersand_assign:
    return "&=";
  case token_kind_t::pipe_assign:
    return "|=";
  case token_kind_t::caret_assign:
    return "^=";
  case token_kind_t::shift_left_assign:
    return "<<=";
  case token_kind_t::shift_right_assign:
    return ">>=";
  }

  return "unknown token";
}

} // namespace frontend
