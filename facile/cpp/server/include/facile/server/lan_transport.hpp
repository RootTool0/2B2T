#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace facile::server {

// Minecraft protocol 777 LAN endpoint. It currently implements the handshake
// and server-list status exchange; play-state packets are handled separately.
class LanTransport {
public:
  LanTransport();
  ~LanTransport();
  LanTransport(const LanTransport&) = delete;
  LanTransport& operator=(const LanTransport&) = delete;

  [[nodiscard]] bool start(std::uint16_t port, std::string& error);
  void stop();
  [[nodiscard]] bool running() const;
  [[nodiscard]] std::uint16_t port() const;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace facile::server
