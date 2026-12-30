#include "moengine/editor/engine_commands.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "embedded/Guide.h"
#include "embedded/LuaReference.h"
#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/reflect/json_schema.h"
#include "moengine/reflect/suggest.h"

namespace moengine {
namespace {

struct Section {
  std::string title;  // Such as "Lua: Physics".
  std::string text;
};

std::string ToText(std::span<const uint8_t> bytes) {
  // Git may have changed the ends of lines on Windows.
  std::string text;
  text.reserve(bytes.size());
  for (const uint8_t byte : bytes) {
    if (byte != '\r') text += static_cast<char>(byte);
  }
  return text;
}

// Adds a section for each heading that has text.
void AddSections(std::string_view document, std::string_view prefix,
                 std::vector<Section>& sections) {
  Section section;
  const auto finish = [&] {
    while (section.text.ends_with('\n')) section.text.pop_back();
    if (!section.title.empty() && !section.text.empty()) {
      sections.push_back(std::move(section));
    }
    section = {};
  };
  while (!document.empty()) {
    const size_t end = std::min(document.find('\n'), document.size());
    const std::string_view line = document.substr(0, end);
    document.remove_prefix(std::min(end + 1, document.size()));
    if (line.starts_with('#')) {
      finish();
      const std::string_view title = line.substr(line.find_first_not_of("# "));
      section.title = std::string(prefix) + std::string(title);
    } else if (!line.empty() || !section.text.empty()) {
      section.text += line;
      section.text += '\n';
    }
  }
  finish();
}

std::vector<Section> LoadSections() {
  std::vector<Section> sections;
  AddSections(ToText(embedded::kGuide), "Guide: ", sections);
  AddSections(ToText(embedded::kLuaReference), "Lua: ", sections);
  return sections;
}

struct DescribeRequest {
  std::vector<std::string> components;
};
struct Description {
  std::string version;
  std::string guide;
  std::vector<std::string> sections;
  Json components = Json::object();
};
struct ReadRequest {
  std::string section;
};
struct DocsSection {
  std::string section;
  std::string text;
};
struct SearchRequest {
  std::string query;
  int limit = 10;
};
struct SearchResult {
  std::vector<DocsSection> matches;
  int total = 0;
};

StatusOr<Description> Describe(const ComponentRegistry& components,
                               const DescribeRequest& request) {
  const TypeRegistry& types = components.types();
  Description result;
  if (!request.components.empty()) {
    for (const std::string& name : request.components) {
      MO_ASSIGN_OR_RETURN(const StructInfo* const type,
                          types.FindComponent(name));
      result.components[name] = JsonSchema(*type);
    }
    return result;
  }
  result.version = MOENGINE_VERSION;
  result.guide = ToText(embedded::kGuide);
  for (const Section& section : LoadSections()) {
    result.sections.push_back(section.title);
  }
  for (const auto& [name, type] : types.components()) {
    result.components[name] = {{"description", type->doc}};
  }
  return result;
}

StatusOr<DocsSection> ReadDocs(const ReadRequest& request) {
  const std::vector<Section> sections = LoadSections();
  std::vector<std::string_view> titles;
  titles.reserve(sections.size());
  for (const Section& section : sections) {
    if (section.title == request.section) {
      return DocsSection{.section = section.title, .text = section.text};
    }
    titles.push_back(section.title);
  }
  return Status(StatusCode::kNotFound,
                "unknown section \"" + request.section + "\"" +
                    DidYouMean(request.section, titles) +
                    " engine.describe lists all of them");
}

std::string LowerCase(std::string text) {
  for (char& c : text) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return text;
}

// Entries of the reference are a line that begins with "- " and those that
// belong to it. Everything else counts as one paragraph.
std::vector<std::string> SplitEntries(const std::string& text) {
  std::vector<std::string> entries(1);
  size_t begin = 0;
  while (begin < text.size()) {
    const size_t end = std::min(text.find('\n', begin), text.size());
    const std::string line = text.substr(begin, end - begin);
    begin = end + 1;
    if ((line.starts_with("- ") || line.empty()) && !entries.back().empty()) {
      entries.emplace_back();
    }
    if (line.empty()) continue;
    if (!entries.back().empty()) entries.back() += '\n';
    entries.back() += line;
  }
  return entries;
}

StatusOr<SearchResult> SearchDocs(const SearchRequest& request) {
  std::vector<std::string> words;
  std::string word;
  for (const char c : LowerCase(request.query) + " ") {
    if (c != ' ') {
      word += c;
    } else if (!word.empty()) {
      words.push_back(std::exchange(word, {}));
    }
  }
  if (words.empty()) {
    return Status(StatusCode::kInvalidArgument, "the query is empty");
  }
  SearchResult result;
  std::ptrdiff_t best = 1;
  for (const Section& section : LoadSections()) {
    const std::string title = LowerCase(section.title);
    for (std::string& entry : SplitEntries(section.text)) {
      const std::string text = title + "\n" + LowerCase(entry);
      const std::ptrdiff_t count =
          std::count_if(words.begin(), words.end(), [&](const std::string& w) {
            return text.find(w) != std::string::npos;
          });
      if (count < best || entry.empty()) continue;
      if (count > best) {
        best = count;
        result = {};
      }
      if (result.total++ < request.limit) {
        result.matches.push_back(
            {.section = section.title, .text = std::move(entry)});
      }
    }
  }
  return result;
}

}  // namespace

void RegisterEngineCommands(CommandRegistry& registry,
                            const ComponentRegistry& components) {
  TypeRegistry& types = registry.types();
  types.Struct<DescribeRequest>("DescribeRequest")
      .Field("components", &DescribeRequest::components)
      .Doc(
          "Returns the schema of these components, such as [\"Camera\"], and "
          "nothing else.");
  types.Struct<Description>("Description")
      .Field("version", &Description::version)
      .Field("guide", &Description::guide)
      .Doc("How to build a game.")
      .Field("sections", &Description::sections)
      .Doc("What docs.read can return.")
      .Field("components", &Description::components)
      .Doc("By name: what they do, or their schema.");
  types.Struct<ReadRequest>("ReadRequest")
      .Field("section", &ReadRequest::section)
      .Doc("Such as \"Lua: Physics\". See engine.describe.")
      .Required();
  types.Struct<DocsSection>("DocsSection")
      .Field("section", &DocsSection::section)
      .Field("text", &DocsSection::text);
  types.Struct<SearchRequest>("SearchRequest")
      .Field("query", &SearchRequest::query)
      .Doc("Words. Finds the entries that have the most of them.")
      .Required()
      .Field("limit", &SearchRequest::limit)
      .Range(1, 100);
  types.Struct<SearchResult>("SearchResult")
      .Field("matches", &SearchResult::matches)
      .Field("total", &SearchResult::total);

  registry.AddGlobal<DescribeRequest, Description>(
      "engine.describe", CommandKind::kRead,
      "Explains how to build a game, and lists all components and sections of "
      "the documentation. Begin with this.",
      [&components](const DescribeRequest& request) {
        return Describe(components, request);
      });
  registry.AddGlobal<ReadRequest, DocsSection>(
      "docs.read", CommandKind::kRead,
      "Returns a section of the documentation, such as all Lua functions for "
      "physics.",
      [](const ReadRequest& request) { return ReadDocs(request); });
  registry.AddGlobal<SearchRequest, SearchResult>(
      "docs.search", CommandKind::kRead,
      "Searches the documentation, including all Lua functions.",
      [](const SearchRequest& request) { return SearchDocs(request); });
}

}  // namespace moengine
