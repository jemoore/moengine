// The models in gltf_samples/.

#ifndef MOENGINE_EDITOR_TESTS_GLTF_SAMPLES_H_
#define MOENGINE_EDITOR_TESTS_GLTF_SAMPLES_H_

#include <array>
#include <ostream>

namespace moengine {

struct GltfSample {
  const char* model;
  const char* file;
};

// How GoogleTest prints it, for example in ctest.
inline void PrintTo(const GltfSample& sample, std::ostream* out) {
  *out << sample.model;
}

inline constexpr std::array kGltfSamples = {
    GltfSample{"BoxInterleaved", "BoxInterleaved.glb"},
    GltfSample{"BoxVertexColors", "BoxVertexColors.glb"},
    GltfSample{"Cameras", "Cameras.gltf"},
    GltfSample{"EmissiveStrengthTest", "EmissiveStrengthTest.glb"},
    GltfSample{"MeshPrimitiveModes", "MeshPrimitiveModes.gltf"},
    GltfSample{"MeshoptCubeTest", "MeshoptCubeTest.gltf"},
    GltfSample{"MetalRoughSpheresNoTextures",
               "MetalRoughSpheresNoTextures.glb"},
    GltfSample{"MultipleScenes", "MultipleScenes.gltf"},
    GltfSample{"NegativeScaleTest", "NegativeScaleTest.glb"},
    GltfSample{"OrientationTest", "OrientationTest.glb"},
    GltfSample{"PointLightIntensityTest", "PointLightIntensityTest.glb"},
    GltfSample{"SimpleMeshes", "SimpleMeshes.gltf"},
    GltfSample{"SimpleMorph", "SimpleMorph.gltf"},
    GltfSample{"SimpleSkin", "SimpleSkin.gltf"},
    GltfSample{"SimpleSparseAccessor", "SimpleSparseAccessor.gltf"},
    GltfSample{"SimpleTexture", "SimpleTexture.gltf"},
    GltfSample{"TextureCoordinateTest", "TextureCoordinateTest.glb"},
    GltfSample{"TextureEncodingTest", "TextureEncodingTest.glb"},
    GltfSample{"TextureSettingsTest", "TextureSettingsTest.glb"},
    GltfSample{"TextureTransformTest", "TextureTransformTest.gltf"},
    GltfSample{"Triangle", "Triangle.gltf"},
    GltfSample{"TriangleWithoutIndices", "TriangleWithoutIndices.gltf"},
    GltfSample{"Unicode❤♻Test", "Unicode❤♻Test.gltf"},
    GltfSample{"UnlitTest", "UnlitTest.glb"},
    GltfSample{"VertexColorTest", "VertexColorTest.glb"},
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_TESTS_GLTF_SAMPLES_H_
