#include "profiler_panel.h"

#include <imgui.h>

#include <chrono>
#include <string>

#include "moengine/editor/play_mode.h"

namespace moengine {
namespace {

using Milliseconds = std::chrono::duration<float, std::milli>;

// At 60 frames per second.
constexpr float kFrameMilliseconds = 1000.0f / 60;

void DrawRow(const std::string& name, float milliseconds) {
  ImGui::TableNextRow();
  ImGui::TableNextColumn();
  // Lights up under the pointer.
  ImGui::Selectable(name.c_str(), false, ImGuiSelectableFlags_SpanAllColumns);
  ImGui::SetItemTooltip("The bar is the time of a frame at 60 per second.");
  ImGui::TableNextColumn();
  ImGui::Text("%.2f ms", static_cast<double>(milliseconds));
  ImGui::TableNextColumn();
  ImGui::ProgressBar(milliseconds / kFrameMilliseconds,
                     ImVec2(-FLT_MIN, ImGui::GetTextLineHeight()), "");
}

bool BeginRows(const char* title) {
  if (!ImGui::BeginTable(title, 3, ImGuiTableFlags_SizingFixedFit)) {
    return false;
  }
  ImGui::TableSetupColumn(title);
  ImGui::TableSetupColumn("Time");
  ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch);
  ImGui::TableHeadersRow();
  return true;
}

void DrawSystems(const PlayMode::StepTimes& times) {
  const auto frames = static_cast<float>(times.frames);
  const float average = Milliseconds(times.total).count() / frames;
  if (BeginRows("CPU")) {
    for (const SystemTime& system : times.systems) {
      DrawRow(system.name, Milliseconds(system.time).count() / frames);
    }
    DrawRow("everything", average);
    DrawRow("longest frame", Milliseconds(times.longest).count());
    ImGui::EndTable();
  }
}

}  // namespace

void ProfilerPanel::Draw(const UiContext& context) {
  if (!ImGui::Begin("Profiler")) {
    ImGui::End();
    return;
  }
  const PlayMode* const play = context.editor.play();
  if (!play) {
    ImGui::TextDisabled("No project is open.");
    ImGui::End();
    return;
  }
  const float width = ImGui::GetContentRegionAvail().x;
  if (ImGui::BeginChild("cpu", ImVec2(width * 0.5f, 0))) {
    if (play->last_times().frames > 0) {
      DrawSystems(play->last_times());
    } else {
      ImGui::TextDisabled("Play the game to see what it needs.");
    }
  }
  ImGui::EndChild();
  ImGui::SameLine();
  if (ImGui::BeginChild("gpu")) {
    constexpr double kReadSeconds = 0.5;
    const double now = ImGui::GetTime();
    if (play->renderer() &&
        (read_time_ < 0 || now - read_time_ >= kReadSeconds)) {
      passes_ = play->renderer()->PassTimes();
      read_time_ = now;
    }
    if (!passes_.empty() && BeginRows("GPU")) {
      float total = 0;
      for (const PassTime& pass : passes_) {
        DrawRow(pass.name, pass.milliseconds);
        total += pass.milliseconds;
      }
      DrawRow("everything", total);
      ImGui::EndTable();
    }
  }
  ImGui::EndChild();
  ImGui::End();
}

}  // namespace moengine
