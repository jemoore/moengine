#include "moengine/platform/local_socket.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "moengine/core/uuid.h"

#ifndef _WIN32
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstring>
#endif

namespace moengine {
namespace {

using testing::HasSubstr;

class LocalSocketTest : public testing::Test {
 protected:
#ifndef _WIN32
  std::string PathOf(const std::string& ending) const {
    return "/tmp/moengine-" + std::to_string(geteuid()) + "/" + name_ + ending;
  }
#endif
  // Repeats what it gets, with the number of the client.
  LocalServer::Options Echo() {
    return {.name = name_, .new_client = [this]() -> LocalServer::Answer {
              return [number = ++clients_](std::string_view message) {
                return std::to_string(number) + ":" + std::string(message);
              };
            }};
  }
  std::unique_ptr<LocalServer> Listen(LocalServer::Options options) {
    StatusOr<std::unique_ptr<LocalServer>> server =
        LocalServer::Listen(std::move(options));
    EXPECT_EQ(server.status(), OkStatus());
    return server.ok() ? *std::move(server) : nullptr;
  }
  std::unique_ptr<LocalClient> Connect() {
    StatusOr<std::unique_ptr<LocalClient>> client = LocalClient::Connect(name_);
    EXPECT_EQ(client.status(), OkStatus());
    return client.ok() ? *std::move(client) : nullptr;
  }
  // The client waits for the answer in another thread.
  StatusOr<std::string> Ask(LocalServer& server, LocalClient& client,
                            const std::string& message) {
    std::future<StatusOr<std::string>> answer =
        std::async(std::launch::async, [&] { return client.Ask(message); });
    while (answer.wait_for(std::chrono::milliseconds(1)) !=
           std::future_status::ready) {
      server.Poll();
      ++polls_;
    }
    return answer.get();
  }

  // Tests run at the same time.
  const std::string name_ = "test-" + Uuid::Random().ToString().substr(0, 18);
  int clients_ = 0;
  int polls_ = 0;
};

TEST_F(LocalSocketTest, AnswersEachClient) {
  const auto server = Listen(Echo());
  const auto first = Connect();
  const auto second = Connect();
  EXPECT_EQ(*Ask(*server, *first, "a"), "1:a");
  EXPECT_EQ(*Ask(*server, *second, "b"), "2:b");
  EXPECT_EQ(*Ask(*server, *first, ""), "1:");
  EXPECT_EQ(server->client_count(), 2);
}

TEST_F(LocalSocketTest, TransfersLongMessages) {
  const auto server = Listen(Echo());
  const auto client = Connect();
  // More than any buffer of the system has.
  std::string message(20 << 20, 'x');
  for (size_t i = 0; i < message.size(); i += 1000) {
    message[i] = static_cast<char>('a' + (i / 1000) % 26);
  }
  const StatusOr<std::string> answer = Ask(*server, *client, message);
  ASSERT_EQ(answer.status(), OkStatus());
  EXPECT_TRUE(*answer == "1:" + message);
  // Not one buffer of the system, such as 8 KB, for each call of Poll.
  EXPECT_LT(polls_, 1000);
}

TEST_F(LocalSocketTest, DisconnectsWhoSendsTooMuch) {
  LocalServer::Options options = Echo();
  options.max_message_bytes = 100;
  const auto server = Listen(std::move(options));
  const auto client = Connect();
  EXPECT_EQ(Ask(*server, *client, std::string(100, 'x')).status(), OkStatus());
  EXPECT_EQ(Ask(*server, *client, std::string(300'000, 'x')).status().code(),
            StatusCode::kUnavailable);
  EXPECT_EQ(server->client_count(), 0);
  // Others are not affected.
  EXPECT_EQ(*Ask(*server, *Connect(), "a"), "2:a");
}

TEST_F(LocalSocketTest, ForgetsClientsThatAreGone) {
  const auto server = Listen(Echo());
  auto client = Connect();
  EXPECT_EQ(Ask(*server, *client, "a").status(), OkStatus());
  client.reset();
  for (int i = 0; i < 1000 && server->client_count() > 0; ++i) server->Poll();
  EXPECT_EQ(server->client_count(), 0);
}

TEST_F(LocalSocketTest, RefusesTooManyClients) {
  const auto server = Listen(Echo());
  std::vector<std::unique_ptr<LocalClient>> clients;
  for (int i = 0; i < 16; ++i) {
    clients.push_back(Connect());
    EXPECT_EQ(Ask(*server, *clients.back(), "a").status(), OkStatus());
  }
  // It does not wait forever.
  EXPECT_EQ(Ask(*server, *Connect(), "a").status().code(),
            StatusCode::kUnavailable);
  EXPECT_EQ(Ask(*server, *clients[0], "a").status(), OkStatus());
}

TEST_F(LocalSocketTest, GivesANameToOneServer) {
  EXPECT_EQ(LocalClient::Connect(name_).status().code(),
            StatusCode::kUnavailable);
  auto server = Listen(Echo());
  EXPECT_TRUE(server->IsReachable());
  EXPECT_EQ(LocalServer::Listen(Echo()).status().code(),
            StatusCode::kAlreadyExists);
  // The attempt did not break the first one.
  const auto client = Connect();
  EXPECT_EQ(*Ask(*server, *client, "a"), "1:a");

  server.reset();
  EXPECT_EQ(client->Ask("b").status().code(), StatusCode::kUnavailable);
  EXPECT_EQ(LocalClient::Connect(name_).status().code(),
            StatusCode::kUnavailable);
  server = Listen(Echo());
  EXPECT_EQ(Ask(*server, *Connect(), "a").status(), OkStatus());
}

TEST_F(LocalSocketTest, RefusesOtherNames) {
  for (const char* const name :
       {"", "../a", "a/b", "A", "a.b", "abcdefghijklmnopqrstuvwxyz0123456"}) {
    LocalServer::Options options = Echo();
    options.name = name;
    EXPECT_EQ(LocalServer::Listen(std::move(options)).status().code(),
              StatusCode::kInvalidArgument)
        << name;
    EXPECT_THAT(LocalClient::Connect(name).status().message(),
                HasSubstr("1 to 32"));
  }
}

#ifndef _WIN32
TEST_F(LocalSocketTest, ReplacesWhatACrashLeft) {
  const std::string path = PathOf(".socket");
  Listen(Echo()).reset();  // Creates the directory.
  const int left = socket(AF_UNIX, SOCK_STREAM, 0);
  ASSERT_GE(left, 0);
  sockaddr_un address = {};
  address.sun_family = AF_UNIX;
  std::memcpy(address.sun_path, path.data(), path.size());
  ASSERT_EQ(
      bind(left, reinterpret_cast<const sockaddr*>(&address), sizeof(address)),
      0);
  close(left);
  EXPECT_EQ(LocalClient::Connect(name_).status().code(),
            StatusCode::kUnavailable);
  const auto server = Listen(Echo());
  EXPECT_EQ(*Ask(*server, *Connect(), "a"), "1:a");

  // The system has cleaned up.
  unlink(path.c_str());
  EXPECT_FALSE(server->IsReachable());
}

TEST_F(LocalSocketTest, LeavesNoFiles) {
  auto server = Listen(Echo());
  EXPECT_EQ(access(PathOf(".socket").c_str(), F_OK), 0);
  server.reset();
  EXPECT_NE(access(PathOf(".socket").c_str(), F_OK), 0);
  EXPECT_NE(access(PathOf(".lock").c_str(), F_OK), 0);
}
#endif

}  // namespace
}  // namespace moengine
