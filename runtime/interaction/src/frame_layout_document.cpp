#include "canvas/interaction/internal/frame_layout_document.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/semantic/rich_text_state.hpp"
#include "frame_layout_candidate.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace canvas::interaction::internal {
namespace {
using namespace semantic;
std::optional<LayoutDimension> convert(const DesignDimension& d, bool frame) {
  if (d.sizing == DesignSizing::kFixed && d.fixed_value && std::isfinite(*d.fixed_value) && *d.fixed_value >= 0 && *d.fixed_value <= 1000000)
    return LayoutDimension{LayoutSizing::kFixed, *d.fixed_value};
  if (d.sizing == DesignSizing::kHug && !d.fixed_value) return LayoutDimension{LayoutSizing::kHug, 0};
  if (!frame && d.sizing == DesignSizing::kFill && !d.fixed_value) return LayoutDimension{LayoutSizing::kFill, 0};
  return {};
}
std::optional<LayoutAlign> align(DesignAlign a) {
  if (a == DesignAlign::kStart) return LayoutAlign::kStart;
  if (a == DesignAlign::kCenter) return LayoutAlign::kCenter;
  if (a == DesignAlign::kEnd) return LayoutAlign::kEnd;
  return {};
}
struct Builder {
  enum class TextPolicy { kReject, kStageUnverified };
  const SemanticReadView& view;
  explicit Builder(const SemanticReadView& source, TextPolicy policy = TextPolicy::kReject) : view(source), textPolicy(policy) {}
  TextPolicy textPolicy;
  FrameDocumentError error = FrameDocumentError::kNone;
  std::vector<ObjectId> preorder;
  std::vector<ObjectRecord> textRecords;
  std::set<ObjectId> seen;

  std::optional<LayoutNode> build(const ObjectRecord& r, std::size_t depth) {
    if (depth > 32 || seen.size() >= 4096 || r.id.isZero() || !seen.insert(r.id).second) {
      error = FrameDocumentError::kInvalidHierarchy; return {};
    }
    if (depth && (r.transform.a != 1 || r.transform.b != 0 || r.transform.c != 0 || r.transform.d != 1 ||
                  !std::isfinite(r.transform.tx) || !std::isfinite(r.transform.ty))) {
      error = FrameDocumentError::kUnsupportedObject; return {};
    }
    preorder.push_back(r.id);
    LayoutNode n;
    if (r.kind == ObjectKind::kFrame) {
      const auto* f = std::get_if<FrameContentV1>(&r.content);
      if (!f || r.kind_version != 1 || f->version != 1) { error = FrameDocumentError::kInvalidConstraint; return {}; }
      const auto w = convert(f->width, true), h = convert(f->height, true);
      const auto main = align(f->main_align), cross = align(f->cross_align);
      if (!w || !h || !main || !cross || (f->axis != DesignAxis::kHorizontal && f->axis != DesignAxis::kVertical)) {
        error = FrameDocumentError::kInvalidConstraint; return {};
      }
      n.container = true; n.width = *w; n.height = *h; n.axis = f->axis == DesignAxis::kHorizontal ? LayoutAxis::kHorizontal : LayoutAxis::kVertical;
      n.mainAlign = *main; n.crossAlign = *cross; n.padding = {f->padding_left, f->padding_top, f->padding_right, f->padding_bottom}; n.gap = f->gap;
      auto children = view.children(r.id);
      if (children.size() > 4096 - seen.size()) { error = FrameDocumentError::kInvalidHierarchy; return {}; }
      if (f->children.size() > children.size()) { error = FrameDocumentError::kInvalidConstraint; return {}; }
      std::set<ObjectId> constraintIds;
      for (const auto& c : f->children) {
        if (c.object_id.isZero() || (!c.width && !c.height) || !constraintIds.insert(c.object_id).second ||
            std::none_of(children.begin(), children.end(), [&](const auto& child) { return child.id == c.object_id; })) {
          error = FrameDocumentError::kInvalidConstraint; return {};
        }
      }
      for (std::size_t i = 0; i < children.size(); ++i) {
        const auto& child = children[i];
        if (child.placement.parent_id != r.id || !child.placement.order_key.isValid() ||
            (i && !(children[i-1].placement.order_key < child.placement.order_key))) {
          error = FrameDocumentError::kInvalidHierarchy; return {};
        }
        auto mapped = build(child, depth + 1); if (!mapped) return {};
        const auto it = std::find_if(f->children.begin(), f->children.end(), [&](const auto& c) { return c.object_id == child.id; });
        if (it != f->children.end()) {
          if (it->width) { auto v = convert(*it->width, false); if (!v) { error = FrameDocumentError::kInvalidConstraint; return {}; } mapped->parentWidth = *v; }
          if (it->height) { auto v = convert(*it->height, false); if (!v) { error = FrameDocumentError::kInvalidConstraint; return {}; } mapped->parentHeight = *v; }
        }
        n.children.push_back(std::move(*mapped));
      }
      return n;
    }
    if (!view.children(r.id).empty()) { error = FrameDocumentError::kUnsupportedObject; return {}; }
    if (r.kind == ObjectKind::kRichText && textPolicy == TextPolicy::kStageUnverified) {
      const auto* text = std::get_if<RichTextContent>(&r.content);
      if (!text || !r.properties.entries.empty() || !validRichTextLayoutState(r.kind_version, *text)) {
        error = FrameDocumentError::kInvalidConstraint; return {};
      }
      n.measurementKey = textRecords.size(); n.requiresMeasurement = true;
      if (text->layout) n.width = {LayoutSizing::kFixed, text->layout->wrap_width};
      textRecords.push_back(r);
      return n;
    }
    if (r.kind == ObjectKind::kRichText || r.kind == ObjectKind::kImage || r.kind == ObjectKind::kSticky) {
      error = FrameDocumentError::kUnverifiedResources; return {};
    }
    const auto setSize = [&](double width, double height) { n.width = {LayoutSizing::kFixed, width}; n.height = {LayoutSizing::kFixed, height}; };
    if (r.kind == ObjectKind::kShape && std::holds_alternative<ShapeContent>(r.content)) {
      const auto& c = std::get<ShapeContent>(r.content);
      if (c.label || !r.properties.entries.empty()) { error = FrameDocumentError::kUnverifiedResources; return {}; }
      setSize(c.width, c.height);
    } else { error = FrameDocumentError::kUnsupportedObject; return {}; }
    return n;
  }
};
void collect(const LayoutBox& box, const std::vector<ObjectId>& ids, std::size_t& index, std::vector<FrameObjectBox>& out) {
  out.push_back({ids[index++], box.x, box.y, box.width, box.height});
  for (const auto& child : box.children) collect(child, ids, index, out);
}
} // namespace

FrameReadCandidate stageFrameReadRecords(std::span<const semantic::ObjectRecord> records, semantic::ObjectId id) {
  const auto rejected = [](FrameDocumentError error) { return FrameReadCandidate{FrameCandidateStatus::kRejected, error, {}, {}, {}}; };
  struct RecordStore final : semantic::ObjectStore {
    std::span<const semantic::ObjectRecord> records;
    std::map<semantic::ObjectId, const semantic::ObjectRecord*> byId;
    std::map<std::optional<semantic::ObjectId>, std::vector<const semantic::ObjectRecord*>> byParent;
    std::size_t size() const noexcept override { return records.size(); }
    bool contains(const semantic::ObjectId& id) const noexcept override { return byId.contains(id); }
    const semantic::ObjectRecord* find(const semantic::ObjectId& id) const noexcept override {
      const auto it = byId.find(id); return it == byId.end() ? nullptr : it->second;
    }
    std::vector<semantic::ObjectRecord> allObjects() const override { return {records.begin(), records.end()}; }
    std::vector<semantic::ObjectRecord> children(const std::optional<semantic::ObjectId>& parent) const override {
      std::vector<semantic::ObjectRecord> result; const auto it = byParent.find(parent);
      if (it != byParent.end()) for (const auto* item : it->second) result.push_back(*item);
      return result;
    }
  } store;
  store.records = records;
  for (const auto& item : records) {
    if (item.kind == semantic::ObjectKind::kComponentInstance) return rejected(FrameDocumentError::kUnsupportedObject);
    if (item.id.isZero() || !store.byId.emplace(item.id, &item).second) return rejected(FrameDocumentError::kInvalidHierarchy);
    store.byParent[item.placement.parent_id].push_back(&item);
  }
  for (auto& [parent, children] : store.byParent) {
    (void)parent;
    std::sort(children.begin(), children.end(), [](const auto* a, const auto* b) { return a->placement.order_key < b->placement.order_key; });
  }
  const auto* root = store.find(id);
  if (!root || root->kind != semantic::ObjectKind::kFrame) return rejected(FrameDocumentError::kInvalidHierarchy);
  const semantic::SemanticReadView view(store, {});
  Builder builder(view, Builder::TextPolicy::kStageUnverified);
  auto node = builder.build(*root, 0);
  if (!node) return rejected(builder.error);
  return {FrameCandidateStatus::kNeedsAudit, FrameDocumentError::kNone, std::move(node),
          std::move(builder.preorder), std::move(builder.textRecords)};
}

FrameReadCandidate mapFrameReadRecords(const semantic::DesignStateV1& state,
                                      std::span<const semantic::ObjectRecord> records, semantic::ObjectId id) {
  if (state.version != 1 || !state.definitions.empty() || !state.variables.empty() || !state.modes.empty() ||
      state.active_mode_id || !state.bindings.empty() || !state.local_overrides.empty() || !state.ranges.empty())
    return {FrameCandidateStatus::kRejected, FrameDocumentError::kDynamicStatePresent, {}, {}, {}};
  return stageFrameReadRecords(records, id);
}

FrameReadCandidate prepareFrameReadCandidate(const CanvasEditingRuntime& owner, const semantic::SemanticReadView& view,
                                            semantic::ObjectId id, const FrameReadBasis& basis) {
  const auto rejected = [](FrameDocumentError error) { return FrameReadCandidate{FrameCandidateStatus::kRejected, error, {}, {}, {}}; };
  if (!view.isOwnerBound() || !view.isCurrent()) return rejected(FrameDocumentError::kUnavailableView);
  if (!owner.ownsSemanticReadView(view)) return rejected(FrameDocumentError::kForeignOwner);
  const auto* manifest = view.manifest();
  const auto matches = [&] {
    return view.isCurrent() && owner.ownsSemanticReadView(view) && !basis.document.isZero() &&
        view.documentId() == basis.document && view.generation() == basis.generation &&
        view.resourceEpoch() == basis.resourceEpoch && view.manifestRevision() == basis.manifestRevision &&
        manifest && view.manifest() == manifest && manifest->manifest_revision == basis.manifestRevision;
  };
  if (!matches()) return rejected(FrameDocumentError::kStaleBasis);
  if (view.designStateStatus() != semantic::DesignStateReadStatus::kAbsent)
    return rejected(FrameDocumentError::kDynamicStatePresent);
  const auto* root = view.find(id);
  if (!matches()) return rejected(FrameDocumentError::kUnavailableView);
  if (!root || root->kind != semantic::ObjectKind::kFrame) return rejected(FrameDocumentError::kInvalidHierarchy);
  Builder builder(view, Builder::TextPolicy::kStageUnverified);
  auto node = builder.build(*root, 0);
  if (!matches() || view.designStateStatus() != semantic::DesignStateReadStatus::kAbsent)
    return rejected(FrameDocumentError::kUnavailableView);
  if (!node) return rejected(builder.error);
  return {FrameCandidateStatus::kNeedsAudit, FrameDocumentError::kNone, std::move(node),
          std::move(builder.preorder), std::move(builder.textRecords)};
}

FrameDocumentLayout layoutFrameDocument(const CanvasEditingRuntime& owner, const semantic::SemanticReadView& view, semantic::ObjectId id,
                                         text::RichTextLayoutService& service, const FrameReadBasis& basis) {
  (void)service; // No owner-bound text service/resource proof exists yet.
  if (!view.isOwnerBound() || !view.isCurrent()) return {FrameDocumentError::kUnavailableView, LayoutError::kNone, {}};
  if (!owner.ownsSemanticReadView(view)) return {FrameDocumentError::kForeignOwner, LayoutError::kNone, {}};
  const auto* manifest = view.manifest();
  const auto matches = [&] {
    return view.isOwnerBound() && view.isCurrent() && owner.ownsSemanticReadView(view) && !basis.document.isZero() && view.documentId() == basis.document &&
        view.generation() == basis.generation && view.resourceEpoch() == basis.resourceEpoch &&
        view.manifestRevision() == basis.manifestRevision && manifest && view.manifest() == manifest &&
        manifest->manifest_revision == basis.manifestRevision;
  };
  if (!matches()) return {FrameDocumentError::kStaleBasis, LayoutError::kNone, {}};
  const auto status = view.designStateStatus();
  if (status == semantic::DesignStateReadStatus::kUnavailable) return {FrameDocumentError::kUnavailableView, LayoutError::kNone, {}};
  if (status == semantic::DesignStateReadStatus::kPresent) return {FrameDocumentError::kDynamicStatePresent, LayoutError::kNone, {}};
  const auto* root = view.find(id);
  if (!matches()) return {FrameDocumentError::kUnavailableView, LayoutError::kNone, {}};
  if (!root || root->kind != semantic::ObjectKind::kFrame) return {FrameDocumentError::kInvalidHierarchy, LayoutError::kNone, {}};
  Builder builder{view}; auto node = builder.build(*root, 0);
  if (!matches() || view.designStateStatus() != semantic::DesignStateReadStatus::kAbsent) return {FrameDocumentError::kUnavailableView, LayoutError::kNone, {}};
  if (!node) return {builder.error, LayoutError::kNone, {}};
  auto result = solveFrameLayout(*node, {});
  if (!matches() || view.designStateStatus() != semantic::DesignStateReadStatus::kAbsent) return {FrameDocumentError::kUnavailableView, LayoutError::kNone, {}};
  if (!result.root) return {FrameDocumentError::kLayoutFailed, result.error, {}};
  FrameDocumentLayout output; output.generation = view.generation(); output.basis = basis;
  std::size_t index = 0; collect(*result.root, builder.preorder, index, output.boxes);
  if (!matches() || view.designStateStatus() != semantic::DesignStateReadStatus::kAbsent) return {FrameDocumentError::kUnavailableView, LayoutError::kNone, {}};
  return output;
}
} // namespace canvas::interaction::internal
