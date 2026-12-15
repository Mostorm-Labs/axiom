#pragma once

#include "canvas/foundation/object_id.hpp"
#include "canvas/runtime/multi_selection.hpp"
#include "canvas/semantic/property_value.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <unordered_set>
#include <utility>
#include <vector>

namespace canvas::semantic { struct ObjectRecord; }

namespace canvas::runtime {
class RuntimeCompositionCore;

// Internal, borrowed capability. Composition outlives this port and its host
// consumers must detach before closing or destroying the composition.
class MultiSelectionPort final {
 public:
  explicit MultiSelectionPort(RuntimeCompositionCore& owner) noexcept : owner_(owner) {}
  [[nodiscard]] bool setPermissionMode(MultiSelectionPermissionMode mode) noexcept;
  // The owner replaces the local write restrictions as one snapshot. These
  // can only narrow an explicitly authorized context, never grant access.
  using ReadOnlyObjects = std::unordered_set<foundation::ObjectId, foundation::ObjectIdHash>;
  [[nodiscard]] bool setReadOnlyObjects(ReadOnlyObjects objects) noexcept;
  // Readers resolve an existing semantic field synchronously, without retaining
  // the record or re-entering the owner. An unbound field remains applicable.
  using PropertyReader = std::optional<semantic::PropertyValue> (*)(const semantic::ObjectRecord&, std::uint32_t);
  static std::optional<semantic::PropertyValue> readCanonicalProperty(
      const semantic::ObjectRecord&, std::uint32_t);
  [[nodiscard]] bool bindPropertyReader(std::uint32_t field, PropertyReader reader) noexcept;
  [[nodiscard]] MultiSelectionProjection read() const noexcept;
  [[nodiscard]] std::optional<std::vector<MultiSelectionRootPropertyValue>> readPropertyValues(
      std::uint32_t, const MultiSelectionStamp&, const std::vector<foundation::ObjectId>&) const noexcept;
  [[nodiscard]] MultiSelectionSubmitReceipt submitProperty(
      std::uint32_t field, const semantic::PropertyValue& value,
      const MultiSelectionStamp& stamp, const std::vector<foundation::ObjectId>& eligible,
      std::uint64_t client, std::uint64_t request) noexcept;
  [[nodiscard]] MultiSelectionSubmitReceipt submitStrokeWidth(
      double width, const MultiSelectionStamp& stamp,
      const std::vector<foundation::ObjectId>& eligible,
      std::uint64_t client, std::uint64_t request) noexcept;
  [[nodiscard]] std::optional<MultiSelectionOutcome> receipt(
      std::uint64_t client, std::uint64_t request) const noexcept;
 private:
  [[nodiscard]] bool canConfigure() const noexcept;
  [[nodiscard]] bool advancePermissionRevision() noexcept;
  [[nodiscard]] MultiSelectionProjection readProjection() const;
  [[nodiscard]] std::optional<semantic::PropertyValue> readProperty(
      const semantic::ObjectRecord&, std::uint32_t) const noexcept;
  [[nodiscard]] MultiSelectionSubmitReceipt submitPropertyImpl(
      std::uint32_t field, const semantic::PropertyValue& value, std::optional<double> strokeWidth,
      const MultiSelectionStamp& stamp, const std::vector<foundation::ObjectId>& eligible,
      std::uint64_t client, std::uint64_t request) noexcept;
  RuntimeCompositionCore& owner_;
  struct FieldBinding {
    std::uint32_t field;
    PropertyReader reader = &readCanonicalProperty;
  };
  std::array<FieldBinding, 8> fields_{{{1U}, {2U}, {3U}, {4U}, {0x100U}, {0x101U}, {0x200U}, {0x201U}}};
  MultiSelectionPermissionMode permissionMode_ = MultiSelectionPermissionMode::kUnconfigured;
  std::uint64_t permissionRevision_ = 1;
  std::map<std::pair<std::uint64_t, std::uint64_t>, std::shared_ptr<MultiSelectionOutcome>> outcomes_;
  std::map<std::uint64_t, std::uint64_t> outcomeHighWater_;
};
}  // namespace canvas::runtime
