#include "moengine/editor/mcp_endpoint.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <future>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/json.h"
#include "moengine/core/uuid.h"
#include "moengine/editor/log_history.h"
#include "moengine/platform/local_socket.h"

namespace moengine {
namespace {

using std::chrono::milliseconds;
using std::chrono::seconds;
using testing::Contains;
using testing::HasSubstr;
using testing::SizeIs;

class McpEndpointTest : public testing::Test {
 protected:
  McpEndpointTest() { logger_.AddSink(log_); }

  std::unique_ptr<McpEndpoint> Open() {
    return std::make_unique<McpEndpoint>(
        name_, registry_,
        [this](std::string_view command, const Json&,
               std::string_view author) -> StatusOr<Json> {
          calls_.push_back(std::string(author) + " " + std::string(command));
          return Json::object();
        },
        logger_);
  }

  // Gives an agent's messages to the bridge while the window goes on.
  std::vector<Json> Talk(McpEndpoint& endpoint, const std::string& messages,
                         Status& status) {
    std::vector<Json> answers;
    std::future<Status> done = std::async(std::launch::async, [&] {
      const std::stringstream input(messages);
      return BridgeMcp(name_, *input.rdbuf(), [&](std::string_view line) {
        answers.push_back(*ParseJson(line));
        return OkStatus();
      });
    });
    while (done.wait_for(milliseconds(1)) != std::future_status::ready) {
      endpoint.Update(milliseconds(1));
    }
    status = done.get();
    return answers;
  }

  std::vector<std::string> Log() const {
    std::vector<std::string> result;
    for (const auto& entry : log_->Read({}, 100).entries) {
      result.push_back(entry.entry.message);
    }
    return result;
  }

  const std::string name_ = "test-" + Uuid::Random().ToString().substr(0, 18);
  Logger logger_;
  std::shared_ptr<LogHistory> log_ = std::make_shared<LogHistory>(100);
  CommandRegistry registry_;
  std::vector<std::string> calls_;
};

constexpr const char* kHello =
    R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{)"
    R"("protocolVersion":"2025-06-18","capabilities":{},)"
    R"("clientInfo":{"name":"tester","version":"1"}}})"
    "\n"
    R"({"jsonrpc":"2.0","method":"notifications/initialized"})"
    "\n"
    R"({"jsonrpc":"2.0","id":2,"method":"ping"})"
    "\n";

TEST_F(McpEndpointTest, LetsAgentsJoin) {
  const auto endpoint = Open();
  endpoint->Update(milliseconds(1));
  ASSERT_TRUE(endpoint->is_listening());
  Status status;
  // The second message needs no answer, and nobody waits for one.
  std::vector<Json> answers = Talk(*endpoint, kHello, status);
  EXPECT_EQ(status, OkStatus());
  ASSERT_THAT(answers, SizeIs(2));
  EXPECT_EQ(answers[0]["id"], 1);
  EXPECT_EQ(answers[0]["result"]["protocolVersion"], "2025-06-18");
  EXPECT_EQ(answers[1]["id"], 2);
  // Another one starts from the beginning.
  answers = Talk(*endpoint, kHello, status);
  EXPECT_THAT(answers, SizeIs(2));
  for (int i = 0; i < 100; ++i) endpoint->Update(milliseconds(1));
  EXPECT_THAT(Log(), Contains("an agent has joined"));
  EXPECT_THAT(Log(), Contains("an agent has left"));
}

// Between two frames, an agent can come and go.
TEST_F(McpEndpointTest, NoticesShortVisits) {
  const auto endpoint = Open();
  endpoint->Update(milliseconds(1));
  for (int i = 0; i < 2; ++i) {
    const auto client = LocalClient::Connect(name_);
    ASSERT_EQ(client.status(), OkStatus());
  }
  for (int i = 0; i < 100; ++i) endpoint->Update(milliseconds(1));
  EXPECT_THAT(Log(), testing::UnorderedElementsAre(
                         "an agent has joined", "an agent has joined",
                         "an agent has left", "an agent has left"));
}

TEST_F(McpEndpointTest, FailsWithoutAnEditor) {
  const std::stringstream input(kHello);
  const Status status = BridgeMcp(name_, *input.rdbuf(), [](std::string_view) {
    ADD_FAILURE();
    return OkStatus();
  });
  EXPECT_EQ(status.code(), StatusCode::kUnavailable);
  EXPECT_THAT(status.message(), HasSubstr("no open editor"));
}

TEST_F(McpEndpointTest, TakesOverWhenTheOtherWindowIsClosed) {
  auto first = Open();
  first->Update(milliseconds(1));
  const auto second = Open();
  second->Update(milliseconds(1));
  second->Update(seconds(3));
  EXPECT_FALSE(second->is_listening());
  // It says so once.
  EXPECT_THAT(Log(), testing::ElementsAre(HasSubstr("another window")));
  first.reset();
  second->Update(milliseconds(1));
  EXPECT_FALSE(second->is_listening());
  second->Update(seconds(3));
  EXPECT_TRUE(second->is_listening());
}

}  // namespace
}  // namespace moengine
