#include "moengine/platform/local_socket.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <optional>
#include <system_error>
#include <utility>
#include <vector>

#include "moengine/core/check.h"

#ifdef _WIN32
// The order matters.
#include <winsock2.h>
//
#include <afunix.h>
#include <shlobj.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#endif

namespace moengine {
namespace {

constexpr int kMaxClients = 16;
constexpr size_t kChunk = size_t{64} << 10;
// How long one call of Poll waits for a client to go on.
constexpr std::chrono::milliseconds kPatience{20};

using Clock = std::chrono::steady_clock;

// ---- What differs between systems ------------------------------------------

#ifdef _WIN32

using Handle = SOCKET;
constexpr Handle kNoHandle = INVALID_SOCKET;

void CloseHandleOf(Handle handle) { closesocket(handle); }
int LastError() { return WSAGetLastError(); }
bool WouldBlock(int error) { return error == WSAEWOULDBLOCK; }
bool WasInterrupted(int error) { return error == WSAEINTR; }
bool IsNobodyThere(int error) { return error == WSAECONNREFUSED; }
int WaitFor(Handle handle, bool to_write, int milliseconds) {
  WSAPOLLFD entry = {.fd = handle,
                     .events = static_cast<SHORT>(to_write ? POLLOUT : POLLIN),
                     .revents = 0};
  return WSAPoll(&entry, 1, milliseconds);
}
bool SetNonBlocking(Handle handle) {
  u_long enabled = 1;
  return ioctlsocket(handle, FIONBIO, &enabled) == 0;
}
// Programs that this one starts must not keep the connection open.
void KeepFromPrograms(Handle handle) {
  SetHandleInformation(reinterpret_cast<HANDLE>(handle), HANDLE_FLAG_INHERIT,
                       0);
}
// The directory of the socket is what keeps others out.
bool IsSameUser(Handle /*handle*/) { return true; }
constexpr int kSendFlags = 0;

// Winsock counts how often it was started.
class Network {
 public:
  Network() {
    WSADATA data;
    is_ready_ = WSAStartup(MAKEWORD(2, 2), &data) == 0;
  }
  ~Network() {
    if (is_ready_) WSACleanup();
  }
  Network(const Network&) = delete;
  Network& operator=(const Network&) = delete;
  bool is_ready() const { return is_ready_; }

 private:
  bool is_ready_ = false;
};

// The file exists as long as this object, or as this program runs.
class NameLock {
 public:
  explicit NameLock(const std::filesystem::path& path)
      : file_(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                          FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE,
                          nullptr)) {}
  ~NameLock() {
    if (is_held()) CloseHandle(file_);
  }
  NameLock(const NameLock&) = delete;
  NameLock& operator=(const NameLock&) = delete;
  bool is_held() const { return file_ != INVALID_HANDLE_VALUE; }

 private:
  HANDLE file_;
};

void RemoveSocketFile(const std::filesystem::path& path) {
  DeleteFileW(path.c_str());
}
bool SocketFileExists(const std::filesystem::path& path) {
  return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

// Below AppData\Local, which other users cannot open.
StatusOr<std::filesystem::path> SocketDirectory() {
  PWSTR local = nullptr;
  const HRESULT result =
      SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local);
  std::filesystem::path directory;
  if (SUCCEEDED(result)) directory = std::filesystem::path(local) / "moengine";
  CoTaskMemFree(local);
  if (directory.empty()) {
    return Status(StatusCode::kUnavailable, "there is no AppData\\Local");
  }
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  if (error) return Status(StatusCode::kUnavailable, error.message());
  return directory;
}

#else

using Handle = int;
constexpr Handle kNoHandle = -1;

void CloseHandleOf(Handle handle) { close(handle); }
int LastError() { return errno; }
bool WouldBlock(int error) { return error == EAGAIN || error == EWOULDBLOCK; }
bool WasInterrupted(int error) { return error == EINTR; }
bool IsNobodyThere(int error) {
  return error == ECONNREFUSED || error == ENOENT;
}
int WaitFor(Handle handle, bool to_write, int milliseconds) {
  pollfd entry = {.fd = handle,
                  .events = static_cast<decltype(pollfd::events)>(
                      to_write ? POLLOUT : POLLIN),
                  .revents = 0};
  return poll(&entry, 1, milliseconds);
}
bool SetNonBlocking(Handle handle) {
  const int flags = fcntl(handle, F_GETFL);
  return flags >= 0 && fcntl(handle, F_SETFL, flags | O_NONBLOCK) == 0;
}
void KeepFromPrograms(Handle handle) { fcntl(handle, F_SETFD, FD_CLOEXEC); }

bool IsSameUser(Handle handle) {
#ifdef __linux__
  ucred peer = {};
  socklen_t size = sizeof(peer);
  return getsockopt(handle, SOL_SOCKET, SO_PEERCRED, &peer, &size) == 0 &&
         peer.uid == geteuid();
#else
  uid_t user = 0;
  gid_t group = 0;
  return getpeereid(handle, &user, &group) == 0 && user == geteuid();
#endif
}

// Writing to someone who is gone must not end this program.
#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

class Network {
 public:
  static bool is_ready() { return true; }
};

// The system gives it back when this program ends, however that happens.
class NameLock {
 public:
  explicit NameLock(const std::filesystem::path& path)
      : path_(path),
        file_(open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW,
                   S_IRUSR | S_IWUSR)) {
    if (file_ < 0) return;
    // Another program may have removed the file since it was opened. A lock of
    // that means nothing, because others would lock a new one.
    struct stat locked = {};
    struct stat current = {};
    if (flock(file_, LOCK_EX | LOCK_NB) != 0 || fstat(file_, &locked) != 0 ||
        lstat(path.c_str(), &current) != 0 || locked.st_ino != current.st_ino ||
        locked.st_dev != current.st_dev) {
      close(file_);
      file_ = -1;
    }
  }
  ~NameLock() {
    if (!is_held()) return;
    unlink(path_.c_str());
    close(file_);
  }
  NameLock(const NameLock&) = delete;
  NameLock& operator=(const NameLock&) = delete;
  bool is_held() const { return file_ >= 0; }

 private:
  const std::filesystem::path path_;
  int file_;
};

void RemoveSocketFile(const std::filesystem::path& path) {
  unlink(path.c_str());
}
bool SocketFileExists(const std::filesystem::path& path) {
  struct stat info = {};
  return lstat(path.c_str(), &info) == 0;
}

// Always the same one, whatever the environment says, because an agent may
// start its program with another environment than the user.
StatusOr<std::filesystem::path> SocketDirectory() {
  std::filesystem::path directory =
      "/tmp/moengine-" + std::to_string(geteuid());
  if (mkdir(directory.c_str(), S_IRWXU) != 0 && errno != EEXIST) {
    return Status(
        StatusCode::kUnavailable,
        directory.string() + ": " + std::generic_category().message(errno));
  }
  // Everyone can create something in /tmp, so it may be a trap.
  struct stat info = {};
  if (lstat(directory.c_str(), &info) != 0 || !S_ISDIR(info.st_mode) ||
      info.st_uid != geteuid() || (info.st_mode & (S_IRWXG | S_IRWXO)) != 0) {
    return Status(
        StatusCode::kPermissionDenied,
        directory.string() + " must be a directory that only you can open");
  }
  return directory;
}

#endif

// ---- The same everywhere ---------------------------------------------------

Status SystemError(const std::string& action, int error) {
  return Status(StatusCode::kUnavailable,
                action + ": " + std::system_category().message(error));
}

class Socket {
 public:
  Socket() = default;
  explicit Socket(Handle handle) : handle_(handle) {
    if (!is_open()) return;
    KeepFromPrograms(handle_);
#ifdef SO_NOSIGPIPE
    const int enabled = 1;
    setsockopt(handle_, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled));
#endif
  }
  ~Socket() { Close(); }
  Socket(Socket&& other) noexcept
      : handle_(std::exchange(other.handle_, kNoHandle)) {}
  Socket& operator=(Socket&& other) noexcept {
    if (this != &other) {
      Close();
      handle_ = std::exchange(other.handle_, kNoHandle);
    }
    return *this;
  }
  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;

  bool is_open() const { return handle_ != kNoHandle; }
  Handle handle() const { return handle_; }
  void Close() {
    if (is_open()) CloseHandleOf(std::exchange(handle_, kNoHandle));
  }

 private:
  Handle handle_ = kNoHandle;
};

// How many bytes were transferred. Nothing if it would have to wait.
// kUnavailable at the end or after an error.
StatusOr<std::optional<size_t>> Transferred(std::ptrdiff_t count) {
  if (count > 0) return std::optional<size_t>(static_cast<size_t>(count));
  const int error = LastError();
  if (count < 0 && (WouldBlock(error) || WasInterrupted(error))) {
    return std::optional<size_t>();
  }
  return Status(StatusCode::kUnavailable, "the connection was closed");
}

StatusOr<std::optional<size_t>> SendSome(const Socket& socket,
                                         std::string_view text) {
  const size_t size = std::min(text.size(), kChunk);
#ifdef _WIN32
  return Transferred(
      send(socket.handle(), text.data(), static_cast<int>(size), kSendFlags));
#else
  return Transferred(send(socket.handle(), text.data(), size, kSendFlags));
#endif
}

// Appends to `text`.
StatusOr<std::optional<size_t>> ReceiveSome(const Socket& socket,
                                            std::string& text) {
  std::array<char, kChunk> buffer;
#ifdef _WIN32
  const auto count =
      recv(socket.handle(), buffer.data(), static_cast<int>(buffer.size()), 0);
#else
  const auto count = recv(socket.handle(), buffer.data(), buffer.size(), 0);
#endif
  StatusOr<std::optional<size_t>> result = Transferred(count);
  if (result.ok() && *result) text.append(buffer.data(), **result);
  return result;
}

struct Address {
  sockaddr_un value = {};
  std::filesystem::path path;
};

StatusOr<Address> AddressOf(const std::string& name) {
  const bool is_valid = !name.empty() && name.size() <= 32 &&
                        std::ranges::all_of(name, [](char c) {
                          return (c >= 'a' && c <= 'z') ||
                                 (c >= '0' && c <= '9') || c == '-' || c == '_';
                        });
  if (!is_valid) {
    return Status(StatusCode::kInvalidArgument,
                  "\"" + name + "\" is not 1 to 32 of a-z, 0-9, - and _");
  }
  MO_ASSIGN_OR_RETURN(const std::filesystem::path directory, SocketDirectory());
  Address address;
  address.path = directory / (name + ".socket");
  const std::u8string text = address.path.u8string();
  if (text.size() >= sizeof(address.value.sun_path)) {
    return Status(StatusCode::kUnavailable,
                  address.path.string() + " is too long for a socket");
  }
  address.value.sun_family = AF_UNIX;
  std::memcpy(address.value.sun_path, text.data(), text.size());
  return address;
}

const sockaddr* AsGeneric(const Address& address) {
  return reinterpret_cast<const sockaddr*>(&address.value);
}

}  // namespace

// ---- LocalServer -----------------------------------------------------------

class LocalServer::Impl {
 public:
  explicit Impl(Options options) : options_(std::move(options)) {}
  ~Impl() {
    if (!socket_.is_open()) return;
    socket_.Close();
    RemoveSocketFile(address_.path);
  }
  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  Status Listen() {
    if (!network_.is_ready()) {
      return Status(StatusCode::kUnavailable, "sockets do not work");
    }
    MO_ASSIGN_OR_RETURN(address_, AddressOf(options_.name));
    std::filesystem::path lock = address_.path;
    lock_.emplace(lock.replace_extension(".lock"));
    if (!lock_->is_held()) {
      return Status(StatusCode::kAlreadyExists,
                    "another program listens as \"" + options_.name + "\"");
    }
    // Left by a program that crashed, because nobody else has the lock.
    RemoveSocketFile(address_.path);
    Socket socket(::socket(AF_UNIX, SOCK_STREAM, 0));
    if (!socket.is_open()) return SystemError("socket", LastError());
    if (bind(socket.handle(), AsGeneric(address_), sizeof(address_.value)) !=
        0) {
      return SystemError(address_.path.string(), LastError());
    }
    socket_ = std::move(socket);  // From now on, there is a file to remove.
    if (listen(socket_.handle(), kMaxClients) != 0 ||
        !SetNonBlocking(socket_.handle())) {
      return SystemError("listen", LastError());
    }
    return OkStatus();
  }

  void Poll() {
    Accept();
    std::erase_if(clients_, [this](Client& client) {
      const Status status = Serve(client);
      return !status.ok();
    });
  }

  int client_count() const { return static_cast<int>(clients_.size()); }
  bool IsReachable() const { return SocketFileExists(address_.path); }

 private:
  struct Client {
    Socket socket;
    Answer answer;
    std::string input;
    size_t searched = 0;  // There is no end of a line in this part of `input`.
    std::string output;
    size_t sent = 0;
  };

  void Accept() {
    while (true) {
      Socket socket(accept(socket_.handle(), nullptr, nullptr));
      if (!socket.is_open()) return;
      // Closing it at once is better than an answer that never comes.
      if (client_count() >= kMaxClients || !IsSameUser(socket.handle()) ||
          !SetNonBlocking(socket.handle())) {
        continue;
      }
      clients_.push_back({.socket = std::move(socket),
                          .answer = options_.new_client(),
                          .input = {},
                          .output = {}});
    }
  }

  // Fails if the client is gone or does something wrong.
  Status Serve(Client& client) {
    const Clock::time_point deadline = Clock::now() + kPatience;
    while (true) {
      MO_ASSIGN_OR_RETURN(const bool is_sent, Send(client, deadline));
      if (!is_sent) return OkStatus();
      const size_t end = client.input.find('\n', client.searched);
      if (end != std::string::npos) {
        const std::string message = client.input.substr(0, end);
        client.input.erase(0, end + 1);
        client.searched = 0;
        client.output = client.answer(message);
        MO_CHECK(client.output.find('\n') == std::string::npos,
                 "an answer is one line");
        client.output += '\n';
        client.sent = 0;
        continue;
      }
      client.searched = client.input.size();
      if (client.input.size() > options_.max_message_bytes) {
        return Status(StatusCode::kResourceExhausted, "too long");
      }
      MO_ASSIGN_OR_RETURN(const std::optional<size_t> count,
                          ReceiveSome(client.socket, client.input));
      if (count) continue;
      // The rest of a message is on its way, but nobody waits for a new one.
      if (client.input.empty() ||
          !Wait(client.socket, /*to_write=*/false, deadline)) {
        return OkStatus();
      }
    }
  }

  // Whether everything was sent.
  static StatusOr<bool> Send(Client& client, Clock::time_point deadline) {
    while (client.sent < client.output.size()) {
      MO_ASSIGN_OR_RETURN(
          const std::optional<size_t> count,
          SendSome(client.socket,
                   std::string_view(client.output).substr(client.sent)));
      if (count) {
        client.sent += *count;
      } else if (!Wait(client.socket, /*to_write=*/true, deadline)) {
        return false;
      }
    }
    client.output.clear();
    client.sent = 0;
    return true;
  }

  static bool Wait(const Socket& socket, bool to_write,
                   Clock::time_point deadline) {
    const auto left =
        std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
    return left.count() > 0 && WaitFor(socket.handle(), to_write,
                                       static_cast<int>(left.count())) > 0;
  }

  const Options options_;
  Network network_;
  Address address_;
  std::optional<NameLock> lock_;
  Socket socket_;
  std::vector<Client> clients_;
};

StatusOr<std::unique_ptr<LocalServer>> LocalServer::Listen(Options options) {
  MO_CHECK(options.new_client, "new_client is missing");
  auto impl = std::make_unique<Impl>(std::move(options));
  MO_RETURN_IF_ERROR(impl->Listen());
  return std::unique_ptr<LocalServer>(new LocalServer(std::move(impl)));
}

LocalServer::LocalServer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
LocalServer::~LocalServer() = default;
void LocalServer::Poll() { impl_->Poll(); }
int LocalServer::client_count() const { return impl_->client_count(); }
bool LocalServer::IsReachable() const { return impl_->IsReachable(); }

// ---- LocalClient -----------------------------------------------------------

class LocalClient::Impl {
 public:
  Status Connect(const std::string& name) {
    if (!network_.is_ready()) {
      return Status(StatusCode::kUnavailable, "sockets do not work");
    }
    MO_ASSIGN_OR_RETURN(const Address address, AddressOf(name));
    socket_ = Socket(::socket(AF_UNIX, SOCK_STREAM, 0));
    if (!socket_.is_open()) return SystemError("socket", LastError());
    if (connect(socket_.handle(), AsGeneric(address), sizeof(address.value)) !=
        0) {
      const int error = LastError();
      return IsNobodyThere(error) ? Status(StatusCode::kUnavailable,
                                           "nobody listens as \"" + name + "\"")
                                  : SystemError(address.path.string(), error);
    }
    if (!IsSameUser(socket_.handle())) {
      return Status(StatusCode::kPermissionDenied,
                    "the program that listens belongs to someone else");
    }
    return OkStatus();
  }

  StatusOr<std::string> Ask(std::string_view message) {
    MO_CHECK(message.find('\n') == std::string_view::npos,
             "a message is one line");
    MO_RETURN_IF_ERROR(Send(message));
    MO_RETURN_IF_ERROR(Send("\n"));
    std::string answer;
    size_t searched = 0;
    while (true) {
      const size_t end = answer.find('\n', searched);
      if (end != std::string::npos) {
        // Nothing can come after it, because nothing else was asked.
        answer.resize(end);
        return answer;
      }
      searched = answer.size();
      MO_RETURN_IF_ERROR(ReceiveSome(socket_, answer).status());
    }
  }

 private:
  Status Send(std::string_view text) {
    while (!text.empty()) {
      MO_ASSIGN_OR_RETURN(const std::optional<size_t> count,
                          SendSome(socket_, text));
      if (count) text.remove_prefix(*count);
    }
    return OkStatus();
  }

  Network network_;
  Socket socket_;
};

StatusOr<std::unique_ptr<LocalClient>> LocalClient::Connect(
    const std::string& name) {
  auto impl = std::make_unique<Impl>();
  MO_RETURN_IF_ERROR(impl->Connect(name));
  return std::unique_ptr<LocalClient>(new LocalClient(std::move(impl)));
}

LocalClient::LocalClient(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
LocalClient::~LocalClient() = default;
StatusOr<std::string> LocalClient::Ask(std::string_view message) {
  return impl_->Ask(message);
}

}  // namespace moengine
