#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "canvas/interaction/internal/cpu_pending_erase.hpp"
#include "canvas/interaction/touch_policy.hpp"
#include "canvas/input/pointer_key.hpp"
#include "canvas/foundation/object_id.hpp"
#include "canvas/foundation/board_color_mode.hpp"
#include "canvas/runtime/canvas_control_types.hpp"
#include "canvas/runtime/connector_sticky_input.hpp"

namespace canvas::input { struct PlatformPointerBatch; }
namespace canvas::semantic { struct Operation; }
namespace canvas::runtime {
class RuntimeComposition;
class RuntimeCompositionCore;
enum class DiagnosticCacheProfile { kLow, kMedium, kHigh, kHigher, kExtreme, kMaximum, kUltra, kUnlimited };
struct DiagnosticCacheLimits final {
  std::optional<std::size_t> optionalBytes, sharedBytes, entryBytes;
};
inline constexpr std::size_t kMaxFontImportBytes = 32U * 1024U * 1024U;
enum class FontImportError { kNone, kInvalidArgument, kBusy, kDecodeFailed, kInvalidFallback, kResourceRejected };
enum class ManagedFontBinding { kReady, kBound, kUnsupported, kBadBytes, kRejected };
struct ManagedFontInfo final {
  std::string_view key, label;
  foundation::ObjectId id{};
  bool loaded = false;
};
struct ManagedFontAsset final {
  ManagedFontInfo font;
  std::string_view path;
  std::string sha256;
  std::size_t byteLength;
  std::optional<foundation::ObjectId> fallback;
};
struct ManagedFontPlan final {
  std::optional<ManagedFontInfo> requested;
  std::vector<ManagedFontAsset> pending;
  std::vector<std::pair<foundation::ObjectId, ManagedFontBinding>> failed;
};
struct FontImportResult final {
  FontImportError error;
  foundation::ObjectId fontId{};
  std::string family{};
};
// Private import-only batch receipt. The identities are in request order.
struct NearHubShapeBatchReceipt final {
  ConnectorCommandState state = ConnectorCommandState::kRejected;
  ConnectorFailureReason reason = ConnectorFailureReason::kObjectRejected;
  std::uint64_t pendingSerial = 0;
  std::vector<foundation::ObjectId> objectIds;
};

// Transitional internal bridge for platform migration. It never owns a core.
class RuntimePlatformAccess final {
 public:
  [[nodiscard]] static RuntimeCompositionCore& core(RuntimeComposition&) noexcept;
  [[nodiscard]] static bool configureInteractionMode(RuntimeComposition&, std::uint32_t) noexcept;
  [[nodiscard]] static std::uint32_t interactionMode(const RuntimeComposition&) noexcept;
  [[nodiscard]] static bool clearLocalSelection(RuntimeComposition&) noexcept;
  [[nodiscard]] static ShapeCommandReceipt createShape(RuntimeComposition&, const ShapeCreateRequest&);
  [[nodiscard]] static NearHubShapeBatchReceipt createNearHubShapeBatch(
      RuntimeComposition&, std::span<const ShapeCreateRequest>);
  [[nodiscard]] static std::uint32_t selectionCursor(RuntimeComposition&, float x, float y) noexcept;
  [[nodiscard]] static FontImportResult importFont(
      RuntimeComposition&, std::vector<std::uint8_t>, std::optional<foundation::ObjectId> fallback);
  static void configureManagedFonts(RuntimeComposition&);
  [[nodiscard]] static std::vector<ManagedFontInfo> listManagedFonts(RuntimeComposition&);
  [[nodiscard]] static ManagedFontPlan planManagedFonts(RuntimeComposition&, std::optional<std::string_view> key);
  [[nodiscard]] static ManagedFontBinding bindManagedFont(
      RuntimeComposition&, foundation::ObjectId, std::vector<std::uint8_t>);
  // Configure an ink-only contact policy before binding the platform surface.
  [[nodiscard]] static bool configureMultiInk(RuntimeComposition&) noexcept;
  // Live contacts use the same generation and admission checks as the public facade.
  // The adapter fixes preview ownership at Down and keeps it through terminal input.
  [[nodiscard]] static std::optional<input::PointerKey> beginContact(
      RuntimeComposition&, const input::PlatformPointerBatch&, bool platformPresentedInk) noexcept;
  [[nodiscard]] static bool submitContact(RuntimeComposition&, const input::PointerKey&,
      const input::PlatformPointerBatch&, bool platformPresentedInk) noexcept;
  // A complete stroke whose platform presentation is already owned by the host.
  [[nodiscard]] static bool submitCompletedInk(RuntimeComposition&,
                                               const input::PlatformPointerBatch&) noexcept;
  [[nodiscard]] static bool configureDiagnosticCache(
      RuntimeComposition&, DiagnosticCacheProfile) noexcept;
  [[nodiscard]] static DiagnosticCacheLimits readDiagnosticCacheLimits(
      const RuntimeComposition&) noexcept;
  // Canonical and preview managed bytes, respectively. Read on the owner thread.
  [[nodiscard]] static std::pair<std::size_t, std::size_t> readDiagnosticCacheUsage(
      const RuntimeComposition&) noexcept;
  [[nodiscard]] static std::optional<interaction::TouchPolicy> readTouchPolicy(const RuntimeComposition&) noexcept;
  [[nodiscard]] static bool setTouchPolicy(RuntimeComposition&, const interaction::TouchPolicy&) noexcept;
#if defined(AXIOM_TOUCH_ACCEPTANCE_DIAGNOSTICS)
  [[nodiscard]] static interaction::TouchDiagnosticState touchDiagnostics(const RuntimeComposition&);
#endif
  [[nodiscard]] static foundation::BoardColorMode readBoardColorMode(const RuntimeComposition&) noexcept;
  [[nodiscard]] static bool setBoardColorMode(RuntimeComposition&, foundation::BoardColorMode) noexcept;
  [[nodiscard]] static std::uint32_t readInkPreviewHoldMs(const RuntimeComposition&) noexcept;
  [[nodiscard]] static bool setInkPreviewHoldMs(RuntimeComposition&, std::uint32_t ms) noexcept;
  [[nodiscard]] static bool setShapeClickSize(RuntimeComposition&, float width, float height) noexcept;
  [[nodiscard]] static bool setShapeCreationPreviewOpacity(RuntimeComposition&, std::optional<std::array<float,2>>) noexcept;
  [[nodiscard]] static bool setStickyCreationPreviewOpacity(RuntimeComposition&, std::optional<float>) noexcept;
  [[nodiscard]] static bool captureQuickConnectorAppearance(RuntimeComposition&);
  [[nodiscard]] static bool canChangeSelectedShapeKind(const RuntimeComposition&,semantic::ObjectId,std::uint32_t,std::uint64_t,std::uint64_t) noexcept;
  [[nodiscard]] static bool changeSelectedShapeKind(RuntimeComposition&,semantic::ObjectId,std::uint32_t,std::uint32_t,std::uint64_t,std::uint64_t);
  [[nodiscard]] static bool initializeDocumentBackground(RuntimeComposition&, const foundation::DocumentBackground&);
  [[nodiscard]] static std::optional<RgbaColor> readInkPreviewColor(
      const RuntimeComposition&) noexcept;
  [[nodiscard]] static bool setInkPreviewColor(
      RuntimeComposition&, std::optional<RgbaColor>) noexcept;
  using PreparedEncodedPublication=bool(*)(void*,const semantic::Operation&,std::span<const std::uint8_t>)noexcept;
  static bool setPreparedEncodedPublication(RuntimeComposition&,PreparedEncodedPublication)noexcept;
  static void failCpuPendingExecutor(RuntimeComposition&)noexcept;
  static void suspendCpuPendingExecutor(RuntimeComposition&)noexcept;
  static bool bindCpuPendingExecutor(RuntimeComposition&,std::uint64_t)noexcept;
  static std::vector<std::uint8_t> takeCpuPendingRequest(RuntimeComposition&)noexcept;
  static bool queueCpuPendingCompletion(RuntimeComposition&,std::array<std::uint64_t,8>,std::span<const std::uint8_t>,bool,std::uint32_t continuationUs=0)noexcept;
  static std::array<std::uint64_t,4> cpuWorkerBasis(RuntimeComposition&)noexcept;
  static interaction::PendingLocalValue pendingLocalValue(RuntimeComposition&);
  static interaction::CpuPendingEraseFacts cpuPendingFacts(RuntimeComposition&)noexcept;
  static bool servicePendingOwner(RuntimeComposition&) noexcept;
  static interaction::CpuPendingEraseStatus cpuPendingStatus(RuntimeComposition&)noexcept;
  static std::optional<interaction::CpuPendingEraseTerminal> cpuPendingTerminal(RuntimeComposition&,std::uint64_t)noexcept;
  static std::uint64_t reserveCpuWorkerGrant(RuntimeComposition&,std::uint64_t,std::size_t)noexcept;
  static bool releaseCpuWorkerGrant(RuntimeComposition&,std::uint64_t,std::uint64_t)noexcept;
  static std::size_t cpuWorkerGrantBytes(RuntimeComposition&)noexcept;
};
}  // namespace canvas::runtime
