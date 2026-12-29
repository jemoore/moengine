// The table with which shaders calculate reflections of the sky.

#ifndef MOENGINE_RENDERER_SRC_BRDF_TABLE_H_
#define MOENGINE_RENDERER_SRC_BRDF_TABLE_H_

#include <nvrhi/nvrhi.h>

#include <cstdint>

namespace moengine {

inline constexpr uint32_t kBrdfTableSize = 128;

// Records the work that fills the table. See shaders/brdf.slang for what is in
// it. Takes the GPU a few milliseconds, once.
nvrhi::TextureHandle CreateBrdfTable(nvrhi::IDevice* device,
                                     nvrhi::ICommandList* commands);

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_BRDF_TABLE_H_
