#include "frontend/ast.hpp"

namespace frontend {

std::string to_string(unary_operator_t op) {
  switch (op) {
  case unary_operator_t::plus:
    return "+";
  case unary_operator_t::minus:
    return "-";
  case unary_operator_t::logical_not:
    return "!";
  case unary_operator_t::bitwise_not:
    return "~";
  case unary_operator_t::address_of:
    return "&";
  case unary_operator_t::dereference:
    return "*";
  }
  return "?";
}

std::string to_string(binary_operator_t op) {
  switch (op) {
  case binary_operator_t::add:
    return "+";
  case binary_operator_t::subtract:
    return "-";
  case binary_operator_t::multiply:
    return "*";
  case binary_operator_t::divide:
    return "/";
  case binary_operator_t::remainder:
    return "%";
  case binary_operator_t::bitwise_and:
    return "&";
  case binary_operator_t::bitwise_or:
    return "|";
  case binary_operator_t::bitwise_xor:
    return "^";
  case binary_operator_t::shift_left:
    return "<<";
  case binary_operator_t::shift_right:
    return ">>";
  case binary_operator_t::equal:
    return "==";
  case binary_operator_t::not_equal:
    return "!=";
  case binary_operator_t::less:
    return "<";
  case binary_operator_t::less_equal:
    return "<=";
  case binary_operator_t::greater:
    return ">";
  case binary_operator_t::greater_equal:
    return ">=";
  case binary_operator_t::logical_and:
    return "&&";
  case binary_operator_t::logical_or:
    return "||";
  }
  return "?";
}

std::string to_string(assignment_operator_t op) {
  switch (op) {
  case assignment_operator_t::assign:
    return "=";
  case assignment_operator_t::add_assign:
    return "+=";
  case assignment_operator_t::subtract_assign:
    return "-=";
  case assignment_operator_t::multiply_assign:
    return "*=";
  case assignment_operator_t::divide_assign:
    return "/=";
  case assignment_operator_t::remainder_assign:
    return "%=";
  case assignment_operator_t::bitwise_and_assign:
    return "&=";
  case assignment_operator_t::bitwise_or_assign:
    return "|=";
  case assignment_operator_t::bitwise_xor_assign:
    return "^=";
  case assignment_operator_t::shift_left_assign:
    return "<<=";
  case assignment_operator_t::shift_right_assign:
    return ">>=";
  }
  return "?";
}

std::string type_to_string(const type_t &type) {
  switch (type.kind) {
  case type_t::kind_t::named:
    return static_cast<const named_type_t &>(type).name;
  case type_t::kind_t::pointer:
    return "ptr " + type_to_string(*static_cast<const pointer_type_t &>(type)
                                        .pointee);
  case type_t::kind_t::array: {
    const auto &array = static_cast<const array_type_t &>(type);
    return "[" + type_to_string(*array.element) + "; " +
           std::to_string(array.size) + "]";
  }
  }
  return "?";
}

} // namespace frontend
