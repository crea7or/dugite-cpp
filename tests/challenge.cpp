#ifdef _WIN32
#include <winsock2.h>
#else
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include "helpers.hpp"
#include <chrono>
#include <array>

namespace tests {
namespace {
#ifdef _WIN32
struct Network {
  Network(const Network&) = delete;
  Network& operator=(const Network&) = delete;
  Network(Network&&) = delete;
  Network& operator=(Network&&) = delete;
  WSADATA data{};
  Network() { CHECK(WSAStartup(MAKEWORD(2, 2), &data) == 0); }
  ~Network() { WSACleanup(); }
};
using Handle = SOCKET;
constexpr auto invalid = INVALID_SOCKET;
#else
using Handle = int;
constexpr auto invalid = -1;
#endif

struct Socket {
  Handle fd;
  explicit Socket(Handle handle) : fd(handle) { CHECK(fd != invalid); }
  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;
  Socket(Socket&&) = delete;
  Socket& operator=(Socket&&) = delete;
  ~Socket() {
#ifdef _WIN32
    closesocket(fd);
#else
    close(fd);
#endif
  }
  bool readable(int micros) const {
    fd_set set;
    FD_ZERO(&set);
#ifndef _WIN32
    CHECK(fd < FD_SETSIZE);
#endif
    FD_SET(fd, &set);
    timeval timeout{0, micros};
    auto ready = select(static_cast<int>(fd + 1), &set, nullptr, nullptr, &timeout);
    CHECK(ready >= 0);
    return ready > 0;
  }
};

void reject_request(Handle server) {
  Socket client(accept(server, nullptr, nullptr));
  std::string headers;
  while (headers.find("\r\n\r\n") == std::string::npos) {
    CHECK(headers.size() < 65536 && client.readable(900000));
    constexpr std::size_t chunk_size = 4096;
    std::array<char, chunk_size> bytes{};
    int count = static_cast<int>(recv(client.fd, bytes.data(), static_cast<int>(bytes.size()), 0));
    CHECK(count > 0);
    headers.append(bytes.data(), static_cast<std::size_t>(count));
  }
  std::string_view response =
      "HTTP/1.1 401 Unauthorized\r\nWWW-Authenticate: Basic realm=\"foo\"\r\n"
      "Content-Type: text/plain\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
  while (!response.empty()) {
    auto n = send(client.fd, response.data(), static_cast<int>(response.size()), 0);
    CHECK(n > 0);
    response.remove_prefix(n);
  }
}
}  // namespace

std::string challenge_clone(Fixture& t) {
  using namespace std::chrono_literals;
#ifdef _WIN32
  Network network;
  int size = sizeof(sockaddr_in);
#else
  socklen_t size = sizeof(sockaddr_in);
#endif
  Socket server(socket(AF_INET, SOCK_STREAM, 0));
  sockaddr_in local{};
  local.sin_family = AF_INET;
  local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  auto addr = static_cast<sockaddr*>(static_cast<void*>(&local));
  CHECK(bind(server.fd, addr, size) == 0);
  CHECK(getsockname(server.fd, addr, &size) == 0);
  CHECK(listen(server.fd, 4) == 0);
  Options opts;
  opts.env = t.env;
  opts.env["GIT_CONFIG_PARAMETERS"] = "'credential.helper='";
  opts.env["NO_PROXY"] = "127.0.0.1";
  opts.env["no_proxy"] = "127.0.0.1";
  auto url = "http://foo:bar@127.0.0.1:" + std::to_string(ntohs(local.sin_port)) + "/";
  auto pending = exec({"clone", "--", url, "."}, t.root, opts);
  constexpr int poll_us = 50000;
  int requests = 0;
  while (pending.wait_for(0ms) != std::future_status::ready) {
    if (server.readable(poll_us)) {
      reject_request(server.fd);
      ++requests;
    }
  }
  auto result = pending.get();
  CHECK(requests > 0);
  CHECK(result.exit_code == 128);
  return result.err;
}
}  // namespace tests
