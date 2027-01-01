#include "export_form.h"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <format>
#include <string>

#include "moengine/core/json.h"
#include "moengine/editor/editor.h"

namespace moengine {
namespace {

constexpr int kFramesToShowMessage = 2;

float TextWidth() { return 32 * ImGui::GetFontSize(); }

// A list that may be long.
void DrawLines(const char* title, const Json& lines) {
  if (lines.empty() || !ImGui::CollapsingHeader(title)) return;
  ImGui::PushTextWrapPos(TextWidth());
  for (const Json& line : lines) {
    ImGui::TextUnformatted(line.get_ref<const std::string&>().c_str());
  }
  ImGui::PopTextWrapPos();
}

}  // namespace

void ExportForm::Begin(UiContext& context) {
  result_ = Json();
  countdown_ = 0;
  context.commands.Post(
      "export.platforms", Json::object(), [this](const Json& result) {
        platforms_.clear();
        for (const Json& entry : result["platforms"]) {
          platforms_.push_back({.name = entry["platform"],
                                .is_available = entry["is_available"],
                                .is_this = entry["is_this_computer"]});
          if (platform_.empty() && platforms_.back().is_this) {
            platform_ = platforms_.back().name;
          }
        }
      });
}

void ExportForm::Start(UiContext& context) {
  const EditorSession* const session = context.editor.session();
  if (session && session->is_modified()) {
    context.commands.Post("scene.save", Json::object());
  }
  context.commands.Post("export.run",
                        {{"platform", platform_},
                         {"test", tests_},
                         {"certificate", certificate_},
                         {"notary_profile", notary_profile_}},
                        [this](const Json& result) { result_ = result; });
}

void ExportForm::Draw(UiContext& context) {
  const bool is_busy = countdown_ > 0;
  if (is_busy && --countdown_ == 0) Start(context);

  ImGui::BeginDisabled(is_busy);
  for (const Platform& platform : platforms_) {
    ImGui::BeginDisabled(!platform.is_available);
    if (ImGui::RadioButton(platform.name.c_str(), platform_ == platform.name)) {
      platform_ = platform.name;
    }
    ImGui::EndDisabled();
    if (!platform.is_available) {
      ImGui::SameLine();
      ImGui::TextDisabled("There is no template for it.");
    }
  }
  ImGui::Checkbox("Run the game for 2 seconds to test it", &tests_);
  ImGui::SetItemTooltip("Only if it is for this computer.");
  if (ImGui::CollapsingHeader("Signing")) {
    ImGui::TextDisabled(
        "So that systems do not warn of the game. See the guide.");
    ImGui::InputText("Certificate", &certificate_);
    ImGui::SetItemTooltip(
        "On a Mac, its name in the keychain. On Windows, its thumbprint.");
    ImGui::InputText("Notary profile", &notary_profile_);
    ImGui::SetItemTooltip("For macOS, if Apple should check the game.");
  }
  ImGui::Separator();
  if (!result_.is_null()) DrawResult();

  const EditorSession* const session = context.editor.session();
  const bool must_save = session && session->is_modified();
  if (ImGui::Button(is_busy     ? "Exporting..."
                    : must_save ? "Save and export"
                                : "Export")) {
    context.commands.ClearError();
    result_ = Json();
    countdown_ = kFramesToShowMessage;
  }
  ImGui::EndDisabled();
}

void ExportForm::DrawResult() {
  // To copy it from there.
  std::string archive = result_["archive"];
  ImGui::SetNextItemWidth(TextWidth());
  ImGui::InputText("Exported to", &archive, ImGuiInputTextFlags_ReadOnly);
  ImGui::TextDisabled(
      "%s",
      std::format("{:.1f} MB, {} scenes, {} assets{}",
                  result_["archive_megabytes"].get<double>(),
                  result_["scenes"].size(), result_["asset_count"].get<int>(),
                  result_["was_tested"].get<bool>() ? ", tested" : "")
          .c_str());
  DrawLines("Warnings", result_["warnings"]);
  DrawLines("Left out, because nothing seems to use them", result_["left_out"]);
  ImGui::Separator();
}

}  // namespace moengine
