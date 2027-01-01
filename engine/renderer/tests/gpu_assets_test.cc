#include "gpu_assets.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "graphics_device.h"
#include "test_gpu.h"

namespace moengine {
namespace {

using testing::IsEmpty;
using testing::SizeIs;

class GpuAssetsTest : public testing::Test {
 protected:
  void SetUp() override {
    RegisterMaterialTypes(types_);
    logger_.AddSink(log_);
    StatusOr<std::unique_ptr<GraphicsDevice>> graphics =
        CreateTestDevice({.logger = &logger_, .enable_validation = true});
    MO_SKIP_WITHOUT_GPU(graphics.status());
    graphics_ = *std::move(graphics);
    commands_ = graphics_->nvrhi()->createCommandList();
    assets_ = std::make_unique<GpuAssets>(
        graphics_->nvrhi(), [this](const AssetId& id) { return Load(id); },
        &jobs_, logger_);
  }
  void TearDown() override {
    ReleaseAll();
    assets_ = nullptr;
    if (graphics_) {
      EXPECT_EQ(graphics_->problem_count(), 0);
    }
  }

  // Runs in jobs. Does not return while the asset is held back.
  StatusOr<std::string> Load(const AssetId& id) {
    std::unique_lock lock(mutex_);
    ++loads_[id];
    changed_.wait(lock, [&] { return !held_.contains(id); });
    const auto it = files_.find(id);
    if (it != files_.end()) return it->second;
    return Status(StatusCode::kNotFound, "no such asset");
  }

  void SetFile(const AssetId& id, std::string file) {
    const std::scoped_lock lock(mutex_);
    files_[id] = std::move(file);
  }
  AssetId Add(std::string file) {
    const AssetId id = AssetId::Random();
    SetFile(id, std::move(file));
    return id;
  }
  AssetId Add(const Material& material) {
    return Add(*EncodeMaterial(types_, material));
  }
  static std::string MeshFile(uint32_t triangles) {
    Mesh mesh;
    mesh.vertices.resize(3);
    for (uint32_t i = 0; i < triangles * 3; ++i) mesh.indices.push_back(i % 3);
    mesh.submeshes.push_back({.index_count = triangles * 3});
    return EncodeMesh(mesh);
  }
  static std::string TextureFile(uint32_t size) {
    return EncodeTexture(
        {.format = TextureFormat::kRgba8,
         .width = size,
         .height = size,
         .mips = {std::string(size_t{size} * size * 4, '\x7f')}});
  }

  void Hold(const AssetId& id) {
    const std::scoped_lock lock(mutex_);
    held_.insert(id);
  }
  void Release(const AssetId& id) {
    {
      const std::scoped_lock lock(mutex_);
      held_.erase(id);
    }
    changed_.notify_all();
  }
  void ReleaseAll() {
    {
      const std::scoped_lock lock(mutex_);
      held_.clear();
    }
    changed_.notify_all();
  }
  int loads(const AssetId& id) {
    const std::scoped_lock lock(mutex_);
    return loads_[id];
  }

  // Calls `find` in a frame of its own.
  void Frame(const std::function<void()>& find,
             GpuAssets::Mode mode = GpuAssets::Mode::kPoll) {
    commands_->open();
    assets_->Begin(commands_, mode);
    find();
    commands_->close();
    graphics_->nvrhi()->executeCommandList(commands_);
    graphics_->nvrhi()->waitForIdle();
  }
  // Repeats frames until everything is loaded, and returns how many it took.
  int FramesUntilLoaded(const std::function<void()>& find) {
    const auto start = std::chrono::steady_clock::now();
    for (int frames = 1;; ++frames) {
      Frame(find);
      if (!assets_->is_loading()) return frames;
      if (std::chrono::steady_clock::now() - start > std::chrono::seconds(30)) {
        ADD_FAILURE() << "still loading";
        return frames;
      }
      std::this_thread::yield();
    }
  }
  uint32_t IndexCount(const AssetId& mesh) {
    const DrawMesh found = assets_->FindMesh(mesh);
    return found.submeshes.empty() ? 0 : found.submeshes[0].index_count;
  }
  float Roughness(const AssetId& material) {
    return assets_->material(assets_->FindMaterial(material).index)
        .factors.roughness;
  }

  Logger logger_;
  std::shared_ptr<MemoryLogSink> log_ = std::make_shared<MemoryLogSink>(100);
  TypeRegistry types_;
  std::mutex mutex_;
  std::condition_variable changed_;
  std::map<AssetId, std::string> files_;  // Guarded by mutex_.
  std::map<AssetId, int> loads_;          // Guarded by mutex_.
  std::set<AssetId> held_;                // Guarded by mutex_.
  JobSystem jobs_{4};
  std::unique_ptr<GraphicsDevice> graphics_;
  nvrhi::CommandListHandle commands_;
  std::unique_ptr<GpuAssets> assets_;
};

TEST_F(GpuAssetsTest, LeavesOutMeshesUntilTheyAreLoaded) {
  const AssetId mesh = Add(MeshFile(1));
  Hold(mesh);
  for (int i = 0; i < 3; ++i) {
    Frame([&] { EXPECT_EQ(IndexCount(mesh), 0); });
    EXPECT_TRUE(assets_->is_loading());
  }
  Release(mesh);
  FramesUntilLoaded([&] { assets_->FindMesh(mesh); });
  Frame([&] { EXPECT_EQ(IndexCount(mesh), 3); });
  EXPECT_FALSE(assets_->is_loading());
  EXPECT_EQ(loads(mesh), 1);
}

TEST_F(GpuAssetsTest, UsesTheDefaultMaterialUntilTexturesAreLoadedToo) {
  Material material{.roughness = 0.25f};
  material.base_color_texture.texture.id = Add(TextureFile(4));
  material.normal_texture.texture.id = Add(TextureFile(4));
  const AssetId texture = material.normal_texture.texture.id;
  const AssetId id = Add(material);
  Hold(texture);
  Hold(id);
  Frame([&] {
    EXPECT_EQ(assets_->FindMaterial(id).index,
              assets_->FindMaterial(AssetId()).index);
  });
  Release(id);
  while (loads(texture) == 0) Frame([&] { assets_->FindMaterial(id); });
  Frame([&] { EXPECT_EQ(Roughness(id), 1); });
  EXPECT_TRUE(assets_->is_loading());
  Release(texture);
  FramesUntilLoaded([&] { assets_->FindMaterial(id); });
  Frame([&] { EXPECT_EQ(Roughness(id), 0.25f); });
}

TEST_F(GpuAssetsTest, KeepsThePreviousVersionWhileReloading) {
  const AssetId mesh = Add(MeshFile(1));
  Material material{.roughness = 0.25f};
  const AssetId texture = Add(TextureFile(4));
  material.base_color_texture.texture.id = texture;
  const AssetId id = Add(material);
  const auto find = [&] {
    assets_->FindMesh(mesh);
    assets_->FindMaterial(id);
  };
  FramesUntilLoaded(find);

  SetFile(mesh, MeshFile(2));
  material.roughness = 0.5f;
  SetFile(id, *EncodeMaterial(types_, material));
  Hold(mesh);
  Hold(id);
  assets_->Reload({{mesh, id}});
  for (int i = 0; i < 3; ++i) {
    Frame([&] {
      EXPECT_EQ(IndexCount(mesh), 3);
      EXPECT_EQ(Roughness(id), 0.25f);
    });
    EXPECT_TRUE(assets_->is_loading());
  }
  ReleaseAll();
  FramesUntilLoaded(find);
  Frame([&] {
    EXPECT_EQ(IndexCount(mesh), 6);
    EXPECT_EQ(Roughness(id), 0.5f);
  });

  // A material changes with its texture, and others are left alone.
  const AssetId other = Add(Material{});
  FramesUntilLoaded([&] { assets_->FindMaterial(other); });
  Hold(texture);
  assets_->Reload({{texture}});
  Frame([&] {
    EXPECT_EQ(Roughness(id), 0.5f);
    assets_->FindMaterial(other);
  });
  EXPECT_TRUE(assets_->is_loading());
  ReleaseAll();
  FramesUntilLoaded(find);
  EXPECT_EQ(loads(texture), 2);
  EXPECT_EQ(loads(other), 1);
}

TEST_F(GpuAssetsTest, ForgetsWhatWasDeleted) {
  const AssetId kept = Add(MeshFile(1));
  const AssetId mesh = Add(MeshFile(1));
  const AssetId texture = Add(TextureFile(4));
  Material description;
  description.base_color_texture.texture.id = texture;
  const AssetId material = Add(description);
  const AssetId missing = AssetId::Random();
  const AssetId missing_but_used = AssetId::Random();
  uint32_t mesh_index = 0;
  uint32_t material_index = 0;
  nvrhi::BufferHandle vertices;
  nvrhi::TextureHandle image;
  FramesUntilLoaded([&] {
    assets_->FindMesh(kept);
    const DrawMesh found = assets_->FindMesh(mesh);
    mesh_index = found.index;
    vertices = found.vertices;
    material_index = assets_->FindMaterial(material).index;
    image = assets_->FindTexture(texture);
    assets_->FindMesh(missing);
    assets_->FindMesh(missing_but_used);
  });
  const auto problems = graphics_->problem_count();
  const auto users = [&](nvrhi::IResource* resource) {
    graphics_->nvrhi()->runGarbageCollection();
    resource->AddRef();
    return resource->Release();
  };
  EXPECT_GT(users(vertices), 1);
  EXPECT_GT(users(image), 1);

  // What is merely not used stays, as its file can be loaded again.
  const auto wait = [&] {
    for (uint64_t i = 0; i < 2 * GpuAssets::kFramesToKeep + 1; ++i) {
      Frame([&] {
        assets_->FindMesh(kept);
        assets_->FindMesh(missing_but_used);
      });
    }
  };
  wait();
  EXPECT_GT(users(vertices), 1);
  EXPECT_GT(users(image), 1);

  assets_->Reload({{kept, mesh, material, texture}});
  wait();
  EXPECT_EQ(users(vertices), 1);
  EXPECT_EQ(users(image), 1);
  EXPECT_EQ(loads(kept), 2);
  EXPECT_EQ(loads(missing), 1);
  EXPECT_EQ(loads(missing_but_used), 1);

  // Others take their places.
  std::set<uint32_t> meshes;
  FramesUntilLoaded([&] {
    meshes = {assets_->FindMesh(missing).index, assets_->FindMesh(mesh).index};
    assets_->FindMaterial(material);
  });
  EXPECT_THAT(meshes, testing::Contains(mesh_index));
  EXPECT_THAT(meshes, testing::Each(testing::Le(3U)));
  EXPECT_EQ(loads(missing), 2);
  Frame([&] {
    EXPECT_EQ(IndexCount(mesh), 3);
    EXPECT_EQ(IndexCount(kept), 3);
    EXPECT_EQ(assets_->FindMaterial(material).index, material_index);
  });
  EXPECT_EQ(graphics_->problem_count(), problems);
}

TEST_F(GpuAssetsTest, NothingChangesDuringAFrame) {
  const AssetId mesh = Add(MeshFile(1));
  Hold(mesh);
  Frame([&] {
    EXPECT_EQ(IndexCount(mesh), 0);
    Release(mesh);
    // It cannot be seen from outside when it is loaded, but it takes far less.
    while (loads(mesh) == 0) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_EQ(IndexCount(mesh), 0);
  });
}

TEST_F(GpuAssetsTest, ReloadingWhileLoadingGivesTheNewVersion) {
  const AssetId mesh = Add(MeshFile(1));
  Hold(mesh);
  Frame([&] { assets_->FindMesh(mesh); });
  while (loads(mesh) == 0) std::this_thread::yield();
  SetFile(mesh, MeshFile(2));
  assets_->Reload({{mesh}});
  Frame([&] { assets_->FindMesh(mesh); });
  while (loads(mesh) == 1) std::this_thread::yield();
  Release(mesh);
  FramesUntilLoaded([&] { assets_->FindMesh(mesh); });
  Frame([&] { EXPECT_EQ(IndexCount(mesh), 6); });
}

TEST_F(GpuAssetsTest, KeepsTheEnvironmentUntilTheNextIsLoaded) {
  const auto environment = [](float light) {
    EnvironmentMap map;
    const auto cube = [](uint32_t levels) {
      CubeMap result{.size = kMinCubeSize, .mips = {}};
      for (uint32_t level = 0; level < levels; ++level) {
        const size_t size = MipSize(kMinCubeSize, level);
        result.mips.emplace_back(6 * size * size * 8, '\0');
      }
      return result;
    };
    map.sky = cube(FullMipCount(kMinCubeSize, kMinCubeSize));
    map.specular = cube(kSpecularLevels);
    map.diffuse[0] = Vec3(light);
    return EncodeEnvironmentMap(map);
  };
  const AssetId a = Add(environment(3));
  const AssetId b = Add(environment(5));
  const auto light = [&](const AssetId& id) {
    return assets_->FindEnvironment(id).diffuse[0].x;
  };
  Hold(a);
  float neutral = 0;
  Frame([&] { neutral = light(AssetId()); });
  Frame([&] { EXPECT_EQ(light(a), neutral); });
  EXPECT_TRUE(assets_->is_loading());
  Release(a);
  FramesUntilLoaded([&] { light(a); });
  Hold(b);
  Frame([&] { EXPECT_EQ(light(b), 3); });
  EXPECT_TRUE(assets_->is_loading());
  Release(b);
  FramesUntilLoaded([&] { light(b); });
  Frame([&] { EXPECT_EQ(light(b), 5); });
  SetFile(b, environment(7));
  assets_->Reload({{b}});
  FramesUntilLoaded([&] { light(b); });
  Frame([&] { EXPECT_EQ(light(b), 7); });
  Frame([&] { EXPECT_EQ(light(AssetId()), neutral); });

  // Another one is wanted while the first is loading.
  Hold(a);
  Frame([&] { light(a); });
  FramesUntilLoaded([&] { light(b); });
  Frame([&] { EXPECT_EQ(light(b), 7); });
  ReleaseAll();

  // The file changes while it is loading.
  Frame([&] { light(AssetId()); });
  const int loads_before = loads(b);
  Hold(b);
  Frame([&] { light(b); });
  while (loads(b) == loads_before) std::this_thread::yield();
  // Read by the first load, which is held back, but must not be used.
  assets_->Reload({{b}});
  Frame([&] { light(b); });
  while (loads(b) == loads_before + 1) std::this_thread::yield();
  Release(b);
  FramesUntilLoaded([&] { light(b); });
  Frame([&] { EXPECT_EQ(light(b), 7); });
}

TEST_F(GpuAssetsTest, SpreadsUploadsOverFrames) {
  constexpr uint32_t kSize = 2048;  // 16 MB.
  static_assert(size_t{kSize} * kSize * 4 * 2 == GpuAssets::kMaxUploadPerFrame);
  std::vector<AssetId> materials;
  std::vector<AssetId> textures;
  for (int i = 0; i < 6; ++i) {
    Material material{.roughness = 0.25f};
    textures.push_back(Add(TextureFile(kSize)));
    material.base_color_texture.texture.id = textures.back();
    materials.push_back(Add(material));
    Hold(textures.back());
  }
  const auto find = [&] {
    for (const AssetId& id : materials) assets_->FindMaterial(id);
  };
  const auto started = [&] {
    return std::ranges::count_if(
        textures, [&](const AssetId& id) { return loads(id) > 0; });
  };
  while (started() < jobs_.worker_count()) Frame(find);
  ReleaseAll();
  // Now several can be uploaded at once.
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  std::ptrdiff_t loaded = 0;
  while (loaded < std::ssize(materials) && !HasFailure()) {
    std::ptrdiff_t now = 0;
    Frame([&] {
      now = std::ranges::count_if(
          materials, [&](const AssetId& id) { return Roughness(id) == 0.25f; });
    });
    EXPECT_LE(now - loaded, 2);
    loaded = now;
  }

  // Without a limit if asked to wait.
  for (const AssetId& id : materials) assets_->Reload({{id}});
  Frame(find, GpuAssets::Mode::kWait);
  EXPECT_FALSE(assets_->is_loading());
}

TEST_F(GpuAssetsTest, PreloadsEverythingAtTheSameTime) {
  Material material{.roughness = 0.25f};
  material.base_color_texture.texture.id = Add(TextureFile(4));
  const AssetId texture = material.base_color_texture.texture.id;
  const AssetId missing = AssetId::Random();
  RenderScene scene;
  scene.objects = {{.mesh = Add(MeshFile(1)), .materials = {Add(material)}},
                   {.mesh = Add(MeshFile(2)), .materials = {missing}}};
  // Goes on only once both meshes are being loaded.
  Hold(scene.objects[0].mesh);
  jobs_.Submit([&] {
    while (loads(scene.objects[1].mesh) == 0) std::this_thread::yield();
    Release(scene.objects[0].mesh);
  });
  commands_->open();
  assets_->Preload(commands_, scene);
  commands_->close();
  graphics_->nvrhi()->executeCommandList(commands_);
  Frame([&] {
    EXPECT_EQ(IndexCount(scene.objects[0].mesh), 3);
    EXPECT_EQ(IndexCount(scene.objects[1].mesh), 6);
    EXPECT_EQ(Roughness(scene.objects[0].materials[0]), 0.25f);
  });
  EXPECT_FALSE(assets_->is_loading());
  EXPECT_EQ(loads(texture), 1);
  EXPECT_EQ(loads(missing), 1);
  EXPECT_THAT(log_->Entries(), SizeIs(1));
}

TEST_F(GpuAssetsTest, CanBeDestroyedWhileLoading) {
  std::vector<AssetId> meshes;
  for (int i = 0; i < 20; ++i) {
    meshes.push_back(Add(MeshFile(1)));
    Hold(meshes.back());
  }
  Frame([&] {
    for (const AssetId& id : meshes) assets_->FindMesh(id);
  });
  ReleaseAll();
  assets_ = nullptr;
  EXPECT_THAT(log_->Entries(), IsEmpty());
}

}  // namespace
}  // namespace moengine
