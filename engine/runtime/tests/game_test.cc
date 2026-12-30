#include "moengine/runtime/game.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "cube_file.h"
#include "moengine/assets/original_file.h"
#include "moengine/audio/components.h"
#include "moengine/physics/components.h"
#include "moengine/renderer/components.h"
#include "moengine/scene/components.h"
#include "moengine/scene/scene_file.h"
#include "moengine/script/script_component.h"
#include "moengine/ui/components.h"
#include "sounds.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using std::chrono::milliseconds;
using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

class GameTest : public testing::Test {
 protected:
  GameTest() {
    logger_.AddSink(log_);
    RegisterEngineComponents(components_);
    settings_.name = "Test";
    settings_.version = "3.2";
    settings_.gravity = Vec3(0, -10, 0);
    settings_.input.actions["jump"] = {Button::kSpace};
    settings_.input.axes["x"] = {.positive = {Button::kD}};
    EXPECT_EQ(settings_.layers.Add("ghost"), OkStatus());
    game_ = MakeGame();
  }

  AssetRef AddAsset(const std::string& path, AssetType type,
                    const std::string& source) {
    const AssetRef asset{.id = AssetId::Random(), .path = path};
    files_[asset.id] = EncodeOriginalFile(type, source);
    paths_.push_back(asset);
    assets_.SetAssets(paths_);
    return asset;
  }
  AssetRef AddScript(const std::string& path, const std::string& body) {
    return AddAsset(path, AssetType::kScript,
                    "local S = {}\n" + body + "\nreturn S");
  }

  std::unique_ptr<Game> MakeGame() {
    return std::make_unique<Game>(Game::Options{
        .components = &components_,
        .logger = &logger_,
        .assets = &assets_,
        .jobs = &jobs_,
        .user_files = &user_files_,
        .read_scene = [this](std::string_view path) -> StatusOr<std::string> {
          const auto it = scenes_.find(std::string(path));
          if (it != scenes_.end()) return it->second;
          return Status(StatusCode::kNotFound, "there is no such scene");
        },
        .settings = settings_,
        .window = {.size = [] { return Vec2(800, 600); },
                   .set_cursor_locked =
                       [this](bool locked) {
                         window_.push_back(locked ? "locked" : "free");
                       },
                   .set_title =
                       [this](const std::string& title) {
                         window_.push_back(title);
                       },
                   .set_fullscreen =
                       [this](bool on) {
                         window_.push_back(on ? "full" : "small");
                       }},
        .draw =
            [this](const RenderScene& scene) {
              drawn_ = scene;
              return OkStatus();
            }});
  }

  Scene& scene() { return game_->engine().scene(); }
  template <typename... Components>
  Entity Add(const std::string& name, const Components&... components) {
    const Entity entity = scene().Create(name);
    (scene().Set(entity, components), ...);
    return entity;
  }

  // Runs Lua, in which `assert` checks something.
  void Check(const std::string& source) {
    EXPECT_EQ(game_->scripts().vm().Run(source, "check").status(), OkStatus())
        << source;
  }
  // The message of the error that it must have.
  std::string ErrorOf(const std::string& source) {
    return game_->scripts().vm().Run(source, "check").status().message();
  }
  void Step(int count = 1) { ASSERT_EQ(game_->Step(count), OkStatus()); }
  void Press(Button button, bool down = true) {
    ASSERT_EQ(
        game_->input().Handle(ButtonEvent{.button = button, .down = down}),
        OkStatus());
  }
  void MoveMouse(const Vec2& position) {
    ASSERT_EQ(game_->input().Handle(
                  MouseMoveEvent{.position = position, .delta = Vec2(3, 4)}),
              OkStatus());
  }

  ComponentRegistry components_;
  Logger logger_;
  const std::shared_ptr<MemoryLogSink> log_ =
      std::make_shared<MemoryLogSink>(100);
  JobSystem jobs_{2};
  std::map<AssetId, std::string> files_;
  milliseconds reading_time_{0};
  std::vector<AssetRef> paths_;
  AssetStore assets_{logger_, &jobs_,
                     [this](const AssetId& id) -> StatusOr<std::string> {
                       std::this_thread::sleep_for(reading_time_);
                       return files_.at(id);
                     }};
  std::map<std::string, std::string> scenes_;
  std::vector<std::string> window_;
  RenderScene drawn_;
  TempDir user_directory_;
  FileSystem user_files_ = *FileSystem::Open(user_directory_.path());
  ProjectSettings settings_;
  std::unique_ptr<Game> game_;
};

TEST_F(GameTest, Queries) {
  const Entity floor = Add("floor", BoxCollider{.size = Vec3(10, 2, 10)});
  Add("ghost", Transform{.position = {0, 5, 0}},
      SphereCollider{.radius = 1, .layer = "ghost"});
  Add("trigger", Transform{.position = {0, 8, 0}},
      SphereCollider{.radius = 1, .is_trigger = true});
  ASSERT_TRUE(scene().IsAlive(floor));
  Check(R"(
    local down = Vec3.new(0, -1, 0)
    local from = Vec3.new(0, 20, 0)
    local hit = Physics.raycast(from, down, 100)
    assert(hit.entity.name == "ghost" and hit.collider == hit.entity)
    assert(math.abs(hit.distance - 14) < 0.001)
    assert((hit.point - Vec3.new(0, 6, 0)):length() < 0.001)
    assert((hit.normal - Vec3.up):length() < 0.001)
    assert(Physics.raycast(from, down, 5) == nil)
    local function name(options)
      return Physics.raycast(from, down, 100, options).entity.name
    end
    assert(name({ triggers = true }) == "trigger")
    assert(name({ layers = { "default" } }) == "floor")
    assert(name({ ignore = Scene.find("ghost") }) == "floor")
    assert(Physics.raycast(from, down, 100, { layers = {} }) == nil)

    local all = Physics.raycast_all(from, down, 100, { triggers = true })
    assert(#all == 3 and all[1].entity.name == "trigger")
    assert(all[3].entity.name == "floor")
    -- Passes beside the sphere, but not at this width.
    local beside = Vec3.new(1.5, 20, 0)
    assert(Physics.raycast(beside, down, 100).entity.name == "floor")
    local wide = Physics.sphere_cast(beside, 1, down, 100)
    assert(wide.entity.name == "ghost")

    local touched = Physics.overlap_sphere(Vec3.new(0, 3, 0), 2.5)
    assert(#touched == 2)
    touched = Physics.overlap_box(Vec3.new(0, 7, 0), Vec3.new(1, 3, 1), nil,
                                  { triggers = true })
    assert(#touched == 2)
    -- A thin box that only reaches the sphere when it is turned.
    local size = Vec3.new(6, 0.1, 0.1)
    local center = Vec3.new(0, 3.5, 3)
    assert(#Physics.overlap_box(center, size) == 0)
    local turned = Quat.from_euler(0, 90, 0)
    assert(#Physics.overlap_box(Vec3.new(0, 4.5, 3), size, turned) == 1)
  )");
  EXPECT_THAT(ErrorOf("Physics.raycast(Vec3.up, Vec3.up, 1, {layer = 1})"),
              HasSubstr("did you mean \"layers\"?"));
  EXPECT_THAT(ErrorOf("Physics.raycast(Vec3.up, Vec3.up, 1, {triggers = 1})"),
              HasSubstr("must be of type boolean"));
  EXPECT_THAT(
      ErrorOf("Physics.raycast(Vec3.up, Vec3.up, 1, {layers = {'gost'}})"),
      HasSubstr("gost"));
}

TEST_F(GameTest, PhysicsSettings) {
  const RigidBody body{.linear_damping = 0};
  Add("a", body, SphereCollider{.radius = 0.5f});
  Add("b", Transform{.position = {0, 0, 0}},
      BoxCollider{.size = Vec3(20, 1, 20), .layer = "ghost"});
  Check(R"(
    assert(Physics.gravity == Vec3.new(0, -10, 0))
    Physics.gravity = Vec3.new(0, -60, 0)
    Physics.set_layer_collision("default", "ghost", false)
  )");
  Step(1);
  Check(R"(
    local velocity = Scene.find("a").RigidBody.velocity
    assert((velocity - Vec3.new(0, -1, 0)):length() < 0.001)
  )");
  Step(60);
  Check(R"(assert(Scene.find("a").Transform.position.y < -10))");
  EXPECT_THAT(ErrorOf("Physics.gravity = Vec3.new(0, 0/0, 0)"),
              HasSubstr("not finite"));
  EXPECT_THAT(ErrorOf("Physics.set_layer_collision('default', 'x', true)"),
              HasSubstr("x"));
}

TEST_F(GameTest, Bodies) {
  settings_.gravity = Vec3(0);
  game_ = MakeGame();
  const RigidBody body{.mass = 2, .linear_damping = 0, .angular_damping = 0};
  const Entity a = Add("a", body, BoxCollider{});
  Add("mover", Transform{.position = {50, 0, 0}},
      RigidBody{.type = BodyType::kKinematic}, BoxCollider{});
  Check(R"(
    local a = Scene.find("a").RigidBody
    a.velocity = Vec3.new(1, 0, 0)
    a.angular_velocity = Vec3.new(0, 2, 0)
    assert(a.velocity == Vec3.new(1, 0, 0))
    assert((a.angular_velocity - Vec3.new(0, 2, 0)):length() < 0.001)
    a:add_impulse(Vec3.new(0, 4, 0))
    assert((a.velocity - Vec3.new(1, 2, 0)):length() < 0.001)
    a.velocity = Vec3.new(0, 0, 0)
    a.angular_velocity = Vec3.new(0, 0, 0)
    a:add_force(Vec3.new(120, 0, 0))
    a:add_torque(Vec3.new(0, 20, 0))
    local mover = Scene.find("mover").RigidBody
    mover:move_kinematic(Vec3.new(51, 0, 0), Quat.from_euler(0, 90, 0))
  )");
  Step();
  Check(R"(
    local a = Scene.find("a").RigidBody
    assert((a.velocity - Vec3.new(1, 0, 0)):length() < 0.001)
    assert(a.angular_velocity.y > 0.5)
    local mover = Scene.find("mover").Transform
    assert(mover.world_position == Vec3.new(51, 0, 0))
    assert(math.abs(mover.euler.y - 90) < 0.01)
    -- Off the center of mass, both turn the body.
    a.angular_velocity = Vec3.new(0, 0, 0)
    a:add_impulse(Vec3.new(0, 0, 1), a:entity().Transform.world_position + Vec3.new(1, 0, 0))
    assert(a.angular_velocity.y < -0.1)
    a.angular_velocity = Vec3.new(0, 0, 0)
    a:add_force(Vec3.new(0, 0, 60), a:entity().Transform.world_position + Vec3.new(1, 0, 0))
  )");
  Step();
  Check(R"(
    local a = Scene.find("a").RigidBody
    assert(a.angular_velocity.y < -0.1)
    a:sleep()
  )");
  Step();
  const Vec3 before = scene().TryGet<Transform>(a)->position;
  Step(5);
  EXPECT_EQ(scene().TryGet<Transform>(a)->position, before);
  Check("Scene.find('a').RigidBody:wake()");
  Check("Scene.find('a').RigidBody.velocity = Vec3.new(6, 0, 0)");
  Step(10);
  EXPECT_NE(scene().TryGet<Transform>(a)->position, before);
  EXPECT_THAT(
      ErrorOf("Scene.find('a').RigidBody:move_kinematic(Vec3.new(0, 0, 0))"),
      HasSubstr("kinematic"));
}

TEST_F(GameTest, Characters) {
  Add("floor", Transform{.position = {0, -0.5f, 0}},
      BoxCollider{.size = Vec3(50, 1, 50)});
  Add("hero", Transform{.position = {0, 3, 0}}, CharacterController{});
  Check(R"(
    local hero = Scene.find("hero").CharacterController
    hero:move(Vec3.new(1, 0, 0))
  )");
  Step();
  Check(R"(
    local hero = Scene.find("hero").CharacterController
    assert(not hero:is_grounded() and hero:ground_normal() == nil)
    assert((hero:velocity() - Vec3.new(1, 0, 0)):length() < 0.01)
  )");
  for (int i = 0; i < 90; ++i) {
    Check("Scene.find('hero').CharacterController:move(Vec3.new(0, -3, 0))");
    Step();
  }
  Check(R"(
    local hero = Scene.find("hero").CharacterController
    assert(hero:is_grounded())
    assert((hero:ground_normal() - Vec3.up):length() < 0.01)
  )");
  EXPECT_THAT(
      ErrorOf(
          "Scene.find('hero').CharacterController:move(Vec3.new(0/0, 0, 0))"),
      HasSubstr("finite"));
}

TEST_F(GameTest, InputFunctions) {
  Press(Button::kSpace);
  Press(Button::kD);
  MoveMouse({120, 80});
  ASSERT_EQ(game_->input().Handle(ScrollEvent{.delta = Vec2(0, 2)}),
            OkStatus());
  Step();
  Check(R"(
    assert(Input.is_down("jump") and Input.is_pressed("jump"))
    assert(not Input.is_released("jump"))
    assert(Input.axis("x") == 1)
    assert(Input.is_key_down("D") and not Input.is_key_down("A"))
    assert(Input.mouse_position() == Vec2.new(120, 80))
    assert(Input.mouse_delta() == Vec2.new(3, 4))
    assert(Input.scroll() == Vec2.new(0, 2))
    Input.set_cursor_locked(true)
    Input.set_cursor_locked(false)
  )");
  Press(Button::kSpace, false);
  Step();
  Check(R"(
    assert(not Input.is_down("jump") and not Input.is_pressed("jump"))
    assert(Input.is_released("jump"))
    assert(Input.mouse_delta() == Vec2.zero and Input.scroll() == Vec2.zero)
  )");
  EXPECT_THAT(window_, ElementsAre("locked", "free"));
  EXPECT_THAT(ErrorOf("Input.is_down('jmp')"), HasSubstr("jmp"));
  EXPECT_THAT(ErrorOf("Input.is_key_down('Spce')"), HasSubstr("Spce"));
}

TEST_F(GameTest, AudioFunctions) {
  const AssetRef clip =
      AddAsset("audio/beep.wav", AssetType::kAudio, MakeSound());
  Add("radio", AudioSource{.clip = clip, .loop = true, .play_on_start = false});
  Step();
  Check(R"(
    local radio = Scene.find("radio").AudioSource
    assert(not radio:is_playing())
    radio:play()
    assert(radio:is_playing())
    radio:pause()
    assert(not radio:is_playing())
    radio:play()
    assert(radio:is_playing())
    radio:stop()
    assert(not radio:is_playing())
    radio:play()
    Audio.stop_all()
    assert(not radio:is_playing())
    Audio.play("audio/beep", { volume = 0.5, pitch = 2, loop = true,
                               bus = "music", position = Vec3.new(1, 0, 0),
                               min_distance = 2, max_distance = 20 })
    Audio.play("audio/beep")
    Audio.set_bus_volume("music", 0.25)
  )");
  EXPECT_EQ(game_->mixer().active_voices(), 2);
  EXPECT_EQ(game_->mixer().bus_volume(AudioBus::kMusic), 0.25f);
  EXPECT_EQ(game_->mixer().bus_volume(AudioBus::kSfx), 1);
  // The short one ends, also while the game is paused.
  game_->engine().SetTimeScale(0);
  Step(10);
  EXPECT_EQ(game_->mixer().active_voices(), 1);
  EXPECT_THAT(ErrorOf("Audio.play('audio/bep')"), HasSubstr("audio/beep"));
  EXPECT_THAT(ErrorOf("Audio.play('audio/beep', {bus = 'musik'})"),
              HasSubstr("did you mean \"music\"?"));
  EXPECT_THAT(ErrorOf("Audio.play('audio/beep', {volum = 1})"),
              HasSubstr("did you mean \"volume\"?"));
}

TEST_F(GameTest, SoundOptions) {
  AddAsset("beep.wav", AssetType::kAudio, MakeSound());
  // The volume at the left and right ear, a little after the start.
  const auto listen = [&](const std::string& options) {
    Check("Audio.stop_all() Audio.play('beep', " + options + ")");
    std::vector<float> samples(4800);
    game_->mixer().Render(samples);
    return Vec2(samples[4000], samples[4001]);
  };
  const Vec2 normal = listen("{}");
  EXPECT_GT(normal.x, 0.1f);
  EXPECT_NEAR(normal.x, normal.y, 1e-4f);
  EXPECT_NEAR(listen("{volume = 0.5}").x, normal.x / 2, 1e-3f);
  const Vec2 right = listen("{position = Vec3.new(3, 0, 0)}");
  EXPECT_GT(right.y, right.x + 0.01f);
  const Vec2 near = listen("{position = Vec3.new(3, 0, 0), min_distance = 3}");
  EXPECT_GT(near.y, right.y + 0.01f);
  const Vec2 far = listen("{position = Vec3.new(3, 0, 0), max_distance = 2}");
  EXPECT_LT(far.y, right.y);

  // Three times as fast, it has ended by then.
  EXPECT_EQ(listen("{pitch = 3}").x, 0);
  Check("Audio.set_bus_volume('music', 0)");
  EXPECT_EQ(listen("{bus = 'music'}").x, 0);
}

TEST_F(GameTest, CameraFunctions) {
  // Looks along -X. The screen is 800 by 600.
  const Transform place{.position = {5, 1, 0},
                        .rotation = QuatFromEulerDegrees({0, 90, 0})};
  Add("wide", place, Camera{.fov = glm::half_pi<float>(), .near_plane = 0.5f});
  Add("flat", place,
      Camera{.projection = Projection::kOrthographic, .ortho_size = 3});
  Add("none", Transform{.scale = Vec3(0)}, Camera{});
  Check(R"(
    local function near(a, b) return (a - b):length() < 0.001 end
    local wide = Scene.find("wide").Camera
    local ray = wide:screen_to_ray(Vec2.new(400, 300))
    assert(near(ray.direction, Vec3.left))
    assert(near(ray.origin, Vec3.new(4.5, 1, 0)))
    -- With 90 degrees, the top is as high as it is far away.
    ray = wide:screen_to_ray(Vec2.new(400, 0))
    assert(near(ray.direction, Vec3.new(-1, 1, 0):normalized()))
    -- The left side of someone who looks along -X is at +Z.
    ray = wide:screen_to_ray(Vec2.new(100, 300))
    assert(near(ray.direction, Vec3.new(-1, 0, 1):normalized()))
    assert(near(wide:world_to_screen(Vec3.new(3, 3, 0)), Vec2.new(400, 0)))
    assert(near(wide:world_to_screen(Vec3.new(3, 1, 2)), Vec2.new(100, 300)))
    assert(wide:world_to_screen(Vec3.new(6, 1, 0)) == nil)
    assert(wide:world_to_screen(Vec3.new(4.8, 1, 0)) == nil)

    local flat = Scene.find("flat").Camera
    ray = flat:screen_to_ray(Vec2.new(400, 0))
    assert(near(ray.direction, Vec3.left))
    assert(near(ray.origin, Vec3.new(4.9, 4, 0)))
    assert(near(flat:world_to_screen(Vec3.new(-9, 4, 0)), Vec2.new(400, 0)))
    assert(flat:world_to_screen(Vec3.new(6, 1, 0)) == nil)
  )");
  EXPECT_THAT(
      ErrorOf("Scene.find('none').Camera:screen_to_ray(Vec2.new(1, 1))"),
      HasSubstr("no camera"));
  EXPECT_THAT(
      ErrorOf("Scene.find('wide').Camera:screen_to_ray(Vec2.new(0/0, 1))"),
      HasSubstr("not finite"));
}

TEST_F(GameTest, UiFunctions) {
  // 108 pixels of 1080 are 60 of 600.
  Add("button", UiImage{.size = Vec2(108), .anchor = UiAnchor::kBottomRight});
  MoveMouse({750, 550});
  Press(Button::kMouseLeft);
  Step();
  Check(R"(
    local button = Scene.find("button")
    assert(Ui.is_hovered(button) and Ui.is_clicked(button))
    assert(Ui.screen_size() == Vec2.new(800, 600))
  )");
  EXPECT_THAT(drawn_.overlay.quads, SizeIs(1));
  Step();
  Check(R"(
    local button = Scene.find("button")
    assert(Ui.is_hovered(button) and not Ui.is_clicked(button))
  )");
  Press(Button::kMouseLeft, false);
  Press(Button::kMouseLeft);
  MoveMouse({730, 550});
  Step();
  Check(R"(
    local button = Scene.find("button")
    assert(not Ui.is_hovered(button) and not Ui.is_clicked(button))
  )");
}

TEST_F(GameTest, TimeFunctions) {
  AddScript("a.lua", R"(
function S:on_fixed_update() Log.info("step " .. Time.frame()) end
function S:on_update(dt)
  assert(dt == Time.delta())
  Log.info("frame " .. Time.frame())
end)");
  Add("a", Script{{{.script = paths_.back()}}});
  Step(1);
  Check(R"(
    assert(math.abs(Time.now() - 1 / 60) < 1e-9)
    assert(math.abs(Time.fixed_delta() - 1 / 60) < 1e-6)
    assert(Time.scale == 1)
    Time.scale = 0
  )");
  Step(1);
  Check("assert(Time.delta() == 0 and math.abs(Time.now() - 1 / 60) < 1e-9)");
  std::vector<std::string> lines;
  for (const LogEntry& entry : log_->Entries()) lines.push_back(entry.message);
  EXPECT_THAT(lines, ElementsAre("step 0", "frame 0", "frame 1"));
  EXPECT_THAT(ErrorOf("Time.scale = -1"), HasSubstr("from 0 to 10"));
  EXPECT_THAT(ErrorOf("Time.scale = 10.1"), HasSubstr("from 0 to 10"));
  EXPECT_THAT(ErrorOf("Time.scale = 0/0"), HasSubstr("from 0 to 10"));
}

TEST_F(GameTest, RandomFunctions) {
  Check(R"(
    Random.seed(7)
    local first, counts = {}, {}
    for i = 1, 6000 do
      local n = Random.int(-1, 4)
      assert(math.type(n) == "integer" and n >= -1 and n <= 4)
      counts[n + 2] = (counts[n + 2] or 0) + 1
      if i <= 20 then first[i] = n end
    end
    for i = 1, 6 do assert(counts[i] > 850 and counts[i] < 1150) end
    Random.seed(7)
    for i = 1, 20 do assert(Random.int(-1, 4) == first[i]) end

    local sum = 0
    for _ = 1, 4000 do
      local x = Random.range(2, 4)
      assert(x >= 2 and x < 4)
      sum = sum + x
    end
    assert(math.abs(sum / 4000 - 3) < 0.05)
    assert(Random.range(5, 5) == 5 and Random.int(5, 5) == 5)
    Random.int(math.mininteger, math.maxinteger)
    -- Three quarters of all numbers. The lowest third must not come more often.
    local first_third = 0
    for _ = 1, 3000 do
      local n = Random.int(-(3 << 61), (3 << 61) - 1)
      if n < -(1 << 61) then first_third = first_third + 1 end
    end
    assert(math.abs(first_third / 3000 - 1 / 3) < 0.05)

    local seen = {}
    for _ = 1, 100 do seen[Random.pick({ "a", "b", "c" })] = true end
    assert(seen.a and seen.b and seen.c)
  )");
  EXPECT_THAT(ErrorOf("Random.int(2, 1)"), HasSubstr("must not be larger"));
  EXPECT_THAT(ErrorOf("Random.range(2, 1)"), HasSubstr("must not be larger"));
  EXPECT_THAT(ErrorOf("Random.range(0/0, 1)"), HasSubstr("must not be larger"));
  EXPECT_THAT(ErrorOf("Random.pick({})"), HasSubstr("empty"));
}

TEST_F(GameTest, SaveFunctions) {
  Check(R"(
    assert(Save.get("score") == nil and Save.get("score", 5) == 5)
    Save.set("score", 1250)
    Save.set("best", { { name = "Ann", points = 2.5 }, { name = "Bo" } })
    Save.set("gone", true)
    Save.delete("gone")
    assert(Save.get("gone") == nil)
  )");
  EXPECT_THAT(ErrorOf("Save.set('a', Vec3.up)"),
              HasSubstr("a Vec3 cannot be stored"));
  EXPECT_THAT(ErrorOf("Save.set('', 1)"), HasSubstr("the key is empty"));
  EXPECT_THAT(ErrorOf("Save.set('a', string.rep('x', 2000000))"),
              HasSubstr("1024 KB"));
  // Written once per second, and at the end.
  Step(59);
  EXPECT_FALSE(*user_files_.Exists("save.json"));
  Step(1);
  EXPECT_TRUE(*user_files_.Exists("save.json"));
  Check("Save.set('score', 1300)");
  game_.reset();
  game_ = MakeGame();
  Check(R"(
    assert(Save.get("score") == 1300)
    local best = Save.get("best")
    assert(#best == 2 and best[1].name == "Ann" and best[1].points == 2.5)
  )");
}

TEST_F(GameTest, LogFunctions) {
  Check("Log.info('one') Log.warn('two') Log.error('three')");
  const std::vector<LogEntry> entries = log_->Entries();
  ASSERT_THAT(entries, SizeIs(3));
  EXPECT_EQ(entries[0].level, LogLevel::kInfo);
  EXPECT_EQ(entries[1].level, LogLevel::kWarning);
  EXPECT_EQ(entries[2].level, LogLevel::kError);
  EXPECT_EQ(entries[2].message, "three");
}

TEST_F(GameTest, AssetFunctions) {
  AddAsset("audio/beep.wav", AssetType::kAudio, MakeSound());
  AddScript("a.lua", R"(
function S:on_start()
  assert(Assets.exists("audio/beep") and not Assets.exists("audio/boop"))
  Assets.preload({ "audio/beep" }, function()
    Log.info("ready in frame " .. Time.frame())
  end)
  Assets.preload({})
end)");
  Add("a", Script{{{.script = paths_.back()}}});
  reading_time_ = milliseconds(50);  // The game waits, so this has no effect.
  Step(3);
  ASSERT_THAT(log_->Entries(), SizeIs(1));
  EXPECT_EQ(log_->Entries()[0].message, "ready in frame 1");
  EXPECT_THAT(ErrorOf("Assets.preload({'audio/boop'})"), HasSubstr("boop"));
}

TEST_F(GameTest, AppFunctions) {
  Check(R"(
    assert(App.version() == "3.2")
    local names = { windows = true, linux = true, macos = true }
    assert(names[App.platform()])
    App.set_window_title("Hello")
    App.set_fullscreen(true)
    App.set_fullscreen(false)
  )");
  EXPECT_THAT(window_, ElementsAre("Hello", "full", "small"));
  EXPECT_FALSE(game_->has_quit());
  AddScript("a.lua", "function S:on_update() App.quit() end");
  Add("a", Script{{{.script = paths_.back()}}});
  Step(5);
  EXPECT_TRUE(game_->has_quit());
  EXPECT_EQ(game_->engine().frames(), 1);
  ASSERT_EQ(game_->Tick(milliseconds(100)), OkStatus());
  EXPECT_EQ(game_->engine().frames(), 1);
}

TEST_F(GameTest, SceneFunctions) {
  const AssetRef script = AddScript("a.lua", R"(
function S:on_start() Log.info("start of " .. Scene.current()) end
function S:on_update()
  if Input.is_pressed("jump") then
    Scene.load("scenes/two")
    assert(Scene.current() == "scenes/one.scene.json")
    assert(self.entity:is_valid())
  end
end
function S:on_destroy() Log.info("end") end)");
  Scene one(components_);
  one.Set(one.Create("one"), Script{{{.script = script}}});
  scenes_["scenes/one.scene.json"] = *WriteScene(one);
  Scene two(components_);
  two.Set(two.Create("two"), Script{{{.script = script}}});
  scenes_["scenes/two.scene.json"] = *WriteScene(two);

  Check("assert(Scene.current() == nil)");
  EXPECT_THAT(ErrorOf("Scene.reload()"), HasSubstr("does not come from"));
  ASSERT_EQ(game_->LoadScene("scenes/one"), OkStatus());
  Step();
  Press(Button::kSpace);
  Step(2);
  EXPECT_EQ(game_->scene_path(), "scenes/two.scene.json");
  Check(R"(
    assert(Scene.find("two") and not Scene.find("one"))
    Scene.create("extra")
    Scene.reload()
    assert(Scene.find("extra"))
  )");
  Step(2);
  Check("assert(Scene.find('two') and not Scene.find('extra'))");
  std::vector<std::string> lines;
  for (const LogEntry& entry : log_->Entries()) lines.push_back(entry.message);
  EXPECT_THAT(lines, ElementsAre("start of scenes/one.scene.json", "end",
                                 "start of scenes/two.scene.json", "end",
                                 "start of scenes/two.scene.json"));

  // The current scene stays if the next one has an error.
  scenes_["scenes/bad.scene.json"] = "{";
  EXPECT_THAT(ErrorOf("Scene.load('scenes/three')"), HasSubstr("three"));
  EXPECT_THAT(ErrorOf("Scene.load('scenes/bad')"), HasSubstr("scenes/bad"));
  Step();
  EXPECT_EQ(game_->scene_path(), "scenes/two.scene.json");
  EXPECT_FALSE(game_->LoadScene("scenes/bad").ok());
}

TEST_F(GameTest, SpawnsPrefabsFromAssets) {
  Scene source(components_);
  const Entity root = source.Create("tree");
  source.Create("leaf", root);
  AddAsset("prefabs/tree.prefab.json", AssetType::kPrefab,
           *WritePrefab(source));
  Check(R"(
    local tree = Scene.spawn("prefabs/tree", { position = Vec3.new(1, 2, 3) })
    assert(tree.name == "tree" and #tree:children() == 1)
  )");
}

TEST_F(GameTest, ChangedAssetsAreUsed) {
  const AssetRef script =
      AddScript("a.lua", "function S:on_update() Log.info('old') end");
  Add("a", Script{{{.script = script}}});
  Step();
  files_[script.id] = EncodeOriginalFile(
      AssetType::kScript,
      "local S = {} function S:on_update() Log.info('new') end return S");
  ASSERT_EQ(game_->ReloadAsset(script), OkStatus());
  Step();
  ASSERT_THAT(log_->Entries(), SizeIs(2));
  EXPECT_EQ(log_->Entries()[1].message, "new");
}

TEST_F(GameTest, AllKindsOfChangedAssetsAreUsed) {
  const auto prefab = [this](const std::string& name) {
    Scene source(components_);
    source.Create(name);
    return *WritePrefab(source);
  };
  const AssetRef tree =
      AddAsset("tree.prefab.json", AssetType::kPrefab, prefab("old"));
  const AssetRef beep = AddAsset("beep.wav", AssetType::kAudio, MakeSound());
  const AssetRef font = AddAsset("a.ttf", AssetType::kFont, "damaged");
  const AssetRef cube{.id = AssetId::Random(), .path = "cube"};
  files_[cube.id] = CubeFile(2);
  Add("text", UiText{.text = "a", .font = font});
  Add("cube", MeshCollider{.mesh = cube});
  const auto check = [&](const std::string& name, float top) {
    Check("assert(Scene.spawn('tree').name == '" + name + "')");
    const auto hit =
        "Physics.raycast(Vec3.new(0, 9, 0), Vec3.down, 20).point.y";
    Check(std::format("assert(math.abs({} - {}) < 0.001)", hit, top));
    Check("Audio.stop_all() Audio.play('beep')");
    std::vector<float> samples(4800);
    game_->mixer().Render(samples);
    return samples.back();
  };
  Step();
  const float level = check("old", 1);
  const size_t warnings = log_->Entries().size();
  EXPECT_EQ(warnings, 1);  // About the font.

  files_[tree.id] = EncodeOriginalFile(AssetType::kPrefab, prefab("new"));
  files_[beep.id] = EncodeOriginalFile(AssetType::kAudio, MakeSound(32));
  files_[cube.id] = CubeFile(4);
  for (const AssetRef& asset : {tree, beep, cube, font}) {
    EXPECT_EQ(game_->ReloadAsset(asset), OkStatus());
  }
  Step();
  EXPECT_NEAR(check("new", 2), level / 2, 1e-3f);
  EXPECT_EQ(log_->Entries().size(), warnings + 1);  // It was read again.
}

// Everything that could differ from one run to the next.
TEST_F(GameTest, SameInputsGiveTheSameState) {
  Scene ball(components_);
  const Entity root = ball.Create("ball");
  ball.Set(root, RigidBody{});
  ball.Set(root, SphereCollider{.restitution = 0.5f});
  AddAsset("ball.prefab.json", AssetType::kPrefab, *WritePrefab(ball));
  const AssetRef script = AddScript("a.lua", R"(
function S:on_start()
  self.ready = false
  Assets.preload({ "ball" }, function() self.ready = true end)
  Timer.every(0.25, function() self:drop() end)
end
function S:drop()
  local at = Vec3.new(Random.range(-2, 2), 6, Random.range(-2, 2))
  local ball = Scene.spawn("ball", { position = at })
  ball.RigidBody:add_impulse(Vec3.new(Input.axis("x"), 0, math.random()))
end
function S:on_update()
  if self.ready and Input.is_pressed("jump") then self:drop() end
end
function S:on_collision_enter(contact)
  contact.other.Transform.scale = Vec3.one * Random.range(0.5, 1)
end)");
  Scene start(components_);
  const Entity floor = start.Create("floor");
  start.Set(floor, BoxCollider{.size = Vec3(20, 1, 20)});
  start.Set(floor, Script{{{.script = script}}});
  scenes_["main.scene.json"] = *WriteScene(start);

  const auto run = [&]() -> std::string {
    game_ = MakeGame();
    EXPECT_EQ(game_->LoadScene("main"), OkStatus());
    for (int i = 0; i < 300; ++i) {
      if (i % 40 == 0) Press(Button::kSpace, i % 80 == 0);
      if (i % 50 == 0) Press(Button::kD, i % 100 == 0);
      Step();
    }
    EXPECT_GT(scene().size(), 20);
    return *WriteScene(scene());
  };
  const std::string first = run();
  EXPECT_EQ(run(), first);
  EXPECT_THAT(log_->Entries(), IsEmpty());
}

}  // namespace
}  // namespace moengine
