#pragma once

#include "frontend/semantic.hpp"
#include "frontend/source.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

namespace hir {

using object_id_t = std::uint32_t;
using label_id_t = std::uint32_t;

inline constexpr object_id_t invalid_object_id =
    static_cast<object_id_t>(-1);
inline constexpr label_id_t invalid_label_id = static_cast<label_id_t>(-1);

enum class object_kind_t { local, parameter, temporary, global };

struct object_t {
  object_id_t id = invalid_object_id;
  std::string name;
  frontend::sem_type_ptr type;
  object_kind_t kind = object_kind_t::temporary;
  frontend::source_span_t span;
};

// Значение константы хранится в варианте, а тип — отдельно. Для целых типов
// используется uint64_t (знаковые значения хранятся в дополнительном коде),
// для bool/char — соответствующие типы, для строкового литерала — string.
struct constant_t {
  frontend::sem_type_ptr type;
  std::variant<std::uint64_t, bool, char, std::string> value =
      std::uint64_t{0};
};

struct value_t {
  enum class kind_t { object, constant };

  kind_t kind = kind_t::object;
  object_id_t object = invalid_object_id;
  constant_t constant;

  static value_t object_ref(object_id_t id) {
    value_t value;
    value.kind = kind_t::object;
    value.object = id;
    return value;
  }

  static value_t from_constant(constant_t constant) {
    value_t value;
    value.kind = kind_t::constant;
    value.constant = std::move(constant);
    return value;
  }
};

enum class operation_kind_t {
  // Константа и копирование объекта.
  constant,
  copy,

  // Унарная арифметика/логика.
  negate,
  bit_not,
  logical_not,

  // Бинарная арифметика и битовые операции.
  add,
  subtract,
  multiply,
  divide,
  remainder,
  bit_and,
  bit_or,
  bit_xor,
  shift_left,
  shift_right,

  // Сравнения.
  equal,
  not_equal,
  less,
  less_equal,
  greater,
  greater_equal,

  // Логические операции высокого уровня.
  logical_and,
  logical_or,

  // Работа с объектами и указателями.
  address_of,
  load,
  store,
  element_ptr,       // указатель на элемент через указатель
  array_element_ptr, // указатель на элемент массива
  cast,

  // Вызов и управление потоком.
  call,
  label,
  jump,
  branch,
  return_value,
  return_void,
  unreachable
};

std::string_view operation_kind_name(operation_kind_t kind);
bool is_terminator(operation_kind_t kind);

struct operation_t {
  operation_kind_t kind = operation_kind_t::unreachable;
  frontend::source_span_t span;

  std::optional<object_id_t> result;
  // До трёх фиксированных аргументов. Для бинарных операций: [lhs, rhs].
  // Для store: [pointer, value]. Для branch: [condition].
  std::array<std::optional<value_t>, 3> args;
  // Список аргументов переменной длины (сейчас используется вызовом).
  std::vector<value_t> variadic_args;

  constant_t constant;      // constant
  label_id_t label = invalid_label_id;       // label
  label_id_t target = invalid_label_id;      // jump
  label_id_t true_target = invalid_label_id; // branch
  label_id_t false_target = invalid_label_id;
  std::string call_name; // call по имени
};

struct label_t {
  label_id_t id = invalid_label_id;
  std::string name;
  frontend::source_span_t span;
};

struct basic_block_t {
  label_id_t label = invalid_label_id;
  std::vector<std::size_t> operations; // индексы в function.operations
  std::vector<label_id_t> successors;
};

struct cfg_t {
  std::vector<basic_block_t> blocks;
  std::unordered_map<label_id_t, std::size_t> label_to_block;
};

struct function_t {
  std::string name;
  frontend::sem_type_ptr return_type;
  std::vector<frontend::sem_type_ptr> parameter_types;
  std::vector<object_id_t> parameters;
  std::vector<object_t> objects;
  std::vector<label_t> labels;
  std::vector<operation_t> operations;
  cfg_t cfg;
  bool external = false;
  frontend::source_span_t span;

  object_id_t add_object(std::string name, frontend::sem_type_ptr type,
                         object_kind_t kind, frontend::source_span_t span = {});
  label_id_t create_label(std::string name,
                          frontend::source_span_t span = {});

  const object_t &object(object_id_t id) const;
  object_t &object(object_id_t id);
  const label_t &label(label_id_t id) const;
  label_t &label(label_id_t id);
};

struct translation_unit_t {
  std::vector<object_t> global_objects;
  std::vector<function_t> functions;

  const function_t *find_function(std::string_view name) const;
  function_t *find_function(std::string_view name);
};

// Строит CFG, при необходимости вставляя метки после переходов и завершая
// последний блок. Модифицирует список операций функции.
void build_cfg(function_t &function);

// Проверяет строгую типизацию, порядок определений и корректность CFG.
// При ошибке бросает frontend_error_t с diagnostic_kind_t::hir.
void validate_translation_unit(const translation_unit_t &unit);

std::string print_translation_unit(const translation_unit_t &unit);

} // namespace hir
