#include "lua_strings.h"

#include <algorithm>
#include <cstddef>

namespace moengine {
namespace {

// If `text` begins with "[[", "[==[" and so on, returns what is between that
// and its end, and removes both from `text`.
bool TakeLongBracket(std::string_view& text, std::string_view& content) {
  if (!text.starts_with('[')) return false;
  const size_t level = text.find_first_not_of('=', 1);
  if (level == std::string_view::npos || text[level] != '[') return false;
  const std::string end = "]" + std::string(level - 1, '=') + "]";
  const size_t begin = level + 1;
  const size_t close = text.find(end, begin);
  content = text.substr(begin, close == std::string_view::npos
                                   ? std::string_view::npos
                                   : close - begin);
  text.remove_prefix(close == std::string_view::npos ? text.size()
                                                     : close + end.size());
  return true;
}

// `text` begins after the quote. Only translates what paths can contain; other
// escape sequences stay as they are.
std::string TakeQuoted(std::string_view& text, char quote) {
  std::string value;
  size_t i = 0;
  for (; i < text.size() && text[i] != quote && text[i] != '\n'; ++i) {
    if (text[i] != '\\' || i + 1 == text.size()) {
      value += text[i];
      continue;
    }
    ++i;
    if (text[i] != '\\' && text[i] != '"' && text[i] != '\'') value += '\\';
    value += text[i];
  }
  text.remove_prefix(std::min(i + 1, text.size()));
  return value;
}

}  // namespace

std::vector<std::string> LuaStrings(std::string_view source) {
  std::vector<std::string> strings;
  while (!source.empty()) {
    std::string_view content;
    if (source.starts_with("--")) {
      source.remove_prefix(2);
      if (TakeLongBracket(source, content)) continue;
      source.remove_prefix(std::min(source.find('\n'), source.size()));
    } else if (source.front() == '"' || source.front() == '\'') {
      const char quote = source.front();
      source.remove_prefix(1);
      strings.push_back(TakeQuoted(source, quote));
    } else if (TakeLongBracket(source, content)) {
      // Lua skips a first empty line.
      if (content.starts_with('\n')) content.remove_prefix(1);
      strings.emplace_back(content);
    } else {
      source.remove_prefix(1);
    }
  }
  return strings;
}

}  // namespace moengine
