#include "poly_haven.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "http_status.h"
#include "md5.h"
#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/editor/http.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;

constexpr const char* kList = "https://api.polyhaven.com/files/sky_1";
constexpr const char* kFile = "https://dl.polyhaven.org/file/a%2B/sky_1_2k.hdr";

// The values of RFC 1321, and one around the size of a block.
TEST(Md5Test, MatchesTheStandard) {
  EXPECT_EQ(Md5(""), "d41d8cd98f00b204e9800998ecf8427e");
  EXPECT_EQ(Md5("a"), "0cc175b9c0f1b6a831c399e269772661");
  EXPECT_EQ(Md5("abc"), "900150983cd24fb0d6963f7d28e17f72");
  EXPECT_EQ(Md5("message digest"), "f96b697d7cb7938d525a2f31aaf161d0");
  EXPECT_EQ(Md5("abcdefghijklmnopqrstuvwxyz"),
            "c3fcd3d76192e4007dfb496cca67e13b");
  EXPECT_EQ(Md5("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
                "0123456789"),
            "d174ab98d277d9f5a5611c2c9f419d9f");
  EXPECT_EQ(Md5("1234567890123456789012345678901234567890123456789012345678901"
                "2345678901234567890"),
            "57edf4a22be3c955ac49da2e2107b67a");
}

class PolyHavenTest : public testing::Test {
 protected:
  PolyHavenTest() { Offer("content", "content"); }

  // `content` is what arrives, and `published` what the list describes.
  void Offer(const std::string& content, const std::string& published) {
    file_ = {
        {"url", kFile}, {"size", published.size()}, {"md5", Md5(published)}};
    web_[kFile] = content;
    Publish();
  }
  void Publish() {
    web_[kList] = Json{{"hdri", {{"2k", {{"hdr", file_}}}}}}.dump();
  }
  StatusOr<DownloadedEnvironment> Download(
      const std::string& name = "sky_1", const std::string& resolution = "2k") {
    return DownloadFromPolyHaven(
        [this](const std::string& url,
               size_t max_bytes) -> StatusOr<std::string> {
          requests_.push_back(url);
          const auto it = web_.find(url);
          if (it == web_.end()) return Status(StatusCode::kNotFound, "404");
          if (it->second.size() > max_bytes) {
            return Status(StatusCode::kResourceExhausted, "large");
          }
          return it->second;
        },
        name, resolution);
  }

  Json file_;
  std::map<std::string, std::string> web_;
  std::vector<std::string> requests_;
};

TEST_F(PolyHavenTest, Downloads) {
  const auto result = Download();
  ASSERT_EQ(result.status(), OkStatus());
  EXPECT_EQ(result->content, "content");
  EXPECT_THAT(result->notice, HasSubstr("https://polyhaven.com/a/sky_1\n"));
  EXPECT_THAT(result->notice, HasSubstr(kFile));
  EXPECT_THAT(result->notice, HasSubstr("CC0"));
  EXPECT_THAT(result->notice, HasSubstr("Powered by Poly Haven"));
  EXPECT_THAT(requests_, ElementsAre(kList, kFile));
}

TEST_F(PolyHavenTest, RefusesDamagedFiles) {
  Offer("c0ntent", "content");
  EXPECT_EQ(Download().status().code(), StatusCode::kDataLoss);
  Offer("conten", "content");
  EXPECT_EQ(Download().status().code(), StatusCode::kDataLoss);
  Offer("content and more", "content");
  EXPECT_EQ(Download().status().code(), StatusCode::kResourceExhausted);
}

TEST_F(PolyHavenTest, OnlyContactsPolyHaven) {
  for (const char* const url :
       {"https://example.com/a.hdr", "http://dl.polyhaven.org/a.hdr",
        "https://dl.polyhaven.org.example.com/a.hdr", "file:///etc/passwd"}) {
    requests_.clear();
    file_["url"] = url;
    Publish();
    EXPECT_EQ(Download().status().code(), StatusCode::kDataLoss) << url;
    EXPECT_THAT(requests_, ElementsAre(kList));
  }
  requests_.clear();
  for (const char* const name : {"", "a/b", "..", "a?b", "a b", "a\n"}) {
    EXPECT_EQ(Download(name).status().code(), StatusCode::kInvalidArgument);
  }
  EXPECT_TRUE(requests_.empty());
}

TEST_F(PolyHavenTest, ExplainsWhatIsMissing) {
  EXPECT_THAT(Download("none").status().message(), HasSubstr("\"none\""));
  EXPECT_THAT(Download("sky_1", "8k").status().message(), HasSubstr("8k"));
  // Such as a texture.
  web_[kList] = R"({ "Diffuse": {} })";
  EXPECT_THAT(Download().status().message(), HasSubstr("not an environment"));
}

TEST_F(PolyHavenTest, SurvivesOtherAnswers) {
  for (const char* const answer :
       {"", "<html>", "[]", "5", R"({"hdri":5})", R"({"hdri":{"2k":[]}})",
        R"({"hdri":{"2k":{"hdr":null}}})", R"({"hdri":{"2k":{"hdr":{}}}})",
        R"({"hdri":{"2k":{"hdr":{"url":5,"md5":5,"size":"a"}}}})"}) {
    web_[kList] = answer;
    EXPECT_FALSE(Download().ok()) << answer;
  }
  file_["size"] = -1;
  Publish();
  EXPECT_EQ(Download().status().code(), StatusCode::kDataLoss);
  file_["size"] = size_t{1} << 40;
  Publish();
  EXPECT_EQ(Download().status().code(), StatusCode::kResourceExhausted);
}

TEST(StatusFromHttpHeadersTest, UsesTheLastAnswer) {
  const auto code = [](std::string_view headers) {
    return StatusFromHttpHeaders(headers).code();
  };
  EXPECT_EQ(code("HTTP/2 200 \r\nserver: x\r\n\r\n"), StatusCode::kOk);
  EXPECT_EQ(code("HTTP/1.1 200 OK\r\n\r\nHTTP/1.1 404 Not Found\r\n\r\n"),
            StatusCode::kNotFound);
  EXPECT_EQ(code("HTTP/1.1 503 Busy\r\n\r\n"), StatusCode::kUnavailable);
  EXPECT_EQ(code("HTTP/2 301\r\nlocation: HTTP/2 200\r\n"),
            StatusCode::kUnavailable);
  EXPECT_EQ(code(""), StatusCode::kUnavailable);
  EXPECT_EQ(code("HTTP/2"), StatusCode::kUnavailable);
}

// Nothing here may use the network.
TEST(HttpsGetTest, RefusesOtherAddresses) {
  for (const char* const url : {"http://localhost/", "file:///etc/passwd", "",
                                "https://a b", "https://a\nb", "-o"}) {
    EXPECT_EQ(HttpsGet(url, 100).status().code(), StatusCode::kInvalidArgument)
        << url;
  }
}

}  // namespace
}  // namespace moengine
