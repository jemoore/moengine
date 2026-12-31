#include "console_panel.h"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <array>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "moengine/editor/project.h"
#include "ui_context.h"

namespace moengine {
namespace {

ImVec4 ColorOf(LogLevel level) {
  switch (level) {
    case LogLevel::kError:
      return {1, 0.4f, 0.4f, 1};
    case LogLevel::kWarning:
      return {1, 0.8f, 0.3f, 1};
    case LogLevel::kInfo:
      return {0.9f, 0.9f, 0.9f, 1};
    case LogLevel::kDebug:
      break;
  }
  return {0.6f, 0.6f, 0.6f, 1};
}

}  // namespace

void ConsolePanel::ReadNew() {
  constexpr size_t kPage = 1'000;
  bool has_more = true;
  while (has_more) {
    const LogHistory::Page page = log_.Read({.after = last_}, kPage);
    has_more = page.has_more;
    for (const auto& [number, entry] : page.entries) {
      last_ = number;
      std::string text = "[" + entry.category + "] " + entry.message;
      for (const LogField& field : entry.fields) {
        text.append(" ").append(field.key).append("=").append(field.value);
      }
      lines_.push_back({.level = entry.level, .text = std::move(text)});
    }
    while (lines_.size() > kMaxLines) lines_.pop_front();
    if (page.entries.empty()) break;
  }
}

void ConsolePanel::Draw(const UiContext& context, SourcePanel& source) {
  ReadNew();
  if (!ImGui::Begin("Console")) {
    ImGui::End();
    return;
  }
  if (ImGui::Button("Clear")) lines_.clear();
  ImGui::SameLine();
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7);
  constexpr std::array kLevels = {"Everything", "Info", "Warnings", "Errors"};
  ImGui::Combo("##level", &min_level_, kLevels.data(),
               static_cast<int>(kLevels.size()));
  ImGui::SameLine();
  ImGui::SetNextItemWidth(-FLT_MIN);
  ImGui::InputTextWithHint("##search", "Search", &search_);

  if (ImGui::BeginChild("lines", ImVec2(0, 0), ImGuiChildFlags_None,
                        ImGuiWindowFlags_HorizontalScrollbar)) {
    std::vector<const Line*> visible;
    for (const Line& line : lines_) {
      if (static_cast<int>(line.level) >= min_level_ &&
          ContainsIgnoringCase(line.text, search_)) {
        visible.push_back(&line);
      }
    }
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(visible.size()));
    while (clipper.Step()) {
      for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
        const Line& line = *visible[static_cast<size_t>(i)];
        ImGui::PushStyleColor(ImGuiCol_Text, ColorOf(line.level));
        // A line each, so that all have the same height.
        const std::string first = line.text.substr(0, line.text.find('\n'));
        ImGui::PushID(i);
        if (ImGui::Selectable(first.c_str())) {
          ImGui::SetClipboardText(line.text.c_str());
          const Project* const project = context.editor.project();
          if (std::optional<SourceLocation> location =
                  project ? FindLocation(project->assets(), line.text)
                          : std::nullopt) {
            source.Show(*std::move(location));
          }
        }
        ImGui::PopID();
        ImGui::PopStyleColor();
        ImGui::SetItemTooltip(
            "%s\n\nClick to copy, and to see the script if there is one.",
            line.text.c_str());
      }
    }
    // Follows new lines unless the user looks at older ones.
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1);
  }
  ImGui::EndChild();
  ImGui::End();
}

}  // namespace moengine
