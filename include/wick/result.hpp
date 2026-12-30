#pragma once

#include <optional>
#include <utility>
#include <variant>

#include "wick/error.hpp"

namespace wick {

template <typename T>
class [[nodiscard]] Result {
 public:
  [[nodiscard]] static Result success(T value) { return Result(std::move(value)); }

  [[nodiscard]] static Result failure(Error error) { return Result(std::move(error)); }

  [[nodiscard]] bool has_value() const noexcept { return std::holds_alternative<T>(storage_); }

  explicit operator bool() const noexcept { return has_value(); }

  [[nodiscard]] T& value() & { return std::get<T>(storage_); }

  [[nodiscard]] const T& value() const& { return std::get<T>(storage_); }

  [[nodiscard]] T&& value() && { return std::get<T>(std::move(storage_)); }

  [[nodiscard]] Error& error() & { return std::get<Error>(storage_); }

  [[nodiscard]] const Error& error() const& { return std::get<Error>(storage_); }

 private:
  explicit Result(T value) : storage_(std::move(value)) {}

  explicit Result(Error error) : storage_(std::move(error)) {}

  std::variant<T, Error> storage_;
};

template <>
class [[nodiscard]] Result<void> {
 public:
  [[nodiscard]] static Result success() { return Result(std::nullopt); }

  [[nodiscard]] static Result failure(Error error) { return Result(std::move(error)); }

  [[nodiscard]] bool has_value() const noexcept { return !error_.has_value(); }

  explicit operator bool() const noexcept { return has_value(); }

  [[nodiscard]] Error& error() & { return error_.value(); }

  [[nodiscard]] const Error& error() const& { return error_.value(); }

 private:
  explicit Result(std::optional<Error> error) : error_(std::move(error)) {}

  explicit Result(Error error) : error_(std::move(error)) {}

  std::optional<Error> error_;
};

using Status = Result<void>;

}  // namespace wick
