#include "frontend/ast_printer.hpp"
#include "frontend/diagnostic.hpp"
#include "frontend/lexer.hpp"
#include "frontend/parser.hpp"
#include "frontend/semantic.hpp"
#include "frontend/token.hpp"
#include "hir/hir.hpp"
#include "hir/hir_builder.hpp"
#include "hir/optimizer.hpp"
#include "lir/lir.hpp"
#include "lir/optimizer.hpp"
#include "codegen/codegen_c.hpp"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void print_usage(std::ostream &stream, const char *program) {
  stream << "usage: " << program
         << " [-O0|-O1|--optimize] [--stats] [--tokens] [--semantic] [--hir] "
            "[--lir] [--c] [--compare] <file.copt>\n"
         << "\n"
         << "  -O0, --no-optimize  disable optimizations (default)\n"
         << "  -O1, -O, --optimize enable HIR and LIR optimizations\n"
         << "  --compare           print -O0 vs -O1 metrics side by side\n"
         << "  --stats             print optimization pass counters to stderr\n"
         << "  --tokens            print the token stream before the AST\n"
         << "  --semantic          print function signatures, variables and expression types\n"
         << "  --hir               print the high-level linear IR and its CFG\n"
         << "  --lir               print the low-level IR\n"
         << "  --c                 print generated pseudo-assembler C (for chibicc)\n"
         << "  --help              show this message\n";
}

std::string read_file(const std::string &path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    throw std::runtime_error("cannot open file '" + path + "'");
  }

  std::ostringstream contents;
  contents << file.rdbuf();
  return contents.str();
}

void print_tokens(const std::vector<frontend::token_t> &tokens) {
  for (std::size_t index = 0; index < tokens.size(); ++index) {
    const frontend::token_t &token = tokens[index];
    std::cout << index << ": " << frontend::token_kind_name(token.kind) << " '"
              << token.text << "' at " << token.span.begin.line << ':'
              << token.span.begin.column << '\n';
  }
}

struct metrics_t {
  std::size_t hir_operations = 0;
  std::size_t hir_objects = 0;
  std::size_t hir_blocks = 0;
  std::size_t lir_instructions = 0;
  std::size_t lir_vregs = 0;
  std::size_t lir_physical = 0;
  std::size_t lir_spilled = 0;
  std::size_t lir_globals = 0;
  std::size_t call_saves = 0;
  std::uint64_t frame_bytes = 0;
  std::size_t c_lines = 0;
  std::size_t c_bytes = 0;
};

std::size_t count_lines(const std::string &text) {
  return static_cast<std::size_t>(
      std::count(text.begin(), text.end(), '\n'));
}

metrics_t collect_metrics(const hir::translation_unit_t &unit,
                          const lir::program_t &program,
                          const std::string &generated_c) {
  metrics_t metrics;
  for (const hir::function_t &function : unit.functions) {
    if (function.external) {
      continue;
    }
    metrics.hir_operations += function.operations.size();
    metrics.hir_objects += function.objects.size();
    metrics.hir_blocks += function.cfg.blocks.size();
  }

  metrics.lir_globals = program.globals.size();
  for (const lir::function_t &function : program.functions) {
    metrics.lir_instructions += function.instructions.size();
    metrics.lir_vregs += function.vregs.size();
    metrics.frame_bytes += function.frame_size;
    std::size_t physical = 0;
    for (const lir::vreg_t &vreg : function.vregs) {
      if (vreg.physical_register) {
        ++physical;
      }
    }
    metrics.lir_physical += physical;
    metrics.lir_spilled += function.vregs.size() - physical;
    for (const lir::instruction_t &instruction : function.instructions) {
      if (instruction.opcode != lir::opcode_t::call) {
        continue;
      }
      metrics.call_saves +=
          function.save_all_vregs_on_call ? physical
                                          : instruction.saved_vregs.size();
    }
  }

  metrics.c_lines = count_lines(generated_c);
  metrics.c_bytes = generated_c.size();
  return metrics;
}

void print_row(const std::string &name, std::uint64_t before,
               std::uint64_t after) {
  const long long change =
      after == before ? 0LL
                      : (static_cast<long long>(after) -
                         static_cast<long long>(before));
  std::cout << std::left << std::setw(18) << name << std::right
            << std::setw(10) << before << std::setw(10) << after
            << std::setw(10);
  if (before != 0) {
    const double percent =
        100.0 * static_cast<double>(change) / static_cast<double>(before);
    std::cout << std::fixed << std::setprecision(1) << percent << '%';
  } else {
    std::cout << "n/a";
  }
  std::cout << '\n';
}

void print_comparison(const std::string &path, const metrics_t &baseline,
                      const metrics_t &optimized,
                      const hir::optimization_stats_t &hir_stats,
                      const lir::optimization_stats_t &lir_stats) {
  std::cout << "Optimization comparison for " << path << '\n';
  std::cout << std::left << std::setw(18) << "metric" << std::right
            << std::setw(10) << "-O0" << std::setw(10) << "-O1"
            << std::setw(10) << "change" << '\n';
  print_row("hir_operations", baseline.hir_operations,
            optimized.hir_operations);
  print_row("hir_objects", baseline.hir_objects, optimized.hir_objects);
  print_row("hir_blocks", baseline.hir_blocks, optimized.hir_blocks);
  print_row("lir_instructions", baseline.lir_instructions,
            optimized.lir_instructions);
  print_row("lir_vregs", baseline.lir_vregs, optimized.lir_vregs);
  print_row("lir_physical", baseline.lir_physical, optimized.lir_physical);
  print_row("lir_spilled", baseline.lir_spilled, optimized.lir_spilled);
  print_row("lir_call_saves", baseline.call_saves, optimized.call_saves);
  print_row("lir_globals", baseline.lir_globals, optimized.lir_globals);
  print_row("frame_bytes", baseline.frame_bytes, optimized.frame_bytes);
  print_row("c_lines", baseline.c_lines, optimized.c_lines);
  print_row("c_bytes", baseline.c_bytes, optimized.c_bytes);

  std::cout << "\nHIR passes (-O1): folded=" << hir_stats.constants_folded
            << " propagated=" << hir_stats.constants_propagated
            << " copies=" << hir_stats.copies_propagated
            << " algebraic=" << hir_stats.algebraic_simplified
            << " branch_folds=" << hir_stats.branches_folded
            << " dead_ops=" << hir_stats.dead_operations_removed
            << " unreachable_blocks=" << hir_stats.unreachable_blocks_removed
            << " objects_removed=" << hir_stats.objects_removed << '\n';
  std::cout << "LIR passes (-O1): dead_instructions="
            << lir_stats.dead_instructions_removed
            << " physical_vregs=" << lir_stats.physical_vregs
            << " spilled_vregs=" << lir_stats.spilled_vregs
            << " home_slots=" << lir_stats.home_slots_before << " -> "
            << lir_stats.home_slots_after
            << " call_saves=" << lir_stats.call_saves_before << " -> "
            << lir_stats.call_saves_after << '\n';
}

void print_stats(const hir::optimization_stats_t &hir_stats,
                 const lir::optimization_stats_t &lir_stats) {
  std::cerr << "HIR: ops " << hir_stats.operations_before << " -> "
            << hir_stats.operations_after << ", objects "
            << hir_stats.objects_before << " -> " << hir_stats.objects_after
            << ", blocks " << hir_stats.blocks_before << " -> "
            << hir_stats.blocks_after << " (folded="
            << hir_stats.constants_folded
            << ", algebraic=" << hir_stats.algebraic_simplified
            << ", branch_folds=" << hir_stats.branches_folded
            << ", dead_ops=" << hir_stats.dead_operations_removed
            << ", unreachable_blocks="
            << hir_stats.unreachable_blocks_removed << ")\n";
  std::cerr << "LIR: instructions " << lir_stats.instructions_before << " -> "
            << lir_stats.instructions_after << ", frame "
            << lir_stats.frame_bytes_before << " -> "
            << lir_stats.frame_bytes_after << " bytes, home_slots "
            << lir_stats.home_slots_before << " -> "
            << lir_stats.home_slots_after << ", call_saves "
            << lir_stats.call_saves_before << " -> "
            << lir_stats.call_saves_after << "\n";
}

} // namespace

int main(int argc, char **argv) {
  std::string path;
  bool show_tokens = false;
  bool show_semantic = false;
  bool show_hir = false;
  bool show_lir = false;
  bool show_c = false;
  bool show_compare = false;
  bool show_stats = false;
  int opt_level = 0;

  for (int index = 1; index < argc; ++index) {
    const std::string argument = argv[index];
    if (argument == "--help" || argument == "-h") {
      print_usage(std::cout, argv[0]);
      return 0;
    }
    if (argument == "--tokens") {
      show_tokens = true;
      continue;
    }
    if (argument == "--semantic") {
      show_semantic = true;
      continue;
    }
    if (argument == "--hir") {
      show_hir = true;
      continue;
    }
    if (argument == "--lir") {
      show_lir = true;
      continue;
    }
    if (argument == "--c") {
      show_c = true;
      continue;
    }
    if (argument == "--compare") {
      show_compare = true;
      continue;
    }
    if (argument == "--stats") {
      show_stats = true;
      continue;
    }
    if (argument == "-O0" || argument == "--no-optimize") {
      opt_level = 0;
      continue;
    }
    if (argument == "-O1" || argument == "-O" ||
        argument == "--optimize") {
      opt_level = 1;
      continue;
    }
    if (!argument.empty() && argument[0] == '-') {
      std::cerr << "unknown option: " << argument << '\n';
      print_usage(std::cerr, argv[0]);
      return 2;
    }
    if (!path.empty()) {
      std::cerr << "only one input file is supported\n";
      print_usage(std::cerr, argv[0]);
      return 2;
    }
    path = argument;
  }

  if (path.empty()) {
    print_usage(std::cerr, argv[0]);
    return 2;
  }

  std::string source;
  try {
    source = read_file(path);
  } catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
  }

  try {
    const std::vector<frontend::token_t> tokens =
        frontend::lexer_t(source).tokenize();
    if (show_tokens) {
      print_tokens(tokens);
    }

    frontend::parser_t parser(tokens);
    const std::unique_ptr<frontend::program_t> program = parser.parse_program();
    const frontend::semantic_result_t semantic =
        frontend::analyze_program(*program);
    const hir::translation_unit_t unoptimized_unit =
        hir::build_translation_unit(*program, semantic);
    hir::validate_translation_unit(unoptimized_unit);

    if (show_compare) {
      const lir::program_t baseline_lir =
          lir::lower_program(unoptimized_unit);
      const std::string baseline_c = codegen::generate_c(baseline_lir);
      const metrics_t baseline_metrics =
          collect_metrics(unoptimized_unit, baseline_lir, baseline_c);

      hir::translation_unit_t optimized_unit = unoptimized_unit;
      const hir::optimization_stats_t hir_stats =
          hir::optimize_translation_unit(optimized_unit);
      hir::validate_translation_unit(optimized_unit);
      lir::program_t optimized_lir = lir::lower_program(optimized_unit);
      const lir::optimization_stats_t lir_stats =
          lir::optimize_program(optimized_lir);
      const std::string optimized_c = codegen::generate_c(optimized_lir);
      const metrics_t optimized_metrics =
          collect_metrics(optimized_unit, optimized_lir, optimized_c);

      print_comparison(path, baseline_metrics, optimized_metrics, hir_stats,
                       lir_stats);
      return 0;
    }

    hir::translation_unit_t unit = unoptimized_unit;
    hir::optimization_stats_t hir_stats;
    lir::optimization_stats_t lir_stats;
    if (opt_level > 0) {
      hir_stats = hir::optimize_translation_unit(unit);
      hir::validate_translation_unit(unit);
    }
    const lir::program_t low_level = lir::lower_program(unit);
    lir::program_t optimized_low_level = low_level;
    if (opt_level > 0) {
      lir_stats = lir::optimize_program(optimized_low_level);
      if (show_stats) {
        print_stats(hir_stats, lir_stats);
      }
    }

    if (show_semantic) {
      std::cout << "Semantic analysis:\n"
                << frontend::format_semantic_result(semantic);
    }

    if (show_hir) {
      std::cout << "HIR:\n" << hir::print_translation_unit(unit);
    }

    if (show_lir) {
      std::cout << "LIR:\n"
                << lir::print_program(opt_level > 0 ? optimized_low_level
                                                    : low_level);
    }

    if (show_c) {
      std::cout << codegen::generate_c(opt_level > 0 ? optimized_low_level
                                                    : low_level);
      return 0;
    }

    std::cout << frontend::print_ast(*program);
    return 0;
  } catch (const frontend::frontend_error_t &error) {
    std::cerr << frontend::format_diagnostic(source, path,
                                             error.diagnostic())
              << '\n';
    return 1;
  } catch (const std::exception &error) {
    std::cerr << "internal error: " << error.what() << '\n';
    return 1;
  }
}
