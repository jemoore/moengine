#include "viewport_panel.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <glm/gtc/matrix_transform.hpp>
#include <utility>

#include "helper_lines.h"
#include "moengine/core/json.h"
#include "moengine/reflect/fields.h"
#include "moengine/scene/components.h"

namespace moengine {
namespace {

constexpr float kGameAspect = 16.0f / 9;

Vec2 ToVec2(const ImVec2& v) { return {v.x, v.y}; }

// The whole prefab at the first click, and a part of it at the next.
Entity WhatToSelect(const Scene& scene, const Selection& selection,
                    Entity clicked) {
  Entity result = clicked;
  for (Entity above = clicked; above != kNullEntity;
       above = scene.Parent(above)) {
    if (scene.TryGetInstance(above)) result = above;
  }
  return result != clicked && selection.Contains(scene.Id(result)) ? clicked
                                                                   : result;
}

}  // namespace

void ViewportPanel::DrawTools() {
  const auto tool = [&](const char* label, const char* hint,
                        ImGuizmo::OPERATION operation) {
    if (ImGui::RadioButton(label, operation_ == operation)) {
      operation_ = operation;
    }
    ImGui::SetItemTooltip("%s", hint);
    ImGui::SameLine();
  };
  tool("Move", "W", ImGuizmo::TRANSLATE);
  tool("Rotate", "E", ImGuizmo::ROTATE);
  tool("Scale", "R", ImGuizmo::SCALE);
  ImGui::Checkbox("World", &in_world_space_);
  ImGui::SetItemTooltip("Along the axes of the world, not of the entity");
  ImGui::SameLine();
  ImGui::Checkbox("Snap", &snaps_);
  ImGui::SetItemTooltip("In steps of 0.5 m, 15\u00b0 or 0.1. Or hold Ctrl.");
}

void ViewportPanel::MoveCamera(UiContext& context, bool is_hovered) {
  const ImGuiIO& io = ImGui::GetIO();
  const float height = image_size_.y;
  if (is_hovered && movement_ == Movement::kNone) {
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      movement_ = Movement::kFly;
    } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
      movement_ = Movement::kPan;
    } else if (io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      movement_ = Movement::kOrbit;
    }
    if (movement_ != Movement::kNone) ImGui::SetWindowFocus();
  }
  if (is_hovered && io.MouseWheel != 0) camera_.Zoom(io.MouseWheel);

  const Vec2 moved = ToVec2(io.MouseDelta);
  const auto key = [](ImGuiKey positive, ImGuiKey negative) {
    return (ImGui::IsKeyDown(positive) ? 1.0f : 0.0f) -
           (ImGui::IsKeyDown(negative) ? 1.0f : 0.0f);
  };
  bool is_held = false;
  switch (movement_) {
    case Movement::kNone:
      break;
    case Movement::kFly:
      is_held = ImGui::IsMouseDown(ImGuiMouseButton_Right);
      camera_.Look(moved, height);
      camera_.Fly({key(ImGuiKey_D, ImGuiKey_A), key(ImGuiKey_E, ImGuiKey_Q),
                   key(ImGuiKey_S, ImGuiKey_W)},
                  io.DeltaTime * (io.KeyShift ? 4.0f : 1.0f));
      break;
    case Movement::kOrbit:
      is_held = ImGui::IsMouseDown(ImGuiMouseButton_Left);
      camera_.Orbit(moved, height);
      break;
    case Movement::kPan:
      is_held = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
      camera_.Pan(moved, height);
      break;
  }
  if (!is_held) movement_ = Movement::kNone;

  if (io.WantTextInput || movement_ != Movement::kNone ||
      !ImGui::IsWindowFocused() || io.KeyCtrl) {
    return;
  }
  if (ImGui::IsKeyPressed(ImGuiKey_W, false)) operation_ = ImGuizmo::TRANSLATE;
  if (ImGui::IsKeyPressed(ImGuiKey_E, false)) operation_ = ImGuizmo::ROTATE;
  if (ImGui::IsKeyPressed(ImGuiKey_R, false)) operation_ = ImGuizmo::SCALE;
  const auto ids = context.selection.ids();
  if (ImGui::IsKeyPressed(ImGuiKey_F, false) && !ids.empty()) {
    const Scene& scene = context.editor.session()->scene();
    const Mat4& world = scene.WorldMatrix(*scene.FindById(ids.back()));
    const float size =
        std::max({glm::length(Vec3(world[0])), glm::length(Vec3(world[1])),
                  glm::length(Vec3(world[2]))});
    camera_.Focus(Vec3(world[3]), std::max(3 * size, 1.0f));
  }
}

Vec3 ViewportPanel::OnGround(const Vec2& pointer) const {
  const Vec2 point = ((pointer - image_min_) / image_size_ * 2.0f - 1.0f) *
                     Vec2(image_size_.x / image_size_.y, -1) *
                     std::tan(ViewportCamera::kFov / 2);
  const Vec3 direction =
      glm::normalize(camera_.rotation() * Vec3(point.x, point.y, -1));
  const Vec3 eye = camera_.position();
  const float distance = direction.y != 0 ? -eye.y / direction.y : -1;
  // Not at the horizon, where one pixel is a kilometer.
  const float limit = 10 * camera_.distance();
  return distance > 0 && distance < limit
             ? eye + direction * distance
             : eye + direction * camera_.distance();
}

bool ViewportPanel::DrawHandles(UiContext& context, const Scene& scene) {
  const auto ids = context.selection.ids();
  if (ids.empty()) {
    dragged_.clear();
    return false;
  }
  const Entity last = *scene.FindById(ids.back());
  if (dragged_.empty()) {
    // Without the scale, which can be zero.
    const Mat4& world = scene.WorldMatrix(last);
    const std::optional<Trs> place = DecomposeTrs(world);
    handle_ = ComposeTrs(
        {.position = Vec3(world[3]),
         .rotation = place ? place->rotation : glm::identity<Quat>()});
  }
  const float aspect = image_size_.x / image_size_.y;
  // It needs a projection with an end.
  const Mat4 projection = glm::perspective(ViewportCamera::kFov, aspect,
                                           ViewportCamera::kNearPlane, 1000.0f);
  const Mat4 view = camera_.ViewFromWorld();
  ImGuizmo::SetDrawlist();
  ImGuizmo::SetOrthographic(false);
  ImGuizmo::SetGizmoSizeClipSpace(0.2f);
  // An arrow shows where larger numbers are.
  ImGuizmo::AllowAxisFlip(false);
  ImGuizmo::SetRect(image_min_.x, image_min_.y, image_size_.x, image_size_.y);
  ImGuizmo::Enable(movement_ == Movement::kNone);
  const Vec3 snap(operation_ == ImGuizmo::TRANSLATE ? 0.5f
                  : operation_ == ImGuizmo::ROTATE  ? 15.0f
                                                    : 0.1f);
  const Mat4 before = handle_;
  const bool changed = ImGuizmo::Manipulate(
      &view[0][0], &projection[0][0], operation_,
      in_world_space_ ? ImGuizmo::WORLD : ImGuizmo::LOCAL, &handle_[0][0],
      nullptr, snaps_ || ImGui::GetIO().KeyCtrl ? &snap.x : nullptr);
  if (!ImGuizmo::IsUsing()) {
    dragged_.clear();
    return ImGuizmo::IsOver();
  }
  if (dragged_.empty()) {
    handle_start_ = before;
    for (const EntityId& id : WithoutDescendants(scene, ids)) {
      const Entity entity = *scene.FindById(id);
      const Entity parent = scene.Parent(entity);
      dragged_.push_back({.id = id,
                          .world = scene.WorldMatrix(entity),
                          .world_from_parent = parent == kNullEntity
                                                   ? Mat4(1)
                                                   : scene.WorldMatrix(parent),
                          .scale = scene.TryGet<Transform>(entity)->scale});
    }
  }
  if (changed) MoveDragged(context);
  return true;
}

void ViewportPanel::MoveDragged(UiContext& context) {
  Json commands = Json::array();
  // How much longer each axis of the handles has become.
  Vec3 stretch(1);
  for (int axis = 0; axis < 3; ++axis) {
    stretch[axis] = glm::length(Vec3(handle_[axis]));
  }
  const Mat4 moved = handle_ * glm::inverse(handle_start_);
  for (const Dragged& dragged : dragged_) {
    Json fields = Json::object();
    if (operation_ == ImGuizmo::SCALE) {
      // Each along its own axes, or they would become skewed.
      const Vec3 scale = dragged.scale * stretch;
      fields["scale"] = {scale.x, scale.y, scale.z};
    } else {
      const Mat4 local =
          glm::inverse(dragged.world_from_parent) * moved * dragged.world;
      const Vec3 position(local[3]);
      // There is no way back from a parent without a size.
      if (!glm::all(glm::lessThan(glm::abs(position), Vec3(1e6f)))) continue;
      fields["position"] = {position.x, position.y, position.z};
      if (operation_ == ImGuizmo::ROTATE) {
        const std::optional<Trs> place = DecomposeTrs(local);
        // Something without a size or below something skewed has none.
        if (!place) continue;
        const Quat& q = place->rotation;
        fields["rotation"] = {q.x, q.y, q.z, q.w};
      }
    }
    commands.push_back({{"command", "component.set"},
                        {"params",
                         {{"entity", dragged.id.ToString()},
                          {"component", "Transform"},
                          {"fields", std::move(fields)}}}});
  }
  if (commands.empty()) return;
  context.commands.PostLive("handles", "edit.batch",
                            {{"commands", std::move(commands)}});
}

void ViewportPanel::Select(UiContext& context, const Scene& scene,
                           const RenderScene& picture) {
  if (!find_object_) return;
  const Vec2 pixel = glm::floor(ToVec2(ImGui::GetIO().MousePos) - image_min_);
  if (pixel.x < 0 || pixel.y < 0) return;
  const StatusOr<std::optional<size_t>> found = find_object_(
      picture, static_cast<uint32_t>(image_size_.x),
      static_cast<uint32_t>(image_size_.y), static_cast<uint32_t>(pixel.x),
      static_cast<uint32_t>(pixel.y));
  if (!found.ok()) return;
  const bool adds = ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift;
  if (!*found) {
    if (!adds) context.selection.Clear();
    return;
  }
  const EntityId id = scene.Id(
      WhatToSelect(scene, context.selection, picture.objects[**found].entity));
  if (adds) {
    context.selection.Toggle(id);
  } else {
    context.selection.Set(id);
  }
}

void ViewportPanel::Draw(UiContext& context, ImGuiHost& host) {
  if (!ImGui::Begin("Scene")) {
    // Nobody can drag what is not shown.
    dragged_.clear();
    movement_ = Movement::kNone;
    ImGui::End();
    return;
  }
  const EditorSession* const session = context.editor.session();
  if (!session) {
    ImGui::TextDisabled("No project is open.");
    ImGui::End();
    return;
  }
  const Scene& scene = session->scene();
  DrawTools();
  const Vec2 space = ToVec2(ImGui::GetContentRegionAvail());
  image_size_ =
      glm::clamp(glm::floor(space), Vec2(16), Vec2(float{kMaxRenderSize}));
  image_min_ = ToVec2(ImGui::GetCursorScreenPos());

  RenderScene picture = ExtractRenderScene(scene);
  RenderCamera camera{.view_from_world = camera_.ViewFromWorld(),
                      .settings = {}};
  // As bright as in the game.
  if (picture.camera) camera.settings = picture.camera->settings;
  camera.settings.projection = Projection::kPerspective;
  camera.settings.fov = ViewportCamera::kFov;
  camera.settings.near_plane = ViewportCamera::kNearPlane;
  picture.camera = camera;
  AddGrid(camera_.target(), camera_.distance(), picture.lines);
  for (const EntityId& id : context.selection.ids()) {
    AddHelpers(scene, *scene.FindById(id), kGameAspect, picture.lines);
  }
  ImGui::Image(host.View({.scene = picture,
                          .width = static_cast<uint32_t>(image_size_.x),
                          .height = static_cast<uint32_t>(image_size_.y)}),
               ImVec2(image_size_.x, image_size_.y));
  const bool is_hovered = ImGui::IsItemHovered();
  const Project* const project = context.editor.project();
  if (const AssetInfo* const asset = DroppedAsset(
          project ? &project->assets() : nullptr, [](const AssetInfo& dragged) {
            return dragged.type == AssetType::kMesh ||
                   dragged.type == AssetType::kPrefab;
          })) {
    AddToScene(context, *asset, OnGround(ToVec2(ImGui::GetIO().MousePos)));
  }
  const bool uses_handles = DrawHandles(context, scene);
  // The handles do not count as used any more when the button is released.
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    pressed_handles_ = uses_handles;
  }
  // Before the camera moves, because this ends an orbit.
  const ImGuiIO& io = ImGui::GetIO();
  const Vec2 pressed = ToVec2(io.MouseClickedPos[ImGuiMouseButton_Left]);
  const bool was_pressed_here =
      glm::all(glm::greaterThanEqual(pressed, image_min_)) &&
      glm::all(glm::lessThan(pressed, image_min_ + image_size_));
  const bool was_clicked = ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
                           was_pressed_here &&
                           io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] <
                               io.MouseDragThreshold * io.MouseDragThreshold;
  if (is_hovered && was_clicked && !pressed_handles_ &&
      movement_ == Movement::kNone) {
    ImGui::SetWindowFocus();
    Select(context, scene, picture);
  }
  MoveCamera(context, is_hovered);
  ImGui::End();
}

}  // namespace moengine
