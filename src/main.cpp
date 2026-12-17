#include "containers/graph.hpp"
#include "containers/tree.hpp"

#include <iostream>
#include <string>

struct node_data_t {
  std::string name;
  int value = 0;
};

struct edge_data_t {
  std::string label;
};

int main() {
  graph::orgraph_t<node_data_t, edge_data_t> graph;

  const auto entry = graph.create_node(node_data_t{"entry", 1});
  const auto body = graph.create_node(node_data_t{"body", 2});
  const auto exit = graph.create_node(node_data_t{"exit", 3});

  graph.create_edge(entry, body, edge_data_t{"fallthrough"});
  graph.create_edge(body, exit, edge_data_t{"return"});
  graph.create_edge(entry, exit, edge_data_t{"early return"});

  graph.write_dot(
      std::cout,
      [](const node_data_t &data) { return data.name; },
      [](const edge_data_t &data) { return data.label; });

  tree::tree_t<node_data_t, edge_data_t> tree;

  const auto root = tree.create_node(node_data_t{"root", 0});
  const auto left = tree.create_node(node_data_t{"left", 1});
  const auto right = tree.create_node(node_data_t{"right", 2});

  tree.create_edge(root, left, edge_data_t{"left branch"});
  tree.create_edge(root, right, edge_data_t{"right branch"});

  std::cout << "tree root: " << tree.get_root()->get_data().name << '\n';
  std::cout << "tree is valid: " << std::boolalpha << tree.is_valid() << '\n';

  return 0;
}
