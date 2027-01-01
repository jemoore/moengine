// Uses every tool as an agent does, through the Model Context Protocol. Fails
// if a tool is missing here, or if an edit cannot be undone.

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "moengine/core/job_system.h"
#include "moengine/core/json.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/editor.h"
#include "moengine/editor/log_history.h"
#include "moengine/editor/mcp_server.h"
#include "moengine/editor/recovery.h"
#include "moengine/scene/scene_file.h"
#include "temp_dir.h"
#include "test_gpu.h"

namespace moengine {
namespace {

std::string Text(const std::filesystem::path& path) {
  const std::u8string text = path.generic_u8string();
  return {text.begin(), text.end()};
}

// No answer of Poly Haven is needed to see that the tool can be called.
StatusOr<std::string> NoDownload(const std::string&, size_t) {
  return Status(StatusCode::kUnavailable, "there is no network in tests");
}

class EveryToolTest : public testing::Test {
 protected:
  Json Ask(const std::string& method, const Json& params) {
    const std::optional<std::string> answer = server_.Handle(Json{
        {"jsonrpc", "2.0"},
        {"id", ++last_id_},
        {"method", method},
        {"params", params}}.dump());
    EXPECT_TRUE(answer) << method;
    const Json json = answer ? *ParseJson(*answer) : Json::object();
    EXPECT_FALSE(json.contains("error")) << json.dump();
    return json.value("result", Json::object());
  }

  std::string Scene() {
    return editor_.session() ? *WriteScene(editor_.session()->scene()) : "";
  }

  Json CallOnce(const std::string& tool, const Json& arguments) {
    const Json result =
        Ask("tools/call", {{"name", tool}, {"arguments", arguments}});
    EXPECT_FALSE(result.value("isError", true)) << tool << result.dump();
    called_.insert(tool);
    return result.value("structuredContent", Json::object());
  }

  // If the tool edits the scene, also undoes and redoes that.
  Json Call(const std::string& tool, const Json& arguments = Json::object()) {
    const std::string before = Scene();
    Json result = CallOnce(tool, arguments);
    const CommandKind kind = editor_.commands().commands().at(tool).kind;
    if (kind == CommandKind::kEdit || kind == CommandKind::kEditWithFiles) {
      const std::string after = Scene();
      EXPECT_NE(before, after) << tool << " has changed nothing";
      CallOnce("edit.undo", Json::object());
      EXPECT_EQ(Scene(), before) << tool << " cannot be undone";
      CallOnce("edit.redo", Json::object());
      EXPECT_EQ(Scene(), after) << tool << " cannot be redone";
    }
    return result;
  }

  std::string Create(const std::string& name) {
    return Call("entity.create", {{"name", name}})["entity"];
  }

  TempDir directory_;
  Logger logger_;
  LogHistory log_{100};
  JobSystem jobs_{1};
  Editor editor_{{.logger = &logger_,
                  .log = &log_,
                  .jobs = &jobs_,
                  .create_renderer =
                      [](Renderer::Options options) {
                        return CreateTestRenderer(std::move(options));
                      },
                  .interactive = true,
                  .download = NoDownload,
                  .templates = MOENGINE_TEMPLATES_DIRECTORY}};
  McpServer server_{editor_.commands(),
                    [this](std::string_view command, const Json& parameters,
                           std::string_view author) {
                      return editor_.Run(command, parameters, author);
                    }};
  int last_id_ = 0;
  std::set<std::string> called_;
};

TEST_F(EveryToolTest, WorksAndCanBeUndone) {
  Ask("initialize", {{"protocolVersion", "2025-06-18"},
                     {"capabilities", Json::object()},
                     {"clientInfo", {{"name", "test"}, {"version", "1"}}}});

  // Projects, and what is known about the engine.
  Call("engine.describe");
  const Json found = Call("docs.search", {{"query", "input"}});
  Call("docs.read", {{"section", found["matches"][0]["section"]}});
  Call("project.create",
       {{"directory", Text(directory_.path() / "game")}, {"name", "game"}});
  Call("project.open", {{"directory", Text(directory_.path() / "game")}});
  Call("project.set_settings", {{"settings", {{"name", "better"}}}});
  EXPECT_EQ(Call("project.get_settings")["settings"]["name"], "better");
  Call("project.validate");
  Call("scene.open", {{"path", "scenes/main.scene.json"}});

  // Entities and their components.
  const std::string body = Create("body");
  const std::string part = Create("part");
  Call("entity.reparent", {{"entity", part}, {"parent", body}});
  Call("entity.update", {{"entity", part}, {"tags", {"a"}}});
  Call("component.add", {{"entity", part}, {"component", "PointLight"}});
  Call("component.set", {{"entity", part},
                         {"component", "PointLight"},
                         {"fields", {{"range", 3}}}});
  const std::string copy =
      Call("entity.duplicate", {{"entity", part}})["entity"];
  Call("component.remove", {{"entity", copy}, {"component", "PointLight"}});
  Call("entity.delete", {{"entity", copy}});
  Call("edit.batch",
       {{"commands",
         {{{"command", "entity.create"}, {"params", {{"name", "b"}}}},
          {{"command", "entity.create"}, {"params", {{"name", "c"}}}}}}});
  Call("entity.get", {{"entity", part}});
  Call("scene.tree");
  Call("scene.query", {{"name", "part"}});
  Call("edit.history");

  // Prefabs.
  std::string instance =
      Call("prefab.create",
           {{"entity", body}, {"path", "prefabs/body.prefab.json"}})["entity"];
  instance = Call("prefab.instantiate",
                  {{"prefab", "prefabs/body.prefab.json"}})["entity"];
  const auto grow = [&](int scale) {
    Call("component.set", {{"entity", instance},
                           {"component", "Transform"},
                           {"fields", {{"scale", {scale, 1, 1}}}}});
  };
  grow(2);
  Call("prefab.apply_overrides", {{"entity", instance}});
  grow(3);
  Call("prefab.revert_overrides", {{"entity", instance}});
  Call("prefab.unpack", {{"entity", instance}});

  // Files.
  Call("asset.import", {{"from", std::string(MOENGINE_SHOWCASE_DIRECTORY) +
                                     "/assets/textures/star.png"},
                        {"path", "textures/star.png"}});
  Call("asset.list");
  Call("asset.get", {{"asset", "textures/star.png"}});
  Call("asset.set_import_settings",
       {{"asset", "textures/star.png"}, {"settings", {{"mipmaps", false}}}});
  Call("asset.move",
       {{"asset", "textures/star.png"}, {"path", "textures/sun.png"}});
  const Json trash = Call("asset.delete", {{"asset", "textures/sun.png"}});
  Call("asset.restore", {{"trash_id", trash["trash_id"]}});
  Call("material.create", {{"path", "materials/a.material.json"}});
  Call("material.set",
       {{"asset", "materials/a.material.json"}, {"fields", {{"metallic", 1}}}});
  Call("mesh.create", {{"path", "meshes/a.mesh.json"}});
  Call("mesh.set",
       {{"asset", "meshes/a.mesh.json"}, {"fields", {{"shape", "sphere"}}}});
  Call("sound.create", {{"path", "audio/a.sound.json"},
                        {"sound", {{"tones", {{{"note", "C4"}}}}}}});
  Call("sound.set",
       {{"asset", "audio/a.sound.json"}, {"fields", {{"length", 1}}}});
  const std::string script = "local A = {}\nreturn A\n";
  Call("script.check", {{"path", "scripts/a.lua"}, {"text", script}});
  Call("script.write", {{"path", "scripts/a.lua"}, {"text", script}});
  EXPECT_EQ(Call("script.read", {{"path", "scripts/a.lua"}})["text"], script);
  Call("script.write",
       {{"path", "tests/a_test.lua"},
        {"text", "test(\"adds\", function() assert(1 + 1 == 2) end)\n"}});
  Call("test.run");

  // It asks Poly Haven, which nobody can reach here.
  const Json fetched =
      Ask("tools/call", {{"name", "environment.fetch_polyhaven"},
                         {"arguments", {{"name", "sky_1"}}}});
  EXPECT_THAT(fetched.dump(), testing::HasSubstr("no network in tests"));
  called_.insert("environment.fetch_polyhaven");

  Call("scene.save");
  Call("scene.state");

  // The game.
  Call("project.set_settings",
       {{"settings",
         {{"input",
           {{"actions", {{"jump", {"Space"}}}},
            {"axes",
             {{"move", {{"negative", {"A"}}, {"positive", {"D"}}}}}}}}}}});
  Call("play.start");
  Call("play.step", {{"frames", 2}});
  Call("play.state");
  Call("play.query", {{"name", "part"}});
  Call("play.entity", {{"entity", instance}});
  Call("play.eval", {{"code", "return 1"}});
  Call("input.press", {{"name", "jump"}});
  Call("input.release", {{"name", "jump"}});
  Call("input.set_axis", {{"axis", "move"}, {"value", 1}});
  Call("input.move_mouse", {{"position", {1, 1}}});
  Call("input.sequence", {{"steps", {{{"frames", 1}}}}});
  Call("play.set_real_time", {{"real_time", true}});
  Call("profile.read");
  Call("log.read");
  Call("play.stop");

  // As if another editor had ended unexpectedly.
  for (const char* const command : {"scene.restore", "scene.delete_copy"}) {
    const RecoveryCopy lost{.id = Uuid::Random(), .text = Scene()};
    ASSERT_EQ(WriteRecoveryCopy(editor_.session()->files(), lost), OkStatus());
    Call(command, {{"copy", lost.id.ToString()}});
  }
  Call("scene.create",
       {{"path", "scenes/second.scene.json"}, {"discard_changes", true}});

  // The game for players.
  Call("scene.save");
  Call("export.platforms");
  Call("export.run");
  EXPECT_TRUE(Call("export.smoke_test", {{"frames", 1}})["passed"]);

  // Pictures need a GPU. This is the last one, so that all others run without.
  const Json tools = Ask("tools/list", Json::object());
  for (const Json& tool : tools["tools"]) {
    const std::string name = tool["name"];
    if (name == "view.screenshot") continue;
    EXPECT_TRUE(called_.contains(name)) << name << " is not used here";
  }
  const StatusOr<std::unique_ptr<Renderer>> renderer = CreateTestRenderer(
      {.logger = &logger_, .load_asset = [](const AssetId&) {
         return Status(StatusCode::kNotFound, "there are none");
       }});
  MO_SKIP_WITHOUT_GPU(renderer.status());
  const Json picture =
      Ask("tools/call",
          {{"name", "view.screenshot"},
           {"arguments",
            {{"camera", Json::object()}, {"width", 32}, {"height", 32}}}});
  EXPECT_FALSE(picture.value("isError", true)) << picture.dump();
}

}  // namespace
}  // namespace moengine
