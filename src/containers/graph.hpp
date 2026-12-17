#pragma once

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <list>
#include <memory>
#include <ostream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace graph {

namespace detail {

// Хранит пользовательские данные узла/дуги. Отдельная специализация для void
// позволяет использовать граф без данных, не заводя фиктивных полей.
template <typename DataT> class data_holder {
public:
  template <typename... Args>
  explicit data_holder(Args &&...args)
      : data_(std::forward<Args>(args)...) {}

  DataT &get() noexcept { return data_; }
  const DataT &get() const noexcept { return data_; }

private:
  DataT data_;
};

template <> class data_holder<void> {
public:
  data_holder() = default;

  template <typename... Args>
  explicit data_holder(Args &&...) {
    static_assert(sizeof...(Args) == 0,
                  "void node/edge data cannot be constructed from arguments");
  }
};

template <typename DataT>
inline constexpr bool is_valid_data_v =
    std::is_void_v<DataT> || (std::is_copy_constructible_v<DataT> &&
                              std::is_copy_assignable_v<DataT>);

// Экранирует строку для использования внутри label="..." в DOT.
inline std::string escape_dot(const std::string &text) {
  std::string result;
  result.reserve(text.size());

  for (const char ch : text) {
    switch (ch) {
    case '\\':
      result += "\\\\";
      break;
    case '"':
      result += "\\\"";
      break;
    case '\n':
      result += "\\n";
      break;
    case '\r':
      result += "\\r";
      break;
    case '\t':
      result += "\\t";
      break;
    default:
      result += ch;
      break;
    }
  }

  return result;
}

} // namespace detail

// Ориентированный граф.
//
// Узлы и дуги хранятся в std::list, поэтому добавление и удаление одного
// элемента не инвалидирует итераторы на остальные элементы. Узел хранит
// итераторы на входящие и исходящие дуги, а дуга — итераторы на предка и
// потомка.
template <typename node_data_t, typename edge_data_t,
          typename Enable = std::enable_if_t<
              detail::is_valid_data_v<node_data_t> &&
              detail::is_valid_data_v<edge_data_t>>>
class orgraph_t {
public:
  class node_t;
  class edge_t;

  using node_iterator = typename std::list<node_t>::iterator;
  using const_node_iterator = typename std::list<node_t>::const_iterator;
  using edge_iterator = typename std::list<edge_t>::iterator;
  using const_edge_iterator = typename std::list<edge_t>::const_iterator;

  using node_iterator_list = std::list<node_iterator>;
  using edge_iterator_list = std::list<edge_iterator>;

  class node_t {
  public:
    // Конструктор публичен, потому что его вызывает аллокатор std::list.
    // Создавать узлы следует через orgraph_t::create_node().
    template <typename... Args>
    explicit node_t(Args &&...args) : data_(std::forward<Args>(args)...) {}

    // Геттеры пользовательских данных. Для node_data_t == void не доступны.
    template <typename U = node_data_t,
              typename = std::enable_if_t<!std::is_void_v<U>>>
    U &get_data() noexcept {
      return data_.get();
    }

    template <typename U = node_data_t,
              typename = std::enable_if_t<!std::is_void_v<U>>>
    const U &get_data() const noexcept {
      return data_.get();
    }

    const edge_iterator_list &get_incoming_edges() const noexcept {
      return incoming_edges_;
    }

    const edge_iterator_list &get_outgoing_edges() const noexcept {
      return outgoing_edges_;
    }

    std::size_t in_degree() const noexcept { return incoming_edges_.size(); }
    std::size_t out_degree() const noexcept { return outgoing_edges_.size(); }

  private:
    friend class orgraph_t;

    detail::data_holder<node_data_t> data_;
    edge_iterator_list incoming_edges_;
    edge_iterator_list outgoing_edges_;
  };

  class edge_t {
  public:
    // Конструктор публичен, потому что его вызывает аллокатор std::list.
    // Создавать дуги следует через orgraph_t::create_edge().
    template <typename... Args>
    edge_t(node_iterator source, node_iterator target, Args &&...args)
        : data_(std::forward<Args>(args)...), source_(source), target_(target) {}

    // Геттеры пользовательских данных. Для edge_data_t == void не доступны.
    template <typename U = edge_data_t,
              typename = std::enable_if_t<!std::is_void_v<U>>>
    U &get_data() noexcept {
      return data_.get();
    }

    template <typename U = edge_data_t,
              typename = std::enable_if_t<!std::is_void_v<U>>>
    const U &get_data() const noexcept {
      return data_.get();
    }

    node_iterator get_source() const noexcept { return source_; }
    node_iterator get_target() const noexcept { return target_; }

  private:
    friend class orgraph_t;

    detail::data_holder<edge_data_t> data_;
    node_iterator source_;
    node_iterator target_;
  };

  orgraph_t() = default;

  // Копирование графа потребовало бы перепривязки всех внутренних итераторов,
  // поэтому по умолчанию оно запрещено. Перемещение безопасно: std::list
  // сохраняет итераторы при перемещении контейнера.
  orgraph_t(const orgraph_t &) = delete;
  orgraph_t &operator=(const orgraph_t &) = delete;

  orgraph_t(orgraph_t &&) = default;
  orgraph_t &operator=(orgraph_t &&) = default;

  virtual ~orgraph_t() = default;

  // Контейнер итераторов на все узлы графа.
  const node_iterator_list &get_nodes() const noexcept { return node_iterators_; }

  // Дополнительный, но удобный геттер контейнера итераторов на все дуги.
  const edge_iterator_list &get_edges() const noexcept { return edge_iterators_; }

  std::size_t node_count() const noexcept { return nodes_.size(); }
  std::size_t edge_count() const noexcept { return edges_.size(); }
  bool empty() const noexcept { return nodes_.empty(); }

  // Создаёт узел без связанных дуг. Аргументы пробрасываются в конструктор
  // пользовательских данных узла.
  template <typename... Args> node_iterator create_node(Args &&...args) {
    nodes_.emplace_back(std::forward<Args>(args)...);

    const node_iterator node = std::prev(nodes_.end());
    node_iterators_.push_back(node);

    debug_check();
    return node;
  }

  // Создаёт дугу source -> target. Аргументы пробрасываются в конструктор
  // пользовательских данных дуги.
  template <typename... Args>
  edge_iterator create_edge(node_iterator source, node_iterator target,
                            Args &&...args) {
    debug_check_node(source);
    debug_check_node(target);

    edges_.emplace_back(source, target, std::forward<Args>(args)...);

    const edge_iterator edge = std::prev(edges_.end());
    edge_iterators_.push_back(edge);
    source->outgoing_edges_.push_back(edge);
    target->incoming_edges_.push_back(edge);

    debug_check();
    return edge;
  }

  // Заменяет предка дуги, сохраняя саму дугу и её данные.
  void replace_source(edge_iterator edge, node_iterator new_source) {
    debug_check_edge(edge);
    debug_check_node(new_source);

    const node_iterator old_source = edge->source_;
    if (old_source == new_source) {
      return;
    }

    old_source->outgoing_edges_.remove(edge);
    edge->source_ = new_source;
    new_source->outgoing_edges_.push_back(edge);

    debug_check();
  }

  // Заменяет потомка дуги, сохраняя саму дугу и её данные.
  void replace_target(edge_iterator edge, node_iterator new_target) {
    debug_check_edge(edge);
    debug_check_node(new_target);

    const node_iterator old_target = edge->target_;
    if (old_target == new_target) {
      return;
    }

    old_target->incoming_edges_.remove(edge);
    edge->target_ = new_target;
    new_target->incoming_edges_.push_back(edge);

    debug_check();
  }

  // Удаляет узел и все связанные с ним дуги.
  void remove_node(node_iterator node) {
    debug_check_node(node);

    // remove_edge сам убирает дугу из обоих списков инцидентности.
    while (!node->incoming_edges_.empty()) {
      remove_edge(node->incoming_edges_.front());
    }
    while (!node->outgoing_edges_.empty()) {
      remove_edge(node->outgoing_edges_.front());
    }

    node_iterators_.remove(node);
    nodes_.erase(node);

    debug_check();
  }

  // Удаляет только указанную дугу.
  void remove_edge(edge_iterator edge) {
    debug_check_edge(edge);

    edge->source_->outgoing_edges_.remove(edge);
    edge->target_->incoming_edges_.remove(edge);
    edge_iterators_.remove(edge);
    edges_.erase(edge);

    debug_check();
  }

  // Полная проверка внутренних инвариантов. Возвращает false, если структура
  // повреждена. Не заменяет отладочные проверки после каждой операции, но
  // может вызываться пользователем вручную.
  bool is_valid() const {
    if (node_iterators_.size() != nodes_.size() ||
        edge_iterators_.size() != edges_.size()) {
      return false;
    }

    std::unordered_set<const node_t *> nodes;
    for (const node_iterator node : node_iterators_) {
      if (!nodes.insert(std::addressof(*node)).second) {
        return false;
      }
    }
    if (nodes.size() != nodes_.size()) {
      return false;
    }
    for (const node_t &node : nodes_) {
      if (nodes.count(std::addressof(node)) == 0) {
        return false;
      }
    }

    std::unordered_set<const edge_t *> edges;
    for (const edge_iterator edge : edge_iterators_) {
      if (!edges.insert(std::addressof(*edge)).second) {
        return false;
      }
    }
    if (edges.size() != edges_.size()) {
      return false;
    }
    for (const edge_t &edge : edges_) {
      if (edges.count(std::addressof(edge)) == 0) {
        return false;
      }
    }

    std::size_t outgoing_count = 0;
    std::size_t incoming_count = 0;

    for (const node_t &node : nodes_) {
      for (const edge_iterator edge : node.outgoing_edges_) {
        if (edges.count(std::addressof(*edge)) == 0 ||
            std::addressof(*edge->source_) != std::addressof(node)) {
          return false;
        }
        ++outgoing_count;
      }

      for (const edge_iterator edge : node.incoming_edges_) {
        if (edges.count(std::addressof(*edge)) == 0 ||
            std::addressof(*edge->target_) != std::addressof(node)) {
          return false;
        }
        ++incoming_count;
      }
    }

    if (outgoing_count != edges_.size() ||
        incoming_count != edges_.size()) {
      return false;
    }

    for (const edge_t &edge : edges_) {
      if (nodes.count(std::addressof(*edge.source_)) == 0 ||
          nodes.count(std::addressof(*edge.target_)) == 0) {
        return false;
      }
    }

    return true;
  }

  // Записывает граф в поток в формате DOT (Graphviz).
  //
  // node_label вызывается с пользовательскими данными узла (или без
  // аргументов, если node_data_t == void) и возвращает подпись узла.
  // edge_label аналогично возвращает подпись дуги.
  template <typename NodeLabel, typename EdgeLabel>
  void write_dot(std::ostream &out, NodeLabel node_label,
                 EdgeLabel edge_label) const {
    std::unordered_map<const node_t *, std::size_t> ids;
    std::size_t next_id = 0;
    for (const node_t &node : nodes_) {
      ids.emplace(std::addressof(node), next_id++);
    }

    out << "digraph G {\n";

    for (const node_t &node : nodes_) {
      out << "  n" << ids.at(std::addressof(node)) << " [label=\""
          << detail::escape_dot(make_node_label(node_label, node))
          << "\"];\n";
    }

    for (const edge_t &edge : edges_) {
      out << "  n" << ids.at(std::addressof(*edge.source_)) << " -> n"
          << ids.at(std::addressof(*edge.target_)) << " [label=\""
          << detail::escape_dot(make_edge_label(edge_label, edge))
          << "\"];\n";
    }

    out << "}\n";
  }

  // Удобная перегрузка: запись сразу в файл.
  template <typename NodeLabel, typename EdgeLabel>
  void write_dot(const std::string &path, NodeLabel node_label,
                 EdgeLabel edge_label) const {
    std::ofstream out(path);
    if (!out) {
      throw std::runtime_error("orgraph_t: cannot open DOT file: " + path);
    }
    write_dot(out, std::move(node_label), std::move(edge_label));
  }

private:
  template <typename NodeLabel>
  static std::string make_node_label(NodeLabel &label, const node_t &node) {
    if constexpr (std::is_void_v<node_data_t>) {
      return label();
    } else {
      return label(node.get_data());
    }
  }

  template <typename EdgeLabel>
  static std::string make_edge_label(EdgeLabel &label, const edge_t &edge) {
    if constexpr (std::is_void_v<edge_data_t>) {
      return label();
    } else {
      return label(edge.get_data());
    }
  }

  bool contains_node(node_iterator node) const {
    return std::find(node_iterators_.begin(), node_iterators_.end(), node) !=
           node_iterators_.end();
  }

  void debug_check_node(node_iterator node) const {
#if !defined(NDEBUG) || defined(GRAPH_DEBUG)
    if (!contains_node(node)) {
      throw std::invalid_argument("orgraph_t: node iterator is not in graph");
    }
#else
    (void)node;
#endif
  }

  void debug_check_edge(edge_iterator edge) const {
#if !defined(NDEBUG) || defined(GRAPH_DEBUG)
    if (std::find(edge_iterators_.begin(), edge_iterators_.end(), edge) ==
        edge_iterators_.end()) {
      throw std::invalid_argument("orgraph_t: edge iterator is not in graph");
    }
#else
    (void)edge;
#endif
  }

  void debug_check() const {
#if !defined(NDEBUG) || defined(GRAPH_DEBUG)
    if (!is_valid()) {
      throw std::logic_error("orgraph_t: internal invariants are broken");
    }
#endif
  }

  std::list<node_t> nodes_;
  std::list<edge_t> edges_;
  node_iterator_list node_iterators_;
  edge_iterator_list edge_iterators_;
};

} // namespace graph
