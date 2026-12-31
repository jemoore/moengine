#include "imgui_host.h"

#include <imgui_internal.h>
// After imgui.h, which it needs.
#include <ImGuizmo.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <utility>
#include <variant>

#include "embedded/RobotoFont.h"
#include "moengine/core/check.h"

namespace moengine {
namespace {

constexpr float kFontSize = 15;  // On an ordinary display.
// ImTextureData::TexID of letters, which SourceOf does not need. Not 0, which
// means that there is no texture yet.
constexpr ImTextureID kLetters = ~ImTextureID{0};

static_assert(sizeof(ImDrawVert) == sizeof(CanvasVertex));
static_assert(offsetof(ImDrawVert, uv) == offsetof(CanvasVertex, uv));
static_assert(offsetof(ImDrawVert, col) == offsetof(CanvasVertex, color));

Vec2 ToVec2(const ImVec2& v) { return {v.x, v.y}; }

// `first` is the place of `from`, and those after it follow in the same order.
std::optional<ImGuiKey> KeyInRange(Button button, Button from, Button to,
                                   ImGuiKey first) {
  if (button < from || button > to) return std::nullopt;
  return static_cast<ImGuiKey>(static_cast<int>(first) +
                               static_cast<int>(button) -
                               static_cast<int>(from));
}

ImGuiKey KeyOf(Button button) {
  if (const auto key = KeyInRange(button, Button::kA, Button::kZ, ImGuiKey_A)) {
    return *key;
  }
  if (const auto key = KeyInRange(button, Button::k0, Button::k9, ImGuiKey_0)) {
    return *key;
  }
  if (const auto key =
          KeyInRange(button, Button::kF1, Button::kF12, ImGuiKey_F1)) {
    return *key;
  }
  if (const auto key = KeyInRange(button, Button::kKeypad0, Button::kKeypad9,
                                  ImGuiKey_Keypad0)) {
    return *key;
  }
  switch (button) {
    case Button::kUp:
      return ImGuiKey_UpArrow;
    case Button::kDown:
      return ImGuiKey_DownArrow;
    case Button::kLeft:
      return ImGuiKey_LeftArrow;
    case Button::kRight:
      return ImGuiKey_RightArrow;
    case Button::kSpace:
      return ImGuiKey_Space;
    case Button::kEnter:
      return ImGuiKey_Enter;
    case Button::kEscape:
      return ImGuiKey_Escape;
    case Button::kTab:
      return ImGuiKey_Tab;
    case Button::kBackspace:
      return ImGuiKey_Backspace;
    case Button::kInsert:
      return ImGuiKey_Insert;
    case Button::kDelete:
      return ImGuiKey_Delete;
    case Button::kHome:
      return ImGuiKey_Home;
    case Button::kEnd:
      return ImGuiKey_End;
    case Button::kPageUp:
      return ImGuiKey_PageUp;
    case Button::kPageDown:
      return ImGuiKey_PageDown;
    case Button::kLeftShift:
      return ImGuiKey_LeftShift;
    case Button::kRightShift:
      return ImGuiKey_RightShift;
    case Button::kLeftControl:
      return ImGuiKey_LeftCtrl;
    case Button::kRightControl:
      return ImGuiKey_RightCtrl;
    case Button::kLeftAlt:
      return ImGuiKey_LeftAlt;
    case Button::kRightAlt:
      return ImGuiKey_RightAlt;
    case Button::kLeftSuper:
      return ImGuiKey_LeftSuper;
    case Button::kRightSuper:
      return ImGuiKey_RightSuper;
    case Button::kMinus:
      return ImGuiKey_Minus;
    case Button::kEqual:
      return ImGuiKey_Equal;
    case Button::kLeftBracket:
      return ImGuiKey_LeftBracket;
    case Button::kRightBracket:
      return ImGuiKey_RightBracket;
    case Button::kBackslash:
      return ImGuiKey_Backslash;
    case Button::kSemicolon:
      return ImGuiKey_Semicolon;
    case Button::kApostrophe:
      return ImGuiKey_Apostrophe;
    case Button::kComma:
      return ImGuiKey_Comma;
    case Button::kPeriod:
      return ImGuiKey_Period;
    case Button::kSlash:
      return ImGuiKey_Slash;
    case Button::kGraveAccent:
      return ImGuiKey_GraveAccent;
    case Button::kCapsLock:
      return ImGuiKey_CapsLock;
    case Button::kScrollLock:
      return ImGuiKey_ScrollLock;
    case Button::kNumLock:
      return ImGuiKey_NumLock;
    case Button::kPrintScreen:
      return ImGuiKey_PrintScreen;
    case Button::kPause:
      return ImGuiKey_Pause;
    case Button::kMenu:
      return ImGuiKey_Menu;
    case Button::kKeypadDecimal:
      return ImGuiKey_KeypadDecimal;
    case Button::kKeypadDivide:
      return ImGuiKey_KeypadDivide;
    case Button::kKeypadMultiply:
      return ImGuiKey_KeypadMultiply;
    case Button::kKeypadSubtract:
      return ImGuiKey_KeypadSubtract;
    case Button::kKeypadAdd:
      return ImGuiKey_KeypadAdd;
    case Button::kKeypadEnter:
      return ImGuiKey_KeypadEnter;
    case Button::kKeypadEqual:
      return ImGuiKey_KeypadEqual;
    default:
      return ImGuiKey_None;  // Gamepads are for games.
  }
}

// Which of both sides it is does not matter for shortcuts.
ImGuiKey ModifierOf(Button button) {
  switch (button) {
    case Button::kLeftControl:
    case Button::kRightControl:
      return ImGuiMod_Ctrl;
    case Button::kLeftShift:
    case Button::kRightShift:
      return ImGuiMod_Shift;
    case Button::kLeftAlt:
    case Button::kRightAlt:
      return ImGuiMod_Alt;
    case Button::kLeftSuper:
    case Button::kRightSuper:
      return ImGuiMod_Super;
    default:
      return ImGuiKey_None;
  }
}

CursorShape ShapeOf(ImGuiMouseCursor cursor) {
  switch (cursor) {
    case ImGuiMouseCursor_TextInput:
      return CursorShape::kText;
    case ImGuiMouseCursor_ResizeAll:
      return CursorShape::kResizeAll;
    case ImGuiMouseCursor_ResizeNS:
      return CursorShape::kResizeVertical;
    case ImGuiMouseCursor_ResizeEW:
      return CursorShape::kResizeHorizontal;
    case ImGuiMouseCursor_ResizeNESW:
      return CursorShape::kResizeDiagonalUp;
    case ImGuiMouseCursor_ResizeNWSE:
      return CursorShape::kResizeDiagonalDown;
    case ImGuiMouseCursor_Hand:
      return CursorShape::kHand;
    case ImGuiMouseCursor_NotAllowed:
      return CursorShape::kNotAllowed;
    default:
      return CursorShape::kArrow;
  }
}

std::shared_ptr<const CanvasImage> CopyOf(const ImTextureData& texture) {
  MO_CHECK(texture.Format == ImTextureFormat_RGBA32,
           "ImGui uses another format than it was told");
  CanvasImage image{.width = static_cast<uint32_t>(texture.Width),
                    .height = static_cast<uint32_t>(texture.Height),
                    .pixels = {}};
  image.pixels.resize(size_t{image.width} * image.height);
  std::memcpy(image.pixels.data(), texture.Pixels,
              image.pixels.size() * sizeof(uint32_t));
  return std::make_shared<const CanvasImage>(std::move(image));
}

}  // namespace

}  // namespace moengine

// ---- What ImGui calls for each widget, if RecordItems was called ----------

void ImGuiTestEngineHook_ItemAdd(
    ImGuiContext* context,  // NOLINT(misc-const-correctness):
                            // ImGui declares it.
    ImGuiID id, const ImRect& box, const ImGuiLastItemData* /*data*/) {
  static_cast<moengine::ImGuiHost*>(context->IO.BackendPlatformUserData)
      ->AddItem(id, {box.Min.x, box.Min.y}, {box.Max.x, box.Max.y});
}
void ImGuiTestEngineHook_ItemInfo(
    ImGuiContext* context,  // NOLINT(misc-const-correctness):
                            // ImGui declares it.
    ImGuiID id, const char* label, ImGuiItemStatusFlags /*flags*/) {
  static_cast<moengine::ImGuiHost*>(context->IO.BackendPlatformUserData)
      ->SetItemLabel(id, label);
}
// Only a debugging window of ImGui uses this.
const char* ImGuiTestEngine_FindItemDebugLabel(ImGuiContext* /*context*/,
                                               ImGuiID /*id*/) {
  return nullptr;
}
// ImGui's own messages, which are for its developers.
void ImGuiTestEngineHook_Log(ImGuiContext* /*context*/, const char* /*format*/,
                             ...) {}

namespace moengine {

void ImGuiHost::RecordItems(bool enabled) {
  context_->TestEngineHookItems = enabled;
}

void ImGuiHost::AddItem(unsigned int id, const Vec2& min, const Vec2& max) {
  items_.push_back({.id = id, .label = {}, .min = min, .max = max});
}

void ImGuiHost::SetItemLabel(unsigned int id, const char* label) {
  // It was added just before, except for some with parts of their own.
  const auto it = std::find_if(items_.rbegin(), items_.rend(),
                               [&](const Item& item) { return item.id == id; });
  if (it != items_.rend() && label) it->label = label;
}

void ImGuiHost::ContextDeleter::operator()(ImGuiContext* context) const {
  ImGui::DestroyContext(context);
}

ImGuiHost::ImGuiHost(Clipboard clipboard)
    : clipboard_(std::move(clipboard)), context_(ImGui::CreateContext()) {
  Activate();
  ImGuiIO& io = ImGui::GetIO();
  io.BackendPlatformName = "moengine";
  io.BackendPlatformUserData = this;
  io.BackendRendererName = "moengine Canvas";
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures |
                     ImGuiBackendFlags_RendererHasVtxOffset |
                     ImGuiBackendFlags_HasMouseCursors;
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
  // Or dragging in the 3D view could move its window.
  io.ConfigWindowsMoveFromTitleBarOnly = true;
  // Whoever uses this decides where to keep the layout.
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  ImFontConfig font;
  font.FontDataOwnedByAtlas = false;
  // ImGui does not write to the data, although it asks for a plain pointer.
  io.Fonts->AddFontFromMemoryTTF(
      const_cast<uint8_t*>(embedded::kRobotoFont.data()),
      static_cast<int>(embedded::kRobotoFont.size()), kFontSize, &font);

  ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
  platform.Platform_ClipboardUserData = this;
  platform.Platform_GetClipboardTextFn = [](ImGuiContext* /*context*/) {
    auto& self = *static_cast<ImGuiHost*>(
        ImGui::GetPlatformIO().Platform_ClipboardUserData);
    if (self.clipboard_.get) self.clipboard_text_ = self.clipboard_.get();
    return self.clipboard_text_.c_str();
  };
  platform.Platform_SetClipboardTextFn = [](ImGuiContext* /*context*/,
                                            const char* text) {
    auto& self = *static_cast<ImGuiHost*>(
        ImGui::GetPlatformIO().Platform_ClipboardUserData);
    self.clipboard_text_ = text;
    if (self.clipboard_.set) self.clipboard_.set(self.clipboard_text_);
  };
}

ImGuiHost::~ImGuiHost() {
  Activate();
  // ImGui insists on this, and that textures are given back.
  ImGui::GetIO().BackendPlatformUserData = nullptr;
  for (ImTextureData* const texture : ImGui::GetPlatformIO().Textures) {
    texture->SetTexID(ImTextureID_Invalid);
    texture->SetStatus(ImTextureStatus_Destroyed);
  }
}

void ImGuiHost::Activate() const { ImGui::SetCurrentContext(context_.get()); }

void ImGuiHost::Handle(const InputEvent& event) {
  Activate();
  std::visit([this](const auto& value) { On(value); }, event);
}

void ImGuiHost::On(const ButtonEvent& event) {
  ImGuiIO& io = ImGui::GetIO();
  if (event.button >= Button::kMouseLeft && event.button <= Button::kMouse5) {
    io.AddMouseButtonEvent(
        static_cast<int>(event.button) - static_cast<int>(Button::kMouseLeft),
        event.down);
    return;
  }
  const ImGuiKey key = KeyOf(event.button);
  if (key == ImGuiKey_None) return;
  if (const ImGuiKey modifier = ModifierOf(event.button);
      modifier != ImGuiKey_None) {
    io.AddKeyEvent(modifier, event.down);
  }
  io.AddKeyEvent(key, event.down);
}

void ImGuiHost::On(const MouseMoveEvent& event) {
  ImGui::GetIO().AddMousePosEvent(event.position.x, event.position.y);
}

void ImGuiHost::On(const ScrollEvent& event) {
  ImGui::GetIO().AddMouseWheelEvent(event.delta.x, event.delta.y);
}

void ImGuiHost::On(const TextEvent& event) {
  ImGui::GetIO().AddInputCharacter(static_cast<unsigned int>(event.character));
}

void ImGuiHost::On(const FocusLostEvent& /*event*/) {
  // Releases all keys.
  ImGui::GetIO().AddFocusEvent(false);
}

void ImGuiHost::SetScale(float scale) {
  scale = std::isfinite(scale) ? std::clamp(scale, 0.5f, 4.0f) : 1.0f;
  if (scale == scale_) return;
  scale_ = scale;
  // Sizes are rounded, so always start from the original ones.
  ImGuiStyle style;
  ImGui::StyleColorsDark(&style);
  style.ScaleAllSizes(scale);
  style.FontSizeBase = kFontSize;
  style.FontScaleDpi = scale;
  ImGui::GetStyle() = style;
}

void ImGuiHost::BeginFrame(const Vec2& size, float scale, float seconds) {
  Activate();
  SetScale(scale);
  ImGuiIO& io = ImGui::GetIO();
  // Something is always needed, even for a window without a size.
  io.DisplaySize = ImVec2(std::max(size.x, 1.0f), std::max(size.y, 1.0f));
  io.DeltaTime = std::isfinite(seconds) ? std::max(seconds, 1e-6f) : 1e-6f;
  sources_.clear();
  views_.clear();
  items_.clear();
  ImGui::NewFrame();
  ImGuizmo::BeginFrame();
}

ImTextureRef ImGuiHost::Texture(CanvasSource source) {
  sources_.push_back(std::move(source));
  return ImTextureID{sources_.size()};
}

ImTextureRef ImGuiHost::View(CanvasView view) {
  views_.push_back(std::move(view));
  return Texture(CanvasViewIndex{views_.size() - 1});
}

void ImGuiHost::UpdateTextures() {
  for (ImTextureData* const texture : ImGui::GetPlatformIO().Textures) {
    if (texture->Status == ImTextureStatus_WantCreate ||
        texture->Status == ImTextureStatus_WantUpdates) {
      // Images never change, so new letters need a new one. This is rare once
      // the usual letters were seen.
      images_[texture->UniqueID] = CopyOf(*texture);
      texture->SetTexID(kLetters);
      texture->SetStatus(ImTextureStatus_OK);
    } else if (texture->Status == ImTextureStatus_WantDestroy) {
      images_.erase(texture->UniqueID);
      texture->SetTexID(ImTextureID_Invalid);
      texture->SetStatus(ImTextureStatus_Destroyed);
    }
  }
}

CanvasSource ImGuiHost::SourceOf(const ImTextureRef& texture) const {
  if (texture._TexData) {
    const auto it = images_.find(texture._TexData->UniqueID);
    return it == images_.end() ? nullptr : it->second;
  }
  MO_CHECK(texture._TexID > 0 && texture._TexID <= sources_.size(),
           "a texture was not made by ImGuiHost in this frame");
  return sources_[texture._TexID - 1];
}

Canvas ImGuiHost::EndFrame() {
  Activate();
  // This has to be asked before the frame ends.
  cursor_ = ShapeOf(ImGui::GetMouseCursor());
  ImGui::Render();
  UpdateTextures();
  const ImDrawData& data = *ImGui::GetDrawData();
  const Vec2 origin = ToVec2(data.DisplayPos);
  Canvas canvas{.size = ToVec2(data.DisplaySize),
                .vertices = {},
                .indices = {},
                .draws = {},
                .views = std::exchange(views_, {})};
  canvas.vertices.reserve(static_cast<size_t>(data.TotalVtxCount));
  canvas.indices.reserve(static_cast<size_t>(data.TotalIdxCount));
  for (const ImDrawList* const list : data.CmdLists) {
    const auto first_vertex = static_cast<uint32_t>(canvas.vertices.size());
    for (const ImDrawVert& vertex : list->VtxBuffer) {
      canvas.vertices.push_back({.position = ToVec2(vertex.pos) - origin,
                                 .uv = ToVec2(vertex.uv),
                                 .color = vertex.col});
    }
    for (const ImDrawCmd& command : list->CmdBuffer) {
      // Nothing here uses callbacks, which are for drawing with a GPU.
      if (command.UserCallback || command.ElemCount == 0) continue;
      canvas.draws.push_back(
          {.clip_min = Vec2(command.ClipRect.x, command.ClipRect.y) - origin,
           .clip_max = Vec2(command.ClipRect.z, command.ClipRect.w) - origin,
           .source = SourceOf(command.TexRef),
           .first_index = static_cast<uint32_t>(canvas.indices.size()),
           .index_count = command.ElemCount});
      for (uint32_t i = 0; i < command.ElemCount; ++i) {
        const ImDrawIdx index =
            list->IdxBuffer[static_cast<int>(command.IdxOffset + i)];
        canvas.indices.push_back(first_vertex + command.VtxOffset + index);
      }
    }
  }
  return canvas;
}

bool ImGuiHost::wants_keyboard() const {
  Activate();
  return ImGui::GetIO().WantCaptureKeyboard;
}

}  // namespace moengine
