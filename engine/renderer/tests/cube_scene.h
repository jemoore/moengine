// The first complete picture: a lit cube whose texture a compute shader makes.
// It proves that the device, shaders and presentation work together on every
// platform. The real renderer does not build on it.

#ifndef MOENGINE_RENDERER_TESTS_CUBE_SCENE_H_
#define MOENGINE_RENDERER_TESTS_CUBE_SCENE_H_

#include <nvrhi/nvrhi.h>

namespace moengine {

class CubeScene {
 public:
  explicit CubeScene(nvrhi::IDevice* device);

  // Clears `target` and draws the cube, turned by `angle` radians.
  void Draw(nvrhi::ICommandList* commands, nvrhi::IFramebuffer* target,
            float angle);

 private:
  void CreateTexture();
  void PrepareTarget(const nvrhi::FramebufferInfoEx& info);

  nvrhi::IDevice* const device_;
  nvrhi::BufferHandle vertices_;
  nvrhi::TextureHandle texture_;
  nvrhi::BindingLayoutHandle layout_;
  nvrhi::BindingSetHandle bindings_;

  // For the current target size and format.
  nvrhi::TextureHandle color_;
  nvrhi::TextureHandle depth_;
  nvrhi::FramebufferHandle framebuffer_;
  nvrhi::GraphicsPipelineHandle pipeline_;
};

}  // namespace moengine

#endif  // MOENGINE_RENDERER_TESTS_CUBE_SCENE_H_
