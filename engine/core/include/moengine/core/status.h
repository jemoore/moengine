// Status and StatusOr<T>: how engine code reports recoverable errors.

#ifndef MOENGINE_CORE_STATUS_H_
#define MOENGINE_CORE_STATUS_H_

#include <concepts>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "moengine/core/check.h"

namespace moengine {

enum class StatusCode {
  kOk,
  kInvalidArgument,     // The caller passed something malformed.
  kNotFound,            // The requested item does not exist.
  kAlreadyExists,       // The item to create already exists.
  kPermissionDenied,    // Not allowed, e.g. a path outside the project.
  kFailedPrecondition,  // Valid request, but not in the current state.
  kResourceExhausted,   // A size, memory or disk limit was reached.
  kDataLoss,            // Data is corrupt.
  kUnimplemented,       // Valid but unsupported.
  kUnavailable,         // A device or service is missing; may work later.
  kInternal,            // A bug, or an unexpected third-party failure.
};

// Stable lower-case name, e.g. "not_found". Used in logs and agent replies.
std::string_view StatusCodeName(StatusCode code);

// The outcome of an operation: OK, or an error code with a message.
class [[nodiscard]] Status {
 public:
  Status() = default;
  // `code` must not be kOk; use the default constructor for success.
  Status(StatusCode code, std::string message)
      : code_(code), message_(std::move(message)) {
    MO_CHECK(code != StatusCode::kOk, "an error Status needs an error code");
  }

  bool ok() const { return code_ == StatusCode::kOk; }
  StatusCode code() const { return code_; }
  const std::string& message() const { return message_; }

  // "ok" or "<code>: <message>".
  std::string ToString() const;

  // Returns this error with "<context>: " before its message. OK is unchanged.
  Status WithContext(std::string_view context) const;

  friend bool operator==(const Status&, const Status&) = default;

 private:
  StatusCode code_ = StatusCode::kOk;
  std::string message_;
};

std::ostream& operator<<(std::ostream& stream, const Status& status);

inline Status OkStatus() { return Status(); }

// Holds either a T or the error that prevented producing one.
template <typename T>
class [[nodiscard]] StatusOr {
 public:
  static_assert(!std::is_reference_v<T>);
  static_assert(!std::same_as<std::remove_cv_t<T>, Status>);

  // Implicit so that functions can simply `return value;` or `return error;`.
  template <typename U = T>
    requires(std::constructible_from<T, U&&> &&
             !std::same_as<std::remove_cvref_t<U>, StatusOr> &&
             !std::same_as<std::remove_cvref_t<U>, Status>)
  StatusOr(U&& value)  // NOLINT(google-explicit-constructor)
      : value_(std::in_place, std::forward<U>(value)) {}
  StatusOr(Status status)  // NOLINT(google-explicit-constructor)
      : status_(std::move(status)) {
    MO_CHECK(!status_.ok(), "StatusOr needs a value or an error");
  }

  bool ok() const { return status_.ok(); }
  const Status& status() const { return status_; }

  // Accessing the value of an error is a programmer error.
  // NOLINTBEGIN(bugprone-unchecked-optional-access): CheckHasValue checks.
  const T& value() const& {
    CheckHasValue();
    return *value_;
  }
  T& value() & {
    CheckHasValue();
    return *value_;
  }
  T&& value() && {
    CheckHasValue();
    return *std::move(value_);
  }
  // NOLINTEND(bugprone-unchecked-optional-access)

  const T& operator*() const& { return value(); }
  T& operator*() & { return value(); }
  T&& operator*() && { return std::move(*this).value(); }
  const T* operator->() const { return &value(); }
  T* operator->() { return &value(); }

 private:
  void CheckHasValue() const { MO_CHECK(status_.ok(), status_.ToString()); }

  Status status_;
  std::optional<T> value_;
};

}  // namespace moengine

#define MO_STATUS_CONCAT_INNER(a, b) a##b
#define MO_STATUS_CONCAT(a, b) MO_STATUS_CONCAT_INNER(a, b)

// Returns from the calling function if `expression`, a Status, is an error.
#define MO_RETURN_IF_ERROR(expression)                                  \
  do {                                                                  \
    if (::moengine::Status mo_status = (expression); !mo_status.ok()) { \
      return mo_status;                                                 \
    }                                                                   \
  } while (false)

// NOLINTBEGIN(bugprone-macro-parentheses): `target` may be a declaration.
// Evaluates a StatusOr. Returns its error, or assigns its value to `target`:
//   MO_ASSIGN_OR_RETURN(const std::string text, ReadText(path));
#define MO_ASSIGN_OR_RETURN(target, expression)                                \
  MO_ASSIGN_OR_RETURN_INNER(MO_STATUS_CONCAT(mo_status_or_, __LINE__), target, \
                            expression)
#define MO_ASSIGN_OR_RETURN_INNER(temporary, target, expression) \
  auto temporary = (expression);                                 \
  if (!temporary.ok()) return temporary.status();                \
  target = *std::move(temporary)
// NOLINTEND(bugprone-macro-parentheses)

#endif  // MOENGINE_CORE_STATUS_H_
