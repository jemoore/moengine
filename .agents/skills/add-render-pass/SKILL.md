---
name: add-render-pass
description: Add a step to the moengine renderer, such as a compute pass or a full-screen effect. Use when adding a class to engine/renderer/src that records GPU work.
---

# Add a render pass

`occlusion_pass.h` and `.cc` are the example for compute, `shadow_pass.h` and
`.cc` for drawing objects.

1. Find the place of the pass in `docs/design/02-renderer.md`, section 3, and
   its budget in section 10. If it is not there, update the design first.
2. Write the shader in `shaders/`. Structures shared with C++ need equal offsets:
   in constant and structured buffers, a `float3` or `uint3` starts at a multiple
   of 16 bytes, so pad with single numbers. Assert the size in C++, and test a
   buffer with more than one element.
3. Add its entry points to `engine/renderer/CMakeLists.txt` with
   `moengine_target_shaders`.
4. Write the class in `src/`. It owns its pipelines, textures and binding sets,
   and creates textures only when they are needed or change size. NVRHI's state
   structures hold plain pointers, so keep the handles as members. Name every
   resource.
5. To draw objects, take a `DrawList` and call `DrawMeshBatch`. Take vertex and
   index buffers from the `DrawBatch`, never from the mesh.
6. Call it in `SceneRenderer::Draw`, inside `timers_.Measure` with a name.
7. Test numbers first: a case with an exact expected value, and one where the
   effect must do nothing. Then add a golden image and look at it (see
   `update-goldens`).
8. Break the shader on purpose, for example with a wrong sign, and see that a
   test fails.
9. Run `build/release/engine/renderer/moengine_render_benchmark` and update the
   table in section 10.
