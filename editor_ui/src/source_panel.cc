#include "source_panel.h"

#include <imgui.h>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <system_error>
#include <utility>

#include "moengine/core/file_system.h"
#include "moengine/editor/project.h"

namespace moengine {
namespace {

constexpr std::string_view kEnding = ".lua";

std::string FileOf(std::string_view path) {
  return "assets/" + std::string(path);
}

}  // namespace

std::optional<SourceLocation> FindLocation(const AssetPipeline& assets,
                                           std::string_view message) {
  for (size_t colon = message.find(':'); colon != std::string_view::npos;
       colon = message.find(':', colon + 1)) {
    const std::string_view before = message.substr(0, colon);
    if (!before.ends_with(kEnding)) continue;
    SourceLocation location;
    const char* const digits = message.data() + colon + 1;
    if (std::from_chars(digits, message.data() + message.size(), location.line)
                .ec != std::errc() ||
        location.line < 1) {
      continue;
    }
    // Names can have spaces, so only the project knows where this one begins.
    for (size_t begin = 0; begin < before.size(); ++begin) {
      constexpr std::string_view kSeparators = " \t\n\"'([";
      if (begin > 0 &&
          kSeparators.find(before[begin - 1]) == std::string_view::npos) {
        continue;
      }
      const std::string_view path = before.substr(begin);
      if (!assets.FindSource(FileOf(path))) continue;
      location.path = path;
      return location;
    }
  }
  return std::nullopt;
}

void SourcePanel::Show(SourceLocation location) {
  location_ = std::move(location);
  is_open_ = true;
  scrolls_ = true;
  lines_.clear();
}

void SourcePanel::Read(const Project& project) {
  lines_.clear();
  read_time_ = ImGui::GetTime();
  const StatusOr<std::string> text =
      project.files().ReadFile(FileOf(location_.path));
  if (!text.ok()) {
    lines_.push_back(text.status().ToString());
    return;
  }
  size_t begin = 0;
  while (begin < text->size()) {
    const size_t end = std::min(text->find('\n', begin), text->size());
    lines_.push_back(text->substr(begin, end - begin));
    begin = end + 1;
  }
}

void SourcePanel::Draw(const UiContext& context) {
  const Project* const project = context.editor.project();
  if (!project) is_open_ = false;
  if (!is_open_) return;
  if (scrolls_) ImGui::SetNextWindowFocus();
  if (ImGui::Begin("Source", &is_open_)) {
    // The user fixes the mistake in another program.
    constexpr double kReadSeconds = 0.5;
    if (lines_.empty() || ImGui::GetTime() - read_time_ > kReadSeconds) {
      Read(*project);
    }
    ImGui::TextDisabled("%s", location_.path.c_str());
    if (ImGui::BeginChild("text", ImVec2(0, 0), ImGuiChildFlags_None,
                          ImGuiWindowFlags_HorizontalScrollbar)) {
      const float height = ImGui::GetTextLineHeightWithSpacing();
      if (std::exchange(scrolls_, false)) {
        // In the middle.
        ImGui::SetScrollY(static_cast<float>(location_.line) * height -
                          ImGui::GetWindowHeight() * 0.5f);
      }
      ImGuiListClipper clipper;
      clipper.Begin(static_cast<int>(lines_.size()), height);
      while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
          ImGui::PushID(i);
          ImGui::TextDisabled("%5d", i + 1);
          ImGui::SameLine();
          const std::string& line = lines_[static_cast<size_t>(i)];
          if (ImGui::Selectable(line.empty() ? " " : line.c_str(),
                                i + 1 == location_.line)) {
            ImGui::SetClipboardText(line.c_str());
          }
          ImGui::PopID();
        }
      }
    }
    ImGui::EndChild();
  }
  ImGui::End();
}

}  // namespace moengine
