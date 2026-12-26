#pragma once

#include "canvas/foundation/object_id.hpp"
#include "canvas/runtime/ink_brush.hpp"
#include "canvas/runtime/canvas_control_types.hpp"
#include "canvas/runtime/appearance.hpp"
#include <cstdint>
#include <optional>
#include <vector>

namespace canvas::runtime {
struct ProgrammaticInkSample final {
  double x = 0, y = 0;
  std::uint64_t timestampNs = 0;
  std::optional<double> pressure;
};
struct ProgrammaticStrokeRequest final {
  foundation::InkBrushConfig brush;
  std::vector<ProgrammaticInkSample> samples;
  std::optional<foundation::ObjectId> objectId;
  std::optional<std::uint64_t> generation;
};
enum class ProgrammaticInkError : std::uint8_t { kNone, kInvalid, kPermission, kBusy, kStale, kRejected };
struct ProgrammaticStrokeResult final {
  ProgrammaticInkError error = ProgrammaticInkError::kRejected;
  foundation::ObjectId objectId{};
  foundation::ObjectId operationId{};
  std::uint64_t runtimeEpoch = 0, ordinal = 0;
};
struct ProgrammaticRoundStrokeSnapshot final {
  ProgrammaticInkError error = ProgrammaticInkError::kRejected;
  foundation::ObjectId objectId{};
  std::uint64_t generation = 0, seed = 0;
  std::array<double,6> transform{};
  foundation::InkBrushConfig brush;
  std::vector<foundation::InkKnot> knots;
};
struct ProgrammaticRoundStrokeInsert final {
  foundation::ObjectId objectId{};
  std::uint64_t generation=0, seed=0;
  std::array<double,6> transform{1,0,0,1,0,0};
  foundation::InkBrushConfig brush;
  std::vector<foundation::InkKnot> knots;
};
struct ProgrammaticErasePoint final { double x = 0, y = 0; };
struct ProgrammaticEraseRequest final {
  std::vector<ProgrammaticErasePoint> points;
  double diameter = 0;
};
struct ProgrammaticEraseResult final {
  ProgrammaticInkError error = ProgrammaticInkError::kRejected;
  std::vector<foundation::ObjectId> affected;
  foundation::ObjectId operationId{};
  std::uint64_t runtimeEpoch = 0, ordinal = 0;
};
struct ProgrammaticShapeRequest final {
  std::uint32_t kind = 0;
  double x = 0, y = 0, width = 0, height = 0;
  CanvasAppearance appearance;
  std::optional<foundation::ObjectId> objectId;
  std::optional<std::uint64_t> generation;
};
using ProgrammaticShapeResult = ProgrammaticStrokeResult;
struct ProgrammaticShapeSnapshot final {
  ProgrammaticInkError error=ProgrammaticInkError::kRejected;
  foundation::ObjectId objectId{};
  std::uint64_t generation=0;
  std::uint32_t kind=0;
  double width=0,height=0;
  std::array<double,6> transform{};
  CanvasAppearance appearance;
};
struct ProgrammaticTextRequest final {
  double x=0, y=0, width=0;
  std::string content;
  std::optional<foundation::ObjectId> objectId;
  std::optional<std::uint64_t> generation;
  std::optional<foundation::ObjectId> expectedFont;
};
struct ProgrammaticPlainTextSnapshot final {
  ProgrammaticInkError error=ProgrammaticInkError::kRejected;
  foundation::ObjectId objectId{}, fontId{};
  std::uint64_t generation=0;
  double width=0;
  std::array<double,6> transform{};
  std::string content;
};
struct ProgrammaticTextUpdate final { foundation::ObjectId objectId{}; std::string content; std::uint64_t generation=0; };
struct ProgrammaticCellUpdate final { foundation::ObjectId objectId{}, rowId{}, columnId{}; std::string content; std::uint64_t generation=0; };
struct ProgrammaticTextResult final {
  ProgrammaticInkError error=ProgrammaticInkError::kRejected;
  bool changed=false;
  foundation::ObjectId operationId{};
  foundation::ObjectId objectId{};
  std::uint64_t runtimeEpoch=0, ordinal=0;
  struct PreviewTransform final { foundation::ObjectId objectId{}; std::array<double,6> matrix{}; };
  std::vector<PreviewTransform> preview;
};
struct ProgrammaticTransformRequest final {
  std::vector<foundation::ObjectId> objectIds;
  std::array<double,6> matrix{1,0,0,1,0,0};
  std::uint64_t generation=0;
  std::optional<foundation::ObjectId> intentGroupId, intentBatchId;
  bool preview=false;
};
struct ProgrammaticIntentCommit final {
  foundation::ObjectId operationId{};
  std::uint64_t runtimeEpoch=0, ordinal=0, generation=0;
};
struct ProgrammaticIntentBatch final {
  foundation::ObjectId batchId{};
  std::vector<ProgrammaticIntentCommit> commits;
};
struct ProgrammaticIntentGroup final {
  bool closed=false, historyApplied=false;
  std::vector<ProgrammaticIntentBatch> batches;
};
struct ProgrammaticDeleteRequest final { std::vector<foundation::ObjectId> objectIds; std::uint64_t generation=0; };
using ProgrammaticGroupRequest = ProgrammaticDeleteRequest;
struct ProgrammaticOrderRequest final { std::vector<foundation::ObjectId> objectIds; std::uint64_t generation=0; bool front=false; };
struct ProgrammaticAppearanceRequest final { std::vector<foundation::ObjectId> objectIds; std::uint64_t generation=0; AppearancePatch patch; };
struct ProgrammaticObjectQuery final {
  std::optional<std::array<double,4>> bounds;
  std::vector<std::uint32_t> kinds;
};
struct ProgrammaticObjectSummary final {
  foundation::ObjectId objectId{};
  std::uint32_t kind=0;
  std::array<double,4> bounds{};
  std::array<double,6> transform{};
};
struct ProgrammaticObjectQueryResult final {
  ProgrammaticInkError error=ProgrammaticInkError::kRejected;
  std::uint64_t generation=0;
  std::vector<ProgrammaticObjectSummary> objects;
};
struct ProgrammaticSceneIndex final {
  ProgrammaticInkError error=ProgrammaticInkError::kRejected;
  std::uint64_t generation=0;
  std::vector<std::pair<foundation::ObjectId,std::uint32_t>> objects;
};
// Canonical identity and placement, independent of scene visibility. The
// transform is parent-local; it is not a world-space bounds projection.
struct ProgrammaticHierarchyObject final {
  foundation::ObjectId objectId{};
  std::optional<foundation::ObjectId> parentId;
  std::uint32_t kind=0;
  std::array<double,6> transform{};
  bool selected=false;
};
struct ProgrammaticHierarchy final {
  ProgrammaticInkError error=ProgrammaticInkError::kRejected;
  std::uint64_t generation=0;
  std::uint64_t selectionRevision=0;
  std::vector<ProgrammaticHierarchyObject> objects;
};
}
