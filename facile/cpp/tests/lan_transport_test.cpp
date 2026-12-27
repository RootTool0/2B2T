#include "facile/protocol/packet_handshake.hpp"
#include "facile/protocol/protocol.hpp"
#include "facile/server/lan_transport.hpp"

#include <cstdint>
#include <iostream>
#include <span>
#include <string>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
using test_socket = SOCKET;
static constexpr test_socket invalid_socket = INVALID_SOCKET;
static void close_test_socket(test_socket s) { closesocket(s); }
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
using test_socket = int;
static constexpr test_socket invalid_socket = -1;
static void close_test_socket(test_socket s) { close(s); }
#endif

namespace {

void varint(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
  do {
    auto byte = static_cast<std::uint8_t>(value & 0x7fU);
    value >>= 7;
    if (value) byte |= 0x80U;
    bytes.push_back(byte);
  } while (value);
}

bool send_bytes(test_socket socket, std::span<const std::uint8_t> bytes) {
  std::size_t sent = 0;
  while (sent < bytes.size()) {
#ifdef _WIN32
    const int n = send(socket, reinterpret_cast<const char*>(bytes.data() + sent),
                       static_cast<int>(bytes.size() - sent), 0);
#else
    const auto n = send(socket, bytes.data() + sent, bytes.size() - sent, 0);
#endif
    if (n <= 0) return false;
    sent += static_cast<std::size_t>(n);
  }
  return true;
}

bool receive_bytes(test_socket socket, std::span<std::uint8_t> bytes) {
  std::size_t received = 0;
  while (received < bytes.size()) {
#ifdef _WIN32
    const int n = recv(socket, reinterpret_cast<char*>(bytes.data() + received),
                       static_cast<int>(bytes.size() - received), 0);
#else
    const auto n = recv(socket, bytes.data() + received, bytes.size() - received, 0);
#endif
    if (n <= 0) return false;
    received += static_cast<std::size_t>(n);
  }
  return true;
}

bool receive_varint(test_socket socket, std::uint32_t& value) {
  value = 0;
  for (int i = 0; i < 5; ++i) {
    std::uint8_t byte = 0;
    if (!receive_bytes(socket, std::span(&byte, 1))) return false;
    value |= static_cast<std::uint32_t>(byte & 0x7fU) << (7 * i);
    if (!(byte & 0x80U)) return true;
  }
  return false;
}

bool send_frame(test_socket socket, std::vector<std::uint8_t> body) {
  std::vector<std::uint8_t> frame;
  varint(frame, static_cast<std::uint32_t>(body.size()));
  frame.insert(frame.end(), body.begin(), body.end());
  return send_bytes(socket, frame);
}

bool receive_frame(test_socket socket, std::vector<std::uint8_t>& body) {
  std::uint32_t size = 0;
  if (!receive_varint(socket, size) || size == 0 || size > 65536) return false;
  body.resize(size);
  return receive_bytes(socket, body);
}

test_socket connect_local(std::uint16_t port) {
  const test_socket socket_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (socket_fd == invalid_socket) return invalid_socket;
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = htons(port);
  if (connect(socket_fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
    close_test_socket(socket_fd);
    return invalid_socket;
  }
  return socket_fd;
}

} // namespace

int main() {
#ifdef _WIN32
  WSADATA winsock{};
  if (WSAStartup(MAKEWORD(2, 2), &winsock) != 0) return 1;
#endif
  facile::server::LanTransport lan;
  std::string error;
  if (!lan.start(0, error) || lan.port() == 0) {
    std::cerr << "could not start LAN listener: " << error << '\n';
    return 2;
  }
  const auto client = connect_local(lan.port());
  if (client == invalid_socket) {
    std::cerr << "could not connect to local LAN listener\n";
    return 3;
  }
  auto intention = facile::protocol::Serverbound::intention(
      {facile::protocol::kProtocolVersion, "localhost", lan.port(), facile::protocol::STATUS}).encode();
  if (!send_frame(client, std::move(intention)) || !send_frame(client, {0})) {
    std::cerr << "could not send Minecraft status handshake\n";
    return 4;
  }
  std::vector<std::uint8_t> body;
  if (!receive_frame(client, body) || body.empty() || body[0] != 0 ||
      std::string(body.begin(), body.end()).find("\"protocol\":777") == std::string::npos) {
    std::cerr << "invalid Minecraft status response\n";
    return 5;
  }
  std::vector<std::uint8_t> ping{1};
  constexpr std::uint8_t nonce[]{0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf0};
  ping.insert(ping.end(), std::begin(nonce), std::end(nonce));
  if (!send_frame(client, std::move(ping)) || !receive_frame(client, body) || body.size() != 9 ||
      body[0] != 1 || !std::equal(std::begin(nonce), std::end(nonce), body.begin() + 1)) {
    std::cerr << "Minecraft ping was not echoed (bytes=" << body.size() << ")\n";
    return 6;
  }
  close_test_socket(client);
  lan.stop();
#ifdef _WIN32
  WSACleanup();
#endif
  std::cout << "ok\n";
  return 0;
}
