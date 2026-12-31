#include "value_editor.h"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "moengine/reflect/fields.h"
#include "moengine/reflect/type_registry.h"
#include "ui_context.h"

namespace moengine {
namespace {

template <typename T>
T ValueOr(StatusOr<T> value, T fallback) {
  return value.ok() ? *std::move(value) : std::move(fallback);
}

template <size_t kCount>
std::array<float, kCount> Floats(const Json& value) {
  std::array<float, kCount> result = {};
  for (size_t i = 0; i < kCount && i < value.size(); ++i) {
    result[i] = value[i].get<float>();
  }
  return result;
}

// Angles are stored in radians, but people think in degrees.
bool DragFloats(const char* label, const FieldInfo& field,
                std::span<float> values) {
  const bool is_angle = field.unit == "rad";
  const float shown_per_stored = is_angle ? glm::degrees(1.0f) : 1;
  std::vector<float> shown(values.begin(), values.end());
  for (float& value : shown) value *= shown_per_stored;
  float min = 0;
  float max = 0;
  if (field.range) {
    min = static_cast<float>(field.range->min) * shown_per_stored;
    max = static_cast<float>(field.range->max) * shown_per_stored;
  }
  // Wide ranges are often only there to keep out nonsense.
  const bool is_narrow = field.range && max - min <= 100;
  const float speed = is_narrow ? (max - min) / 500 : is_angle ? 0.5f : 0.02f;
  std::string format = "%.3f";
  if (is_angle) {
    format = "%.1f\u00b0";
  } else if (!field.unit.empty()) {
    format.append(" ").append(field.unit == "%" ? "%%" : field.unit);
  }
  const float* const least = field.range ? &min : nullptr;
  const float* const most = field.range ? &max : nullptr;
  const ImGuiSliderFlags flags =
      field.range ? ImGuiSliderFlags_AlwaysClamp : ImGuiSliderFlags_None;
  // Only a single one has its label as its name.
  const bool changed =
      shown.size() == 1
          ? ImGui::DragScalar(label, ImGuiDataType_Float, shown.data(), speed,
                              least, most, format.c_str(), flags)
          : ImGui::DragScalarN(label, ImGuiDataType_Float, shown.data(),
                               static_cast<int>(shown.size()), speed, least,
                               most, format.c_str(), flags);
  if (!changed) return false;
  for (size_t i = 0; i < values.size(); ++i) {
    values[i] = shown[i] / shown_per_stored;
    // Rounding must not leave the range.
    if (field.range) {
      values[i] = std::clamp(values[i], static_cast<float>(field.range->min),
                             static_cast<float>(field.range->max));
    }
  }
  return true;
}

template <size_t kCount>
bool EditFloats(const char* label, const FieldInfo& field, Json& value) {
  std::array<float, kCount> numbers = Floats<kCount>(value);
  if (!DragFloats(label, field, numbers)) return false;
  if (!std::ranges::all_of(numbers, [](float f) { return std::isfinite(f); })) {
    return false;
  }
  value = numbers;
  return true;
}

bool EditInt(const char* label, const FieldInfo& field, const TypeInfo& type,
             Json& value) {
  int64_t min = type.int_min;
  int64_t max = type.int_max;
  if (field.range) {
    min = std::max(min, static_cast<int64_t>(std::ceil(field.range->min)));
    max = std::min(max, static_cast<int64_t>(std::floor(field.range->max)));
  }
  auto number = value.get<int64_t>();
  if (!ImGui::DragScalar(label, ImGuiDataType_S64, &number, 0.1f, &min, &max,
                         nullptr, ImGuiSliderFlags_AlwaysClamp)) {
    return false;
  }
  value = number;
  return true;
}

// Components have linear light, but people choose colors as displays show them.
bool EditColor(const char* label, Json& value) {
  std::array<float, 4> color = Floats<4>(value);
  for (size_t i = 0; i < 3; ++i) color[i] = SrgbFromLinear(color[i]);
  if (!ImGui::ColorEdit4(
          label, color.data(),
          ImGuiColorEditFlags_Float | ImGuiColorEditFlags_AlphaPreviewHalf)) {
    return false;
  }
  for (size_t i = 0; i < 3; ++i) color[i] = LinearFromSrgb(color[i]);
  value = color;
  return true;
}

bool EditEnum(const char* label, const TypeInfo& type, Json& value) {
  bool changed = false;
  const auto current = value.get<std::string>();
  if (!ImGui::BeginCombo(label, current.c_str())) return false;
  for (const auto& [name, number] : type.enum_values) {
    if (ImGui::Selectable(name.c_str(), name == current) && name != current) {
      value = name;
      changed = true;
    }
  }
  ImGui::EndCombo();
  return changed;
}

// What a new element of a list has.
Json DefaultOf(const TypeInfo& type) {
  switch (type.kind) {
    case TypeKind::kBool:
      return false;
    case TypeKind::kInt:
    case TypeKind::kFloat:
      return 0;
    case TypeKind::kString:
      return "";
    case TypeKind::kEnum:
      return type.enum_values.empty() ? Json("")
                                      : Json(type.enum_values.front().first);
    case TypeKind::kVec2:
      return Json::array({0, 0});
    case TypeKind::kVec3:
      return Json::array({0, 0, 0});
    case TypeKind::kVec4:
      return Json::array({0, 0, 0, 0});
    case TypeKind::kQuat:
      return Json::array({0, 0, 0, 1});
    case TypeKind::kColor:
      return Json::array({1, 1, 1, 1});
    case TypeKind::kEntity:
    case TypeKind::kAsset:
    case TypeKind::kOptional:
      return nullptr;
    case TypeKind::kJson:
      return Json::object();
    case TypeKind::kList:
      return Json::array();
    case TypeKind::kStruct: {
      const StructInfo::Object object = type.structure->make();
      return ValueOr(
          GetFields(*type.structure, object.get(), FieldSelection::kAll),
          Json(Json::object()));
    }
  }
  return nullptr;
}

}  // namespace

bool ValueEditor::Edit(const FieldInfo& field, const Targets& targets,
                       const std::string& path, Json& value) {
  const Place place = {.field = field, .targets = targets, .path = path};
  ImGui::PushID(path.c_str());
  const bool changed =
      EditValue(place, *field.type, Readable(field.name).c_str(), value);
  if (!field.doc.empty()) {
    ImGui::SetItemTooltip("%s", field.doc.c_str());
  }
  ImGui::PopID();
  return changed;
}

bool ValueEditor::EditValue(const Place& place, const TypeInfo& type,
                            const char* label, Json& value) {
  switch (type.kind) {
    case TypeKind::kBool: {
      bool checked = value.get<bool>();
      if (!ImGui::Checkbox(label, &checked)) return false;
      value = checked;
      return true;
    }
    case TypeKind::kInt:
      return EditInt(label, place.field, type, value);
    case TypeKind::kFloat: {
      auto number = value.get<float>();
      if (!DragFloats(label, place.field, std::span(&number, 1)) ||
          !std::isfinite(number)) {
        return false;
      }
      value = number;
      return true;
    }
    case TypeKind::kString: {
      auto text = value.get<std::string>();
      if (!ImGui::InputText(label, &text)) return false;
      value = text;
      return true;
    }
    case TypeKind::kEnum:
      return EditEnum(label, type, value);
    case TypeKind::kVec2:
      return EditFloats<2>(label, place.field, value);
    case TypeKind::kVec3:
      return EditFloats<3>(label, place.field, value);
    case TypeKind::kVec4:
      return EditFloats<4>(label, place.field, value);
    case TypeKind::kQuat:
      return EditRotation(place, label, value);
    case TypeKind::kColor:
      return EditColor(label, value);
    case TypeKind::kEntity:
      return EditEntity(place, label, value);
    case TypeKind::kAsset:
      return EditAsset(place, label, value);
    case TypeKind::kJson:
      return EditJson(place, label, value);
    case TypeKind::kList:
      return EditList(place, type, label, value);
    case TypeKind::kOptional:
      return EditOptional(place, type, label, value);
    case TypeKind::kStruct:
      return EditStruct(place, type, label, value);
  }
  return false;
}

bool ValueEditor::EditRotation(const Place& place, const char* label,
                               Json& value) {
  const std::array<float, 4> q = Floats<4>(value);
  const Quat rotation(q[3], q[0], q[1], q[2]);
  Vec3& angles = angles_[place.path];
  // Opposite quaternions are the same rotation.
  if (std::abs(glm::dot(QuatFromEulerDegrees(angles), rotation)) < 0.999999f) {
    angles = EulerDegreesFromQuat(rotation);
  }
  Vec3 edited = angles;
  if (!ImGui::DragFloat3(label, &edited.x, 0.5f, 0, 0, "%.1f\u00b0") ||
      !std::isfinite(edited.x + edited.y + edited.z)) {
    return false;
  }
  angles = edited;
  const Quat result = QuatFromEulerDegrees(edited);
  value = {result.x, result.y, result.z, result.w};
  return true;
}

bool ValueEditor::EditEntity(const Place& place, const char* label,
                             Json& value) {
  const Scene& scene = *place.targets.scene;
  std::string preview = "None";
  if (!value.is_null()) {
    preview = "Missing";
    const auto id = EntityId::Parse(value.get<std::string>());
    const StatusOr<Entity> entity =
        id.ok() ? scene.FindById(*id) : StatusOr<Entity>(id.status());
    if (entity.ok()) preview = scene.TryGet<Name>(*entity)->name;
  }
  bool changed = false;
  if (ImGui::BeginCombo(label, preview.c_str())) {
    if (ImGui::IsWindowAppearing()) {
      search_.clear();
      ImGui::SetKeyboardFocusHere();
    }
    ImGui::InputTextWithHint("##search", "Search", &search_);
    if (ImGui::Selectable("None", value.is_null()) && !value.is_null()) {
      value = nullptr;
      changed = true;
    }
    for (const Entity entity : scene.InOrder()) {
      const std::string& name = scene.TryGet<Name>(entity)->name;
      if (!ContainsIgnoringCase(name, search_)) continue;
      const std::string id = scene.Id(entity).ToString();
      ImGui::PushID(id.c_str());
      const bool is_current = value == Json(id);
      if (ImGui::Selectable(name.c_str(), is_current) && !is_current) {
        value = id;
        changed = true;
      }
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload* const payload =
            ImGui::AcceptDragDropPayload(kEntityPayload)) {
      value = std::string(static_cast<const char*>(payload->Data),
                          static_cast<size_t>(payload->DataSize));
      changed = true;
    }
    ImGui::EndDragDropTarget();
  }
  return changed;
}

bool ValueEditor::EditAsset(const Place& place, const char* label,
                            Json& value) {
  const AssetRef current = ValueOr(AssetRefFromJson(value), AssetRef());
  const AssetInfo* const info =
      place.targets.assets ? place.targets.assets->Find(current.id) : nullptr;
  const std::string preview = current.id.is_nil() ? "None"
                              : info              ? info->path
                                                  : "Missing: " + current.path;
  const std::string& needed = place.field.asset_type;
  const auto fits = [&](const AssetInfo& asset) {
    return needed.empty() || AssetTypeName(asset.type) == needed;
  };
  const bool is_open =
      ImGui::BeginCombo(label, preview.c_str(), ImGuiComboFlags_HeightLarge);
  if (!is_open) {
    const AssetInfo* const dropped = DroppedAsset(place.targets.assets, fits);
    if (!dropped || dropped->id == current.id) return false;
    value = AssetRefToJson({.id = dropped->id, .path = dropped->path});
    return true;
  }
  bool changed = false;
  if (ImGui::IsWindowAppearing()) {
    search_.clear();
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::InputTextWithHint("##search", "Search", &search_);
  if (ImGui::Selectable("None", current.id.is_nil()) && !current.id.is_nil()) {
    value = nullptr;
    changed = true;
  }
  const auto assets = place.targets.assets ? place.targets.assets->List()
                                           : std::vector<const AssetInfo*>();
  for (const AssetInfo* const asset : assets) {
    if (!fits(*asset)) continue;
    if (!ContainsIgnoringCase(asset->path, search_)) continue;
    const bool is_current = asset->id == current.id;
    if (ImGui::Selectable(asset->path.c_str(), is_current) && !is_current) {
      value = AssetRefToJson({.id = asset->id, .path = asset->path});
      changed = true;
    }
  }
  ImGui::EndCombo();
  return changed;
}

bool ValueEditor::EditJson(const Place& place, const char* label, Json& value) {
  const auto unfinished = json_texts_.find(place.path);
  std::string text =
      unfinished != json_texts_.end()
          ? unfinished->second
          : ValueOr(WriteJson(value, JsonStyle::kPretty), std::string("{}"));
  const bool is_edited = ImGui::InputTextMultiline(
      label, &text, ImVec2(0, 4 * ImGui::GetTextLineHeightWithSpacing()));
  const bool is_active = ImGui::IsItemActive();
  StatusOr<Json> parsed = ParseJson(text);
  const bool is_valid = parsed.ok() && parsed->is_object();
  if (is_active) {
    json_texts_[place.path] = text;
  } else {
    json_texts_.erase(place.path);
  }
  if (is_active && !is_valid) {
    ImGui::TextDisabled("This has to be a JSON object.");
  }
  if (!is_edited || !is_valid || *parsed == value) return false;
  value = *std::move(parsed);
  return true;
}

bool ValueEditor::EditList(const Place& place, const TypeInfo& type,
                           const char* label, Json& value) {
  bool changed = false;
  const bool is_open =
      ImGui::TreeNodeEx("##list", ImGuiTreeNodeFlags_AllowOverlap, "%s (%zu)",
                        label, value.size());
  ImGui::SameLine();
  if (ImGui::SmallButton("Add")) {
    value.push_back(DefaultOf(*type.element));
    changed = true;
  }
  if (!is_open) return changed;
  std::optional<size_t> removed;
  for (size_t i = 0; i < value.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::SmallButton("x")) removed = i;
    ImGui::SetItemTooltip("Remove");
    ImGui::SameLine();
    Place element = place;
    element.path.append("/").append(std::to_string(i));
    changed |=
        EditValue(element, *type.element, std::to_string(i).c_str(), value[i]);
    ImGui::PopID();
  }
  if (removed) {
    value.erase(value.begin() + static_cast<std::ptrdiff_t>(*removed));
    changed = true;
  }
  ImGui::TreePop();
  return changed;
}

bool ValueEditor::EditOptional(const Place& place, const TypeInfo& type,
                               const char* label, Json& value) {
  bool has_value = !value.is_null();
  bool changed = ImGui::Checkbox("##has_value", &has_value);
  ImGui::SetItemTooltip("Whether this is set");
  if (changed) value = has_value ? DefaultOf(*type.element) : Json(nullptr);
  ImGui::SameLine();
  if (value.is_null()) {
    ImGui::TextDisabled("%s", label);
  } else {
    changed |= EditValue(place, *type.element, label, value);
  }
  return changed;
}

bool ValueEditor::EditStruct(const Place& place, const TypeInfo& type,
                             const char* label, Json& value) {
  if (!ImGui::TreeNodeEx("##struct", ImGuiTreeNodeFlags_None, "%s", label)) {
    return false;
  }
  bool changed = false;
  for (const FieldInfo& field : type.structure->fields) {
    changed |= Edit(field, place.targets, place.path + "/" + field.name,
                    value[field.name]);
  }
  ImGui::TreePop();
  return changed;
}

}  // namespace moengine
