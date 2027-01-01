#include "moengine/editor/mcp_server.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fuzz.h"
#include "moengine/core/file_system.h"
#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/editor/command_registry.h"
#include "moengine/editor/editor_session.h"
#include "moengine/editor/scene_commands.h"
#include "moengine/runtime/game.h"
#include "moengine/scene/component_registry.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;

// With the members that each request needs since 2026-07-28.
Json WithMeta(Json params, std::string_view version = "2026-07-28") {
  params["_meta"] = {
      {"io.modelcontextprotocol/protocolVersion", version},
      {"io.modelcontextprotocol/clientInfo",
       {{"name", "robot"}, {"version", "1"}}},
      {"io.modelcontextprotocol/clientCapabilities", Json::object()}};
  return params;
}

struct DeepResult {
  Json value = Json::object();
};

struct PictureResult {
  std::optional<std::string> png;
  int width = 0;
};

class McpServerTest : public testing::Test {
 protected:
  McpServerTest() {
    RegisterEngineComponents(components_);
    RegisterSceneCommands(registry_);
    RegisterEditCommands(registry_);
  }

  std::optional<Json> Send(const Json& message) {
    const std::optional<std::string> answer = server_.Handle(message.dump());
    if (!answer) return std::nullopt;
    EXPECT_EQ(answer->find('\n'), std::string::npos);
    Json json = ParseJson(*answer).value();
    EXPECT_EQ(json["jsonrpc"], "2.0");
    EXPECT_NE(json.contains("result"), json.contains("error")) << json;
    return json;
  }

  Json Call(std::string_view method, const Json& params) {
    const Json answer = Send({{"jsonrpc", "2.0"},
                              {"id", 7},
                              {"method", method},
                              {"params", params}})
                            .value_or(Json::object());
    EXPECT_EQ(answer.value("id", Json()), 7);
    return answer;
  }

  Json CallTool(std::string_view name, const Json& arguments) {
    return Call("tools/call",
                WithMeta({{"name", name}, {"arguments", arguments}}));
  }

  int ErrorCode(std::string_view method, const Json& params) {
    const Json answer = Call(method, params);
    return answer.contains("error") ? answer["error"]["code"].get<int>() : 0;
  }

  Json Initialize(std::string_view version) {
    const Json answer =
        Call("initialize", {{"protocolVersion", version},
                            {"capabilities", Json::object()},
                            {"clientInfo", {{"name", "old robot"}}}});
    EXPECT_EQ(
        Send({{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}}),
        std::nullopt);
    return answer["result"];
  }

  TempDir directory_;
  ComponentRegistry components_;
  CommandRegistry registry_;
  EditorSession session_{{.files = *FileSystem::Open(directory_.path()),
                          .components = &components_,
                          .read_prefab = {},
                          .refresh_assets = {}}};
  McpServer server_{
      registry_, [this](std::string_view command, const Json& parameters,
                        std::string_view author) {
        return registry_.Run(session_, command, parameters, author);
      }};
};

// ---- Without a handshake ---------------------------------------------------

TEST_F(McpServerTest, Discovers) {
  const Json result = Call("server/discover", WithMeta({}))["result"];
  EXPECT_EQ(result["resultType"], "complete");
  EXPECT_EQ(result["supportedVersions"][0], "2026-07-28");
  EXPECT_TRUE(result["capabilities"].contains("tools"));
  EXPECT_EQ(result["_meta"]["io.modelcontextprotocol/serverInfo"]["name"],
            "moengine");
  EXPECT_GE(result["ttlMs"], 0);
  EXPECT_EQ(result["cacheScope"], "public");
  EXPECT_THAT(result["instructions"].get<std::string>(),
              HasSubstr("engine.describe"));
}

TEST_F(McpServerTest, ListsTools) {
  const Json result = Call("tools/list", WithMeta({}))["result"];
  EXPECT_EQ(result["resultType"], "complete");
  EXPECT_GE(result["ttlMs"], 0);
  EXPECT_EQ(result["cacheScope"], "public");
  EXPECT_FALSE(result.contains("nextCursor"));
  ASSERT_EQ(result["tools"].size(), registry_.commands().size());
  for (const Json& tool : result["tools"]) {
    const Command& command = **registry_.Find(tool["name"].get<std::string>());
    EXPECT_EQ(tool["description"], command.doc);
    EXPECT_EQ(tool["inputSchema"]["type"], "object");
    EXPECT_EQ(tool["outputSchema"]["type"], "object");
    EXPECT_EQ(tool["annotations"]["readOnlyHint"],
              command.kind == CommandKind::kRead);
    EXPECT_EQ(tool["annotations"]["destructiveHint"],
              command.kind == CommandKind::kAction);
  }
  EXPECT_EQ(ErrorCode("tools/list", WithMeta({{"cursor", "x"}})), -32602);
}

TEST_F(McpServerTest, CallsTools) {
  Json result = CallTool("entity.create", {{"name", "Café"}})["result"];
  EXPECT_EQ(result["resultType"], "complete");
  EXPECT_EQ(result["isError"], false);
  const Json entity = result["structuredContent"]["entity"];
  EXPECT_EQ(result["content"][0]["type"], "text");
  EXPECT_EQ(*ParseJson(result["content"][0]["text"].get<std::string>()),
            result["structuredContent"]);
  EXPECT_EQ(session_.undo_steps().back().author, "robot");
  result = CallTool("entity.get", {{"entity", entity}})["result"];
  EXPECT_EQ(result["structuredContent"]["name"], "Café");

  // Arguments may be left out.
  result = Call("tools/call", WithMeta({{"name", "scene.tree"}}))["result"];
  EXPECT_EQ(result["structuredContent"]["total"], 1);
}

TEST_F(McpServerTest, AgentsSeeTheirMistakes) {
  Json result = CallTool("entity.create", {{"nmae", "x"}})["result"];
  EXPECT_EQ(result["isError"], true);
  EXPECT_FALSE(result.contains("structuredContent"));
  EXPECT_THAT(result["content"][0]["text"].get<std::string>(),
              HasSubstr("did you mean \"name\"?"));
  result = CallTool("entity.create", {{"index", -1}})["result"];
  EXPECT_EQ(result["isError"], true);
  result = CallTool("entity.create", Json::array())["result"];
  EXPECT_EQ(result["isError"], true);
  EXPECT_EQ(session_.scene().size(), 0u);

  const Json error = CallTool("entity.creat", Json::object())["error"];
  EXPECT_EQ(error["code"], -32602);
  EXPECT_THAT(error["message"].get<std::string>(),
              HasSubstr("did you mean \"entity.create\"?"));
  EXPECT_EQ(ErrorCode("tools/call", WithMeta({{"name", 3}})), -32602);
  EXPECT_EQ(ErrorCode("tools/call", WithMeta({})), -32602);
}

TEST_F(McpServerTest, EachRequestNeedsAVersion) {
  const Json error = Call("tools/list", WithMeta({}, "1900-01-01"))["error"];
  EXPECT_EQ(error["code"], -32022);
  EXPECT_EQ(error["data"]["requested"], "1900-01-01");
  EXPECT_THAT(error["data"]["supported"],
              ElementsAre("2026-07-28", "2025-11-25", "2025-06-18"));

  EXPECT_EQ(ErrorCode("tools/list", Json::object()), -32602);
  Json params = WithMeta({});
  params["_meta"].erase("io.modelcontextprotocol/clientCapabilities");
  EXPECT_EQ(ErrorCode("tools/list", params), -32602);
  params = WithMeta({});
  params["_meta"]["io.modelcontextprotocol/protocolVersion"] = 1;
  EXPECT_EQ(ErrorCode("tools/list", params), -32602);
  EXPECT_EQ(ErrorCode("tools/list", {{"_meta", 1}}), -32602);
  EXPECT_EQ(ErrorCode("tools/list", Json::array()), -32602);
}

TEST_F(McpServerTest, ClientsNeedNoName) {
  Json params = WithMeta({{"name", "entity.create"}});
  for (const Json& info :
       {Json(), Json("x"), Json({{"name", 1}}), Json({{"name", ""}}),
        Json({{"name", std::string(1000, 'x')}})}) {
    params["_meta"]["io.modelcontextprotocol/clientInfo"] = info;
    EXPECT_TRUE(Call("tools/call", params).contains("result")) << info;
    EXPECT_EQ(session_.undo_steps().back().author, "agent") << info;
  }
}

// ---- With a handshake
// --------------------------------------------------------

TEST_F(McpServerTest, SpeaksOlderRevisions) {
  for (const std::string_view version : {"2025-06-18", "2025-11-25"}) {
    const Json hello = Initialize(version);
    EXPECT_EQ(hello["protocolVersion"], Json(version));
    EXPECT_EQ(hello["serverInfo"]["name"], "moengine");
    EXPECT_TRUE(hello["capabilities"].contains("tools"));
    EXPECT_FALSE(hello.contains("resultType"));

    const Json tools = Call("tools/list", Json::object())["result"];
    EXPECT_EQ(tools["tools"].size(), registry_.commands().size());
    EXPECT_FALSE(tools.contains("resultType"));
    EXPECT_FALSE(tools.contains("ttlMs"));
    const Json result =
        Call("tools/call", {{"name", "entity.create"}})["result"];
    EXPECT_TRUE(result["structuredContent"].contains("entity"));
    EXPECT_FALSE(result.contains("resultType"));
    EXPECT_EQ(session_.undo_steps().back().author, "old robot");
    EXPECT_EQ(Call("ping", Json::object())["result"], Json::object());
  }
  // Requests of the new kind still stand for themselves.
  EXPECT_TRUE(
      Call("tools/list", WithMeta({}))["result"].contains("resultType"));
}

TEST_F(McpServerTest, OffersWhatItKnows) {
  for (const std::string_view version :
       {"2024-11-05", "2026-07-28", "2030-01-01", ""}) {
    EXPECT_EQ(Initialize(version)["protocolVersion"], "2025-11-25") << version;
  }
  EXPECT_EQ(ErrorCode("initialize", Json::object()), -32602);
}

// ---- Messages
// ------------------------------------------------------------------

TEST_F(McpServerTest, RefusesWrongMessages) {
  const auto code = [&](std::string_view text) {
    const std::optional<std::string> answer = server_.Handle(text);
    if (!answer) return 0;
    const Json json = *ParseJson(*answer);
    return json.contains("error") ? json["error"]["code"].get<int>() : 1;
  };
  EXPECT_EQ(code("{"), -32700);
  EXPECT_EQ(code("\xff"), -32700);
  EXPECT_EQ(code("[]"), -32600);
  EXPECT_EQ(code("3"), -32600);
  EXPECT_EQ(code("{}"), -32600);
  EXPECT_EQ(code(R"({"jsonrpc":"2.0"})"), -32600);
  EXPECT_EQ(code(R"({"jsonrpc":"1.0","id":1,"method":"ping"})"), -32600);
  EXPECT_EQ(code(R"({"jsonrpc":"2.0","id":null,"method":"ping"})"), -32600);
  EXPECT_EQ(code(R"({"jsonrpc":"2.0","id":1.5,"method":"ping"})"), -32600);
  EXPECT_EQ(code(R"({"jsonrpc":"2.0","id":1})"), -32600);
  EXPECT_EQ(code(R"({"jsonrpc":"2.0","id":1,"method":2})"), -32600);
  EXPECT_EQ(ErrorCode("resources/list", WithMeta({})), -32601);
  // Answers and notifications get no answer.
  EXPECT_EQ(code(R"({"jsonrpc":"2.0","id":1,"result":{}})"), 0);
  EXPECT_EQ(code(R"({"jsonrpc":"2.0","method":"notifications/cancelled",
                     "params":{"requestId":1}})"),
            0);
  EXPECT_EQ(code(R"({"jsonrpc":"2.0","method":"tools/call"})"), 0);

  const Json answer = *Send({{"jsonrpc", "2.0"},
                             {"id", "text"},
                             {"method", "server/discover"},
                             {"params", WithMeta({})}});
  EXPECT_EQ(answer["id"], "text");
}

TEST_F(McpServerTest, ReportsResultsThatCannotBeWritten) {
  // As deep as JSON may be, and the message around it makes it deeper.
  registry_.types()
      .Struct<DeepResult>("DeepResult")
      .Field("value", &DeepResult::value);
  registry_.Add<NoParameters, DeepResult>(
      "test.deep", CommandKind::kRead, "Returns nested objects.",
      [](const EditorSession&, const NoParameters&) -> StatusOr<DeepResult> {
        DeepResult result;
        for (int i = 2; i < kMaxJsonDepth; ++i) {
          result.value = {{"a", std::move(result.value)}};
        }
        return result;
      });
  const Json answer = CallTool("test.deep", Json::object());
  EXPECT_EQ(answer["error"]["code"], -32603);
}

TEST_F(McpServerTest, SendsPictures) {
  registry_.types()
      .Struct<PictureResult>("PictureResult")
      .Field("png", &PictureResult::png)
      .Field("width", &PictureResult::width);
  registry_.Add<NoParameters, PictureResult>(
      "test.picture", CommandKind::kRead, "Returns a picture.",
      [](const EditorSession&, const NoParameters&) -> StatusOr<PictureResult> {
        return PictureResult{.png = "QUJD", .width = 3};
      });
  const Json result = CallTool("test.picture", Json::object())["result"];
  EXPECT_EQ(result["structuredContent"],
            Json({{"png", nullptr}, {"width", 3}}));
  ASSERT_EQ(result["content"].size(), 2u);
  EXPECT_EQ(result["content"][0]["text"], R"({"png":null,"width":3})");
  EXPECT_EQ(
      result["content"][1],
      Json({{"type", "image"}, {"data", "QUJD"}, {"mimeType", "image/png"}}));
}

// Changes messages at random. Nothing may crash.
TEST_F(McpServerTest, SurvivesDamagedMessages) {
  const std::vector<std::string> messages = {
      Json({{"jsonrpc", "2.0"},
            {"id", 1},
            {"method", "tools/call"},
            {"params", WithMeta({{"name", "entity.create"},
                                 {"arguments", {{"name", "x"}}}})}})
          .dump(),
      R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":)"
      R"({"protocolVersion":"2025-11-25","clientInfo":{"name":"a"}}})"};
  const int iterations = FuzzIterations(20'000);
  std::mt19937 random(FuzzSeed(1));
  for (int i = 0; i < iterations; ++i) {
    std::string message = messages[random() % messages.size()];
    for (uint32_t k = random() % 4; k-- > 0;) {
      message[random() % message.size()] = static_cast<char>(random() % 256);
    }
    const std::optional<std::string> answer = server_.Handle(message);
    if (answer) {
      ASSERT_TRUE(ParseJson(*answer).ok()) << message;
    }
  }
}

TEST_F(McpServerTest, ServesLines) {
  Initialize("2025-11-25");
  const auto ping = [](int id) {
    return Json({{"jsonrpc", "2.0"}, {"id", id}, {"method", "ping"}}).dump();
  };
  // With both kinds of line ends, empty lines, a message that is too long,
  // and no line end after the last one.
  const std::stringstream input(ping(1) + "\n\n\r\n" + ping(2) + "\r\n" +
                                std::string(kMaxMcpMessageBytes + 1, ' ') +
                                "\n" + ping(3));
  const auto handle = [this](std::string_view message) {
    return server_.Handle(message);
  };
  std::vector<Json> answers;
  const Status status =
      ServeMcp(handle, *input.rdbuf(), [&](std::string_view text) {
        EXPECT_TRUE(text.ends_with('\n'));
        answers.push_back(*ParseJson(text));
        return OkStatus();
      });
  EXPECT_EQ(status, OkStatus());
  ASSERT_EQ(answers.size(), 4u);
  EXPECT_EQ(answers[0]["id"], 1);
  EXPECT_EQ(answers[1]["id"], 2);
  EXPECT_EQ(answers[2]["error"]["code"], -32600);
  EXPECT_EQ(answers[3]["id"], 3);

  // Ends once nobody listens.
  const std::stringstream more(ping(1) + "\n" + ping(2) + "\n");
  int count = 0;
  EXPECT_EQ(ServeMcp(handle, *more.rdbuf(),
                     [&](std::string_view) {
                       ++count;
                       return Status(StatusCode::kUnavailable, "gone");
                     })
                .code(),
            StatusCode::kUnavailable);
  EXPECT_EQ(count, 1);
}

}  // namespace
}  // namespace moengine
