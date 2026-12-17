#pragma once

#include "containers/graph.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace tree {

// Дерево — ориентированный граф, у которого есть корень, каждая вершина имеет
// не более одного предка, а циклы отсутствуют.
template <typename node_data_t, typename edge_data_t,
          typename Enable = std::enable_if_t<
              graph::detail::is_valid_data_v<node_data_t> &&
              graph::detail::is_valid_data_v<edge_data_t>>>
class tree_t : private graph::orgraph_t<node_data_t, edge_data_t> {
public:
  using base_t = graph::orgraph_t<node_data_t, edge_data_t>;

  using typename base_t::const_node_iterator;
  using typename base_t::edge_iterator;
  using typename base_t::edge_iterator_list;
  using typename base_t::node_iterator;
  using typename base_t::node_iterator_list;
  using node_t = typename base_t::node_t;
  using edge_t = typename base_t::edge_t;

  // Публично наследоваться от графа нельзя: это позволило бы обойти проверки
  // дерева через приведение к базовой ссылке. Пробрасываем только безопасные
  // операции чтения и удаления дуги.
  using base_t::edge_count;
  using base_t::empty;
  using base_t::get_edges;
  using base_t::get_nodes;
  using base_t::node_count;
  using base_t::remove_edge;
  using base_t::write_dot;

  tree_t() = default;

  tree_t(const tree_t &) = delete;
  tree_t &operator=(const tree_t &) = delete;

  tree_t(tree_t &&) = default;
  tree_t &operator=(tree_t &&) = default;

  ~tree_t() override = default;

  // Первый созданный узел автоматически становится корнем.
  template <typename... Args> node_iterator create_node(Args &&...args) {
    const node_iterator node =
        base_t::create_node(std::forward<Args>(args)...);

    if (!has_root_) {
      root_ = node;
      has_root_ = true;
    }

    return node;
  }

  // В дереве у потомка не может быть двух предков, а новая дуга не должна
  // создавать цикл.
  template <typename... Args>
  edge_iterator create_edge(node_iterator source, node_iterator target,
                            Args &&...args) {
    if (!target->get_incoming_edges().empty()) {
      throw std::logic_error("tree_t: target already has a parent");
    }
    if (is_reachable(target, source)) {
      throw std::logic_error("tree_t: edge would create a cycle");
    }

    return base_t::create_edge(source, target,
                               std::forward<Args>(args)...);
  }

  // При замене предка проверяем, что дуга target -> new_source не создаст цикл.
  void replace_source(edge_iterator edge, node_iterator new_source) {
    if (edge->get_source() == new_source) {
      return;
    }
    if (is_reachable(edge->get_target(), new_source)) {
      throw std::logic_error("tree_t: edge replacement would create a cycle");
    }

    base_t::replace_source(edge, new_source);
  }

  // При замене потомка он не должен уже иметь предка, а новая дуга не должна
  // создавать цикл.
  void replace_target(edge_iterator edge, node_iterator new_target) {
    if (edge->get_target() == new_target) {
      return;
    }
    if (!new_target->get_incoming_edges().empty()) {
      throw std::logic_error("tree_t: new target already has a parent");
    }
    if (is_reachable(new_target, edge->get_source())) {
      throw std::logic_error("tree_t: edge replacement would create a cycle");
    }

    base_t::replace_target(edge, new_target);
  }

  // Удаляем узел вместе с инцидентными дугами. Если удалён корень, корнем
  // становится первый оставшийся узел (если дерево не опустело).
  void remove_node(node_iterator node) {
    const bool root_removed = has_root_ && node == root_;

    base_t::remove_node(node);

    if (!root_removed) {
      return;
    }

    if (this->get_nodes().empty()) {
      has_root_ = false;
    } else {
      root_ = this->get_nodes().front();
    }
  }

  node_iterator get_root() noexcept { return root_; }
  const_node_iterator get_root() const noexcept { return root_; }
  bool has_root() const noexcept { return has_root_; }

  // Проверка корректности дерева: базовые инварианты графа, наличие корня,
  // не более одного предка у каждой вершины и отсутствие циклов.
  bool is_valid() const {
    if (!base_t::is_valid()) {
      return false;
    }

    const bool should_have_root = !this->get_nodes().empty();
    if (has_root_ != should_have_root) {
      return false;
    }

    if (has_root_) {
      const auto &nodes = this->get_nodes();
      if (std::find(nodes.begin(), nodes.end(), root_) == nodes.end()) {
        return false;
      }
    }

    for (const node_iterator node : this->get_nodes()) {
      if (node->get_incoming_edges().size() > 1) {
        return false;
      }
    }

    return !has_cycle();
  }

private:
  // Проверяет достижимость target из from по исходящим дугам.
  bool is_reachable(node_iterator from, node_iterator target) const {
    std::vector<node_iterator> stack{from};
    std::unordered_set<const node_t *> visited;

    while (!stack.empty()) {
      const node_iterator current = stack.back();
      stack.pop_back();

      if (current == target) {
        return true;
      }
      if (!visited.insert(std::addressof(*current)).second) {
        continue;
      }

      for (const edge_iterator edge : current->get_outgoing_edges()) {
        stack.push_back(edge->get_target());
      }
    }

    return false;
  }

  bool has_cycle() const {
    enum class Color : unsigned char { white, gray, black };

    std::unordered_map<const node_t *, Color> colors;
    for (const node_iterator node : this->get_nodes()) {
      colors.emplace(std::addressof(*node), Color::white);
    }

    // Итеративный DFS с цветами: серая вершина на пути означает цикл.
    for (const node_iterator start : this->get_nodes()) {
      if (colors.at(std::addressof(*start)) != Color::white) {
        continue;
      }

      std::vector<node_iterator> stack{start};

      while (!stack.empty()) {
        const node_iterator current = stack.back();
        Color &color = colors.at(std::addressof(*current));

        if (color == Color::white) {
          color = Color::gray;
        }

        bool descended = false;
        for (const edge_iterator edge : current->get_outgoing_edges()) {
          const node_iterator next = edge->get_target();
          const Color next_color = colors.at(std::addressof(*next));

          if (next_color == Color::gray) {
            return true;
          }
          if (next_color == Color::white) {
            stack.push_back(next);
            descended = true;
            break;
          }
        }

        if (!descended) {
          color = Color::black;
          stack.pop_back();
        }
      }
    }

    return false;
  }

  node_iterator root_{};
  bool has_root_ = false;
};

} // namespace tree
