#include "frontend/diagnostic.hpp"

#include <sstream>

namespace frontend {
namespace {

// Возвращает строку source, в которой находится позиция location.
std::string_view line_at(std::string_view source, std::size_t offset) {
  if (offset > source.size()) {
    offset = source.size();
  }
  const std::size_t previous_newline =
      source.rfind('\n', offset == 0 ? 0 : offset - 1);
  const std::size_t begin = (previous_newline == std::string_view::npos ||
                             previous_newline >= offset)
                                ? 0
                                : previous_newline + 1;
  std::size_t line_end = source.find('\n', offset);
  if (line_end == std::string_view::npos) {
    line_end = source.size();
  }
  if (line_end > begin && source[line_end - 1] == '\r') {
    --line_end;
  }
  return source.substr(begin, line_end - begin);
}

} // namespace

std::string format_diagnostic(std::string_view source, std::string_view filename,
                              const diagnostic_t &diagnostic) {
  const std::string_view shown_filename =
      filename.empty() ? std::string_view{"<input>"} : filename;
  const std::string_view line = line_at(source, diagnostic.span.begin.offset);

  std::string kind_name;
  switch (diagnostic.kind) {
  case diagnostic_kind_t::lexical:
    kind_name = "lexical";
    break;
  case diagnostic_kind_t::syntax:
    kind_name = "syntax";
    break;
  case diagnostic_kind_t::semantic:
    kind_name = "semantic";
    break;
  case diagnostic_kind_t::hir:
    kind_name = "hir";
    break;
  }

  std::ostringstream result;
  result << shown_filename << ':' << diagnostic.span.begin.line << ':'
         << diagnostic.span.begin.column << ": " << kind_name
         << " error: " << diagnostic.message << '\n';

  // Табуляции разворачиваем, иначе маркер ошибки окажется не под тем символом.
  std::string rendered_line;
  std::size_t caret_column = 1;
  for (std::size_t i = 0; i < line.size(); ++i) {
    if (i + 1 == diagnostic.span.begin.column) {
      caret_column = rendered_line.size() + 1;
    }
    const char character = line[i];
    if (character == '\t') {
      const std::size_t spaces = 4 - (rendered_line.size() % 4);
      rendered_line.append(spaces, ' ');
    } else {
      rendered_line.push_back(character);
    }
  }
  if (diagnostic.span.begin.column > line.size()) {
    caret_column = rendered_line.size() + 1;
  }

  result << rendered_line << '\n'
         << std::string(caret_column - 1, ' ') << '^';
  return result.str();
}

} // namespace frontend
