#include "facile/server/lan_transport.hpp"

#include "facile/protocol/packet_handshake.hpp"
#include "facile/protocol/protocol.hpp"

#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <span>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using facile_socket = SOCKET;
static constexpr facile_socket kInvalidSocket = INVALID_SOCKET;
static int socket_error() { return WSAGetLastError(); }
static void close_socket(facile_socket s) { closesocket(s); }
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
using facile_socket = int;
static constexpr facile_socket kInvalidSocket = -1;
static int socket_error() { return errno; }
static void close_socket(facile_socket s) { close(s); }
#endif

namespace facile::server {
namespace {

bool receive_exact(facile_socket socket, std::span<std::uint8_t> bytes) {
  std::size_t at = 0;
  while (at < bytes.size()) {
#ifdef _WIN32
    const int n = recv(socket, reinterpret_cast<char*>(bytes.data() + at),
                       static_cast<int>(bytes.size() - at), 0);
#else
    const auto n = recv(socket, bytes.data() + at, bytes.size() - at, 0);
#endif
    if (n <= 0) return false;
    at += static_cast<std::size_t>(n);
  }
  return true;
}

bool send_exact(facile_socket socket, std::span<const std::uint8_t> bytes) {
  std::size_t at = 0;
  while (at < bytes.size()) {
#ifdef _WIN32
    const int n = send(socket, reinterpret_cast<const char*>(bytes.data() + at),
                       static_cast<int>(bytes.size() - at), 0);
#else
    const auto n = send(socket, bytes.data() + at, bytes.size() - at, 0);
#endif
    if (n <= 0) return false;
    at += static_cast<std::size_t>(n);
  }
  return true;
}

bool read_varint(facile_socket socket, std::uint32_t& value) {
  value = 0;
  for (int i = 0; i < 5; ++i) {
    std::uint8_t byte = 0;
    if (!receive_exact(socket, std::span(&byte, 1))) return false;
    value |= static_cast<std::uint32_t>(byte & 0x7fU) << (7 * i);
    if ((byte & 0x80U) == 0) return true;
  }
  return false;
}

void append_varint(std::vector<std::uint8_t>& out, std::uint32_t value) {
  do {
    std::uint8_t byte = static_cast<std::uint8_t>(value & 0x7fU);
    value >>= 7;
    if (value != 0) byte |= 0x80U;
    out.push_back(byte);
  } while (value != 0);
}

bool read_packet(facile_socket socket, std::vector<std::uint8_t>& body) {
  std::uint32_t size = 0;
  if (!read_varint(socket, size) || size == 0 || size > 1'048'576U) return false;
  body.resize(size);
  return receive_exact(socket, body);
}

bool packet_id(std::span<const std::uint8_t> body, std::uint32_t& id, std::size_t& at) {
  id = 0;
  at = 0;
  for (int i = 0; i < 5 && at < body.size(); ++i) {
    const std::uint8_t byte = body[at++];
    id |= static_cast<std::uint32_t>(byte & 0x7fU) << (7 * i);
    if ((byte & 0x80U) == 0) return true;
  }
  return false;
}

bool send_frame(facile_socket socket, std::span<const std::uint8_t> body) {
  std::vector<std::uint8_t> frame;
  frame.reserve(body.size() + 5);
  append_varint(frame, static_cast<std::uint32_t>(body.size()));
  frame.insert(frame.end(), body.begin(), body.end());
  return send_exact(socket, frame);
}

void answer_status(facile_socket socket) {
  constexpr std::string_view status =
      R"({"version":{"name":"26.3","protocol":777},"players":{"max":8,"online":1},"description":{"text":"Facile LAN"}})";
  std::vector<std::uint8_t> body{0};
  append_varint(body, static_cast<std::uint32_t>(status.size()));
  body.insert(body.end(), status.begin(), status.end());
  std::uint32_t id = 0;
  std::size_t at = 0;
  if (!read_packet(socket, body) || !packet_id(body, id, at) || id != 0 || at != body.size()) return;
  body.clear();
  body.push_back(0);
  append_varint(body, static_cast<std::uint32_t>(status.size()));
  body.insert(body.end(), status.begin(), status.end());
  if (!send_frame(socket, body) || !read_packet(socket, body)) return;
  if (!packet_id(body, id, at) || id != 1 || body.size() - at != 8) return;
  std::vector<std::uint8_t> pong{1};
  pong.insert(pong.end(), body.begin() + static_cast<std::ptrdiff_t>(at), body.end());
  (void)send_frame(socket, pong);
}

void reject_play(facile_socket socket) {
  constexpr std::string_view reason =
      R"({"text":"This Facile build does not support multiplayer gameplay yet."})";
  std::vector<std::uint8_t> body{0}; // Login Clientbound Disconnect packet id.
  append_varint(body, static_cast<std::uint32_t>(reason.size()));
  body.insert(body.end(), reason.begin(), reason.end());
  (void)send_frame(socket, body);
}

void serve_peer(facile_socket socket) {
  std::vector<std::uint8_t> body;
  if (!read_packet(socket, body)) return;
  std::uint32_t id = 0;
  std::size_t at = 0;
  if (!packet_id(body, id, at) || id != facile::protocol::SERVERBOUND_INTENTION_ID) return;
  const auto hello = facile::protocol::decode_intention(
      static_cast<std::int32_t>(id), std::span<const std::uint8_t>(body).subspan(at),
      facile::protocol::VANILLA_HOST_LIMIT);
  if (!hello.ok) return;
  if (hello.value.intent == facile::protocol::STATUS) answer_status(socket);
  else if (hello.value.intent == facile::protocol::LOGIN) reject_play(socket);
}

} // namespace

struct LanTransport::Impl {
  mutable std::mutex mutex;
  facile_socket listener = kInvalidSocket;
  std::thread worker;
  std::atomic<bool> active{false};
  std::uint16_t bound_port = 0;
#ifdef _WIN32
  bool winsock_started = false;
#endif

  void run() {
    while (active.load(std::memory_order_acquire)) {
      sockaddr_in peer{};
#ifdef _WIN32
      int peer_size = sizeof(peer);
#else
      socklen_t peer_size = sizeof(peer);
#endif
      const facile_socket client = accept(listener, reinterpret_cast<sockaddr*>(&peer), &peer_size);
      if (client == kInvalidSocket) {
        if (active.load(std::memory_order_acquire)) continue;
        break;
      }
#ifdef _WIN32
      DWORD timeout = 1500;
      setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
#else
      timeval timeout{1, 500000};
      setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
#endif
      serve_peer(client);
      close_socket(client);
    }
  }
};

LanTransport::LanTransport() : impl_(std::make_unique<Impl>()) {}
LanTransport::~LanTransport() { stop(); }

bool LanTransport::start(std::uint16_t port, std::string& error) {
  std::lock_guard lock(impl_->mutex);
  if (impl_->active.load(std::memory_order_acquire)) {
    error = "LAN listener is already running";
    return false;
  }
#ifdef _WIN32
  WSADATA data{};
  const int startup = WSAStartup(MAKEWORD(2, 2), &data);
  if (startup != 0) {
    error = "WSAStartup failed: " + std::to_string(startup);
    return false;
  }
  impl_->winsock_started = true;
#endif
  const facile_socket listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (listener == kInvalidSocket) {
    error = "socket failed: " + std::to_string(socket_error());
#ifdef _WIN32
    WSACleanup();
    impl_->winsock_started = false;
#endif
    return false;
  }
  int reuse = 1;
  setsockopt(listener, SOL_SOCKET, SO_REUSEADDR,
#ifdef _WIN32
             reinterpret_cast<const char*>(&reuse), sizeof(reuse)
#else
             &reuse, sizeof(reuse)
#endif
  );
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_ANY);
  address.sin_port = htons(port);
  if (bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 ||
      listen(listener, 16) != 0) {
    error = "could not bind LAN port " + std::to_string(port) + ": " +
            std::to_string(socket_error());
    close_socket(listener);
#ifdef _WIN32
    WSACleanup();
    impl_->winsock_started = false;
#endif
    return false;
  }
#ifdef _WIN32
  int address_size = sizeof(address);
#else
  socklen_t address_size = sizeof(address);
#endif
  if (getsockname(listener, reinterpret_cast<sockaddr*>(&address), &address_size) != 0) {
    error = "could not read bound LAN port: " + std::to_string(socket_error());
    close_socket(listener);
#ifdef _WIN32
    WSACleanup();
    impl_->winsock_started = false;
#endif
    return false;
  }
  impl_->listener = listener;
  impl_->bound_port = ntohs(address.sin_port);
  impl_->active.store(true, std::memory_order_release);
  impl_->worker = std::thread([state = impl_.get()] { state->run(); });
  error.clear();
  return true;
}

void LanTransport::stop() {
  if (!impl_) return;
  std::lock_guard lock(impl_->mutex);
  if (!impl_->active.exchange(false, std::memory_order_acq_rel)) return;
  const facile_socket listener = impl_->listener;
  close_socket(listener);
  if (impl_->worker.joinable()) impl_->worker.join();
  impl_->listener = kInvalidSocket;
  impl_->bound_port = 0;
#ifdef _WIN32
  if (impl_->winsock_started) {
    WSACleanup();
    impl_->winsock_started = false;
  }
#endif
}

bool LanTransport::running() const {
  return impl_->active.load(std::memory_order_acquire);
}

std::uint16_t LanTransport::port() const {
  std::lock_guard lock(impl_->mutex);
  return impl_->bound_port;
}

} // namespace facile::server
