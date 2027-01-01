# 02 Renderer

## 1. Device layer

NVRHI wraps an existing Vulkan device; it does not create one, open a window or present. We write a `GraphicsDevice` class for that:

- Creates the Vulkan 1.3 instance, picks a GPU, creates the device and NVRHI wrapper.
- Owns the swapchain, two frames in flight, and semaphore and event-query synchronization.
- Calls NVRHI's garbage collection once per frame so released resources are freed.
- Supports **offscreen mode** with no window, surface or swapchain. Tests and headless agents use this.

**Required features:** Vulkan 1.3 with dynamic rendering, synchronization2 and timeline semaphores, plus anisotropic filtering. If they are missing, startup fails with a message naming the GPU and the missing feature.

**Not used:** geometry shaders and unrestarted triangle strips (absent on Metal), ray tracing, mesh shaders, bindless resources.

**Loading Vulkan:** Windows and Linux use the system loader. macOS loads the MoltenVK library bundled with the app. In development, the Vulkan loader can be used instead, to enable validation layers; the instance then needs the portability enumeration flag.

**Metal argument buffers are off.** With them, MoltenVK 1.4.2 sometimes lost everything a compute shader had written to a texture, if no other shader read it in the same frame. We saw this on virtual machines, where Metal has no residency sets; macOS 14 has none either, so players could be affected. Without them, a shader stage can use at most 16 samplers, which is enough since we do not use bindless resources. Check again when updating MoltenVK.

**Debugging:** debug builds enable the NVRHI validation layer and, where installed, the Khronos layers. Any validation error fails a test. Every pass and resource is named, for RenderDoc and Xcode captures.

**Replaceability:** NVRHI is subject to the go/no-go test in 07, M1. NVRHI types therefore stay inside the `renderer` module; other modules see only `RenderScene` and asset handles.

## 2. Shaders

- Written in Slang under `shaders/` (those only for tests: next to the tests), compiled to SPIR-V at build time with dependency tracking, and embedded in the library.
- NVRHI expects register types at fixed offsets: textures 0, samplers 128, constant buffers 256, writable resources 384. `slangc` is passed matching `-fvk-*-shift` options. A test reflects each compiled shader and checks its bindings against the C++ layout.
- NVRHI's comparison samplers are fixed to "less than". With reversed depth, the result is therefore 1 where a point is **in shadow**, and shaders use `1 - result`.
- NVRHI state structures hold plain pointers. Keep the handles of pipelines, framebuffers and binding sets alive until the state has been set.
- NVRHI keeps what commands use until the GPU has done them, except for images that are only cleared or resolved. `cmake/Dependencies.cmake` corrects that, and `graphics_device_test.cc` shows whether it is still needed after an update.
- NVRHI flips the viewport so that clip space has +Y up. Shaders and projection matrices must not flip again.
- Structures shared with C++ live in one header, with size and offset assertions on the C++ side.
- Editor builds can recompile changed shaders while running. If compilation fails, the previous version stays active.
- Variants are limited to a fixed list: alpha mode, MSAA, double-sided. All are compiled in advance. Pipelines are created during loading, not on first use, and stored in an on-disk cache.

## 3. Frame

```
RenderScene
  1  Shadow maps            cascades, spot and point atlas
  2  Depth + normal         reversed depth, opaque and alpha-tested
  3  Light clustering       CPU → GPU buffer
  4  SSAO                   compute, then blur
  5  Opaque                 PBR, depth test EQUAL, same vertex shader as 2
  6  Sky
  7  Transparent            sorted back to front
  8  MSAA resolve
  9  Tonemap                HDR → display
 10  Lines                  only for tools
 11  Overlay                game UI
```

The overlay is a list of rectangles, each with a color, a texture or the shape of a letter. It is blended after tonemapping, so its colors are shown exactly as given, whatever the exposure is. Neighbors with the same texture are drawn together. While a texture loads, its rectangle is left out.

**For tools**, the renderer has three more things. None of them costs a game anything, since it does not use them:

- `RenderScene::lines` are lines of about two pixels, wherever they are, such as the shape of a collider or the range of a light. They are drawn on the finished picture and look up the depth of the scene, so that what is behind an object is faint but still visible.
- `Renderer::FindObject` tells which object is seen at a pixel. It draws the objects again to a target of a single pixel with a view of only that pixel, so nearly everything is culled. It follows the holes of alpha-tested materials. It waits for the GPU, which is fine for a click but not for every frame.
- `Renderer::RenderCanvas` fills a window with the triangles of a `Canvas`, which show plain colors, images, textures of the project, or scenes with a size of their own. The editor turns the output of its UI library into a `Canvas`. So `moengine` does not depend on that library, the library does not depend on NVRHI, and tests can draw the whole editor to an image.

Passes are an ordered list of small classes, each with `Resize` and `Execute`. NVRHI tracks resource states, so a general render graph isn't justified for so few passes.

**Formats**

| Target | Format |
|---|---|
| Color | RGBA16F |
| Depth | D32F |
| Normals | RG16 snorm, octahedral |
| Ambient occlusion | R8 |
| Shadows | D32F |
| Output | 8-bit sRGB, or offscreen RGBA8 |

**Anti-aliasing:** MSAA off or 4× (default). Every Vulkan 1.3 device supports 4×, but not 2×. With MSAA, SSAO uses sample 0 of depth and normals. Normal-map shimmer is reduced by widening roughness where normals vary quickly.

**Assets:** `Renderer` gets cooked files from a function, so it needs neither the editor nor a file system. They are loaded when first drawn, on the main thread for now, and again after `ReloadAssets`. What cannot be loaded is reported once: a material or base color becomes magenta, a mesh a cube, an environment the neutral gradient.

**Drawing:** `ExtractRenderScene` copies what the renderer needs into a `RenderScene`. `BuildDrawList` then does CPU frustum culling against the bounding box of each submesh, in the space of the object, which is tighter than a box in world space. Opaque draws are sorted by pipeline, material and mesh, and identical mesh and material pairs are instanced. Transparent draws are sorted back to front by the center of their box.

## 4. PBR materials

The glTF 2.0 metallic-roughness model:

- Diffuse: Lambert, reduced by what is reflected at the surface. Specular: GGX distribution, height-correlated Smith visibility, Schlick Fresnel.
- Inputs: base color, metallic, roughness, normal, occlusion, emissive with strength; each a factor and an optional texture.
- Alpha modes: opaque, mask, blend. Double-sided supported.
- Roughness is clamped to 0.045 or more to avoid numerical artifacts.
- Multiple-scattering energy compensation, so rough metals don't darken.
- A dielectric and a metal are shaded separately, and `metallic` mixes the results. Mixing their properties instead loses up to a third of the light in between.
- Unlit materials show their base color regardless of lights and exposure, but are tonemapped like everything else.

Materials are assets. An entity can replace single numbers of them through `overrides` in `MeshRenderer`: colors, metallic, roughness, strengths and the alpha cutoff, for each material slot. Overrides are stored for each drawn instance, so objects that differ only in them are still drawn together, and changing them in every frame costs nothing extra. Textures and the alpha mode need another material.

## 5. Lights

| Light | Unit | Limit |
|---|---|---|
| Directional | lux | 4, of which 1 casts shadows |
| Point | candela | 256 local lights in total |
| Spot | candela | (included above) |

Local lights fall off with the inverse square of distance, fading smoothly to zero at `range`. The view is split into 16×9×24 clusters, and each has one bit for every light that can reach it. This needs up to 110 KB for each frame but can never overflow, and lights are added in the same order everywhere. Slices grow with distance from 0.5 m to 500 m. A spot light counts with a sphere around its cone, not its whole range. Building the clusters takes 0.05 ms for 256 lights that reach 6 m, and 0.7 ms if all reach everything, so it does not use jobs.

## 6. Image-based lighting

HDRIs from Poly Haven (CC0) are imported from `.hdr` files. The importer produces, all but the lookup table:

| Output | Size |
|---|---|
| Environment cubemap | Up to 1024² per face (setting `max_size`), with mips. A 2K HDRI has detail for 512² |
| Diffuse light | 9 spherical-harmonic coefficients |
| Blurred specular cubemap | Up to 256² per face, 6 roughness levels |
| BRDF lookup table | 128², shared, computed by the GPU at startup, checked against integration on the CPU |

- This runs on the CPU, not in compute passes, so that importing works without a GPU, in CI and for agents, and gives the same result on each run. A 2K HDRI takes a few seconds.
- Both cubemaps use 16-bit floating-point numbers, so light is clamped to 65504.
- Reflections use 1024 samples per pixel for the sharpest blurred level, and up to 65536 for the roughest ones, which have few pixels. With a small, bright sun, the error compared to an exact solution is then below 5% on rough surfaces. With 2048 for all levels it was up to 50%, seen as bright dots. On nearly smooth surfaces, up to 30% remain at the edge of the sun, where the resolution is the limit.
- The middle of the image is -Z (forward), and +X is right of it.
- Results are cached with the imported asset, so games never pay this cost.
- `Environment` sets the HDRI, rotation, intensity, and whether the sky is visible. Without an HDRI, a neutral gradient is used, gray and brighter above.
- An HDRI containing a bright sun, combined with a directional light, counts the sun twice. The importer warns about it.

## 7. Soft shadows

**Directional: cascaded shadow maps**

- The first directional light in the hierarchy with `cast_shadows` has shadows.
- 4 cascades of 2048², split by a blend of logarithmic and uniform distances; default range 100 m (`shadow_distance`). Something up to 1 km closer to the light than the visible part casts a shadow into it.
- Each cascade is fitted to a sphere and snapped to whole texels, so shadows don't shimmer as the camera moves.
- Softness uses PCSS: Up to 16 samples estimate the distance to the occluder and up to 32 filter the edge, fewer where they cover few texels. Contact points stay sharp and distant shadows spread. The light's `angular_size` controls it. A shadow blurs over 64 texels to each side at most. The blocker samples are denser in the middle, since only things right above a point can hide the light if they are close to it.
- The sample pattern is rotated per pixel with fixed noise, independent of time, so results are repeatable.
- Neighboring cascades blend across a 10% overlap.

**Spot and point**

- Share one 4096² atlas. A spot light uses one tile, a point light six. A spot light wider than 60° to each side also uses six, since a single view would get too coarse.
- Tiles have 128 to 1024 texels to a side, in powers of two, following the light's size on screen. Lights that reach nothing visible get none.
- Each view ends at the light's `range`, so objects beyond it cost nothing. Objects closer than 2 cm to the light cast no shadow, so that a lamp's own bulb can surround it.
- 16 samples with a fixed radius: 1% of half the view, but at least 1.5 texels.
- When the atlas is full, all tiles get smaller. Beyond 256 views, the lights that look smallest lose their shadows and a warning is logged.

**No false shadows:** each sample is compared with the depth that the surface itself has at that place, following its slope, so wide blurs work on slanted surfaces. A texel stores the depth at its center, which is off by up to one texel times the slope. Moving the point along the surface normal by `shadow_bias` texels covers that at every angle, so one number per light is enough; the default is 2.

Where two walls meet, samples beside a point on one wall see the other wall. A sample therefore counts only what is at least 4 times as far above the surface as the sample is from the point. This keeps corners bright if light meets both walls at 15° or more; below that, a thin line in the corner can be darker. In return, a shadow starts slightly away from a low step. The position of a pixel is interpolated at a covered sample (`centroid`), or it could lie behind the next wall.

**What casts shadows:** both sides of every surface, so that a wall with only a front still keeps light out. Alpha-tested materials cast shadows with holes, and blended ones none.

## 8. SSAO

Ground-truth ambient occlusion (GTAO) in compute:

- Input is depth plus the normals of the triangles. The smooth normals of a mesh would see the edges between its own triangles as something in the way. 3 directions with 6 steps to each side.
- What blocks light is measured as its height above the plane of the surface, so a flat surface gives exactly 1 at every angle.
- `Environment` has the settings `occlusion`, `occlusion_radius` (0.5 m), `occlusion_strength` and `occlusion_full_resolution`. Things count fully up to half the radius, then less and less. Up close, the radius shrinks to 15% of the height of the picture.
- Runs at half resolution by default. The noise repeats every 4×4 texels, and a blur over exactly that area cancels it, staying on the same plane.
- There is no separate step to enlarge the result. The opaque pass takes it from those texels whose depth lies on the plane of the surface it shades. This has no halos, even where several surfaces share an antialiased pixel.
- Affects **only ambient light**, multiplied with the material's occlusion texture. Direct light is never darkened.
- Limits: only what is in the picture blocks light. Beside a step, the result is up to 0.1 lighter than the exact formula, since a few samples can miss an edge.

## 9. HDR and output

- All lighting is in linear HDR. Exposure is manual, in EV, per camera.
- The shaders multiply light by the exposure before writing it, so bright scenes stay within the range of 16-bit numbers.
- Tonemappers: **Khronos PBR Neutral** (default, keeps base colors faithful), ACES fitted, and none for tests.
- Output is dithered by less than one step of 255 to prevent banding in skies.
- Exactly one sRGB conversion takes place, done by the output format. Game UI is composited after tonemapping, so its colors are not altered.

## 10. Budgets

Target: 1080p at 60 fps on an Apple M1 or a GTX 1060-class GPU, with 1,000 visible objects, 500k triangles, one shadowed sun, 32 local lights and 4× MSAA.

| Stage | First budget | Revised | Estimate for an M1 |
|---|---|---|---|
| Shadows | 3.0 ms | 3.0 ms | 2.8 ms |
| Depth and normals | 1.5 ms | 1.0 ms | 0.9 ms |
| SSAO | 1.5 ms | 2.4 ms | 2.3 ms |
| Opaque and sky | 5.0 ms | 6.4 ms | 6.4 ms |
| Everything else | 2.0 ms | 0.2 ms | 0.2 ms |
| **Total** | **13.0 ms** | **13.0 ms** | **12.6 ms** |

The total stays. The split is revised, since depth and tonemapping need less than planned, and SSAO and shading more. GPU timers per pass are shown in the editor and available to agents.

`Renderer::PassTimes` returns the time of each step for the last finished frame, without waiting for the GPU. The virtual Macs in CI cannot measure time and report 0. `moengine_render_benchmark` measures the scene above in a release build.

**Measured** on 2026-12-29 with an Apple M5 with 8 GPU cores, median:

| Step | No local light with shadows | 8 of 32 with shadows |
|---|---|---|
| Shadows | 1.4 ms | 1.7 ms |
| Depth and normals | 0.4 ms | 0.4 ms |
| Occlusion | 1.1 ms | 1.1 ms |
| Scene | 3.2 ms | 3.7 ms |
| Tonemap | 0.1 ms | 0.1 ms |
| Overlay: 1,000 letters on a panel | under 0.01 ms | under 0.01 ms |
| **Total** | **6.2 ms** | **7.1 ms** |

**No M1 or GTX 1060 was available, so whether they meet the budget is an estimate.** By published Geekbench 6 Metal scores (about 66,900 and 33,000), an M1 takes twice as long: 12.6 ms for the scene above. With 8 local lights that cast shadows it would take about 14 ms, which is over the budget but still within the 16.7 ms of a frame at 60 fps. Measure again once such a machine is available.

What helped so far: light clusters (10.4 to 7.7 ms with 8 shadows; with 256 lights, shading went from 29 to 8.4 ms), and taking fewer samples of the sun's shadow where they cover few texels (7.7 to 7.0 ms). Material overrides cost 0.1 ms.

## 11. Verifying correctness

| Test | Shows |
|---|---|
| White furnace: a white sphere in uniform white light | Energy is neither gained nor lost |
| BRDF against numerical integration on the CPU | The formulas and lookup table are right |
| Constant-color HDRI | Spherical harmonics and specular filtering keep the right level |
| Camera moves by less than a texel | Shadow cascades stay stable |
| Flat plane, no occluders | SSAO gives exactly 1 |
| Floor beside a step | SSAO is close to the exact formula |
| Known input values | Tonemap output matches the reference |
| Golden images per feature | No unintended visual change (06 §2) |
