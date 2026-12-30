#pragma once

#include <cstddef>
#include <memory>
#include <string>

#include "wick/service/wick_service.hpp"

namespace wick::api {

inline constexpr std::size_t kMaxRequestBytes = 8U << 20U;
inline constexpr std::size_t kMaxApiTopK = 1'000;
inline constexpr std::size_t kMaxApiBatchRecords = 256;

class HttpServer {
 public:
  explicit HttpServer(WickService& service);
  ~HttpServer();

  HttpServer(const HttpServer&) = delete;
  HttpServer& operator=(const HttpServer&) = delete;
  HttpServer(HttpServer&&) = delete;
  HttpServer& operator=(HttpServer&&) = delete;

  [[nodiscard]] bool listen(const std::string& host, int port);
  [[nodiscard]] bool bind_to_port(const std::string& host, int port);
  [[nodiscard]] int bind_to_any_port(const std::string& host);
  [[nodiscard]] bool listen_after_bind();
  [[nodiscard]] bool is_running() const;
  void stop();

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace wick::api
