#pragma once

#include <string>
#include <string_view>

namespace rune {

enum class ErrorCode {
  kInvalidArgument,
  kDimensionMismatch,
  kNonFiniteVector,
  kZeroNormVector,
  kDuplicateId,
  kRecordNotFound,
  kCollectionAlreadyExists,
  kCollectionNotFound,
  kInvalidTopK,
  kStorageError,
  kCorruptionDetected,
  kInvalidMetadata,
  kInvalidFilter,
  kInternalError,
};

[[nodiscard]] constexpr std::string_view to_string(ErrorCode code) noexcept {
  switch (code) {
    case ErrorCode::kInvalidArgument:
      return "INVALID_ARGUMENT";
    case ErrorCode::kDimensionMismatch:
      return "DIMENSION_MISMATCH";
    case ErrorCode::kNonFiniteVector:
      return "NON_FINITE_VECTOR";
    case ErrorCode::kZeroNormVector:
      return "ZERO_NORM_VECTOR";
    case ErrorCode::kDuplicateId:
      return "DUPLICATE_ID";
    case ErrorCode::kRecordNotFound:
      return "RECORD_NOT_FOUND";
    case ErrorCode::kCollectionAlreadyExists:
      return "COLLECTION_ALREADY_EXISTS";
    case ErrorCode::kCollectionNotFound:
      return "COLLECTION_NOT_FOUND";
    case ErrorCode::kInvalidTopK:
      return "INVALID_TOP_K";
    case ErrorCode::kStorageError:
      return "STORAGE_ERROR";
    case ErrorCode::kCorruptionDetected:
      return "CORRUPTION_DETECTED";
    case ErrorCode::kInvalidMetadata:
      return "INVALID_METADATA";
    case ErrorCode::kInvalidFilter:
      return "INVALID_FILTER";
    case ErrorCode::kInternalError:
      return "INTERNAL_ERROR";
  }

  return "UNKNOWN";
}

struct Error {
  ErrorCode code;
  std::string message;

  friend bool operator==(const Error&, const Error&) = default;
};

}  // namespace rune
