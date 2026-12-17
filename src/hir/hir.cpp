#include "hir/hir.hpp"

#include <stdexcept>
#include <utility>

namespace hir {

std::string_view operation_kind_name(operation_kind_t kind) {
  switch (kind) {
  case operation_kind_t::constant:
    return "const";
  case operation_kind_t::copy:
    return "copy";
  case operation_kind_t::negate:
    return "neg";
  case operation_kind_t::bit_not:
    return "bit_not";
  case operation_kind_t::logical_not:
    return "logical_not";
  case operation_kind_t::add:
    return "add";
  case operation_kind_t::subtract:
    return "sub";
  case operation_kind_t::multiply:
    return "mul";
  case operation_kind_t::divide:
    return "div";
  case operation_kind_t::remainder:
    return "rem";
  case operation_kind_t::bit_and:
    return "bit_and";
  case operation_kind_t::bit_or:
    return "bit_or";
  case operation_kind_t::bit_xor:
    return "bit_xor";
  case operation_kind_t::shift_left:
    return "shl";
  case operation_kind_t::shift_right:
    return "shr";
  case operation_kind_t::equal:
    return "eq";
  case operation_kind_t::not_equal:
    return "ne";
  case operation_kind_t::less:
    return "lt";
  case operation_kind_t::less_equal:
    return "le";
  case operation_kind_t::greater:
    return "gt";
  case operation_kind_t::greater_equal:
    return "ge";
  case operation_kind_t::logical_and:
    return "logical_and";
  case operation_kind_t::logical_or:
    return "logical_or";
  case operation_kind_t::address_of:
    return "address_of";
  case operation_kind_t::load:
    return "load";
  case operation_kind_t::store:
    return "store";
  case operation_kind_t::element_ptr:
    return "element_ptr";
  case operation_kind_t::array_element_ptr:
    return "array_element_ptr";
  case operation_kind_t::cast:
    return "cast";
  case operation_kind_t::call:
    return "call";
  case operation_kind_t::label:
    return "label";
  case operation_kind_t::jump:
    return "jump";
  case operation_kind_t::branch:
    return "branch";
  case operation_kind_t::return_value:
    return "return";
  case operation_kind_t::return_void:
    return "return_void";
  case operation_kind_t::unreachable:
    return "unreachable";
  }
  return "unknown";
}

bool is_terminator(operation_kind_t kind) {
  switch (kind) {
  case operation_kind_t::jump:
  case operation_kind_t::branch:
  case operation_kind_t::return_value:
  case operation_kind_t::return_void:
  case operation_kind_t::unreachable:
    return true;
  default:
    return false;
  }
}

object_id_t function_t::add_object(std::string object_name,
                                   frontend::sem_type_ptr object_type,
                                   object_kind_t kind,
                                   frontend::source_span_t object_span) {
  const object_id_t id = static_cast<object_id_t>(objects.size());
  objects.push_back(object_t{id, std::move(object_name), std::move(object_type),
                             kind, object_span});
  return id;
}

label_id_t function_t::create_label(std::string label_name,
                                    frontend::source_span_t label_span) {
  const label_id_t id = static_cast<label_id_t>(labels.size());
  labels.push_back(label_t{id, std::move(label_name), label_span});
  return id;
}

const object_t &function_t::object(object_id_t id) const {
  if (id >= objects.size()) {
    throw std::out_of_range("hir: object id out of range");
  }
  return objects[id];
}

object_t &function_t::object(object_id_t id) {
  if (id >= objects.size()) {
    throw std::out_of_range("hir: object id out of range");
  }
  return objects[id];
}

const label_t &function_t::label(label_id_t id) const {
  if (id >= labels.size()) {
    throw std::out_of_range("hir: label id out of range");
  }
  return labels[id];
}

label_t &function_t::label(label_id_t id) {
  if (id >= labels.size()) {
    throw std::out_of_range("hir: label id out of range");
  }
  return labels[id];
}

const function_t *translation_unit_t::find_function(std::string_view name) const {
  for (const function_t &function : functions) {
    if (function.name == name) {
      return &function;
    }
  }
  return nullptr;
}

function_t *translation_unit_t::find_function(std::string_view name) {
  for (function_t &function : functions) {
    if (function.name == name) {
      return &function;
    }
  }
  return nullptr;
}

} // namespace hir
