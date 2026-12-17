#include "containers/graph.hpp"
#include "containers/tree.hpp"

#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace {

void check(bool condition, const std::string &message) {
  if (!condition) {
    throw std::runtime_error("test failed: " + message);
  }
}

template <typename Function>
void check_throws(Function &&function, const std::string &message) {
  bool thrown = false;
  try {
    function();
  } catch (const std::logic_error &) {
    thrown = true;
  }
  check(thrown, message);
}

struct node_data_t {
  std::string name;
  int value = 0;
};

struct edge_data_t {
  std::string label;
};

void test_empty_graph() {
  graph::orgraph_t<node_data_t, edge_data_t> graph;

  check(graph.empty(), "new graph is empty");
  check(graph.node_count() == 0, "new graph has no nodes");
  check(graph.edge_count() == 0, "new graph has no edges");
  check(graph.get_nodes().empty(), "node iterator list is empty");
  check(graph.is_valid(), "empty graph is valid");
}

void test_nodes_and_edges() {
  graph::orgraph_t<node_data_t, edge_data_t> graph;

  const auto first = graph.create_node(node_data_t{"first", 1});
  const auto second = graph.create_node(node_data_t{"second", 2});
  const auto third = graph.create_node(node_data_t{"third", 3});

  const auto first_to_second =
      graph.create_edge(first, second, edge_data_t{"1 -> 2"});
  const auto second_to_third =
      graph.create_edge(second, third, edge_data_t{"2 -> 3"});

  check(graph.get_nodes().size() == 3, "three nodes were created");
  check(graph.get_edges().size() == 2, "two edges were created");
  check(first->get_data().value == 1, "node data is stored");
  check(first_to_second->get_data().label == "1 -> 2", "edge data is stored");

  check(first->get_outgoing_edges().size() == 1, "first has one outgoing edge");
  check(first->get_incoming_edges().empty(), "first has no incoming edges");
  check(second->get_incoming_edges().size() == 1, "second has one incoming edge");
  check(second->get_outgoing_edges().size() == 1, "second has one outgoing edge");
  check(third->get_incoming_edges().size() == 1, "third has one incoming edge");

  check(first_to_second->get_source() == first, "edge source is correct");
  check(first_to_second->get_target() == second, "edge target is correct");
  check(second_to_third->get_source() == second, "edge source is correct");
  check(second_to_third->get_target() == third, "edge target is correct");

  check(graph.is_valid(), "graph is valid after insertion");
}

void test_replace_endpoints() {
  graph::orgraph_t<node_data_t, edge_data_t> graph;

  const auto first = graph.create_node(node_data_t{"first", 1});
  const auto second = graph.create_node(node_data_t{"second", 2});
  const auto third = graph.create_node(node_data_t{"third", 3});

  const auto edge = graph.create_edge(first, second, edge_data_t{"edge"});

  graph.replace_source(edge, third);
  check(edge->get_source() == third, "source was replaced");
  check(first->get_outgoing_edges().empty(), "old source was detached");
  check(third->get_outgoing_edges().size() == 1, "new source was attached");

  graph.replace_target(edge, first);
  check(edge->get_target() == first, "target was replaced");
  check(second->get_incoming_edges().empty(), "old target was detached");
  check(first->get_incoming_edges().size() == 1, "new target was attached");
  check(graph.is_valid(), "graph is valid after endpoint replacement");
}

void test_removal() {
  graph::orgraph_t<node_data_t, edge_data_t> graph;

  const auto first = graph.create_node(node_data_t{"first", 1});
  const auto second = graph.create_node(node_data_t{"second", 2});
  const auto third = graph.create_node(node_data_t{"third", 3});

  const auto first_to_second = graph.create_edge(first, second, edge_data_t{"a"});
  const auto second_to_third = graph.create_edge(second, third, edge_data_t{"b"});
  const auto first_to_third = graph.create_edge(first, third, edge_data_t{"c"});

  graph.remove_edge(first_to_third);
  check(graph.edge_count() == 2, "one edge was removed");
  check(first->get_outgoing_edges().size() == 1,
        "removed edge is detached from source");
  check(third->get_incoming_edges().size() == 1,
        "removed edge is detached from target");
  check(first_to_second->get_source() == first, "other edge is untouched");
  check(second_to_third->get_target() == third, "other edge is untouched");

  graph.remove_node(second);
  check(graph.node_count() == 2, "node was removed");
  check(graph.edge_count() == 0, "incident edges were removed");
  check(first->get_outgoing_edges().empty(), "first has no outgoing edges");
  check(third->get_incoming_edges().empty(), "third has no incoming edges");
  check(graph.is_valid(), "graph is valid after removal");
}

void test_void_data() {
  graph::orgraph_t<void, void> graph;

  const auto first = graph.create_node();
  const auto second = graph.create_node();
  const auto edge = graph.create_edge(first, second);

  check(edge->get_source() == first, "void-data edge source is correct");
  check(edge->get_target() == second, "void-data edge target is correct");
  check(graph.is_valid(), "void-data graph is valid");

  std::ostringstream dot;
  graph.write_dot(dot, [] { return std::string{"node"}; },
                  [] { return std::string{"edge"}; });
  check(dot.str().find("digraph G") != std::string::npos,
        "DOT output contains graph header");
  check(dot.str().find("->") != std::string::npos, "DOT output contains edge");
}

void test_dot_output() {
  graph::orgraph_t<node_data_t, edge_data_t> graph;

  const auto first = graph.create_node(node_data_t{"first \"quoted\"", 1});
  const auto second = graph.create_node(node_data_t{"second", 2});
  graph.create_edge(first, second, edge_data_t{"labelled"});

  std::ostringstream dot;
  graph.write_dot(
      dot, [](const node_data_t &data) { return data.name; },
      [](const edge_data_t &data) { return data.label; });

  const std::string text = dot.str();
  check(text.find("first \\\"quoted\\\"") != std::string::npos,
        "DOT labels are escaped");
  check(text.find("labelled") != std::string::npos, "DOT edge label is present");
}

void test_tree() {
  tree::tree_t<node_data_t, edge_data_t> tree;

  const auto root = tree.create_node(node_data_t{"root", 0});
  const auto left = tree.create_node(node_data_t{"left", 1});
  const auto right = tree.create_node(node_data_t{"right", 2});

  check(tree.get_root() == root, "first node becomes root");
  check(tree.has_root(), "tree reports root");

  tree.create_edge(root, left, edge_data_t{"left"});
  tree.create_edge(root, right, edge_data_t{"right"});

  check(tree.is_valid(), "tree is valid");
  check_throws([&] { tree.create_edge(left, right, edge_data_t{"bad"}); },
               "tree rejects a second parent");
  check_throws([&] { tree.create_edge(left, root, edge_data_t{"bad"}); },
               "tree rejects a cycle");
  check(tree.is_valid(), "tree remains valid after rejected operations");
}

void test_tree_hides_mutable_graph_interface() {
  using tree_t = tree::tree_t<node_data_t, edge_data_t>;
  using graph_t = graph::orgraph_t<node_data_t, edge_data_t>;

  static_assert(std::is_base_of_v<graph_t, tree_t>,
                "tree_t must derive from orgraph_t");
  static_assert(!std::is_convertible_v<tree_t *, graph_t *>,
                "tree_t must not expose the mutable graph interface");
}

void test_tree_root_removal() {
  tree::tree_t<node_data_t, edge_data_t> tree;

  const auto root = tree.create_node(node_data_t{"root", 0});
  const auto child = tree.create_node(node_data_t{"child", 1});

  tree.create_edge(root, child, edge_data_t{"edge"});
  tree.remove_node(root);

  check(tree.has_root(), "tree still has a root");
  check(tree.get_root() == child, "remaining node becomes root");
  check(tree.is_valid(), "tree is valid after root removal");

  tree.remove_node(child);
  check(!tree.has_root(), "empty tree has no root");
  check(tree.is_valid(), "empty tree is valid");
}

} // namespace

int main() {
  test_empty_graph();
  test_nodes_and_edges();
  test_replace_endpoints();
  test_removal();
  test_void_data();
  test_dot_output();
  test_tree();
  test_tree_hides_mutable_graph_interface();
  test_tree_root_removal();
  return 0;
}
