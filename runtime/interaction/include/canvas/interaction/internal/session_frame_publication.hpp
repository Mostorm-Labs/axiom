#pragma once
#include "canvas/semantic/canonical_commit_record.hpp"
#include "canvas/semantic/operation.hpp"
#include <cstdint>
#include <span>

namespace canvas::sdk { class Session; }
namespace canvas::runtime { class RuntimeCompositionCore; class RuntimePlatformAccess; }
namespace canvas::interaction { class CanvasEditingRuntime; }

namespace canvas::interaction::internal {
// Only the private Session adapter can create this capability. Its callbacks
// are not the consumer-provided LocalOperationSink and cannot escape Session.
class SessionFramePublication final {
  friend class canvas::sdk::Session;
  friend class canvas::runtime::RuntimePlatformAccess;
  friend class canvas::runtime::RuntimeCompositionCore;
  friend class canvas::interaction::CanvasEditingRuntime;
  using Prepare = bool (*)(void*, const semantic::Operation&, std::span<const std::uint8_t>, semantic::ApplySource) noexcept;
  using Current = bool (*)(void*, const semantic::Operation&, std::span<const std::uint8_t>,
                           const semantic::CanonicalCommitRecord&) noexcept;
  using Abort = void (*)(void*) noexcept;
  using Consume = void (*)(void*, const semantic::CanonicalCommitRecord&) noexcept;
  SessionFramePublication(const void* owner, void* context, Prepare prepare, Current current,
      Abort abort, Consume consume) noexcept
      : owner_(owner), context_(context), prepare_(prepare), current_(current), abort_(abort), consume_(consume) {}
  SessionFramePublication(const SessionFramePublication&) = delete;
  SessionFramePublication& operator=(const SessionFramePublication&) = delete;
  const void* owner_;
  void* context_;
  Prepare prepare_;
  Current current_;
  Abort abort_;
  Consume consume_;
};
}
