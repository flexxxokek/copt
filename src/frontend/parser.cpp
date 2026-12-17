#include "frontend/parser.hpp"

#include "frontend/lexer.hpp"

#include <limits>
#include <stdexcept>
#include <utility>

namespace frontend {
namespace {

binary_operator_t binary_operator_from_token(token_kind_t kind) {
  switch (kind) {
  case token_kind_t::plus:
    return binary_operator_t::add;
  case token_kind_t::minus:
    return binary_operator_t::subtract;
  case token_kind_t::star:
    return binary_operator_t::multiply;
  case token_kind_t::slash:
    return binary_operator_t::divide;
  case token_kind_t::percent:
    return binary_operator_t::remainder;
  case token_kind_t::ampersand:
    return binary_operator_t::bitwise_and;
  case token_kind_t::pipe:
    return binary_operator_t::bitwise_or;
  case token_kind_t::caret:
    return binary_operator_t::bitwise_xor;
  case token_kind_t::shift_left:
    return binary_operator_t::shift_left;
  case token_kind_t::shift_right:
    return binary_operator_t::shift_right;
  case token_kind_t::equal:
    return binary_operator_t::equal;
  case token_kind_t::not_equal:
    return binary_operator_t::not_equal;
  case token_kind_t::less:
    return binary_operator_t::less;
  case token_kind_t::less_equal:
    return binary_operator_t::less_equal;
  case token_kind_t::greater:
    return binary_operator_t::greater;
  case token_kind_t::greater_equal:
    return binary_operator_t::greater_equal;
  case token_kind_t::logical_and:
    return binary_operator_t::logical_and;
  case token_kind_t::logical_or:
    return binary_operator_t::logical_or;
  default:
    break;
  }
  throw std::logic_error("token is not a binary operator");
}

assignment_operator_t assignment_operator_from_token(token_kind_t kind) {
  switch (kind) {
  case token_kind_t::assign:
    return assignment_operator_t::assign;
  case token_kind_t::plus_assign:
    return assignment_operator_t::add_assign;
  case token_kind_t::minus_assign:
    return assignment_operator_t::subtract_assign;
  case token_kind_t::star_assign:
    return assignment_operator_t::multiply_assign;
  case token_kind_t::slash_assign:
    return assignment_operator_t::divide_assign;
  case token_kind_t::percent_assign:
    return assignment_operator_t::remainder_assign;
  case token_kind_t::ampersand_assign:
    return assignment_operator_t::bitwise_and_assign;
  case token_kind_t::pipe_assign:
    return assignment_operator_t::bitwise_or_assign;
  case token_kind_t::caret_assign:
    return assignment_operator_t::bitwise_xor_assign;
  case token_kind_t::shift_left_assign:
    return assignment_operator_t::shift_left_assign;
  case token_kind_t::shift_right_assign:
    return assignment_operator_t::shift_right_assign;
  default:
    break;
  }
  throw std::logic_error("token is not an assignment operator");
}

unary_operator_t unary_operator_from_token(token_kind_t kind) {
  switch (kind) {
  case token_kind_t::plus:
    return unary_operator_t::plus;
  case token_kind_t::minus:
    return unary_operator_t::minus;
  case token_kind_t::bang:
    return unary_operator_t::logical_not;
  case token_kind_t::tilde:
    return unary_operator_t::bitwise_not;
  case token_kind_t::ampersand:
    return unary_operator_t::address_of;
  case token_kind_t::star:
    return unary_operator_t::dereference;
  default:
    break;
  }
  throw std::logic_error("token is not a unary operator");
}

bool is_assignment_operator(token_kind_t kind) {
  return kind == token_kind_t::assign || kind == token_kind_t::plus_assign ||
         kind == token_kind_t::minus_assign ||
         kind == token_kind_t::star_assign ||
         kind == token_kind_t::slash_assign ||
         kind == token_kind_t::percent_assign ||
         kind == token_kind_t::ampersand_assign ||
         kind == token_kind_t::pipe_assign ||
         kind == token_kind_t::caret_assign ||
         kind == token_kind_t::shift_left_assign ||
         kind == token_kind_t::shift_right_assign;
}

bool is_unary_operator(token_kind_t kind) {
  return kind == token_kind_t::plus || kind == token_kind_t::minus ||
         kind == token_kind_t::bang || kind == token_kind_t::tilde ||
         kind == token_kind_t::ampersand || kind == token_kind_t::star;
}

// Чем больше число, тем выше приоритет. Ноль означает «не бинарный оператор».
int binary_precedence(token_kind_t kind) {
  switch (kind) {
  case token_kind_t::logical_or:
    return 1;
  case token_kind_t::logical_and:
    return 2;
  case token_kind_t::pipe:
    return 3;
  case token_kind_t::caret:
    return 4;
  case token_kind_t::ampersand:
    return 5;
  case token_kind_t::equal:
  case token_kind_t::not_equal:
    return 6;
  case token_kind_t::less:
  case token_kind_t::less_equal:
  case token_kind_t::greater:
  case token_kind_t::greater_equal:
    return 7;
  case token_kind_t::shift_left:
  case token_kind_t::shift_right:
    return 8;
  case token_kind_t::plus:
  case token_kind_t::minus:
    return 9;
  case token_kind_t::star:
  case token_kind_t::slash:
  case token_kind_t::percent:
    return 10;
  default:
    return 0;
  }
}

} // namespace

parser_t::parser_t(std::vector<token_t> tokens) : tokens_(std::move(tokens)) {
  if (tokens_.empty() ||
      tokens_.back().kind != token_kind_t::end_of_file) {
    tokens_.push_back(token_t{token_kind_t::end_of_file, {}, {},
                              tokens_.empty() ? source_span_t{}
                                              : tokens_.back().span});
  }
}

const token_t &parser_t::peek(std::size_t ahead) const {
  const std::size_t index = position_ + ahead;
  return index < tokens_.size() ? tokens_[index] : tokens_.back();
}

const token_t &parser_t::advance() {
  const token_t &token = peek();
  if (position_ + 1 < tokens_.size()) {
    ++position_;
  }
  return token;
}

const token_t &parser_t::previous() const {
  return position_ == 0 ? tokens_.front() : tokens_[position_ - 1];
}

bool parser_t::check(token_kind_t kind) const { return peek().kind == kind; }

bool parser_t::match(token_kind_t kind) {
  if (!check(kind)) {
    return false;
  }
  advance();
  return true;
}

const token_t &parser_t::expect(token_kind_t kind,
                                std::string_view description) {
  if (!check(kind)) {
    error("expected " + std::string(description) + ", got '" +
          std::string(token_kind_name(peek().kind)) + "'");
  }
  return advance();
}

void parser_t::error(std::string message) const {
  error_at(peek().span, std::move(message));
}

void parser_t::error_at(source_span_t span, std::string message) const {
  throw frontend_error_t(diagnostic_t{diagnostic_kind_t::syntax,
                                      std::move(message), span});
}

std::unique_ptr<program_t> parser_t::parse_program() {
  auto program = std::make_unique<program_t>();
  program->span.begin = peek().span.begin;

  while (!check(token_kind_t::end_of_file)) {
    if (!check(token_kind_t::keyword_fn)) {
      error("only function declarations are allowed at the top level; expected "
            "'fn'");
    }
    program->functions.push_back(parse_function());
  }

  program->span.end = peek().span.end;
  return program;
}

std::unique_ptr<function_decl_t> parser_t::parse_function() {
  const token_t &fn_token = expect(token_kind_t::keyword_fn, "'fn'");
  const token_t &name_token =
      expect(token_kind_t::identifier, "function name");

  auto function = std::make_unique<function_decl_t>();
  function->span.begin = fn_token.span.begin;
  function->name = name_token.text;

  expect(token_kind_t::left_paren, "'(' after function name");
  while (!check(token_kind_t::right_paren)) {
    const token_t &parameter_name =
        expect(token_kind_t::identifier, "parameter name");
    expect(token_kind_t::colon, "':' after parameter name");
    type_ptr parameter_type = parse_type();

    parameter_t parameter;
    parameter.span =
        merge_spans(parameter_name.span, parameter_type->span);
    parameter.name = parameter_name.text;
    parameter.type = std::move(parameter_type);
    function->parameters.push_back(std::move(parameter));

    if (!match(token_kind_t::comma)) {
      break;
    }
    if (check(token_kind_t::right_paren)) {
      break; // разрешаем завершающую запятую
    }
  }
  expect(token_kind_t::right_paren, "')' after parameter list");

  if (match(token_kind_t::arrow)) {
    function->return_type = parse_type();
  } else {
    // Возвращаемый тип можно не писать: по умолчанию функция возвращает void.
    function->return_type = std::make_unique<named_type_t>(
        source_span_t{name_token.span.end, name_token.span.end}, "void");
  }

  function->body = parse_block();
  function->span.end = function->body->span.end;
  return function;
}

type_ptr parser_t::parse_type() {
  if (const token_t &pointer_token = peek();
      match(token_kind_t::keyword_ptr)) {
    type_ptr pointee = parse_type();
    const source_span_t span = merge_spans(pointer_token.span, pointee->span);
    return std::make_unique<pointer_type_t>(span, std::move(pointee));
  }

  if (match(token_kind_t::left_bracket)) {
    const source_location_t begin = previous().span.begin;
    type_ptr element = parse_type();
    expect(token_kind_t::semicolon, "';' between array element type and size");
    const token_t &size_token =
        expect(token_kind_t::integer_literal, "array size");
    const std::uint64_t size = parse_integer_value(size_token);
    const token_t &close =
        expect(token_kind_t::right_bracket, "']' after array type");
    return std::make_unique<array_type_t>(
        source_span_t{begin, close.span.end}, std::move(element), size);
  }

  const token_t &name = expect(token_kind_t::identifier, "type name");
  return std::make_unique<named_type_t>(name.span, name.text);
}

block_ptr parser_t::parse_block() {
  const token_t &open = expect(token_kind_t::left_brace, "'{'");
  std::vector<stmt_ptr> statements;

  while (!check(token_kind_t::right_brace) &&
         !check(token_kind_t::end_of_file)) {
    statements.push_back(parse_statement());
  }

  const token_t &close =
      expect(token_kind_t::right_brace, "'}' to close the block");
  return std::make_unique<block_stmt_t>(
      source_span_t{open.span.begin, close.span.end}, std::move(statements));
}

stmt_ptr parser_t::parse_statement() {
  if (check(token_kind_t::left_brace)) {
    return parse_block();
  }

  if (match(token_kind_t::keyword_let)) {
    const source_location_t begin = previous().span.begin;
    const token_t &name = expect(token_kind_t::identifier, "variable name");
    expect(token_kind_t::colon,
           "':' after variable name (the language requires explicit types)");
    type_ptr type = parse_type();

    expr_ptr initializer;
    if (match(token_kind_t::assign)) {
      initializer = parse_expression();
    }

    const token_t &semicolon =
        expect(token_kind_t::semicolon, "';' after variable declaration");
    return std::make_unique<let_stmt_t>(
        source_span_t{begin, semicolon.span.end}, name.text, std::move(type),
        std::move(initializer));
  }

  if (check(token_kind_t::keyword_if)) {
    return parse_if_statement();
  }

  if (match(token_kind_t::keyword_while)) {
    const source_location_t begin = previous().span.begin;
    expr_ptr condition = parse_expression();
    block_ptr body = parse_block();
    const source_span_t span = merge_spans(condition->span, body->span);
    return std::make_unique<while_stmt_t>(
        source_span_t{begin, span.end}, std::move(condition), std::move(body));
  }

  if (match(token_kind_t::keyword_return)) {
    const source_location_t begin = previous().span.begin;
    expr_ptr value;
    if (!check(token_kind_t::semicolon)) {
      value = parse_expression();
    }
    const token_t &semicolon =
        expect(token_kind_t::semicolon, "';' after return statement");
    return std::make_unique<return_stmt_t>(
        source_span_t{begin, semicolon.span.end}, std::move(value));
  }

  if (match(token_kind_t::keyword_break)) {
    const source_location_t begin = previous().span.begin;
    const token_t &semicolon =
        expect(token_kind_t::semicolon, "';' after break");
    return std::make_unique<break_stmt_t>(
        source_span_t{begin, semicolon.span.end});
  }

  if (match(token_kind_t::keyword_continue)) {
    const source_location_t begin = previous().span.begin;
    const token_t &semicolon =
        expect(token_kind_t::semicolon, "';' after continue");
    return std::make_unique<continue_stmt_t>(
        source_span_t{begin, semicolon.span.end});
  }

  const source_location_t begin = peek().span.begin;
  expr_ptr expression = parse_expression();
  const token_t &semicolon =
      expect(token_kind_t::semicolon, "';' after expression");
  return std::make_unique<expr_stmt_t>(
      source_span_t{begin, semicolon.span.end}, std::move(expression));
}

std::unique_ptr<if_stmt_t> parser_t::parse_if_statement() {
  const token_t &if_token = expect(token_kind_t::keyword_if, "'if'");
  expr_ptr condition = parse_expression();
  block_ptr then_branch = parse_block();

  auto statement = std::make_unique<if_stmt_t>(
      source_span_t{if_token.span.begin, then_branch->span.end},
      std::move(condition), std::move(then_branch));

  while (match(token_kind_t::keyword_elif)) {
    const source_location_t branch_begin = peek(-1).span.begin;
    expr_ptr branch_condition = parse_expression();
    block_ptr branch_body = parse_block();

    elif_branch_t branch;
    branch.span =
        source_span_t{branch_begin, branch_body->span.end};
    branch.condition = std::move(branch_condition);
    branch.body = std::move(branch_body);
    statement->span.end = branch.span.end;
    statement->elif_branches.push_back(std::move(branch));
  }

  if (match(token_kind_t::keyword_else)) {
    if (check(token_kind_t::keyword_if)) {
      // else if — синтаксический сахар: оборачиваем вложенный if в блок,
      // чтобы в AST было единое представление условных веток.
      std::unique_ptr<if_stmt_t> nested = parse_if_statement();
      const source_span_t nested_span = nested->span;
      std::vector<stmt_ptr> statements;
      statements.push_back(std::move(nested));
      statement->else_branch = std::make_unique<block_stmt_t>(
          nested_span, std::move(statements));
    } else {
      statement->else_branch = parse_block();
    }
    statement->span.end = statement->else_branch->span.end;
  }

  return statement;
}

expr_ptr parser_t::parse_expression() { return parse_assignment(); }

expr_ptr parser_t::parse_assignment() {
  expr_ptr left = parse_binary_expression(1);

  if (!is_assignment_operator(peek().kind)) {
    return left;
  }

  const token_t &operator_token = advance();
  const assignment_operator_t op =
      assignment_operator_from_token(operator_token.kind);
  // Присваивание правоассоциативно: a = b = c разбирается как a = (b = c).
  expr_ptr right = parse_assignment();
  const source_span_t span = merge_spans(left->span, right->span);
  return std::make_unique<assignment_expr_t>(span, op, std::move(left),
                                             std::move(right));
}

expr_ptr parser_t::parse_binary_expression(int minimum_precedence) {
  expr_ptr left = parse_unary_expression();

  while (true) {
    const int precedence = binary_precedence(peek().kind);
    if (precedence < minimum_precedence) {
      break;
    }

    const token_t &operator_token = advance();
    const binary_operator_t op =
        binary_operator_from_token(operator_token.kind);
    // +1 делает операторы левоассоциативными: a - b - c = (a - b) - c.
    expr_ptr right = parse_binary_expression(precedence + 1);
    const source_span_t span = merge_spans(left->span, right->span);
    left = std::make_unique<binary_expr_t>(span, op, std::move(left),
                                           std::move(right));
  }

  return left;
}

expr_ptr parser_t::parse_unary_expression() {
  if (!is_unary_operator(peek().kind)) {
    return parse_postfix_expression();
  }

  const token_t &operator_token = advance();
  const unary_operator_t op = unary_operator_from_token(operator_token.kind);
  expr_ptr operand = parse_unary_expression();
  const source_span_t span = merge_spans(operator_token.span, operand->span);
  return std::make_unique<unary_expr_t>(span, op, std::move(operand));
}

expr_ptr parser_t::parse_postfix_expression() {
  expr_ptr expression = parse_primary_expression();

  while (true) {
    if (match(token_kind_t::left_paren)) {
      std::vector<expr_ptr> arguments;
      while (!check(token_kind_t::right_paren)) {
        arguments.push_back(parse_expression());
        if (!match(token_kind_t::comma)) {
          break;
        }
        if (check(token_kind_t::right_paren)) {
          break;
        }
      }
      const token_t &close =
          expect(token_kind_t::right_paren, "')' after call arguments");
      expression = std::make_unique<call_expr_t>(
          source_span_t{expression->span.begin, close.span.end},
          std::move(expression), std::move(arguments));
      continue;
    }

    if (match(token_kind_t::left_bracket)) {
      expr_ptr index = parse_expression();
      const token_t &close =
          expect(token_kind_t::right_bracket, "']' after index");
      expression = std::make_unique<index_expr_t>(
          source_span_t{expression->span.begin, close.span.end},
          std::move(expression), std::move(index));
      continue;
    }

    break;
  }

  return expression;
}

expr_ptr parser_t::parse_primary_expression() {
  if (check(token_kind_t::integer_literal)) {
    const token_t &token = advance();
    return std::make_unique<integer_literal_expr_t>(
        token.span, parse_integer_value(token), token.text);
  }

  if (check(token_kind_t::char_literal)) {
    const token_t &token = advance();
    if (token.value.empty()) {
      error_at(token.span, "empty character literal");
    }
    return std::make_unique<char_literal_expr_t>(token.span, token.value[0]);
  }

  if (check(token_kind_t::string_literal)) {
    const token_t &token = advance();
    return std::make_unique<string_literal_expr_t>(token.span, token.value);
  }

  if (match(token_kind_t::keyword_true)) {
    return std::make_unique<bool_literal_expr_t>(previous().span, true);
  }

  if (match(token_kind_t::keyword_false)) {
    return std::make_unique<bool_literal_expr_t>(previous().span, false);
  }

  if (check(token_kind_t::identifier)) {
    const token_t &token = advance();
    return std::make_unique<identifier_expr_t>(token.span, token.text);
  }

  if (match(token_kind_t::left_paren)) {
    const source_location_t begin = previous().span.begin;
    expr_ptr inner = parse_expression();
    const token_t &close =
        expect(token_kind_t::right_paren, "')' after expression");
    return std::make_unique<group_expr_t>(
        source_span_t{begin, close.span.end}, std::move(inner));
  }

  if (match(token_kind_t::left_bracket)) {
    const source_location_t begin = previous().span.begin;
    std::vector<expr_ptr> elements;
    while (!check(token_kind_t::right_bracket)) {
      elements.push_back(parse_expression());
      if (!match(token_kind_t::comma)) {
        break;
      }
      if (check(token_kind_t::right_bracket)) {
        break;
      }
    }
    const token_t &close =
        expect(token_kind_t::right_bracket, "']' after array literal");
    return std::make_unique<array_literal_expr_t>(
        source_span_t{begin, close.span.end}, std::move(elements));
  }

  error("expected expression, got '" +
        std::string(token_kind_name(peek().kind)) + "'");
}

std::uint64_t parser_t::parse_integer_value(const token_t &token) const {
  std::string digits;
  int base = 10;
  std::size_t index = 0;

  if (token.text.size() >= 2 && token.text[0] == '0' &&
      (token.text[1] == 'x' || token.text[1] == 'X')) {
    base = 16;
    index = 2;
  } else if (token.text.size() >= 2 && token.text[0] == '0' &&
             (token.text[1] == 'b' || token.text[1] == 'B')) {
    base = 2;
    index = 2;
  }

  for (; index < token.text.size(); ++index) {
    if (token.text[index] != '_') {
      digits.push_back(token.text[index]);
    }
  }

  if (digits.empty()) {
    error_at(token.span, "integer literal has no digits");
  }

  std::uint64_t value = 0;
  for (const char digit : digits) {
    int digit_value = -1;
    if (digit >= '0' && digit <= '9') {
      digit_value = digit - '0';
    } else if (digit >= 'a' && digit <= 'f') {
      digit_value = digit - 'a' + 10;
    } else if (digit >= 'A' && digit <= 'F') {
      digit_value = digit - 'A' + 10;
    }

    if (digit_value < 0 || digit_value >= base) {
      error_at(token.span, "invalid digit in integer literal");
    }

    if (value > (std::numeric_limits<std::uint64_t>::max() -
                 static_cast<std::uint64_t>(digit_value)) /
                    static_cast<std::uint64_t>(base)) {
      error_at(token.span, "integer literal is too large");
    }
    value = value * static_cast<std::uint64_t>(base) +
            static_cast<std::uint64_t>(digit_value);
  }

  return value;
}

std::unique_ptr<program_t> parse_source(std::string_view source) {
  lexer_t lexer(source);
  parser_t parser(lexer.tokenize());
  return parser.parse_program();
}

} // namespace frontend
