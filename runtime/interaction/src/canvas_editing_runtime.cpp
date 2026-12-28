#include "component_profile.hpp"
#include "canvas/scene/paint_order.hpp"
#include "canvas/semantic/internal/managed_fonts.hpp"
#include "canvas/foundation/internal/g5_observation.hpp"
namespace g5 = canvas::foundation::internal::g5;
#include "canvas/foundation/internal/frame_timing.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/interaction/internal/intent_scene_changes.hpp"
#include "canvas/interaction/internal/session_frame_publication.hpp"
#include "first_component_intent.hpp"
#include "canvas/interaction/sibling_order.hpp"
#include "cpu_pending_erase_state.hpp"
#include "partial_erase_geometry.hpp"
#include "pending_scene_preparation.hpp"
#include "canvas/semantic/table_content.hpp"
#include "undoable_command.hpp"
#include "design_identity_preflight.hpp"
#include "design_document_audit.hpp"
#include "canvas/semantic/staged_object_view.hpp"
#include "design_state_plan.hpp"
#include "accepted_operation_access.hpp"
#include "object_store_mutator.hpp"
#include "../../scene/src/first_frame_read.hpp"
#include "../../semantic/src/object_scan.hpp"

#include "canvas/semantic/brush_engine_codec.hpp"
#include "canvas/semantic/codec.hpp"
#include "canvas/semantic/normalizer.hpp"
#include "canvas/semantic/connector_validation.hpp"
#include "canvas/semantic/rich_text_state.hpp"
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
#include "qualification_checkpoint.hpp"
#endif
#include "canvas/semantic/commit_publication_projection.hpp"
#include "canvas/scene/direct_render_scene.hpp"
#include "canvas/scene/uniform_grid_spatial_index.hpp"
#include "canvas/scene/full_scene_compiler.hpp"
#include "canvas/scene/bounds_system.hpp"
#include "canvas/scene/hierarchy_geometry.hpp"
#include "canvas/scene/derived_geometry.hpp"
#include "canvas/render/visibility_resolver.hpp"
#include "canvas/render/direct_reference_source.hpp"
#include "canvas/render/frame_plan.hpp"
#include "canvas/render/image_resource.hpp"
#include "canvas/render/navigation_sources.hpp"

#include <bit>
#include <array>
#include <cmath>
#include <exception>
#include <memory>
#include <atomic>
#include <limits>
#include <vector>
#include <algorithm>
#include <functional>
#include <cstdio>
#include <array>
#include <iterator>
#include <unordered_set>
#include <unordered_map>
#include <chrono>
#include <sstream>
#include <type_traits>
#include <climits>
#define AXIOM_ANDROID_DIAG(...) std::fprintf(stderr, "[axiom] " __VA_ARGS__), std::fputc('\n', stderr)

#if defined(AXIOM_ENABLE_FRAME_TIMING)
#define AXIOM_ERASE_REJECT(stage) std::fprintf(stderr,"AXIOM_ERASE_REJECT stage=%s session=%llu\n",stage,static_cast<unsigned long long>(pointerId))
#else
#define AXIOM_ERASE_REJECT(stage) ((void)0)
#endif
#include <utility>

namespace canvas::interaction {
namespace {
// Restore prefetch is optional. Bound the work of building a whole-scene draw
// list before Render checks whether it can prepare this particular document.
constexpr auto kMaxOverviewObjects = render::kNavigationOverviewEntryLimit;
constexpr unsigned kMaxOverviewOpportunities = 256;
std::optional<foundation::WorldRect> documentViewBounds(const RuntimeScene& scene) {
  std::optional<foundation::WorldRect> bounds;
  for (const auto& record : scene.records()) {
    if (!record.worldBounds.isFiniteAndOrdered()) return {};
    bounds = bounds ? foundation::unionRects(*bounds, record.worldBounds) : record.worldBounds;
  }
  return bounds;
}

class PublicationReservation final {
    LocalOperationSink* sink_;
    bool ready_;

  public:
    PublicationReservation(LocalOperationSink* sink, const semantic::Operation& op,
                           std::span<const std::uint8_t> verifiedBytes = {})
        : sink_(sink), ready_(!sink || (verifiedBytes.empty()
              ? sink->preparePublication({&op, 1})
              : sink->prepareEncodedPublication(op, verifiedBytes))) {}
    ~PublicationReservation() {
        if (sink_)
            sink_->abortPreparedPublication();
    }
    explicit operator bool() const noexcept {
        return ready_;
    }
};
bool propertyBool(const semantic::PropertyBag& bag, std::uint32_t id, bool fallback) {
  for (const auto& entry : bag.entries) if (entry.field_id == id)
    if (const auto* value = std::get_if<bool>(&entry.value)) return *value;
  return fallback;
}
}
namespace {
bool validColor(runtime::RgbaColor color) noexcept {
  return std::ranges::all_of(std::array{color.r, color.g, color.b, color.a},
      [](float component) { return std::isfinite(component) && component >= 0 && component <= 1; });
}
render::PreviewStyleOverride inkPreviewStyle(std::optional<runtime::RgbaColor> color,
                                            foundation::BoardColorMode mode) noexcept {
  render::PreviewStyleOverride style;
  style.colorMode = mode;
  if (color) {
    style.red = color->r;
    style.green = color->g;
    style.blue = color->b;
    style.alpha = color->a;
    style.opacityMultiplier = color->a;
  } else {
    style.preferCapturedPaint = true;
  }
  return style;
}
bool validAppearance(const runtime::CanvasAppearance& a) {
  return validColor(a.fill)&&validColor(a.stroke)&&std::isfinite(a.strokeWidth)&&
      a.strokeWidth>0&&std::isfinite(a.opacity)&&a.opacity>=0&&a.opacity<=1;
}
bool usesDerivedAppearance(const semantic::PropertyBag& bag) {
  for(const auto& p:bag.entries){if(p.field_id==0x102U||p.field_id==0x103U)return true;if(const auto* fill=std::get_if<semantic::FillStyleValue>(&p.value);fill&&std::holds_alternative<semantic::PatternFillV1>(*fill))return true;}return false;
}
constexpr float kAttachmentPortGap = 28.0F;
constexpr float kLayoutSnapReachLogicalPx = 160.0F;
semantic::PropertyBag appearanceProperties(const runtime::CanvasAppearance& a,bool shape) {
  const auto color=[](runtime::RgbaColor c){return semantic::ColorValue{c.r,c.g,c.b,c.a};};
  semantic::PropertyBag bag;
  bag.entries.push_back({3U,a.opacity});
  if(shape)bag.entries.push_back({0x100U,semantic::FillStyleValue{
      a.fillEnabled?semantic::FillStyleValue{semantic::SolidFill{color(a.fill)}}:
                    semantic::FillStyleValue{semantic::NoFill{}}}});
  bag.entries.push_back({0x101U,semantic::StrokeStyleValue{
      a.strokeEnabled?semantic::StrokeStyleValue{semantic::SolidStroke{
          color(a.stroke),a.strokeWidth,semantic::StrokeCap::kButt,
          semantic::MiterJoin{4.0},semantic::SolidDash{}}}:
          semantic::StrokeStyleValue{semantic::NoStroke{}}}});
  return bag;
}

// Derived Scene identity only. Hash each field in a fixed order, independent
// of structure padding, locale and the boundaries of owner-thread slices.
struct SceneMaskStamp {
  std::uint32_t hash;
  std::size_t bytes = 0;

  void byte(std::uint8_t value) {
    hash = (hash ^ value) * 16777619U;
    ++bytes;
  }
  void word(std::uint64_t value) {
    for (unsigned shift = 0; shift < 64; shift += 8)
      byte(static_cast<std::uint8_t>(value >> shift));
  }
  void number(double value) {
    word(std::bit_cast<std::uint64_t>(value == 0.0 ? 0.0 : value));
  }
  void point(const semantic::Vec2& value) {
    number(value.x);
    number(value.y);
  }
  void append(const semantic::EraseCubicSegment& segment) {
    point(segment.p0.position);
    number(segment.p0.radius);
    point(segment.p1.position);
    number(segment.p1.radius);
    point(segment.control1);
    point(segment.control2);
  }
  void append(const semantic::PathCommand& command) {
    byte(static_cast<std::uint8_t>(command.index()));
    std::visit([&](const auto& value) {
      if constexpr (requires { value.point; }) point(value.point);
      if constexpr (requires { value.control; }) point(value.control);
      if constexpr (requires { value.control1; }) {
        point(value.control1);
        point(value.control2);
      }
      if constexpr (requires { value.end; }) point(value.end);
    }, command);
  }

  bool advance(const semantic::EraseMaskRecord& mask, std::size_t& cursor, std::size_t limit) {
    if (cursor == 0) {
      for (auto part : mask.id.bytes) byte(part);
      byte(static_cast<std::uint8_t>(mask.geometry.index()));
    }
    const auto consume = [&](const auto& values) {
      if (cursor == 0) word(values.size());
      const auto end = cursor + std::min(limit, values.size() - cursor);
      while (cursor < end) append(values[cursor++]);
      return cursor == values.size();
    };
    if (const auto* sweep = std::get_if<semantic::SweptCircleMask>(&mask.geometry))
      return consume(sweep->segments);
    const auto& path = std::get<semantic::FilledPathMask>(mask.geometry).path;
    if (cursor == 0) byte(static_cast<std::uint8_t>(path.fill_rule));
    return consume(path.commands);
  }
};

template<class Record>
std::string sceneContentBody(const Record& record) {
  std::ostringstream out;
  out.precision(17);
  out << record.referenceGeometryDigest << '|';
  for (const auto& entry : record.properties.entries) {
    out << entry.field_id << ':' << entry.value.index() << ':';
    std::visit([&](const auto& value) {
      using T = std::decay_t<decltype(value)>;
      if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, float>) {
        out << value;
      } else if constexpr (std::is_same_v<T, semantic::BlendModeValue> ||
                           std::is_same_v<T, semantic::ConnectorDecorationValue>) {
        out << static_cast<unsigned>(value);
      } else if constexpr (std::is_same_v<T, semantic::ColorValue>) {
        out << value.r << ',' << value.g << ',' << value.b << ',' << value.a;
      } else if constexpr (std::is_same_v<T, semantic::FillStyleValue>) {
        out << value.index();
        std::visit([&](const auto& fill) {
          using F = std::decay_t<decltype(fill)>;
          if constexpr (std::is_same_v<F, semantic::SolidFill> || std::is_same_v<F, semantic::PatternFillV1>) {
            out << fill.color.r << ',' << fill.color.g << ',' << fill.color.b << ',' << fill.color.a;
            if constexpr(std::is_same_v<F,semantic::PatternFillV1>)out << ':' << fill.version << ':' << static_cast<unsigned>(fill.kind) << ':' << fill.angle << ':' << fill.gap << ':' << fill.width;
          }
        }, value);
      } else if constexpr (std::is_same_v<T, semantic::CornerStyleV1>) {out << value.version << ":" << value.radius;
      } else if constexpr (std::is_same_v<T, semantic::SketchStyleV1>) {
        out << value.version << ':' << value.seed << ':' << value.roughness << ':' << value.enabled;
      } else if constexpr (std::is_same_v<T, semantic::StrokeStyleValue>) {
        out << value.index();
        std::visit([&](const auto& stroke) {
          using S = std::decay_t<decltype(stroke)>;
          if constexpr (std::is_same_v<S, semantic::SolidStroke>) {
            out << stroke.color.r << ',' << stroke.color.g << ',' << stroke.color.b << ','
                << stroke.color.a << ':' << stroke.width << ':'
                  << static_cast<unsigned>(stroke.cap) << ':' << stroke.join.index() << ':';
                std::visit([&](const auto& join) {
                  using J = std::decay_t<decltype(join)>;
                  if constexpr (std::is_same_v<J, semantic::MiterJoin>) {
                    out << join.limit;
                  }
                }, stroke.join);
                out << ':' << stroke.dash.index() << ':';
                std::visit([&](const auto& dash) {
                  using D = std::decay_t<decltype(dash)>;
                  if constexpr (std::is_same_v<D, semantic::DashPattern>) {
                    out << dash.offset << ':' << dash.segments.size();
                    for (const auto segment : dash.segments) out << ':' << segment;
                  }
                }, stroke.dash);
          }
        }, value);
      }
    }, entry.value);
    out << '|';
  }
  return out.str();
}

bool isInkKind(semantic::ObjectKind kind) noexcept {
  return kind == semantic::ObjectKind::kVectorStroke || kind == semantic::ObjectKind::kDabStroke;
}

bool runtimeTraversalLess(const canvas::RuntimeSceneRecord& left,
                          const canvas::RuntimeSceneRecord& right) noexcept {
  return scene::detail::paintOrderLess(isInkKind(left.kind), left.hierarchyOrder,
                                       left.placement.order_key, left.objectId,
                                       isInkKind(right.kind), right.hierarchyOrder,
                                       right.placement.order_key, right.objectId);
}

int fontCollectionIndex(const std::vector<std::uint8_t>& metadata) noexcept {
  std::size_t offset = 0U;
  while (offset < metadata.size()) {
    std::uint64_t key = 0U;
    unsigned shift = 0U;
    bool complete = false;
    while (offset < metadata.size() && shift < 64U) {
      const auto byte = metadata[offset++];
      key |= static_cast<std::uint64_t>(byte & 0x7FU) << shift;
      if ((byte & 0x80U) == 0U) { complete = true; break; }
      shift += 7U;
    }
    if (!complete || key == 0U || (key & 7U) != 0U) return 0;
    std::uint64_t value = 0U;
    shift = 0U; complete = false;
    while (offset < metadata.size() && shift < 64U) {
      const auto byte = metadata[offset++];
      value |= static_cast<std::uint64_t>(byte & 0x7FU) << shift;
      if ((byte & 0x80U) == 0U) { complete = true; break; }
      shift += 7U;
    }
    if (!complete) return 0;
    if ((key >> 3U) == 2U) {
      return value > static_cast<std::uint64_t>(INT_MAX) ? 0 : static_cast<int>(value);
    }
  }
  return 0;
}
}
class EditingSceneCompiler final : public canvas::ISemanticSceneCompiler {
 public:
  foundation::Result<canvas::CompiledSceneSnapshot> compileFull(
      const semantic::SemanticReadView& view) const override {
    auto projection = canvas::scene::FullSceneCompiler::compile(view, nullptr, true);
    if (!projection) return foundation::Result<canvas::CompiledSceneSnapshot>::failure(projection.error());
    return compileRecords(std::span(projection.value().records), view.generation(), true);
  }
  template<class Record>
  foundation::Result<canvas::CompiledSceneSnapshot> compileRecords(
      std::span<Record> records, semantic::SemanticGeneration generation, bool prune) const {
    canvas::CompiledSceneSnapshot result{canvas::SceneRevision(generation.value()), {}};
    result.records.reserve(records.size());
    std::unordered_set<foundation::ObjectId, foundation::ObjectIdHash> activeIds;
    activeIds.reserve(records.size());
    for (const auto& record : records) activeIds.insert(record.objectId);
    if(prune)for(auto it=stampMetadata_.begin();it!=stampMetadata_.end();)
      it=activeIds.contains(it->first)?std::next(it):stampMetadata_.erase(it);
    if (prune) for (auto it = renderSlots_.begin(); it != renderSlots_.end();) {
      it = activeIds.contains(it->first) ? std::next(it) : renderSlots_.erase(it);
    }
    if (prune) for (auto it = hitSlots_.begin(); it != hitSlots_.end();) {
      it = activeIds.contains(it->first) ? std::next(it) : hitSlots_.erase(it);
    }
    const auto allocateSlot = [](auto& slots, auto& used, std::uint32_t candidate,
                                 foundation::ObjectId id) {
      if (const auto existing = slots.find(id); existing != slots.end()) return existing->second;
      for (;;) {
        if (used.insert(candidate).second) {
          slots.emplace(id, candidate);
          return candidate;
        }
        ++candidate;
      }
    };
    const bool hierarchical=std::any_of(records.begin(),records.end(),[](const auto& r){return r.kind==semantic::ObjectKind::kSection||r.kind==semantic::ObjectKind::kGroup;});
    std::uint64_t traversalOrdinal=0;
    for (auto& record : records) {
      ++traversalOrdinal;
      if(record.kind==semantic::ObjectKind::kGroup)continue;
      canvas::SceneObjectKind kind = canvas::SceneObjectKind::kShape;
      switch (record.kind) {
        case semantic::ObjectKind::kImage: kind = canvas::SceneObjectKind::kImage; break;
        case semantic::ObjectKind::kVectorPath: kind = canvas::SceneObjectKind::kVectorPath; break;
        case semantic::ObjectKind::kRichText: kind = canvas::SceneObjectKind::kRichText; break;
        case semantic::ObjectKind::kVectorStroke: kind = canvas::SceneObjectKind::kVectorStroke; break;
        case semantic::ObjectKind::kDabStroke: kind = canvas::SceneObjectKind::kDabStroke; break;
        case semantic::ObjectKind::kConnector: kind = canvas::SceneObjectKind::kConnector; break;
        case semantic::ObjectKind::kSticky: kind = canvas::SceneObjectKind::kSticky; break;
        case semantic::ObjectKind::kSection: kind = canvas::SceneObjectKind::kSection; break;
        default: break;
      }
      const auto flags = static_cast<canvas::SceneRecordFlags>(
          (propertyBool(record.properties, 1U, true) ? static_cast<std::uint32_t>(canvas::SceneRecordFlags::kVisible) : 0U) |
          static_cast<std::uint32_t>(canvas::SceneRecordFlags::kHitTestable) |
          (propertyBool(record.properties, 2U, false) ? static_cast<std::uint32_t>(canvas::SceneRecordFlags::kLocked) : 0U));
      std::uint64_t slot = 1469598103934665603ULL;
      for (const auto byte : record.objectId.bytes) { slot ^= byte; slot *= 1099511628211ULL; }
      const auto contentGeneration = memoizedContentGeneration(record, generation);
      auto order = canvas::SceneOrderKey(record.placement.order_key.bytes());
      if(hierarchical) {
        std::array<std::uint8_t,8> bytes{};
        for(unsigned i=0;i<8;++i)bytes[i]=static_cast<std::uint8_t>(traversalOrdinal>>(56-8*i));
        order=canvas::SceneOrderKey(bytes);
      }
      const auto renderSlot = allocateSlot(renderSlots_, renderSlotsUsed_, static_cast<std::uint32_t>(slot), record.objectId);
      const auto hitSlot = allocateSlot(hitSlots_, hitSlotsUsed_,
          static_cast<std::uint32_t>(slot ^ 0x9e3779b9U), record.objectId);
      result.records.push_back({record.objectId, canvas::SceneOrderKey(order.bytes()), kind, flags,
                                record.worldBounds, canvas::ContentRevision(contentGeneration),
                                canvas::RenderPayloadRef{renderSlot, contentGeneration},
                                canvas::HitGeometryRef{hitSlot, contentGeneration}, record.transform,
                                record.derivedGeometry, record.properties, hierarchical?traversalOrdinal:0});
    }
    return foundation::Result<canvas::CompiledSceneSnapshot>::success(std::move(result));
  }
  foundation::Result<canvas::CompiledSceneDelta> compileDelta(
      const semantic::SemanticReadView& view, const semantic::ChangeSet& changes) const override {
    (void)view;
    (void)changes;
    return foundation::Result<canvas::CompiledSceneDelta>::failure(
        {foundation::ErrorCode::kRequiresFullRebuild, "editor scene changes use the shared full projection"});
  }
  foundation::Result<canvas::CompiledSceneDelta> compilePreparedDelta(
      const semantic::SemanticReadView& view, const semantic::ChangeSet& changes,
      std::span<const canvas::RuntimeSceneRecord> affected, const canvas::SceneReadView& before) const override {
    auto compiled = compileRecords(affected, view.generation(), false);
    if (!compiled) return foundation::Result<canvas::CompiledSceneDelta>::failure(compiled.error());
    canvas::CompiledSceneDelta delta{before.revision(),
      canvas::SceneRevision(std::max(before.revision().value()+1,view.generation().value())),{},std::nullopt};
    for (const auto& change : changes.objects()) {
      const auto* old = before.find(change.object_id);
      const auto found = std::find_if(compiled.value().records.begin(),compiled.value().records.end(),
        [&](const auto& r){return r.objectId==change.object_id;});
      const bool haveNew = found!=compiled.value().records.end();
      if (old && haveNew) {
        if (*old != *found) delta.mutations.push_back({canvas::SceneMutationKind::kUpdate,change.object_id,*old,*found});
      } else if (haveNew) delta.mutations.push_back({canvas::SceneMutationKind::kInsert,change.object_id,std::nullopt,*found});
      else if (old) {
        // Local deletion bypasses the full compiler's pruning pass. Don't
        // retain serialized stroke bodies or mask storage after repeated undo.
        stampMetadata_.erase(change.object_id);
        preparedStamps_.erase(change.object_id);
        delta.mutations.push_back({canvas::SceneMutationKind::kRemove,change.object_id,*old,std::nullopt});
      }
    }
    return foundation::Result<canvas::CompiledSceneDelta>::success(std::move(delta));
  }
  bool prepareMaskStamp(const RuntimeSceneRecord& before,
      std::shared_ptr<const semantic::Operation> operation,std::size_t itemIndex,
      PendingSceneStampPreparation::Job& job,std::size_t maxSteps,std::uint64_t micros){
    const auto& item=std::get<semantic::AddEraseMasksOp>(operation->payload).items[itemIndex];
    if(!job.operation){
      job.operation=operation;job.before=before;job.body=sceneContentBody(before);
      for(const auto& mask:before.eraseMasks)job.masks.push_back(&mask);
      for(const auto& mask:item.masks)job.masks.push_back(&mask);
      std::sort(job.masks.begin(),job.masks.end(),[](auto a,auto b){return a->id<b->id;});
      job.hashes.reserve(job.masks.size());
      // Only a shared, immutable before-image can supply a prefix without
      // another walk over its geometry. A new ID can sort before an old one.
      const auto memo = stampMetadata_.find(before.objectId);
      if (memo != stampMetadata_.end() && memo->second.body == job.body &&
          memo->second.hashAfterMask.size() == before.eraseMasks.size() &&
          memo->second.masks.storage() == before.eraseMasks.storage()) {
        const auto& hashes = memo->second.hashAfterMask;
        while (job.mask < hashes.size() && job.masks[job.mask] == &before.eraseMasks[job.mask]) {
          job.hashes.push_back(hashes[job.mask++]);
        }
      }
      if (!job.hashes.empty()) {
        job.hash = job.hashes.back();
      } else {
        for (unsigned char c : job.body) job.hash = (job.hash ^ c) * 16777619U;
      }
    }
    // Exact immutable owners and pointees are part of the cursor, not just IDs.
    if(job.operation.get()!=operation.get()||job.operation.owner_before(operation)||operation.owner_before(job.operation))return false;
    if(job.before.content.shared()!=before.content.shared()||
       job.before.eraseMasks.storage()!=before.eraseMasks.storage()||
       job.before.properties!=before.properties||job.before.referenceGeometryDigest!=before.referenceGeometryDigest)return false;
    const auto began=std::chrono::steady_clock::now();
    for(std::size_t step=0;job.mask<job.masks.size()&&step<maxSteps;++step){
      if(std::chrono::steady_clock::now()-began>=std::chrono::microseconds(micros))return false;
      SceneMaskStamp stamp{job.hash};
      [[maybe_unused]] const auto previous = job.primitive;
      const bool done = stamp.advance(*job.masks[job.mask], job.primitive, 32);
      AXIOM_FRAME_TIMING_ADD(stamp_primitives, job.primitive - previous);
      AXIOM_FRAME_TIMING_ADD(stamp_calls, 1);
      AXIOM_FRAME_TIMING_ADD(stamp_bytes, stamp.bytes);
      job.hash = stamp.hash;
      if (done) {
        job.hashes.push_back(job.hash);
        ++job.mask;
        job.primitive = 0;
      }
    }
    job.ready=job.mask==job.masks.size();return job.ready;
  }
  void retainPreparedStamp(foundation::ObjectId id,const std::shared_ptr<PendingSceneStampPreparation::Job>& job){preparedStamps_[id]=job;}
 private:
  mutable std::unordered_map<foundation::ObjectId,std::weak_ptr<PendingSceneStampPreparation::Job>,foundation::ObjectIdHash> preparedStamps_;
  struct StampMetadata final {
    std::string body;
    canvas::scene::SharedVector<semantic::EraseMaskRecord> masks;
    std::vector<std::uint32_t> hashAfterMask;
    bool fromPreparedJob = false;
  };
  mutable std::unordered_map<foundation::ObjectId,StampMetadata,foundation::ObjectIdHash> stampMetadata_;
  template<class Record>
  std::uint32_t memoizedContentGeneration(Record& record, semantic::SemanticGeneration generation) const {
    constexpr bool fullProjection = std::is_same_v<Record, canvas::scene::InspectionRecord>;
    auto body = sceneContentBody(record);
    const auto hashBytes=[](std::uint32_t hash,std::string_view text){for(unsigned char byte:text){hash^=byte;hash*=16777619U;}return hash;};
    if constexpr (fullProjection) {
      if (record.eraseMasks.empty()) {
        stampMetadata_.erase(record.objectId);
        const auto hash = hashBytes(2166136261U, body);
        return hash ? hash : 1U;
      }
    }
    auto& memo = stampMetadata_[record.objectId];
    if constexpr (!fullProjection) {
      if (const auto prepared = preparedStamps_.find(record.objectId); prepared != preparedStamps_.end()) {
        const auto job = prepared->second.lock();
        preparedStamps_.erase(prepared);
        if (job && job->ready && job->body == body && job->masks.size() == record.eraseMasks.size() &&
            std::equal(job->masks.begin(), job->masks.end(), std::as_const(record.eraseMasks).begin(),
                       [](const auto* planned, const auto& actual) { return *planned == actual; })) {
          memo = {std::move(body), record.eraseMasks, job->hashes, true};
          return job->hash ? job->hash : 1U;
        }
      }
    }
    [[maybe_unused]]std::uint64_t compared=0,primitives=0,serialized=0,bytes=0;
    std::size_t prefix=0;
    const auto storage = [&] {
      if constexpr (fullProjection) return decltype(memo.masks.storage()){};
      else return record.eraseMasks.storage();
    }();
    // Full recovery can reuse hashes from the same canonical fields. Keep
    // the full hash independent of the separately sliced preparation path.
    if (memo.body == body && (!fullProjection || !memo.fromPreparedJob)) {
      if constexpr (!fullProjection) {
        const auto known = memo.masks.storage();
        if (storage.get() == known.get() && !storage.owner_before(known) &&
            !known.owner_before(storage)) {
          prefix = record.eraseMasks.size();
        }
      }
      while (prefix < std::min(memo.masks.size(), record.eraseMasks.size())) {
        ++compared;const auto& old=std::as_const(memo.masks)[prefix];const auto& next=std::as_const(record.eraseMasks)[prefix];
        if(old.id!=next.id||old.geometry.index()!=next.geometry.index())break;
        const bool equal=std::visit([&](const auto& a){using T=std::decay_t<decltype(a)>;const auto& b=std::get<T>(next.geometry);
          if constexpr(requires{a.segments;})return a.segments.size()==b.segments.size()&&std::equal(a.segments.begin(),a.segments.end(),b.segments.begin(),[&](const auto& x,const auto& y){++primitives;return x==y;});
          else return a.path.fill_rule==b.path.fill_rule&&a.path.commands.size()==b.path.commands.size()&&std::equal(a.path.commands.begin(),a.path.commands.end(),b.path.commands.begin(),[&](const auto& x,const auto& y){++primitives;return x==y;});
        },old.geometry);if(!equal)break;++prefix;
      }
    }
    const auto maskCount = record.eraseMasks.size();
    auto hash = prefix ? memo.hashAfterMask[prefix - 1] : hashBytes(2166136261U, body);
    std::vector<std::uint32_t> updatedHashes;
    if (prefix < maskCount) {
      updatedHashes.reserve(maskCount);
      updatedHashes.insert(updatedHashes.end(), memo.hashAfterMask.begin(),
                           memo.hashAfterMask.begin() + prefix);
      for (std::size_t i = prefix; i < maskCount; ++i) {
        SceneMaskStamp stamp{hash};
        std::size_t cursor = 0;
        stamp.advance(std::as_const(record.eraseMasks)[i], cursor, std::numeric_limits<std::size_t>::max());
        bytes += stamp.bytes;
        ++serialized;
        hash = stamp.hash;
        updatedHashes.push_back(hash);
      }
    }
    const auto retainedMasks = [&] {
      if constexpr (fullProjection) {
        // A full rebuild hashes prepared records independently. Keep their
        // immutable storage only after checking every canonical field.
        if (prefix == maskCount && memo.masks.size() == maskCount) return memo.masks;
        if (memo.fromPreparedJob && memo.masks == record.eraseMasks) return memo.masks;
        return canvas::scene::SharedVector(std::move(record.eraseMasks));
      } else {
        return record.eraseMasks;
      }
    }();
    if (prefix < maskCount) memo.hashAfterMask = std::move(updatedHashes);
    else memo.hashAfterMask.resize(prefix);
    memo.body = std::move(body);
    memo.fromPreparedJob = prefix != 0 && memo.fromPreparedJob;
    memo.masks = retainedMasks;
    G5_OBSERVE(g5::Kind::Counter,g5::Tag::mask_scene,false,3,g5::word(record.objectId,0),g5::word(record.objectId,1),generation.value(),
      reinterpret_cast<std::uintptr_t>(storage.get()),prefix,compared,primitives,serialized,bytes,hash);
    (void)generation;return hash?hash:1U;
  }
  mutable std::unordered_map<foundation::ObjectId, std::uint32_t,
                             foundation::ObjectIdHash> renderSlots_;
  mutable std::unordered_map<foundation::ObjectId, std::uint32_t,
                             foundation::ObjectIdHash> hitSlots_;
  mutable std::unordered_set<std::uint32_t> renderSlotsUsed_;
  mutable std::unordered_set<std::uint32_t> hitSlotsUsed_;
};
bool preparePendingMaskStamps(canvas::ISemanticSceneCompiler& base,
 const std::vector<RuntimeSceneRecord>& proofs,std::shared_ptr<const semantic::Operation> operation,
 PendingSceneStampPreparation& state,std::size_t steps,std::uint64_t micros){
 auto* compiler=dynamic_cast<EditingSceneCompiler*>(&base);
 if(!compiler||!operation||!std::holds_alternative<semantic::AddEraseMasksOp>(operation->payload)){state.failed=true;return false;}
 if(!state.operation||state.operation.get()!=operation.get()||state.operation.owner_before(operation)||operation.owner_before(state.operation))state=PendingSceneStampPreparation{};
 if(!state.operation)state.operation=operation;
 const auto& items=std::get<semantic::AddEraseMasksOp>(operation->payload).items;
 if(state.target>=items.size())return true;
 const auto proof=std::find_if(proofs.begin(),proofs.end(),[&](const auto& p){return p.objectId==items[state.target].object_id;});
 if(proof==proofs.end()){state.failed=true;return false;}
 if(state.jobs.size()==state.target)state.jobs.push_back(std::make_shared<PendingSceneStampPreparation::Job>());
 auto& job=state.jobs[state.target];
 if(compiler->prepareMaskStamp(*proof,operation,state.target,*job,steps,micros)){compiler->retainPreparedStamp(proof->objectId,job);++state.target;}
 return state.target==items.size();
}
}  // namespace canvas::interaction

namespace {
constexpr std::uint64_t kFnvOffset = 1469598103934665603ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

std::uint64_t hashBytes(std::uint64_t hash, const void* data, std::size_t size) noexcept {
  const auto* bytes = static_cast<const std::uint8_t*>(data);
  for (std::size_t i = 0; i < size; ++i) {
    hash ^= bytes[i];
    hash *= kFnvPrime;
  }
  return hash;
}

template <typename T>
std::uint64_t hashValue(std::uint64_t hash, const T& value) noexcept {
  return hashBytes(hash, &value, sizeof(value));
}

std::int64_t quantize(double value) noexcept {
  return static_cast<std::int64_t>(std::llround(value * 1000.0));
}

std::uint64_t hashOutline(const std::vector<canvas::ink::reference::StrokeOutlinePoint>& outline) noexcept {
  auto hash = kFnvOffset;
  for (const auto& point : outline) {
    const auto x = quantize(point.x);
    const auto y = quantize(point.y);
    hash = hashValue(hash, x);
    hash = hashValue(hash, y);
  }
  return hash;
}

std::uint64_t hashCompactKnots(const std::vector<canvas::foundation::InkKnot>& knots) noexcept {
  auto hash = kFnvOffset;
  for (const auto& knot : knots) {
    hash = hashValue(hash, knot.x);
    hash = hashValue(hash, knot.y);
    hash = hashValue(hash, knot.pressure);
  }
  return hash;
}

canvas::foundation::WorldRect transformedBounds(
    const canvas::foundation::WorldRect& bounds,
    const canvas::semantic::Transform2D& transform) noexcept {
  const std::array<canvas::foundation::WorldPoint, 4> corners{{
      {static_cast<float>(transform.a * bounds.left + transform.c * bounds.top + transform.tx),
       static_cast<float>(transform.b * bounds.left + transform.d * bounds.top + transform.ty)},
      {static_cast<float>(transform.a * bounds.right + transform.c * bounds.top + transform.tx),
       static_cast<float>(transform.b * bounds.right + transform.d * bounds.top + transform.ty)},
      {static_cast<float>(transform.a * bounds.right + transform.c * bounds.bottom + transform.tx),
       static_cast<float>(transform.b * bounds.right + transform.d * bounds.bottom + transform.ty)},
      {static_cast<float>(transform.a * bounds.left + transform.c * bounds.bottom + transform.tx),
       static_cast<float>(transform.b * bounds.left + transform.d * bounds.bottom + transform.ty)},
  }};
  canvas::foundation::WorldRect result{corners[0].x, corners[0].y, corners[0].x, corners[0].y};
  for (const auto& corner : corners) {
    result.left = std::min(result.left, corner.x);
    result.top = std::min(result.top, corner.y);
    result.right = std::max(result.right, corner.x);
    result.bottom = std::max(result.bottom, corner.y);
  }
  return result;
}
canvas::foundation::WorldRect interactionBounds(const canvas::RuntimeSceneRecord& record) noexcept {
  return (record.kind==canvas::semantic::ObjectKind::kSection || canvas::interaction::usesDerivedAppearance(record.properties))?transformedBounds(record.geometryBounds,record.transform):record.worldBounds;
}


canvas::foundation::WorldRect viewBounds(
    const canvas::foundation::WorldRect& world,
    const canvas::interaction::ViewportGesture& viewport) noexcept {
  const float scale = viewport.scale > 0.0F && std::isfinite(viewport.scale)
      ? viewport.scale : 1.0F;
  return {world.left * scale + viewport.translationX,
          world.top * scale + viewport.translationY,
          world.right * scale + viewport.translationX,
          world.bottom * scale + viewport.translationY};
}

}  // namespace

namespace canvas::interaction {

CanvasEditingRuntime::CanvasEditingRuntime(render::ViewId viewId)
    : input_(std::make_unique<input::InputRouter>()),
      ink_(std::make_unique<ink::InkEngine>(ink::BrushDescriptor{1.0F})),
      preview_(std::make_unique<ink::PreviewModel>()),
      interaction_(std::make_unique<interaction::InteractionRuntime>(
          *this, *this, *this, *this, *this,static_cast<TextEditPort*>(this))),
      lifecycle_(std::make_unique<render::SurfaceLifecycle>(render::SurfaceSnapshot{
          viewId, render::SurfaceGeneration{1},
          render::MetricsGeneration{1},
          render::SurfaceMetrics{1.0F, 1.0F, 1, 1, 1.0F, 1.0F}})),
      tracker_(std::make_unique<render::PresentationTracker>(*lifecycle_)),
      coordinator_(std::make_unique<interaction::CanvasInteractionCoordinator>()),
      dispatchRuntime_(*this),
      viewportController_(std::make_unique<interaction::ViewportInteractionController>()),
      appBinding_(std::make_unique<render::RuntimeAppBinding>(
          viewId, render::SurfaceProfile{
              {"cpu-raster", render::RenderTargetKind::kCpuRaster,
               render::RenderTargetBackend::kRaster,
               render::RenderTargetFormat::kRgba8888,
               {1.0F, 1.0F, 1U, 1U, 1.0F, 1.0F},
               {false, false, false, true, false, false}},
              std::make_unique<render::RasterSkiaSurfaceProvider>()})),
      viewId_(viewId),
      runtimeSceneHost_(std::make_unique<canvas::Scene>(
          std::make_unique<canvas::DirectRenderScene>(),
          std::make_unique<canvas::UniformGridSpatialIndex>())),
      sceneBinding_(std::make_unique<canvas::SceneBinding>(*runtimeSceneHost_)),
      sceneCoordinator_(std::make_unique<canvas::IncrementalRuntimeCoordinator>(*sceneBinding_)),
      sceneCompiler_(std::make_unique<EditingSceneCompiler>()),
      history_(*this), ownerThread_(std::this_thread::get_id()) {
  appBinding_->setSessionCancelSink(this);
  sceneCoordinator_->setDeferredConnectorRouting(true);
  history_.setIntentSubmitter(this, [](void* context, std::span<const semantic::Operation> operations,
      std::span<const HistoryExpectation> expectations, EditorHistory::IntentCommit commit,
      void* commitContext) {
    return static_cast<CanvasEditingRuntime*>(context)->submitHistoryIntent(
        operations, expectations, commit, commitContext);
  });
}

void CanvasEditingRuntime::bindResourceServices(
    render::ImageResourceResolver* images,
    text::RichTextLayoutService* textService) noexcept {
  ++presentationResourceEpoch_;exactDemand_.reset();
  imageResolver_ = images;
  skiaRenderer_.setImageResolver(images);
  previewRenderer_.setImageResolver(images);
  textLayoutService_ = textService;
  if (sceneCoordinator_ != nullptr) sceneCoordinator_->setTextLayoutService(textService);
}

std::optional<semantic::ResourceId> CanvasEditingRuntime::initialTextFont() const noexcept {
  if (managedTextDefault_ && semantic::internal::resolveFontResource(*resourceManifestPort_, *managedTextDefault_))
    return managedTextDefault_;
  return TextEditPort::initialTextFont();
}

void CanvasEditingRuntime::setManagedTextDefault(semantic::ResourceId font) noexcept {
  managedTextDefault_ = font;
  if (textLayoutService_) textLayoutService_->setPresentationFont(font);
  refreshResourceManifestServices();
}

void CanvasEditingRuntime::refreshResourceManifestServices() noexcept {
  if (textLayoutService_ != nullptr && resourceManifestPort_ != nullptr) {
    const auto registerFont = [&](const semantic::ResourceManifestEntry& entry) {
      textLayoutService_->registerFont({entry.resource_id, entry.content_hash.substr(7U),
          fontCollectionIndex(entry.metadata), semantic::fontFallbackResource(entry.metadata)});
    };
    textLayoutService_->clearFonts();
    for (const auto& entry : resourceManifestPort_->entries)
      if (entry.resource_kind == semantic::ResourceKind::kFont) registerFont(entry);
    if (managedTextDefault_) {
      for (const auto& font : semantic::internal::managedFonts()) {
        if (semantic::internal::resolveFontResource(*resourceManifestPort_, font.entry.resource_id) == &font.entry)
          registerFont(font.entry);
      }
    }
  }
  (void)refreshResourceDerivedState();
}

bool CanvasEditingRuntime::refreshResourceDerivedState(bool restoredResourcesReady) noexcept {
  if (closed_ || std::this_thread::get_id() != ownerThread_) return false;
  resourceSceneInvalid_ = true;
  ++presentationResourceEpoch_;exactDemand_.reset();
  // ResourceProvider generations are external to the semantic Scene. Refresh
  // the renderer-owned resource epoch as well, so retained navigation image
  // tiles cannot outlive a replaced image/font payload.
  skiaRenderer_.setImageResolver(imageResolver_);
  previewRenderer_.setImageResolver(imageResolver_);
  // Startup fonts do not affect verified resource-free shapes or Frame boundaries.
  // Never carry an anchored layout, changed manifest or prior generation
  // through a resource epoch change without measuring the entire graph.
  if (themeSceneBasis_ && resourceManifestPort_ && semanticObjects_.designState() &&
      (semanticObjects_.size() == 1 || (semanticObjects_.size() == 3 &&
       semanticObjects_.designState()->document_identities.size() == 3)) &&
      semanticObjects_.designState()->ranges.empty() &&
      resourceManifestPort_->entries.empty() && resourceManifestPort_->retired_entries.empty() &&
      themeSceneBasis_->manifest == resourceManifestPort_ &&
      themeSceneBasis_->manifestRevision == resourceManifestPort_->manifest_revision &&
      themeSceneBasis_->document == documentId_ && themeSceneBasis_->generation == semanticGeneration_.current() &&
      themeSceneBasis_->ordinal == canonicalCommitOrdinal() && runtimeSceneHost_ && sceneCoordinator_ &&
      runtimeSceneHost_->semanticGeneration() == semanticGeneration_.current() &&
      sceneCoordinator_->runtimeScene().generation() == semanticGeneration_.current() &&
      !sceneCoordinator_->publicationGate_.transactionActive && !historyPublicationPending_ &&
      !explicitIntentActive_ && !publicationCallbackActive_) {
    retainThemeSceneBasis();
    resourceSceneInvalid_ = false;
    canonicalPresentationDirty_ = true;
    return true;
  }
  // The restored flat Frame graph has no font or image dependencies.
  if (restoredFrameCurrent()) {
    resourceSceneInvalid_ = false;
    canonicalPresentationDirty_ = true;
    return true;
  }
  if (semanticObjects_.designState() || !runtimeSceneHost_ || !sceneCoordinator_ ||
      runtimeSceneHost_->semanticGeneration() != semanticGeneration_.current() ||
      sceneCoordinator_->runtimeScene().generation() != semanticGeneration_.current()) return false;
  if (sceneCoordinator_ != nullptr && textLayoutService_ != nullptr) {
    const auto refreshed = sceneCoordinator_->refreshTextResources();
    if (!refreshed) return false;
  }
  if (restoredResourcesReady && semanticObjects_.size() && semanticObjects_.size() <= kMaxOverviewObjects)
    restoredOverviewOpportunities_ = kMaxOverviewOpportunities;
  resourceSceneInvalid_ = false;
  canonicalPresentationDirty_ = true;
  return true;
}

bool CanvasEditingRuntime::registerInputSource(input::InputSourceId source,
                                               std::string_view platform) noexcept {
  return !closed_ && appBinding_ != nullptr && appBinding_->registerInputSource({source, std::string(platform)});
}

bool CanvasEditingRuntime::resourceRetirementPending() const noexcept {
  std::lock_guard lock(previewProviderMutex_);
  return skiaRenderer_.resourceRetirementPending() || previewRenderer_.resourceRetirementPending();
}

void CanvasEditingRuntime::serviceResourceRetirements(render::ResourceServiceMode mode) noexcept {
  std::lock_guard lock(previewProviderMutex_);
  skiaRenderer_.serviceResourceRetirements(mode);
  previewRenderer_.serviceResourceRetirements(mode);
}

void CanvasEditingRuntime::close() noexcept {
  // The owner-created first Frame request holds borrowed plans and Scene
  // preparations until its synchronous call unwinds. Reentrant close must
  // not invalidate those borrows or destroy the owner.
  if (emptyFrameRequestActive_ || frameRecoveryActive_ || frameCompensationActive_ || designIdReserved()) return;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
  canvas::qualification::deactivateGroup(fc08Qualification_.get());
#endif
  if (closed_) return;
  sectionTitleEditor_.reset();
  skiaRenderer_.retireAllCpuPendingHandoffs();
  clearAppearancePreview();
  abortExplicitIntent();
  acceptedAdoptionEvidence_.reset();
  cancelConnectorRouting();
  if (surfaceTransitionActive_) {
    surfaceAbortRequested_ = true;
    surface_.available = false;
    closed_ = true;
    exactDemand_.reset();
    frameCoordinator_.close();
    return;
  }
  pendingCanonicalProvider_.reset();
  pendingPreviewProvider_.reset();
  cancelDisplayDemands();
  cancelAllPointers();
  cpuPending_.reset();
  {
    std::lock_guard providerLock(previewProviderMutex_);
    std::lock_guard stateLock(previewStateMutex_);
    if (previewController_) (void)previewController_->cancel();
    if (previewProvider_) previewProvider_->setOverlayVisible(false);
    previewRenderer_.closeCompactResources();
    skiaRenderer_.closeCompactResources();
  }
  exactDemand_.reset();
  frameCoordinator_.close();
  surface_.available = false;
  closed_ = true;
}

bool CanvasEditingRuntime::unregisterInputSource(input::InputSourceId source,
                                                  std::uint64_t sequence,
                                                  std::uint64_t timestampNs) noexcept {
  return appBinding_ != nullptr &&
      appBinding_->unregisterInputSource(source, sequence, timestampNs);
}

interaction::DispatchMode CanvasEditingRuntime::dispatchMode() const noexcept {
  if (selectionMode_) return interaction::DispatchMode::kSelection;
  if (creationMode_ || creationActive()) return interaction::DispatchMode::kCreation;
  if (panTool_) return interaction::DispatchMode::kPan;
  if (toolMode_ == ToolMode::kObjectEraser) return interaction::DispatchMode::kObjectEraser;
  if (toolMode_ == ToolMode::kPartialEraser) return interaction::DispatchMode::kPartialEraser;
  return interaction::DispatchMode::kBrush;
}

bool CanvasEditingRuntime::selection(const input::PointerSample& sample,
                                  std::uint64_t) noexcept {
  // Selection releases may legitimately reject their canonical commit (for
  // example when the operation-id frontier is exhausted) while the platform
  // input batch itself remains accepted.  The pre-dispatch Host path ignored
  // that commit result; keep the same boundary after routing through the
  // shared Runtime so a rejected no-op release cannot poison the input lane.
  if (!sample.predicted) {
    (void)acquisitionPointer(sample);
  }
  return true;
}

bool CanvasEditingRuntime::creation(const input::PointerSample& sample,
                                 std::uint64_t) noexcept {
  return sample.predicted || creationPointer(sample.key, sample.phase, sample.x, sample.y,sample.capabilities.tool==input::PointerTool::kFinger);
}

bool CanvasEditingRuntime::pan(const input::PointerSample& sample,
                            std::uint64_t) noexcept {
  if (!sample.key.valid()) return false;
  const auto session = sample.key;
  if (sample.phase == input::PointerPhase::kDown) {
    panPointers_[session] = {sample.x, sample.y};
    return true;
  }
  if (sample.phase == input::PointerPhase::kMove) {
    const auto it = panPointers_.find(session);
    if (it == panPointers_.end()) return true;
    const float dx = sample.x - it->second.first;
    const float dy = sample.y - it->second.second;
    if ((dx != 0.0F || dy != 0.0F) && !applyViewportNavigation(
            {interaction::ViewportNavigationKind::kWheelPan, -dx, -dy,
             sample.x, sample.y, 1.0F})) return false;
    it->second = {sample.x, sample.y};
    return true;
  }
  if (sample.phase == input::PointerPhase::kUp ||
      sample.phase == input::PointerPhase::kCancel) {
    panPointers_.erase(session);
  }
  return true;
}

bool CanvasEditingRuntime::brush(const input::PointerSample& sample,
                              std::uint64_t session) noexcept {
  if (!sample.key.valid()) return false;
  return brushBatch(std::span<const input::PointerSample>(&sample, 1U), session);
}

bool CanvasEditingRuntime::brushBatch(
    std::span<const input::PointerSample> samples,
    std::uint64_t session) noexcept {
  if (samples.empty()) return false;
  if(transientTrails_.trails().contains(session)||
      (samples.front().phase==input::PointerPhase::kDown&&inkBrushConfig_&&inkBrushConfig_->family==foundation::InkFamily::kLaser)){
    const auto now=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    if(samples.front().phase==input::PointerPhase::kDown){
        if(!transientTrails_.begin(session,*inkBrushConfig_)||!previewController_||!previewProvider_||!previewController_->begin(1,session,1,previewProvider_->generation()))return false;
    }
    const auto lastTime=samples.back().timestampNs;
    for(const auto& sample:samples){
        if(sample.phase==input::PointerPhase::kCancel){transientTrails_.cancel(session);if(previewController_&&previewProvider_)(void)previewController_->retireSession(session,previewProvider_->generation());return true;}
        if(sample.predicted)continue;
        if(sample.phase==input::PointerPhase::kUp){(void)transientTrails_.end(session);continue;}
        const auto delta=lastTime>=sample.timestampNs?lastTime-sample.timestampNs:0;
        auto sampleTime=now>delta?now-delta:0;
        const auto& retained=transientTrails_.trails().at(session).points;
        if(!retained.empty())sampleTime=std::max(sampleTime,retained.back().time);
        if(!transientTrails_.append(session,sample.x,sample.y,sampleTime))return false;
    }
    advanceLaserPresentation(now);return true;
  }
  displayInputKey_=samples.front().key;
  if (samples.front().phase == input::PointerPhase::kDown) {
    if(!reservePendingLocal(samples.front().key,"brush"))return false;
    const auto loaded=brushCatalog_.loadDefault(selectedBrushProfile_,selectedBrushRevision_);
    if(!loaded||!beginBrushSession(session,loaded.package,0x4500ULL+session))return false;
  }
  std::vector<ink::BrushSample> confirmed;
  std::vector<ink::BrushSample> predicted;
  confirmed.reserve(samples.size());
  for (const auto& sample : samples) {
    if (sample.phase == input::PointerPhase::kCancel) break;
    const ink::BrushSample point{sample.x, sample.y, sample.pressure,
                                 sample.capabilities.pressure, sample.sequence,sample.timestampNs,sample.capabilities.pressure,sample.phase==input::PointerPhase::kUp};
    if (sample.predicted) predicted.push_back(point);
    else {
      // A confirmed observation replaces the preceding speculative tail.
      predicted.clear();
      confirmed.push_back(point);
    }
  }
  if ((!confirmed.empty() || !predicted.empty()) &&
      !appendBrushSamples(session, confirmed, predicted, false)) return false;
  const auto& last = samples.back();
  if (!last.predicted && last.phase == input::PointerPhase::kUp)
    return finishBrushSession(session);
  if (!last.predicted && last.phase == input::PointerPhase::kCancel)
    return cancelBrushSession(session);
  return true;
}

bool CanvasEditingRuntime::eraser(const input::PointerSample& sample,
                               std::uint64_t session) noexcept {
  if (!sample.key.valid()) return false;
  displayInputKey_=sample.key;
  if (sample.phase == input::PointerPhase::kDown && !sample.predicted &&
      !eraserBegin(session)) return false;
  // Pointer-up is terminal control. The last rendered move already owns the
  // retained eraser trace; sampling the up coordinate here would extend the
  // committed mask after the preview has stopped and cause a visible jump.
  if (sample.phase != input::PointerPhase::kCancel &&
      sample.phase != input::PointerPhase::kUp &&
      !eraserSample(session, sample.x, sample.y, true)) return false;
  if (sample.phase == input::PointerPhase::kUp && !sample.predicted) {
    const auto finished = eraserFinish(session);
    return finished;
  }
  if (sample.phase == input::PointerPhase::kCancel && !sample.predicted) {
    (void)eraserCancel(session);
  }
  return true;
}

bool CanvasEditingRuntime::cancel(interaction::DispatchMode mode,
                               const input::PointerSample& sample,
                               std::uint64_t session) noexcept {
  if (!sample.key.valid()) return false;
  switch (mode) {
    case interaction::DispatchMode::kBrush:
      return cancelBrushSession(session);
    case interaction::DispatchMode::kObjectEraser:
    case interaction::DispatchMode::kPartialEraser:
      return eraserCancel(session);
    case interaction::DispatchMode::kSelection:
      if (selectionMode_) {
        auto cancelled=sample;cancelled.phase=input::PointerPhase::kCancel;
        (void)acquisitionPointer(cancelled);
      }
      return true;
    case interaction::DispatchMode::kCreation:
      creations_.erase(sample.key);
    creationClickOrigins_.erase(sample.key);creationSiblingPrototypes_.erase(sample.key);
      creationFences_.erase(sample.key);
      if (creations_.empty() && !selectionTransformActive() && !regionSelectionActive()) (void)clearTransientOverlay();
      canonicalPresentationDirty_ = true;
      return true;
    case interaction::DispatchMode::kPan:
      panPointers_.erase(sample.key);
      return true;
  }
  return false;
}

bool CanvasEditingRuntime::beginStroke(std::uint64_t strokeId) noexcept {
  if (std::this_thread::get_id() != ownerThread_ || publicationCallbackActive_) return false;
  strokeStartNs_ = 0;
  return ink_->begin(strokeId) && preview_->begin(strokeId) &&
         interaction_->startSession(strokeId);
}

bool CanvasEditingRuntime::beginStroke(const input::PointerKey& key, std::uint64_t strokeId) noexcept {
  if (std::this_thread::get_id() != ownerThread_ || publicationCallbackActive_) return false;
  if (!key.valid() || keyedStrokeIds_.contains(key)) return false;
  if (!ink_->begin(key, strokeId) || !preview_->beginKeyed(strokeId) ||
      !interaction_->startSession(key, strokeId)) return false;
  keyedStrokeIds_.emplace(key, strokeId);
  return true;
}

bool CanvasEditingRuntime::accept(const input::PointerSampleBatch& batch,
                               std::uint64_t observationTimeNs) {
  if (batch.samples.empty() ||
      input_->dispatch(batch) != input::DispatchDisposition::kDelivered) {
    return false;
  }
  if (interaction_->textSession() && interaction_->textSession()->read().phase != runtime::TextPhase::kClosed) return true;
  std::vector<ink::StrokePoint> confirmed;
  std::vector<ink::StrokePoint> predicted;
  confirmed.reserve(batch.samples.size());
  predicted.reserve(batch.samples.size());
  bool viewportContactsChanged = false;
  for (const auto& sample : batch.samples) {
    // Legacy/native ingress may omit phase on already-open sessions. Only
    // feed contacts into the coordinator once a down has established them or
    // the runtime already owns the key; otherwise preserve the keyed ink
    // session's existing append behavior.
    const bool trackedContact = sample.key.valid() &&
        (sample.phase == input::PointerPhase::kDown || coordinator_->hasContact(sample.key));
    interaction::InteractionRoutingResult routing{};
    if (trackedContact) {
      routing = coordinator_->route(sample, *viewportController_);
      if (routing.becameViewport) {
        for (const auto& key : routing.cancelPointers) {
          const auto existing = keyedStrokeIds_.find(key);
          if (existing == keyedStrokeIds_.end()) continue;
          (void)ink_->cancel(key);
          (void)preview_->cancelKeyed(existing->second);
          (void)interaction_->cancel(key, existing->second);
          keyedStrokeIds_.erase(existing);
        }
      }
      if (routing.viewportClaimed) viewportContactsChanged = true;
      if (routing.endedViewport) viewportController_->endGesture();
      if (routing.cancelsInk && sample.phase != input::PointerPhase::kUp &&
          keyedStrokeIds_.contains(sample.key)) {
        const auto ignoredStroke = keyedStrokeIds_.at(sample.key);
        (void)ink_->cancel(sample.key);
        (void)preview_->cancelKeyed(ignoredStroke);
        (void)interaction_->cancel(sample.key, ignoredStroke);
        keyedStrokeIds_.erase(sample.key);
      }
    }
    const input::PointerSample contentSample = trackedContact ? routing.routedSample : sample;
    baselineTrace_.push_back({contentSample.sequence, contentSample.timestampNs,
                              sample.x, sample.y, contentSample.x, contentSample.y,
                              contentSample.pressure,
                              contentSample.key, contentSample.phase});
    baselineViewport_.push_back({contentSample.sequence, coordinator_->viewportClaimed(),
                                 viewportController_->state().scale,
                                 viewportController_->state().translationX,
                                 viewportController_->state().translationY});
    if (trackedContact && !routing.routesToInk) continue;
    const ink::StrokePoint point{contentSample.x, contentSample.y,
                                 contentSample.pressure};
    if (sample.predicted) {
      predicted.push_back(point);
    } else {
      if (!ink_->append(contentSample)) return false;
      confirmed.push_back(point);
    }
  }
  if (confirmed.empty() && predicted.empty()) {
    if (viewportContactsChanged) {
      const auto viewportSamples = coordinator_->viewportSamples();
      if (viewportSamples.size() >= 2U &&
          !viewportController_->updateGesture(viewportSamples[0], viewportSamples[1])) return false;
    }
    hud_.batch = batch.samples.size();
    return true;
  }
  const auto keyed = batch.samples.front().key;
  if (keyed.valid()) {
    const auto it = keyedStrokeIds_.find(keyed);
    if (it == keyedStrokeIds_.end() || !preview_->updateKeyed(it->second, confirmed, predicted)) return false;
  } else if (!preview_->update(confirmed, predicted)) return false;
  if (viewportContactsChanged) {
    const auto viewportSamples = coordinator_->viewportSamples();
    if (viewportSamples.size() >= 2U &&
        !viewportController_->updateGesture(viewportSamples[0], viewportSamples[1])) return false;
  }
  const auto firstNs = batch.samples.front().timestampNs;
  const auto lastNs = batch.samples.back().timestampNs;
  strokeStartNs_ = strokeStartNs_ == 0 ? firstNs : strokeStartNs_;
  hud_.batch = batch.samples.size();
  hud_.sampleHz = batch.samples.size() > 1 && lastNs > firstNs
                      ? static_cast<double>(batch.samples.size() - 1) * 1'000'000'000.0 /
                            static_cast<double>(lastNs - firstNs)
                      : 0.0;
  hud_.queueAgeMs = observationTimeNs >= lastNs
                        ? static_cast<double>(observationTimeNs - lastNs) / 1'000'000.0
                        : 0.0;
  hud_.inkMs = observationTimeNs >= strokeStartNs_
                   ? static_cast<double>(observationTimeNs - strokeStartNs_) / 1'000'000.0
                   : 0.0;
  if (keyed.valid()) {
    const auto* state = preview_->snapshot(keyedStrokeIds_.at(keyed));
    hud_.previewRevision = state == nullptr ? 0 : state->revision;
    hud_.predictionDepth = state == nullptr ? 0 : state->predicted.size();
  } else {
    hud_.previewRevision = preview_->snapshot().revision;
    hud_.predictionDepth = preview_->snapshot().predicted.size();
  }
  return true;
}

bool CanvasEditingRuntime::acceptPlatformBatch(const input::PlatformPointerBatch& batch,
                                               std::uint64_t observationTimeNs,
                                               bool platformPresentedInk) {
  G5_SCOPE(g5Scope,g5::Tag::input,g5::Purpose::none);

  if (closed_ || surfaceTransitionActive_ || !surface_.available || std::this_thread::get_id() != ownerThread_ ||
      publicationCallbackActive_) return false;
  (void)observationTimeNs;
  if (batch.samples.empty()) return false;
  if (platformPresentedInk && (dispatchMode() != DispatchMode::kBrush ||
      (inkBrushConfig_ && inkBrushConfig_->family == foundation::InkFamily::kLaser))) return false;
  // Platform-owned ink can arrive as a complete stroke or successive live batches.
  // Run the same BrushSession and Operation path without a second live layer.
  struct PreviewScope {
    bool& current;
    bool previous;
    ~PreviewScope() { current = previous; }
  } previewScope{platformPresentedInk_, std::exchange(platformPresentedInk_, platformPresentedInk)};
  if(pendingHistoryBarrier()&&!panTool_&&!batch.samples.empty()&&batch.samples.front().phase==input::PointerPhase::kDown)return false;
  exactDemand_.reset();
  const auto source = batch.samples.front().source;
  if (appBinding_ == nullptr) return false;
  if (!appBinding_->hasInputSource(source)) {
    if (appBinding_->isRetiredInputSource(source)) return false;
    if (!appBinding_->registerInputSource({source, "platform"})) return false;
  }
  const auto routed = appBinding_->submit(source, batch);
  G5_OBSERVE(g5::Kind::Admission,g5::Tag::input_result,true,routed.accepted,routed.terminalCancel);
#if defined(AXIOM_G5_UR0_DIAGNOSTICS)
  if(g5::enabled())for(const auto& point:routed.normalized.samples)g5::emit(g5::Kind::Stage,g5::Tag::pointer_identity,{point.key.source,point.key.pointer,point.key.generation,point.sequence,point.timestampNs,static_cast<unsigned>(point.phase),point.predicted},true);
#endif
  if (!routed.accepted && !routed.terminalCancel) { AXIOM_ANDROID_DIAG("ingress rejected samples=%zu", routed.normalized.samples.size()); return false; }
  if (imageCropPointer_) {
    // Retain normal ingress identities, then give Crop exclusive ownership.
    const auto consume = imageCropPointer_;
    for (const auto& sample : routed.normalized.samples) consume(sample);
    return routed.accepted || routed.terminalCancel;
  }
  std::vector<input::PointerSample> routedSamples;
  routedSamples.reserve(routed.normalized.samples.size());
  for (const auto& sample : routed.normalized.samples)
    if (panTool_||(selectionMode_&&selectionAcquisitionMode_!=runtime::CanvasSelectionMode::kPoint)||
        selectedObjectCount()>1U||!shapeExpandPointer(sample)) routedSamples.push_back(sample);
  if (routed.terminalCancel) shapeExpandPointerKeys_.clear();
  // Normalize/retire full pointer identities even while the text editor owns input.
  if(textTool_ || (interaction_->textSession() && interaction_->textSession()->read().phase!=runtime::TextPhase::kClosed) || !textPointerKeys_.empty()){
    for(const auto& sample:routedSamples)(void)textPointer(sample);
    if(routed.terminalCancel){textPointerKeys_.clear();textCreation_.reset();}
    return routed.accepted || routed.terminalCancel;
  }
  if (selectionMode_ || creationMode_ || creationActive() || panTool_) {
    bool viewportContactsChanged = false;
    for (const auto& sample : routedSamples) {
      if (!sample.key.valid()) continue;
      if(!sample.predicted&&sample.capabilities.tool!=input::PointerTool::kFinger&&tablePointer(sample.key,sample.phase,sample.x,sample.y))continue;
      if (selectionMode_ && (sample.capabilities.tool==input::PointerTool::kFinger ||
          coordinator_->hasContact(sample.key))) {
        const auto routing=coordinator_->route(sample);
        for (const auto& key:routing.cancelPointers) {
          auto cancelSample=sample;cancelSample.key=key;cancelSample.phase=input::PointerPhase::kCancel;
          (void)dispatchRuntime_.cancel(cancelSample);
        }
        if (routing.becameViewport) resetTextTap();
        if (routing.endedViewport) viewportController_->endGesture();
        if (routing.viewportClaimed) viewportContactsChanged = true;
        if (!routing.routesToInk) continue;
      }
      // Capture selection before Down can acquire a different object. Complete
      // only after dispatch retires Up, when the existing text owner is ready.
      if (selectionMode_ && selectionAcquisitionMode_==runtime::CanvasSelectionMode::kPoint &&
          sample.phase==input::PointerPhase::kDown) (void)observeTextTap(sample);
      if (!dispatchRuntime_.submit(sample)) { resetTextTap(); return false; }
      if(sample.phase==input::PointerPhase::kDown)(void)clearCreationHover();
      if(selectionMode_&&selectionAcquisitionMode_==runtime::CanvasSelectionMode::kPoint&&selectedObjectCount()==1&&(sample.phase==input::PointerPhase::kDown||sample.phase==input::PointerPhase::kUp)){
        runtime::TextIntent cell;cell.object=selection_.primary();cell.viewX=sample.x;cell.viewY=sample.y;(void)tableTargetAt(cell);
      }
      if (selectionMode_ && selectionAcquisitionMode_==runtime::CanvasSelectionMode::kPoint && !textTool_ &&
          sample.phase!=input::PointerPhase::kDown &&
          (!interaction_->textSession() ||
           interaction_->textSession()->read().phase == runtime::TextPhase::kClosed))
        (void)observeTextTap(sample);
    }
    if (viewportContactsChanged) {
      const auto previousGeneration = cameraGeneration();
      const auto contacts = coordinator_->viewportSamples();
      if (contacts.size() >= 2U && !viewportController_->updateGesture(contacts[0], contacts[1]))
        return false;
      if (!invalidateViewportChange(previousGeneration)) return false;
      canonicalPresentationDirty_ = true;
    }
    if (routed.terminalCancel) cancelAllPointers();
    return routed.accepted || routed.terminalCancel;
  }
  bool previewDirty = false;
  std::vector<input::PointerSample> inkBatch;
  const auto flushInk = [&]() {
    if (inkBatch.empty()) return true;
    const bool accepted = dispatchRuntime_.submitBatch(inkBatch);
    if (!accepted) for (const auto& sample : inkBatch)
      if (sample.phase == input::PointerPhase::kDown || sample.phase == input::PointerPhase::kUp || sample.phase == input::PointerPhase::kCancel ||
          (cpuPending_&&cpuPending_->error=="ACTIVE_TRACE_CAPACITY_CANCELLED")) {
        baselineDownTimestamps_.erase(sample.key);
        // Dispatch has cancelled the rejected session; retire its exact ingress
        // key too. Other pointers/sources and accepted commits stay untouched.
        const auto cancelled=appBinding_->cancelPointer(sample.key,sample.sequence,sample.timestampNs);
        for(const auto& terminal:cancelled.normalized.samples){
          const auto routing=coordinator_->route(terminal);
          if(routing.endedViewport)viewportController_->endGesture();
          (void)dispatchRuntime_.cancel(terminal);
        }
      }
    inkBatch.clear();
    return accepted;
  };
  auto cameraBefore = cameraGeneration();
  const auto viewportBefore = viewportController_->state();
  for (const auto& sample : routedSamples) {
    if (!sample.key.valid()) continue;
    if (panTool_) {
      if (sample.phase == input::PointerPhase::kDown) {
        panPointers_[sample.key] = {sample.x, sample.y};
      } else if (sample.phase == input::PointerPhase::kMove) {
        const auto it = panPointers_.find(sample.key);
        if (it != panPointers_.end()) {
          const float dx = sample.x - it->second.first;
          const float dy = sample.y - it->second.second;
          if ((dx != 0.0F || dy != 0.0F) && !applyViewportNavigation(
                  {interaction::ViewportNavigationKind::kWheelPan, -dx, -dy,
                   sample.x, sample.y, 1.0F})) return false;
          cameraBefore = cameraGeneration();
          it->second = {sample.x, sample.y};
        }
      } else if (sample.phase == input::PointerPhase::kUp ||
                 sample.phase == input::PointerPhase::kCancel) {
        panPointers_.erase(sample.key);
      }
      baselineTrace_.push_back({sample.sequence, sample.timestampNs, sample.x, sample.y,
                                sample.x, sample.y, sample.pressure, sample.key,
                                sample.phase, interaction::ContactDisposition::kViewportGesture,
                                true, 0U, 0U});
      continue;
    }
    if (!inkBatch.empty() && (sample.key != inkBatch.front().key ||
        sample.phase == input::PointerPhase::kDown ||
        sample.phase == input::PointerPhase::kCancel)) {
      if (!flushInk()) return false;
    }
    auto routing = coordinator_->route(sample);
    if ((!routing.cancelPointers.empty() || routing.cancelsInk ||
         !routing.routesToInk) && !flushInk()) return false;
    if (routing.endedViewport) viewportController_->endGesture();
    // Preserve the original AutoIntent handoff boundary: once Runtime claims
    // a viewport gesture, every pending ink session participating in that
    // claim must be cancelled before any further sample can reach BrushSession.
    for (const auto& cancelled : routing.cancelPointers) {
      auto cancelSample = sample;
      cancelSample.key = cancelled;
      cancelSample.phase = input::PointerPhase::kCancel;
      (void)dispatchRuntime_.cancel(cancelSample);
    }
    if (routing.cancelsInk && sample.phase != input::PointerPhase::kUp) {
      (void)dispatchRuntime_.cancel(sample);
      baselineDownTimestamps_.erase(sample.key);
      continue;
    }
    if (sample.phase == input::PointerPhase::kDown) {
      baselineDownTimestamps_[sample.key] = sample.timestampNs;
    }
    const auto downIt = baselineDownTimestamps_.find(sample.key);
    const auto downTimestampNs = downIt == baselineDownTimestamps_.end()
        ? 0U : downIt->second;
    const auto downTimeDeltaNs = downTimestampNs != 0U &&
            sample.timestampNs >= downTimestampNs
        ? sample.timestampNs - downTimestampNs : 0U;
    if (sample.key.valid()) {
      const auto content = viewportController_->viewToContent(sample.x, sample.y);
      routing.routedSample.x = content.first;
      routing.routedSample.y = content.second;
    }
    G5_OBSERVE(g5::Kind::Stage,g5::Tag::routed_sample,true,sample.sequence,sample.key.source,sample.key.pointer,sample.key.generation,g5::bits(routing.routedSample.x),g5::bits(routing.routedSample.y),g5::bits(sample.pressure),routing.viewportClaimed,static_cast<unsigned>(routing.disposition));
    baselineTrace_.push_back({sample.sequence, sample.timestampNs, sample.x, sample.y,
                              routing.routedSample.x, routing.routedSample.y,
                              sample.pressure, sample.key, sample.phase,
                              routing.disposition, routing.viewportClaimed,
                              downTimestampNs, downTimeDeltaNs});
    baselineViewport_.push_back({sample.sequence, coordinator_->viewportClaimed(),
                                 viewportController_->state().scale,
                                 viewportController_->state().translationX,
                                 viewportController_->state().translationY});
    if (routing.routesToInk) {
      inkBatch.push_back(routing.routedSample);
      previewDirty = true;
    }
    if (sample.phase == input::PointerPhase::kUp ||
        sample.phase == input::PointerPhase::kCancel) {
      if (!flushInk()) return false;
      baselineDownTimestamps_.erase(sample.key);
    }
  }
  if (!flushInk()) return false;
  if (coordinator_->viewportClaimed()) {
    const auto viewportSamples = coordinator_->viewportSamples();
    if (viewportSamples.size() >= 2U &&
        !viewportController_->updateGesture(viewportSamples[0], viewportSamples[1]))
      return false;
  }
  const auto viewportAfter = viewportController_->state();
  const bool viewportChanged = viewportBefore.scale != viewportAfter.scale ||
      viewportBefore.translationX != viewportAfter.translationX ||
      viewportBefore.translationY != viewportAfter.translationY;
  if (viewportChanged && cameraBefore != cameraGeneration() &&
      !invalidateViewportChange(cameraBefore)) return false;
  if (viewportChanged && activeSurfaceProvider() != nullptr && surface_.available) {
    // A viewport-only frame redraws the canonical document but is not the
    // canonical-visible receipt for the active brush commit.  Retained amber
    // preview must survive this redraw until the matching commit frame.
    if (platformPresentationDeferred_) {
      // Windows consumes this invalidation from its render pump. Keeping it
      // in Runtime makes the scheduling decision explicit without doing a
      // fence wait from the input callback.
      canonicalPresentationDirty_ = true;
    } else if (!G5_CALL(g5::Tag::canonical,g5::Purpose::canonical,presentCanonicalFrame(nextCanonicalFrameId(), 0.0, false))) {
      return false;
    }
  }
  // Preview submission is display-frame gated by the platform host. The
  // batch only updates Runtime-retained geometry; Java/Choreographer calls
  // presentBrushPreview() once for the latest dirty revision.
  (void)previewDirty;
  if (routed.terminalCancel) cancelAllPointers();
  return true;
}

bool CanvasEditingRuntime::cancelPlatformPointer(const input::PointerKey& key,
                                                  std::uint64_t sequence,
                                                  std::uint64_t timestampNs) noexcept {
  if (!key.valid() || sequence == 0U) return false;
  if (appBinding_ == nullptr) return false;
  const auto result = appBinding_->cancelPointer(key, sequence, timestampNs);
  if (!result.accepted) return false;
  onSessionCancel(result);
  return true;
}

namespace {
std::array<semantic::Vec2,4> attachmentPortsInWorld(const RuntimeSceneRecord& record, double gap) {
  const auto& geometry=record.geometryBounds;
  const auto& outline=usesDerivedAppearance(record.properties) ? geometry : record.visualBounds;
  const double x=(geometry.left+geometry.right)*.5, y=(geometry.top+geometry.bottom)*.5;
  const auto& t=record.transform;
  const auto map=[&](double px,double py)->semantic::Vec2 {
    return {t.a*px+t.c*py+t.tx,t.b*px+t.d*py+t.ty};
  };
  const auto center=map(x,y);
  std::array ports{map(x,outline.top),map(outline.right,y),map(x,outline.bottom),map(outline.left,y)};
  for(auto& port:ports) {
    const double dx=port.x-center.x,dy=port.y-center.y,length=std::hypot(dx,dy);
    if(length>1e-8){port.x+=gap*dx/length;port.y+=gap*dy/length;}
  }
  return ports;
}
}

std::array<render::ScreenPoint, 4> CanvasEditingRuntime::attachmentPortCenters(
    const RuntimeSceneRecord& record) const noexcept {
  const auto& camera=viewportController_->state();
  const auto ports=attachmentPortsInWorld(record,kAttachmentPortGap/camera.scale);
  std::array<render::ScreenPoint,4> screen;
  for(std::size_t i=0;i<ports.size();++i)
    screen[i]={static_cast<float>(ports[i].x*camera.scale+camera.translationX),
               static_cast<float>(ports[i].y*camera.scale+camera.translationY)};
  return screen;
}

std::optional<foundation::WorldPoint> CanvasEditingRuntime::fixedAttachmentPosition(
    const semantic::AttachedEndpoint& attached) const {
  if (!std::holds_alternative<semantic::StablePortAnchor>(attached.anchor) || !sceneCoordinator_) return {};
  const auto* projected=sceneCoordinator_->runtimeScene().find(attached.target_object_id);
  const auto* object=semanticObjects_.find(attached.target_object_id);
  if (!projected || !object) return {};
  auto world=*object;
  world.transform=projected->transform;
  return scene::connectorAnchorPoint(world,attached.anchor,{});
}

foundation::WorldPoint CanvasEditingRuntime::defaultAttachmentEnd(foundation::WorldPoint source,
                                                                 std::uint32_t targetPort) noexcept {
  constexpr float boardGap=148;
  switch(targetPort) {
    case 1: source.y+=boardGap;break;
    case 2: source.x-=boardGap;break;
    case 3: source.y-=boardGap;break;
    case 4: source.x+=boardGap;break;
  }
  return source;
}

runtime::ConnectorToolDefaults CanvasEditingRuntime::resolvedConnectorDefaults(bool connectionTool) const noexcept {
  const auto& stored = connectionTool ? connectorDefaults_ : activeConnectorDefaults();
  auto defaults = stored;
  if (&stored == &connectorDefaults_ && !connectorEndMarkerExplicit_ && futureStyle_.enabled)
    defaults.endMarker = runtime::ConnectorMarker::kOpenArrow;
  return defaults;
}

void CanvasEditingRuntime::materializeCreationAppearance(semantic::ObjectRecord& record, bool fill) {
  record.properties = appearanceProperties(futureAppearance_, fill);
  materializeAppearance(record, fill);
}

semantic::ObjectRecord CanvasEditingRuntime::makeCreationPrototype(CreationPreset preset,bool linked) {
  semantic::ObjectRecord record;record.id=allocateTextIdentity();if(record.id.isZero())return {};
  record.placement.order_key=semantic::OrderKey{{0xFE,1}};
  if(preset==CreationPreset::kTable) {
    record.kind=semantic::ObjectKind::kTable;record.kind_version=1;
    semantic::TableContent table;table.cells.resize(4);
    for(int i=0;i<2;++i){const auto row=allocateTextIdentity(),column=allocateTextIdentity();
      if(row.isZero()||column.isZero())return {};table.rows.push_back({row,48});table.columns.push_back({column,120});}
    record.content=std::move(table);materializeStructuralAppearance(record);return record;
  }
  const bool sticky=preset==CreationPreset::kSticky;
  const auto kind = shapeKind(preset);
  const bool shape = kind != 0;
  const bool filled=shape||linked||(sticky&&futureStyleConfigured_);
  if(sticky){record.kind=semantic::ObjectKind::kSticky;record.kind_version=1;record.content=semantic::StickyContent{200,200};}
  else if(shape){record.kind=semantic::ObjectKind::kShape;record.kind_version=shapeCreationVersion(kind);
    record.content=semantic::ShapeContent{kind,120,80};}
  else if(preset==CreationPreset::kLine||preset==CreationPreset::kArrow) {
    const auto& defaults = preset == CreationPreset::kLine ? lineDefaults_ : connectorDefaults_;
    record.kind = semantic::ObjectKind::kConnector;
    record.kind_version = semantic::connectorKindVersion(defaults.routing);
    record.content = semantic::ConnectorContent{{semantic::FreePointEndpoint{{0,0}}},
        {semantic::FreePointEndpoint{{120,0}}}, defaults.routing, defaults.bend};
  } else return {};
  materializeCreationAppearance(record,filled);
  if (record.kind==semantic::ObjectKind::kConnector) {
    const auto defaults = preset == CreationPreset::kLine ? lineDefaults_ : resolvedConnectorDefaults(true);
    if (defaults.startMarker != runtime::ConnectorMarker::kNone)
      record.properties.entries.push_back({0x200U, defaults.startMarker});
    if (defaults.endMarker != runtime::ConnectorMarker::kNone || preset == CreationPreset::kArrow)
      record.properties.entries.push_back({0x201U, defaults.endMarker});
  }
  return record;
}

std::vector<render::SnapGuideGeometry> CanvasEditingRuntime::alignCreationPlacement(
    semantic::ObjectRecord& prototype) const {
  const auto bounds = scene::computeBounds(prototype);
  if (!bounds.finite || !sceneCoordinator_ || !runtimeSceneHost_) return {};
  const auto source = transformedBounds(bounds.geometry, prototype.transform);
  const auto viewport = viewportController_->state();
  const float reach = kLayoutSnapReachLogicalPx / viewport.scale;
  const foundation::WorldRect neighbourhood{source.left - reach, source.top - reach,
                                             source.right + reach, source.bottom + reach};
  const auto query = runtimeSceneHost_->query(canvas::SceneQuery{neighbourhood});
  if (!query) return {};
  std::vector<interaction::SnapTarget> targets;
  targets.reserve(query.value().backToFront.size());
  for (const auto id : query.value().backToFront) {
    const auto* record = sceneCoordinator_->runtimeScene().find(id);
    if (!record) continue;
    const auto target = transformedBounds(record->geometryBounds, record->transform);
    targets.push_back({id, viewBounds(target, viewport), false,
                       transformOverrides_.find(id) != nullptr, isInkKind(record->kind)});
  }
  interaction::SnapResolver resolver;
  const auto snap = resolver.resolve({viewBounds(source, viewport)}, targets);
  std::vector<render::SnapGuideGeometry> guides;
  if (snap.x && snap.xGuide) {
    prototype.transform.tx += snap.x->correction / viewport.scale;
    const auto& guide = *snap.xGuide;
    guides.push_back({render::SnapGuideAxis::kVertical, {guide.position, guide.spanStart},
                      {guide.position, guide.spanEnd}});
  }
  if (snap.y && snap.yGuide) {
    prototype.transform.ty += snap.y->correction / viewport.scale;
    const auto& guide = *snap.yGuide;
    guides.push_back({render::SnapGuideAxis::kHorizontal, {guide.spanStart, guide.position},
                      {guide.spanEnd, guide.position}});
  }
  return guides;
}

bool CanvasEditingRuntime::configureInitialRenderCache(const render::RenderCacheOptions& options) noexcept {
  if (std::this_thread::get_id() != ownerThread_ || closed_ || surface_.available) return false;
  try {
    return skiaRenderer_.setRenderCacheOptions(options) && previewRenderer_.setRenderCacheOptions(options);
  } catch (...) {
    return false;
  }
}

bool CanvasEditingRuntime::selectCreationPreset(CreationPreset preset) noexcept {
  if (preset>CreationPreset::kParallelogram) return false;
  if (closed_ || !brushSessions_.empty() || !eraserTraces_.empty() || !keyedStrokeIds_.empty() ||
      panTool_ || creationActive()) return false;
  connectorHover_.reset();
  if (selectionMode_) {
    dispatchRuntime_.cancelAll();
    resetTextTap();
    selectionMode_ = false;
    cancelSelectionTransform();
    quickConnectorStarts_.clear();
  }
  if(preset==CreationPreset::kTable||preset==CreationPreset::kSection){selection_.cancel();selectionView_.reset();}
  (void)clearCreationHover();
  creationPreset_ = preset;
  creationMode_ = true;
  if (!selection_.primary().isZero()) (void)renderSelectionOverlay();
  return true;
}

bool CanvasEditingRuntime::creationPointer(const input::PointerKey& key, input::PointerPhase phase,
                                        float x, float y,bool touch) noexcept {
  displayInputKey_=key;
  if (closed_ || std::this_thread::get_id() != ownerThread_ || publicationCallbackActive_) return false;
  if (!key.valid() || !std::isfinite(x) || !std::isfinite(y) || surface_.width == 0U ||
      surface_.height == 0U) return false;
  if(creationPreset_==CreationPreset::kTable||creationPreset_==CreationPreset::kSection)
    return placementPointer(key,phase,x,y);
  const auto content = viewportController_->viewToContent(x, y);
  const auto viewportTopLeft = viewportController_->viewToContent(0.0F, 0.0F);
  const auto viewportBottomRight = viewportController_->viewToContent(
      surface_.logicalWidth, surface_.logicalHeight);
  const foundation::WorldRect viewport{
      (std::min)(viewportTopLeft.first, viewportBottomRight.first),
      (std::min)(viewportTopLeft.second, viewportBottomRight.second),
      (std::max)(viewportTopLeft.first, viewportBottomRight.first),
      (std::max)(viewportTopLeft.second, viewportBottomRight.second)};
  const auto eraseSession = [&] {
    creations_.erase(key);
    creationFences_.erase(key);
    creationClickOrigins_.erase(key);creationSiblingPrototypes_.erase(key);
  };
  const bool canAttach=creationPreset_==CreationPreset::kArrow;
  const bool quick=quickConnectorStarts_.contains(key);
  const auto refreshTargets = [&](CreationSession& creation) {
    if (!historySceneReady()) return false;
    if(creationPreset_==CreationPreset::kLine || creationPreset_==CreationPreset::kArrow) {
      creationFences_[key]={semanticGeneration_.current(),cameraGeneration()};
      return !creation.startAttachment() || textWritable(creation.startAttachment()->target_object_id);
    }
    const auto queried = runtimeSceneHost_->query(canvas::SceneQuery{viewport});
    if (!queried) return false;
    std::vector<interaction::SnapTarget> targets;
    const auto view = runtimeSceneHost_->read();
    for (const auto id : queried.value().backToFront) {
      const auto* record = view.find(id);
      if (record == nullptr ||
          (record->kind != canvas::SceneObjectKind::kShape &&
           record->kind != canvas::SceneObjectKind::kImage &&
           record->kind != canvas::SceneObjectKind::kSticky) ||
          std::find(selection_.selected().begin(), selection_.selected().end(), id) !=
              selection_.selected().end()) continue;
      const auto* projected=sceneCoordinator_->runtimeScene().find(id);
      targets.push_back({id, projected?interactionBounds(*projected):record->worldBounds, false, false});
    }
    creation.setSnapTargets(std::move(targets));
    creation.setSnapScale(viewportController_->state().scale);
    creationFences_[key] = {semanticGeneration_.current(), cameraGeneration()};
    return true;
  };
  if (phase == input::PointerPhase::kDown) {
    connectorHover_.reset();
    if (creations_.contains(key)) return false;
    if(!reservePendingLocal(key,"create"))return false;
    auto& creation = creations_[key];
    creation.setRouting(activeConnectorDefaults().routing, activeConnectorDefaults().bend);
    latestCreationPointer_ = key;
    if (!refreshTargets(creation)) { eraseSession(); return false; }
    if (const auto explicitStart=quickConnectorStarts_.find(key); explicitStart!=quickConnectorStarts_.end())
      creation.setStartAttachment(explicitStart->second);
    else if(canAttach)creation.setStartAttachment(connectorAttachmentAt(x,y,{},touch).attachment);
    const bool normalHover=validCreationHover(true)&&creationHover_->source.isZero();
    const bool linkedHover=creationHover_&&!creationHover_->source.isZero()&&
      creationHover_->context==regionContext()&&creationHover_->generation==semanticGeneration_.current().value()&&
      creationHover_->defaults==appearanceDefaults()&&creation.startAttachment()&&
      *creation.startAttachment()==semantic::AttachedEndpoint{creationHover_->source,semantic::StablePortAnchor{creationHover_->port}};
    auto prototype=(normalHover||linkedHover)?creationHover_->preview.primary:makeCreationPrototype(creationPreset_);
    if(linkedHover&&creationHover_->preview.sibling)creationSiblingPrototypes_[key]=*creationHover_->preview.sibling;
    foundation::WorldPoint start{content.first,content.second};
    if (normalHover) {
      if (creationHover_->x != x || creationHover_->y != y) {
        prototype.transform.tx = start.x;
        prototype.transform.ty = start.y;
        (void)alignCreationPlacement(prototype);
      }
      start = {static_cast<float>(prototype.transform.tx), static_cast<float>(prototype.transform.ty)};
    }
    (void)clearCreationHover();
    const auto seed=++creationSerial_+(std::uint64_t{1}<<48U);
    if(quick) {
      const auto anchor=fixedAttachmentPosition(quickConnectorStarts_.at(key));
      if(!anchor){cancelPendingLocal(key);eraseSession();return false;}
      start=*anchor;
    }
    if(prototype.id.isZero()||!creation.begin(key,creationPreset_,CreationStyle{prototype.properties},
       start,viewport,seed,prototype.id)){eraseSession();return false;}
    const bool box=shapeKind(creationPreset_) != 0 || creationPreset_==CreationPreset::kSticky;
    if(quick || box) creationClickOrigins_[key]={x,y};
    if(box) {
      const float width=creationPreset_==CreationPreset::kSticky?200.0F:120.0F;
      const float height=creationPreset_==CreationPreset::kSticky?200.0F:80.0F;
      creation.setSnapTargets({});
      (void)creation.move(key,{start.x+width,start.y+height});
    }
  canonicalPresentationDirty_ = true;
    // A zero-size box has no transient geometry yet. Do not repaint the
    // canonical target on Down; the first valid Move will submit the preview.
    if (creation.preview().valid) {
      if (platformPresentationDeferred_) transientOverlayDirty_ = true;
      else (void)G5_CALL(g5::Tag::transient,g5::Purpose::transient,presentTransientOverlayFrame(nextCanonicalFrameId()));
    }
    return true;
  }
  const auto session = creations_.find(key);
  if (session == creations_.end()) return true;
  auto& creation = session->second;
  const auto updateEndAttachment=[&] {
    if(canAttach) {
      const auto pick=connectorAttachmentAt(x,y,creation.endAttachment(),touch);
      creation.setEndAttachment(pick.attachment,pick.nearby);
    }
  };
  latestCreationPointer_ = key;
  canonicalPresentationDirty_ = true;
  // A press starts on the screen button, but its connector starts on the model perimeter.
  // Some input batches first report the displacement on Up.
  auto click=creationClickOrigins_.find(key);
  if(click!=creationClickOrigins_.end() && std::hypot(x-click->second.x,y-click->second.y)>=4) {
    creationClickOrigins_.erase(click);
    click=creationClickOrigins_.end();
  }
  if (phase == input::PointerPhase::kMove) {
    if(click!=creationClickOrigins_.end())return true;
    if (!refreshTargets(creation)) eraseSession();
    else {
      updateEndAttachment();
      if (!creation.move(key, {content.first, content.second})) eraseSession();
      else if(quick && creation.preview().valid && creation.startAttachment() && !creation.endAttachment()){
        const auto start=*creation.startAttachment();
        if(const auto* port=std::get_if<semantic::StablePortAnchor>(&start.anchor)){
          auto& sibling=creationSiblingPrototypes_[key];
          sibling=makeConnectorSibling(start.target_object_id,siblingAttachmentPort(start.target_object_id,port->port_id),
                                       creation.preview().end,std::move(sibling));
        }
      }
    }
    // The transient object and snap guides are part of the next display
    // frame, so make the owner host repaint immediately after every move.
    canonicalPresentationDirty_ = true;
    if (platformPresentationDeferred_) transientOverlayDirty_ = true;
    else (void)G5_CALL(g5::Tag::transient,g5::Purpose::transient,presentTransientOverlayFrame(nextCanonicalFrameId()));
    return true;
  }
  if (phase == input::PointerPhase::kCancel) {
    cancelPendingLocal(key);
    eraseSession();
    (void)clearTransientOverlay();
    return true;
  }
  if (phase != input::PointerPhase::kUp) return false;
  // Never silently re-snap at Up after the last visible preview became stale.
  const auto fence = creationFences_.find(key);
  if (fence == creationFences_.end() || fence->second.semantic != semanticGeneration_.current() ||
      fence->second.camera != cameraGeneration()) { eraseSession(); return false; }
  updateEndAttachment();
  foundation::WorldPoint finalEnd{content.first, content.second};
  const auto sourcePoint=creation.preview().start;
  const bool portClick=quick && click!=creationClickOrigins_.end() && creation.startAttachment().has_value();
  if(portClick) {
    const auto start=*creation.startAttachment();
    const auto port=std::get<semantic::StablePortAnchor>(start.anchor).port_id;
    finalEnd=defaultAttachmentEnd(sourcePoint,siblingAttachmentPort(start.target_object_id,port));
    creation.setSnapTargets({});
    creation.setEndAttachment(std::nullopt);
  } else if(click!=creationClickOrigins_.end()) {
    const auto start=creation.preview().start;
    finalEnd={start.x+(creationPreset_==CreationPreset::kSticky?200.0F:120.0F),
              start.y+(creationPreset_==CreationPreset::kSticky?200.0F:80.0F)};
    creation.setSnapTargets({});
  }
  if (!creation.move(key, finalEnd)) { eraseSession(); return true; }
  const auto startAttachment = creation.startAttachment();
  const auto prototypeIt=creationSiblingPrototypes_.find(key);
  const auto siblingPrototype=prototypeIt==creationSiblingPrototypes_.end()?semantic::ObjectRecord{}:prototypeIt->second;
  const auto commit = creation.finish(key);
  eraseSession();
  // Keep the last transient shape/guide visible until the canonical frame
  // containing the committed object is accepted. Hiding it here exposes the
  // previous canonical frame for one compositor refresh, which is the
  // pointer-up flash seen on Windows.
  transientOverlayDirty_ = false;
  transientOverlayHandoffPending_ = true;
  if (previewProvider_ != nullptr) previewProvider_->setOverlayVisible(!platformPresentationDeferred_);
  if (!commit.has_value()) {
    return true;
  }
  const auto ordinal = localOperationOrdinal();
  if (ordinal == 0U) return false;
  std::vector<semantic::ObjectRecord> inserted{commit->record};
  std::vector<semantic::ObjectId> inverseIds{commit->record.id};
  if ((creationPreset_ == CreationPreset::kLine || creationPreset_ == CreationPreset::kArrow) &&
      quick && startAttachment.has_value()) {
    auto& connector = inserted.front();
    auto* connectorContent = std::get_if<semantic::ConnectorContent>(&connector.content);
    const bool endAttached = connectorContent != nullptr &&
        std::holds_alternative<semantic::AttachedEndpoint>(connectorContent->end.value);
    if (connectorContent != nullptr && !endAttached) {
      const auto* freeEnd = std::get_if<semantic::FreePointEndpoint>(&connectorContent->end.value);
      if (freeEnd != nullptr) {
        std::uint32_t sourcePort=2;
        if(const auto* port=std::get_if<semantic::StablePortAnchor>(&startAttachment->anchor))sourcePort=port->port_id;
        const auto targetPort=siblingAttachmentPort(startAttachment->target_object_id,sourcePort);
        auto target=makeConnectorSibling(startAttachment->target_object_id,targetPort,
            {static_cast<float>(freeEnd->point.x),static_cast<float>(freeEnd->point.y)},siblingPrototype);
        if(target.id.isZero())return false;
        // Reserve a distinct ordering lane using the full creation serial.
        auto order=connector.placement.order_key.bytes();
        std::vector<std::uint8_t> siblingOrder(order.begin(),order.end());
        siblingOrder.front()=0xFD;
        target.placement.order_key=semantic::OrderKey{std::move(siblingOrder)};
        connectorContent->end.value=semantic::AttachedEndpoint{target.id,semantic::StablePortAnchor{targetPort}};
        if(portClick && !layoutConnectorSibling(connector,target,targetPort,sourcePoint)) {
          cancelPendingLocal(key);
          transientOverlayHandoffPending_=false;
          (void)clearTransientOverlay();
          return false;
        }
        const auto* source=semanticObjects_.find(startAttachment->target_object_id);
        placeInContainingSection(target,source?source->placement.parent_id:std::nullopt);
        inserted.push_back(std::move(target));
        inverseIds.push_back(inserted.back().id);
      }
    }
  }
  if(inserted.front().kind==semantic::ObjectKind::kConnector)
    placeNewConnector(inserted.front(),std::span(inserted).subspan(1));
  // Creation is a staged graph: route against both existing objects and the
  // synthesized target. The shared route must accept the endpoints and path
  // before either record can be inserted.
  if (inserted.front().kind == semantic::ObjectKind::kConnector) {
    auto staged = semanticObjects_.allObjects();
    staged.insert(staged.end(),inserted.begin()+1,inserted.end());
    const auto route=scene::stagedConnectorRoute(inserted.front(),std::move(staged));
    if (!route || route->status != runtime::ConnectorRouteStatus::kReady) {
      transientOverlayHandoffPending_ = false;
      (void)clearTransientOverlay();
      return false;
    }
  }
  if (inserted.front().kind==semantic::ObjectKind::kShape || inserted.front().kind==semantic::ObjectKind::kSticky)
    placeInContainingSection(inserted.front());
  if(pendingLocalEnabled())return enqueuePendingCreate(std::move(inserted),commit->record.kind==semantic::ObjectKind::kSticky);
  semantic::Operation operation{
      localOperationIdentity(ordinal), documentId_,
      1U, 1U, semantic::InsertObjectsOp{std::move(inserted)}};
  const auto inverseId = allocateOperationId();
  if (inverseId.isZero()) return false;
  const bool applied = applyLocalHistoryOperation(std::move(operation),
      {inverseId, documentId_, 1U, 1U, semantic::DeleteObjectsOp{std::move(inverseIds)}});
  // Keep the creation frame until canonical presentation, but finish the local
  // one-shot tool only after a successful commit.
  if (applied) selectCreatedObject(commit->record.id,
      commit->record.kind == semantic::ObjectKind::kSticky);
  return applied;
}

bool CanvasEditingRuntime::commitStroke(const input::PointerKey& key, std::uint64_t strokeId,
                                     std::uint64_t operationId) noexcept {
  if (std::this_thread::get_id() != ownerThread_ || publicationCallbackActive_) return false;
  if (!keyedStrokeIds_.contains(key)) return false;
  const auto* state = preview_->snapshot(strokeId);
  const auto finished = ink_->finish(key);
  if (state == nullptr || !finished.has_value()) return false;
  const auto committedPoints = state->confirmed;
  const auto operation = legacyStrokeOperation(*finished, operationId);
  if (!interaction_->commit(key, strokeId, interaction::OperationRequest{operationId, operation})) return false;
  if (!committedPoints.empty()) committedStrokes_.push_back(committedPoints);
  preview_->cancelKeyed(strokeId);
  keyedStrokeIds_.erase(key);
  return true;
}

bool CanvasEditingRuntime::cancelStroke(const input::PointerKey& key) noexcept {
  const auto entry = keyedStrokeIds_.find(key);
  if (entry == keyedStrokeIds_.end()) return false;
  ink_->cancel(key);
  preview_->cancelKeyed(entry->second);
  if (!interaction_->cancel(key, entry->second)) return false;
  keyedStrokeIds_.erase(entry);
  return true;
}

void CanvasEditingRuntime::onSessionCancel(
    const input::PlatformInteractionIngressResult& result) noexcept {
  (void)clearCreationHover();
  for (const auto& sample : result.normalized.samples) {
    if (!sample.key.valid()) continue;
    textPointerKeys_.erase(sample.key);
    if (textCreation_ && textCreation_->key == sample.key) textCreation_.reset();
    placementPointers_.erase(sample.key);
    if(placementCreation_&&placementCreation_->key==sample.key)cancelPlacementCreation();
    textTapContacts_.erase(sample.key);
    previousTouchTap_.reset();
    if (textTapContacts_.empty()) textTapMultiContact_ = false;
    const auto routing = coordinator_->route(sample);
    if (routing.endedViewport) viewportController_->endGesture();
    baselineDownTimestamps_.erase(sample.key);
    (void)cancelStroke(sample.key);
    (void)dispatchRuntime_.cancel(sample);
    panPointers_.erase(sample.key);
    creations_.erase(sample.key);
    creationClickOrigins_.erase(sample.key);creationSiblingPrototypes_.erase(sample.key);
    creationFences_.erase(sample.key);
    if (creations_.empty() && !selectionTransformActive() && !regionSelectionActive()) (void)clearTransientOverlay();
    canonicalPresentationDirty_ = true;
  }
}

void CanvasEditingRuntime::cancelAllPointers() noexcept {
  exactDemand_.reset();
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
  canvas::qualification::clearGroup(fc08Qualification_.get());
#endif
  cancelConnectorRouting();
  cancelRegionSelection();acquisitionClickPointers_.clear();
  textPointerKeys_.clear();
  textCreation_.reset();
  cancelPlacementCreation();
  resetTextTap();
  shapeExpandPointerKeys_.clear();
  creations_.clear();
  creationClickOrigins_.clear();creationSiblingPrototypes_.clear();
  (void)clearCreationHover();
  creationFences_.clear();
  quickConnectorStarts_.clear();
  cancelSelectionTransform();
  for (const auto& [key, strokeId] : keyedStrokeIds_) {
    ink_->cancel(key);
    preview_->cancelKeyed(strokeId);
  }
  keyedStrokeIds_.clear();
  coordinator_->reset();
  // Cancel contacts, not the view. Focus/tool/surface transitions also use
  // this path; preserve the displayed camera and its monotonic generation.
  viewportController_->endGesture();
  interaction_->cancelKeyedSessions(interaction::CancellationReason::kSourceLost);
  dispatchRuntime_.cancelAll();
  for (auto& [pointer, session] : brushSessions_) {
    (void)pointer;
    session->cancel();
  }
  transientTrails_.clear();
  if(!objectEraseCandidates_.empty())canonicalPresentationDirty_=true;
  objectEraseCandidates_.clear();
  brushSessions_.clear();
  brushSessionPackages_.clear();
  brushSessionSeeds_.clear();
  brushPreviews_.clear();
  panPointers_.clear();
  pendingCanonicalIdentities_.clear();
  liveErasePreview_.reset();
  eraserTraces_.clear();
  eraserPreviewRevisions_.clear();
}

std::optional<bool> CanvasEditingRuntime::deleteProgrammaticObjects(
    std::span<const foundation::ObjectId> ids, std::uint64_t generation) noexcept {
  if (!textReady() || explicitIntentActive_ || appearanceSession_ || ids.empty() || ids.size()>65535 ||
      generation!=semanticGeneration_.current().value() ||
      (interaction_->textSession() && interaction_->textSession()->active())) return std::nullopt;
  try {
    std::unordered_set<foundation::ObjectId,foundation::ObjectIdHash> unique;
    for (const auto id:ids) {
      if (id.isZero() || !unique.insert(id).second || !textWritable(id) ||
          std::find(selection_.selected().begin(),selection_.selected().end(),id)!=selection_.selected().end())
        return std::nullopt;
    }
    if (!deleteObjectBatch(std::vector<foundation::ObjectId>(ids.begin(),ids.end()),false,false)) return std::nullopt;
    return true;
  } catch (...) { return std::nullopt; }
}

std::optional<bool> CanvasEditingRuntime::transformProgrammaticObjects(
    std::span<const foundation::ObjectId> ids, const semantic::Transform2D& delta,
    std::uint64_t generation, std::optional<semantic::ObjectId> groupId,
    std::optional<semantic::ObjectId> batchId, bool preview,
    std::vector<runtime::ProgrammaticTextResult::PreviewTransform>* previewValues) noexcept {
  if (!textReady() || explicitIntentActive_ || appearanceSession_ || ids.empty() || ids.size()>65535 ||
      groupId.has_value()!=batchId.has_value() ||
      (preview && (!groupId || !previewValues)) ||
      (groupId && (groupId->isZero() || batchId->isZero() || !canAppendIntentGroup(*groupId,*batchId))) ||
      generation!=semanticGeneration_.current().value() ||
      (interaction_->textSession() && interaction_->textSession()->active()) ||
      !std::isfinite(delta.a) || !std::isfinite(delta.b) || !std::isfinite(delta.c) ||
      !std::isfinite(delta.d) || !std::isfinite(delta.tx) || !std::isfinite(delta.ty)) return std::nullopt;
  try {
    std::unordered_set<foundation::ObjectId,foundation::ObjectIdHash> unique;
    for (const auto id:ids) if (id.isZero() || !unique.insert(id).second || !textWritable(id)) return std::nullopt;
    semantic::SetTransformsOp forward, inverse;
    for (const auto id:ids) {
      const auto* current=semanticObjects_.find(id);
      const auto* projected=sceneCoordinator_->runtimeScene().find(id);
      if (!current || !projected) return std::nullopt;
      auto parent=current->placement.parent_id;
      for (std::size_t depth=0;parent && depth<=semanticObjects_.size();++depth) {
        if (unique.contains(*parent)) return std::nullopt;
        const auto* record=semanticObjects_.find(*parent);if (!record) return std::nullopt;
        parent=record->placement.parent_id;
      }
      if (parent) return std::nullopt;
      auto next=scene::composeTransform(delta,projected->transform);
      if (current->placement.parent_id) {
        const auto* parentScene=sceneCoordinator_->runtimeScene().find(*current->placement.parent_id);
        semantic::Transform2D inverseParent;
        if (!parentScene || !scene::inverseTransform(parentScene->transform,inverseParent)) return std::nullopt;
        next=scene::composeTransform(inverseParent,next);
      }
      if (next==current->transform) continue;
      forward.items.push_back({id,next});inverse.items.push_back({id,current->transform});
    }
    if (forward.items.empty()) {
      if (groupId && !preview) intentGroups_.at(*groupId).batches.push_back({*batchId,{}});
      return false;
    }
    const auto f=allocateOperationId(),i=allocateOperationId();if (f.isZero() || i.isZero()) return std::nullopt;
    if (groupId) {
      const semantic::Operation operation{f,documentId_,1,1,std::move(forward)};
      if (!beginExplicitIntent() || !prepareGroupedExplicitIntent(*groupId,*batchId,std::span(&operation,1U)))
        return std::nullopt;
      if (preview) {
        previewValues->clear();previewValues->reserve(ids.size());
        for (const auto id:ids) {
          const auto* item=explicitIntent_->postState().find(id);
          if (!item) {abortExplicitIntent();return std::nullopt;}
          const auto& m=item->transform;
          previewValues->push_back({id,{m.a,m.b,m.c,m.d,m.tx,m.ty}});
        }
        abortExplicitIntent();return true;
      }
      if (!commitExplicitIntent()) return std::nullopt;
      return true;
    }
    if (!applyLocalHistoryOperation({f,documentId_,1,1,std::move(forward)},
                                    {i,documentId_,1,1,std::move(inverse)})) return std::nullopt;
    return true;
  } catch (...) { if (groupId && explicitIntentActive_) abortExplicitIntent();return std::nullopt; }
}

std::optional<std::string> CanvasEditingRuntime::readProgrammaticText(foundation::ObjectId id) const {
  const auto* object=semanticObjects_.find(id);
  if (!object || object->kind!=semantic::ObjectKind::kRichText) return std::nullopt;
  const auto* content=std::get_if<semantic::RichTextContent>(&object->content);
  if (!content) return std::nullopt;
  std::string text;
  for (std::size_t i=0;i<content->document.paragraphs.size();++i) {
    if (i) text.push_back('\n');
    for (const auto& run:content->document.paragraphs[i].runs) text+=run.text;
  }
  return text;
}

std::optional<foundation::ObjectId> CanvasEditingRuntime::createProgrammaticText(
    double x, double y, double width, std::string_view text, std::optional<foundation::ObjectId> parent,
    std::optional<foundation::ObjectId> requestedId) noexcept {
  if (!textReady() || explicitIntentActive_ || appearanceSession_ || !resourceManifestPort_ ||
      !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width) ||
      std::abs(x)>1e7 || std::abs(y)>1e7 || width<=0 || width>1e7 || text.empty() || text.size()>65536)
    return std::nullopt;
  try {
    if(requestedId && (requestedId->isZero() || semanticObjects_.contains(*requestedId))) return std::nullopt;
    if (parent) {
      const auto* sticky=semanticObjects_.find(*parent);
      if (!sticky || sticky->kind!=semantic::ObjectKind::kSticky || !textWritable(*parent)) return std::nullopt;
      for (const auto& child:semanticObjects_.children(parent)) if(child.kind==semantic::ObjectKind::kRichText)return std::nullopt;
    }
    const auto font=initialTextFont(); if (!font) return std::nullopt;
    semantic::TextStyle style{*font,16,400,false,false,{0,0,0,1}};
    semantic::ParagraphStyle paragraphStyle{semantic::ParagraphAlignment::kLeft,1,0,0};
    semantic::RichTextContent content; content.layout=semantic::RichTextLayout{width};
    std::size_t start=0;
    do {
      const auto end=text.find('\n',start);
      const auto part=text.substr(start,end==std::string_view::npos?end:end-start);
      semantic::Paragraph paragraph{allocateTextIdentity(),paragraphStyle,{}};
      if (paragraph.id.isZero()) return std::nullopt;
      if (!part.empty()) paragraph.runs.push_back({std::string(part),style});
      content.document.paragraphs.push_back(std::move(paragraph));
      if (end==std::string_view::npos) break;
      start=end+1;
    } while (start<=text.size());
    semantic::ObjectRecord object; object.id=requestedId ? *requestedId : allocateTextIdentity();
    if (object.id.isZero()) return std::nullopt;
    object.kind=semantic::ObjectKind::kRichText; object.kind_version=2;
    object.transform.tx=x;object.transform.ty=y;object.content=std::move(content);object.placement.parent_id=parent;
    auto order=semanticObjects_.lastChildOrderBytes(parent);
    if (!nextSiblingOrderKey(order)) return std::nullopt;
    object.placement.order_key=semantic::OrderKey(std::move(order));
    const auto forward=allocateOperationId(),inverse=allocateOperationId();
    if (forward.isZero() || inverse.isZero() || !applyLocalHistoryOperation(
        {forward,documentId_,1,1,semantic::InsertObjectsOp{{object}}},
        {inverse,documentId_,1,1,semantic::DeleteObjectsOp{{object.id}}})) return std::nullopt;
    return object.id;
  } catch (...) { return std::nullopt; }
}

std::optional<bool> CanvasEditingRuntime::updateProgrammaticText(
    foundation::ObjectId id, std::string_view text) noexcept {
  if (!textReady() || explicitIntentActive_ || appearanceSession_ || text.size()>65536 || !textWritable(id))
    return std::nullopt;
  if (const auto* active=interaction_->textSession(); active && active->editingObject(id)) return std::nullopt;
  try {
    const auto* current=semanticObjects_.find(id);
    if (!current || current->kind!=semantic::ObjectKind::kRichText) return std::nullopt;
    const auto oldText=readProgrammaticText(id);
    if (!oldText) return std::nullopt;
    if (*oldText==text) return false;
    const auto* old=std::get_if<semantic::RichTextContent>(&current->content);
    if (!old || !resourceManifestPort_) return std::nullopt;
    semantic::TextStyle style;
    semantic::ParagraphStyle paragraphStyle{semantic::ParagraphAlignment::kLeft,1,0,0};
    bool foundStyle=false;
    for (const auto& p:old->document.paragraphs) {
      if (!foundStyle) paragraphStyle=p.style;
      if (!p.runs.empty()) { style=p.runs.front().style;foundStyle=true;break; }
    }
    if (!foundStyle) { const auto font=initialTextFont();if (!font) return std::nullopt;style={*font,16,400,false,false,{0,0,0,1}}; }
    semantic::RichTextContent replacement; replacement.layout=old->layout;
    std::size_t start=0;
    do {
      const auto end=text.find('\n',start);const auto part=text.substr(start,end==std::string_view::npos?end:end-start);
      semantic::Paragraph p{allocateTextIdentity(),paragraphStyle,{}};if (p.id.isZero()) return std::nullopt;
      if (!part.empty()) p.runs.push_back({std::string(part),style});replacement.document.paragraphs.push_back(std::move(p));
      if (end==std::string_view::npos) break;start=end+1;
    } while (start<=text.size());
    auto after=*current; after.content=replacement;
    const auto f=allocateOperationId(),i=allocateOperationId();if (f.isZero() || i.isZero()) return std::nullopt;
    const std::uint32_t deltaVersion=current->kind_version==3 ? 3 : 2;
    semantic::RichTextDelta forwardDelta{deltaVersion,{semantic::RestoreRichTextStateStep{{current->kind_version,replacement}}},semantic::richTextStateDigest(documentId_,*current)};
    semantic::RichTextDelta inverseDelta{deltaVersion,{semantic::RestoreRichTextStateStep{{current->kind_version,*old}}},semantic::richTextStateDigest(documentId_,after)};
    if (!applyLocalHistoryOperation({f,documentId_,1,1,semantic::EditRichTextOp{id,std::move(forwardDelta)}},
                                    {i,documentId_,1,1,semantic::EditRichTextOp{id,std::move(inverseDelta)}})) return std::nullopt;
    return true;
  } catch (...) { return std::nullopt; }
}

std::optional<std::vector<semantic::ObjectRecord>> CanvasEditingRuntime::prepareProgrammaticShapes(
    std::span<const runtime::ProgrammaticShapeRequest> requests) const {
    std::vector<semantic::ObjectRecord> objects;
    std::vector<foundation::ObjectId> ids;
    objects.reserve(requests.size()); ids.reserve(requests.size());
    auto order = semanticObjects_.lastChildOrderBytes(std::nullopt);
    for (const auto& request : requests) {
      if (!request.objectId || request.objectId->isZero() ||
          semanticObjects_.contains(*request.objectId) ||
          std::find(ids.begin(), ids.end(), *request.objectId) != ids.end() ||
          request.kind < 1 || request.kind > 5 || !std::isfinite(request.x) ||
          !std::isfinite(request.y) || !std::isfinite(request.width) || !std::isfinite(request.height) ||
          std::abs(request.x) > 1e7 || std::abs(request.y) > 1e7 ||
          request.width <= 0 || request.height <= 0 || request.width > 1e7 || request.height > 1e7 ||
          !validAppearance(request.appearance) || !nextSiblingOrderKey(order)) return std::nullopt;
      semantic::ObjectRecord object;
      object.id = *request.objectId;
      object.kind = semantic::ObjectKind::kShape;
      object.kind_version = shapeCreationVersion(request.kind);
      object.content = semantic::ShapeContent{request.kind, request.width, request.height};
      object.transform.tx = request.x; object.transform.ty = request.y;
      object.properties = appearanceProperties(request.appearance, true);
      object.placement.order_key = semantic::OrderKey(order);
      ids.push_back(object.id); objects.push_back(std::move(object));
    }
    return objects;
}

bool CanvasEditingRuntime::insertProgrammaticShapesAtomic(
    std::span<const runtime::ProgrammaticShapeRequest> requests, std::uint64_t generation) noexcept {
  if (!textReady() || explicitIntentActive_ || appearanceSession_ || requests.empty() ||
      requests.size() > 4096 || generation != semanticGeneration().value()) return false;
  try {
    auto objects=prepareProgrammaticShapes(requests);if(!objects)return false;
    std::vector<foundation::ObjectId> ids;ids.reserve(objects->size());
    for(const auto& object:*objects)ids.push_back(object.id);
    const auto forward = allocateOperationId(), inverse = allocateOperationId();
    if (forward.isZero() || inverse.isZero()) return false;
    return applyLocalHistoryOperation({forward, documentId_, 1, 1, semantic::InsertObjectsOp{std::move(*objects)}},
                                     {inverse, documentId_, 1, 1, semantic::DeleteObjectsOp{std::move(ids)}});
  } catch (...) { return false; }
}

bool CanvasEditingRuntime::insertProgrammaticShapesGrouped(
    std::span<const runtime::ProgrammaticShapeRequest> requests, std::uint64_t generation,
    semantic::ObjectId groupId, semantic::ObjectId batchId) noexcept {
  if (!textReady() || explicitIntentActive_ || appearanceSession_ || requests.empty() ||
      requests.size()>4096U || generation!=semanticGeneration().value() || groupId.isZero() || batchId.isZero() ||
      !canAppendIntentGroup(groupId,batchId)) return false;
  try {
    auto objects=prepareProgrammaticShapes(requests);if(!objects)return false;
    const auto operationId=allocateOperationId();if(operationId.isZero())return false;
    const semantic::Operation operation{operationId,documentId_,1,1,semantic::InsertObjectsOp{std::move(*objects)}};
    return beginExplicitIntent() && prepareGroupedExplicitIntent(groupId,batchId,std::span(&operation,1U)) &&
           commitExplicitIntent();
  } catch (...) { if(explicitIntentActive_)abortExplicitIntent();return false; }
}

internal::TemplateResult internal::FirstComponentSubmitter::runTemplate(
    CanvasEditingRuntime& owner, const TemplateRequest& input) try {
  using namespace semantic;
  TemplateResult out;
  if (std::this_thread::get_id() != owner.ownerThread_ || owner.publicationCallbackActive_ ||
      owner.emptyFrameRequestActive_ || owner.frameRecoveryActive_ || owner.frameCompensationActive_ ||
      owner.designIdReserved() || owner.explicitIntentActive_) return {};
  if (!owner.multiSelectionPermissionAllowed_) {
    out.status = TemplateStatus::denied;
    return out;
  }
  const auto view = owner.captureSemanticReadView();
  if (!view || !owner.ownsSemanticReadView(*view)) return {};
  out.permissionRevision = owner.multiSelectionPermissionRevision_;
  if (view->generation().value() != input.generation ||
      (input.action != TemplateAction::authorize && input.permissionRevision != out.permissionRevision)) {
    out.status = TemplateStatus::stale;
    return out;
  }
  out.status = TemplateStatus::success;
  if (input.action == TemplateAction::authorize) return out;
  if (input.action == TemplateAction::create) {
    FirstComponentRequest request;
    request.shape = ShapeContent{1, input.width, input.height, {}};
    const auto& c = input.fill;
    request.properties.entries = {{0x100U, FillStyleValue{SolidFill{{c[0], c[1], c[2], c[3]}}}}};
    const auto result = submit(owner, request, &buildFirstComponentOperation);
    if (!result) return {};
    const auto& ids = result->ids;
    out.ids = {ids.definition, ids.source, ids.instance, ids.materialized};
    out.commit = {ids.operation.value(), result->stamp.runtime_epoch.value(),
                  result->stamp.ordinal.value(), result->generation.value()};
    return out;
  }
  const auto& ids = input.ids;
  if (input.action == TemplateAction::inspect) {
    const auto* state = view->designState();
    const auto* live = view->find(ids.instance);
    if (!state || !live || view->size() != 1 || !view->manifest()) return {};
    const auto child = semantic::internal::componentOccurrence(*state, *live, *view->manifest());
    if (!child || !owner.ownsSemanticReadView(*view)) return {};
    const auto& definition = state->definitions.front();
    const auto& source = definition.source_objects.front();
    const auto& shape = std::get<ShapeContent>(source.content);
    if (shape.shape_kind != 1) return {};
    out.ids = {definition.definition_id, source.id, live->id, child->id};
    out.width = shape.width;
    out.height = shape.height;
    out.overridden = !std::get<ComponentInstanceContentV1>(live->content).overrides.empty();
    for (const auto& p : source.properties.entries)
      if (p.field_id == 3) out.sourceOpacity = std::get<float>(p.value);
    bool solid = false;
    for (const auto& p : child->properties.entries) {
      if (p.field_id == 3) out.opacity = std::get<float>(p.value);
      if (p.field_id == 0x100U) {
        const auto& color = std::get<SolidFill>(std::get<FillStyleValue>(p.value)).color;
        out.fill = {color.r, color.g, color.b, color.a};
        solid = true;
      }
    }
    return solid ? out : TemplateResult{};
  }
  if (input.action != TemplateAction::setOpacity && input.action != TemplateAction::clearOpacity) return {};
  const auto& c = input.creation;
  const FirstComponentReceipt receipt{
      {OperationId{c.operation}, ids.definition, ids.source, ids.instance, ids.materialized},
      SemanticGeneration{c.generation}, {RuntimeEpoch{c.epoch}, CommitOrdinal{c.ordinal}}};
  const auto action = input.action == TemplateAction::setOpacity ? ComponentEdit::setOpacity : ComponentEdit::clearOpacity;
  const auto stamp = edit(owner, *view, receipt, action, input.opacity);
  if (!stamp) return {};
  const auto& applied = *owner.lastAppliedCommit_;
  out.commit = {applied.operation_id.value(), stamp->runtime_epoch.value(), stamp->ordinal.value(),
                applied.after_generation.value()};
  return out;
} catch (...) { return {}; }

std::optional<internal::FirstComponentReceipt> internal::FirstComponentSubmitter::submit(
    CanvasEditingRuntime& owner, const FirstComponentRequest& request, FirstComponentBuilder builder) try {
  using namespace semantic;
  using semantic::internal::IdentityRole;
  if (std::this_thread::get_id() != owner.ownerThread_) return std::nullopt;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
  if (canvas::qualification::observing(owner.fc08Qualification_)) return std::nullopt;
  canvas::qualification::FaultScope fault{owner.fc08Qualification_.get()};
#endif
  if (builder != &buildFirstComponentOperation ||
      owner.designIdReserved() || owner.emptyFrameRequestActive_ || owner.frameRecoveryActive_ || owner.frameCompensationActive_ ||
      !owner.operationNamespaceBound_ || !owner.multiSelectionPermissionAllowed_ || !owner.textReady() ||
      owner.explicitIntentActive_ || owner.appearanceSession_ || !owner.readOnlyObjects_.empty() ||
      owner.semanticObjects_.size() != 0 || owner.semanticObjects_.designState() ||
      owner.semanticGeneration_.current().value() != 0 || owner.canonicalCommitClock_.lastCommittedOrdinal().value() != 0 ||
      owner.canonicalCommitClock_.runtimeEpoch().value() == 0 || owner.submittedOperationCount_ != 0 ||
      owner.history_.canUndo() || owner.history_.canRedo() || !owner.resourceManifestPort_ ||
      owner.resourceManifestPort_->schema_version != 1 || !owner.resourceManifestPort_->entries.empty() ||
      !owner.resourceManifestPort_->retired_entries.empty() || request.shape.label || request.properties.entries.size() > 2)
    return std::nullopt;
  const auto view = owner.captureSemanticReadView();
  if (!view || !owner.ownsSemanticReadView(*view)) return std::nullopt;
  const auto permissionRevision = owner.multiSelectionPermissionRevision_;
  const auto basisOrdinal = owner.canonicalCommitClock_.lastCommittedOrdinal();
  const auto basisEpoch = owner.canonicalCommitClock_.runtimeEpoch();
  auto nextObject = owner.nextObjectIdentityOrdinal_;
  std::array<ObjectId, 4> values{};
  for (std::size_t index = 0; index < values.size(); ++index) {
    for (unsigned attempt = 0; attempt < 4096 && nextObject && nextObject != std::numeric_limits<std::uint64_t>::max(); ++attempt) {
      auto value = ObjectId::fromUint64(nextObject++);
      value.bytes[15] = 0x4FU;
      for (std::size_t byte = 0; byte < value.bytes.size(); ++byte) value.bytes[byte] ^= owner.operationNamespace_.bytes[byte];
      if (!value.isZero() && !owner.semanticObjects_.contains(value) &&
          std::find(values.begin(), values.begin() + index, value) == values.begin() + index) {
        values[index] = value; break;
      }
    }
    if (values[index].isZero()) return std::nullopt;
  }
  auto nextOperation = owner.nextHistoryOperationOrdinal_;
  OperationId operation{};
  for (unsigned attempt = 0; attempt < 4096 && nextOperation && nextOperation != std::numeric_limits<std::uint64_t>::max(); ++attempt) {
    const auto value = owner.localOperationIdentity(nextOperation++);
    if (!value.isZero() && !semantic::internal::AcceptedOperationAccess::find(owner.appliedOperations_, value)) {
      operation = value; break;
    }
  }
  if (operation.isZero() || !owner.ownsSemanticReadView(*view)) return std::nullopt;
  const FirstComponentIds ids{operation, values[0], values[1], values[2], values[3]};
  struct Guard final { bool& active; explicit Guard(bool& value) noexcept : active(value) { active = true; }
    ~Guard() { active = false; } } guard(owner.emptyFrameRequestActive_);
  std::optional<Operation> candidate;
  {
    struct Lane final { bool& active; explicit Lane(bool& value) noexcept : active(value) { active = true; }
      ~Lane() { active = false; } } lane(owner.publicationCallbackActive_);
    candidate = builder(owner.documentId_, request, ids);
    semantic::internal::observeIntentPrepare(138U, 0U);
  }
  if (!candidate || !owner.ownsSemanticReadView(*view) || !owner.multiSelectionPermissionAllowed_ ||
      owner.multiSelectionPermissionRevision_ != permissionRevision || owner.canonicalCommitClock_.lastCommittedOrdinal() != basisOrdinal ||
      owner.canonicalCommitClock_.runtimeEpoch() != basisEpoch || owner.semanticGeneration_.current().value() != 0 ||
      semantic::internal::AcceptedOperationAccess::find(owner.appliedOperations_, operation) ||
      candidate->id != operation || candidate->document_id != owner.documentId_ ||
      candidate->schema_version != 1 || candidate->payload_version != 1) return std::nullopt;
  auto* edit = std::get_if<EditDesignStateOpV1>(&candidate->payload);
  if (!edit || edit->before || !edit->after || edit->inverse_of_operation_id || !edit->text_transitions.empty() ||
      edit->objects.size() != 1 || edit->objects.front().object_id != ids.instance || edit->objects.front().before ||
      !edit->objects.front().after) return std::nullopt;
  const auto& state = *edit->after;
  if (state.version != 1 || state.definitions.size() != 1 || state.definitions.front().definition_id != ids.definition ||
      state.definitions.front().revision != 1 || state.definitions.front().root_source_id != ids.source ||
      state.definitions.front().source_objects.size() != 1 || state.document_identities.size() != 4 ||
      !state.scoped_identities.empty() || !state.variables.empty() || !state.modes.empty() || state.active_mode_id ||
      !state.bindings.empty() || !state.local_overrides.empty() || !state.ranges.empty()) return std::nullopt;
  const auto& source = state.definitions.front().source_objects.front();
  const auto& live = *edit->objects.front().after;
  const auto* instance = std::get_if<ComponentInstanceContentV1>(&live.content);
  const SourcePath path{{ids.definition, ids.source}};
  if (source.id != ids.source || source.kind != ObjectKind::kShape || source.kind_version != 1 ||
      source.placement.parent_id || source.placement.order_key != OrderKey({1}) || source.transform != request.sourceTransform ||
      source.content != ObjectContent{request.shape} || !source.erase_masks.empty() || live.id != ids.instance ||
      live.kind != ObjectKind::kComponentInstance || live.kind_version != 1 || live.placement.parent_id ||
      live.placement.order_key != OrderKey({1}) || live.transform != request.instanceTransform ||
      !live.properties.entries.empty() || !live.erase_masks.empty() || !instance || instance->version != 1 || instance->definition_id != ids.definition ||
      instance->mappings.size() != 1 || instance->mappings.front().source != path ||
      instance->mappings.front().materialized_id != ids.materialized || !instance->overrides.empty()) return std::nullopt;
  const std::array<IdentityRole, 4> roles{IdentityRole::kDefinition, IdentityRole::kSourceObject,
      IdentityRole::kInstance, IdentityRole::kMaterialized};
  for (std::size_t index = 0; index < values.size(); ++index) {
    const auto found = std::find_if(state.document_identities.begin(), state.document_identities.end(),
        [&](const auto& identity) { return identity.key.id == values[index]; });
    if (found == state.document_identities.end() || found->key.scope != semantic::internal::IdentityScope::kDocument ||
        found->key.owner || found->key.text_container || found->role != roles[index] || found->retired_by ||
        found->origin.kind != semantic::internal::IdentityOriginKind::kCreated || found->origin.creation_operation != operation ||
        found->origin.initial_role != roles[index] || found->origin.adoption_basis || found->origin.copy_source) return std::nullopt;
    if (index == 3) {
      if (found->origin.initial_owner != ids.instance || found->current_owner != ids.instance ||
          found->origin.initial_path != path || found->current_path != path) return std::nullopt;
    } else if (found->origin.initial_owner || found->current_owner || found->origin.initial_path || found->current_path)
      return std::nullopt;
  }
  // Compare against normalization of the actual request, including authored
  // defaults, while preserving the exact owner-issued identity graph.
  auto expected = *candidate;
  auto& expectedEdit = std::get<EditDesignStateOpV1>(expected.payload);
  auto& expectedSource = expectedEdit.after->definitions.front().source_objects.front();
  expectedSource.properties = request.properties;
  const auto normalized = normalizeOperation(expected);
  if (!normalized.ok() || normalized.value.payload != candidate->payload || !owner.ownsSemanticReadView(*view) ||
      semantic::internal::auditDesignDocument(state, std::span<const ObjectRecord>{&live, 1}, *owner.resourceManifestPort_).issue !=
          semantic::internal::DesignDocumentAuditIssue::kNeedsFinalValidation) return std::nullopt;
  StagedObjectView staged(owner.semanticObjects_);
  staged.stageDesignState(edit->after);
  if (!staged.stageCreate(live) || semantic::internal::prepareDesignHistoryInverseBudget(
      *candidate, owner.semanticObjects_, staged).issue != semantic::internal::DesignHistoryInverseBudgetIssue::kReady ||
      !owner.ownsSemanticReadView(*view) || owner.multiSelectionPermissionRevision_ != permissionRevision ||
      !owner.multiSelectionPermissionAllowed_) return std::nullopt;
  {
    struct Lane final { bool& active; explicit Lane(bool& value) noexcept : active(value) { active = true; }
      ~Lane() { active = false; } } lane(owner.publicationCallbackActive_);
    semantic::internal::observeIntentPrepare(139U, 0U);
  }
  if (!owner.ownsSemanticReadView(*view) || !owner.multiSelectionPermissionAllowed_ ||
      owner.multiSelectionPermissionRevision_ != permissionRevision ||
      owner.canonicalCommitClock_.lastCommittedOrdinal() != basisOrdinal || owner.canonicalCommitClock_.runtimeEpoch() != basisEpoch ||
      semantic::internal::AcceptedOperationAccess::find(owner.appliedOperations_, operation)) return std::nullopt;
  CanvasEditingRuntime::FirstFrameReservation reservation{std::move(*candidate), owner.nextObjectIdentityOrdinal_,
      owner.nextHistoryOperationOrdinal_, nextObject, nextOperation, permissionRevision};
  struct Release final {
    CanvasEditingRuntime& owner;
    ~Release() { owner.reservedFirstFrame_ = nullptr; }
  } release{owner};
  owner.reservedFirstFrame_ = &reservation;
  if (!owner.history_.executeUndoable(reservation.operation) || !reservation.committed) return std::nullopt;
  return FirstComponentReceipt{ids, owner.semanticGeneration_.current(), owner.lastAppliedCommit_->commit_stamp};
} catch (...) { return std::nullopt; }

std::optional<semantic::CanonicalCommitStamp> internal::FirstComponentSubmitter::edit(
    CanvasEditingRuntime& owner, const semantic::SemanticReadView& view, const FirstComponentReceipt& receipt,
    ComponentEdit action, float opacity) try {
  using namespace semantic;
  using namespace semantic::internal;
  if (std::this_thread::get_id() != owner.ownerThread_ || owner.emptyFrameRequestActive_ ||
      owner.frameRecoveryActive_ || owner.frameCompensationActive_ || owner.designIdReserved() ||
      !owner.textReady() || !owner.operationNamespaceBound_ ||
      !owner.multiSelectionPermissionAllowed_ || owner.explicitIntentActive_ || owner.appearanceSession_ ||
      !owner.readOnlyObjects_.empty() || !owner.ownsSemanticReadView(view) || !view.designState() ||
      view.size() != 1 || !view.manifest() || !owner.acceptedAdoptionEvidence_ ||
      owner.acceptedAdoptionEvidence_->operation != receipt.ids.operation ||
      owner.canonicalCommitClock_.lastCommittedOrdinal().value() != owner.history_.size() ||
      receipt.stamp.runtime_epoch != owner.canonicalCommitClock_.runtimeEpoch() ||
      receipt.stamp.ordinal.value() != 1 || receipt.generation.value() != 1 ||
      !std::isfinite(opacity) || opacity < 0 || opacity > 1) return {};
  const auto& ids = receipt.ids;
  const auto* original = AcceptedOperationAccess::find(owner.appliedOperations_, ids.operation);
  const auto* live = view.find(ids.instance);
  if (!original || original->document_id != owner.documentId_ || !live) return {};
  const auto& state = *view.designState();
  auto child = componentOccurrence(state, *live, *view.manifest());
  if (!child || child->id != ids.materialized || state.definitions.front().definition_id != ids.definition ||
      state.definitions.front().root_source_id != ids.source) return {};
  auto nextOperation = owner.nextHistoryOperationOrdinal_;
  if (!nextOperation || nextOperation == std::numeric_limits<std::uint64_t>::max()) return {};
  const auto operation = owner.localOperationIdentity(nextOperation++);
  if (operation.isZero() || AcceptedOperationAccess::find(owner.appliedOperations_, operation)) return {};
  auto nextObject = owner.nextObjectIdentityOrdinal_;
  EditDesignStateOpV1 change;
  change.before = change.after = state;
  auto& ledger = change.after->document_identities;
  auto root = *live;
  auto& instance = std::get<ComponentInstanceContentV1>(root.content);
  if (action == ComponentEdit::sourceOpacity) {
    auto& definition = change.after->definitions.front();
    if (definition.revision == std::numeric_limits<std::uint64_t>::max()) return {};
    auto& properties = definition.source_objects.front().properties.entries;
    const auto found = std::find_if(properties.begin(), properties.end(), [](const auto& p) { return p.field_id == 3; });
    if ((found == properties.end() && opacity == 1) ||
        (found != properties.end() && found->value == PropertyValue{opacity})) return {};
    if (found != properties.end()) properties.erase(found);
    if (opacity != 1) properties.insert(properties.begin(), {3, PropertyValue{opacity}});
    ++definition.revision;
  } else if (action == ComponentEdit::setOpacity) {
    if (instance.overrides.empty()) {
      if (ledger.size() >= 65535 || !nextObject || nextObject == std::numeric_limits<std::uint64_t>::max()) return {};
      auto id = ObjectId::fromUint64(nextObject++);
      id.bytes[15] = 0x4FU;
      for (std::size_t i = 0; i < id.bytes.size(); ++i) id.bytes[i] ^= owner.operationNamespace_.bytes[i];
      if (id.isZero()) return {};
      IdentityRecord identity;
      identity.key.id = id;
      identity.origin.creation_operation = operation;
      identity.origin.initial_role = identity.role = IdentityRole::kInstanceOverride;
      ledger.push_back(identity);
      std::sort(ledger.begin(), ledger.end(), [](const auto& a, const auto& b) {
        return identityKeyOrder(a.key) < identityKeyOrder(b.key);
      });
      InstanceOverride item;
      item.override_id = id;
      item.target.emplace();
      item.target->object_id = ids.instance;
      item.target->instance_source = instance.mappings.front().source;
      item.target->kind = DesignTargetKind::kProperty;
      item.target->property_field_id = 3;
      item.action = InstanceOverrideAction::kSetValue;
      instance.overrides.push_back(std::move(item));
    }
    instance.overrides.front().value = PropertyValue{opacity};
  } else if (action == ComponentEdit::clearOpacity) {
    if (instance.overrides.empty()) return {};
    for (auto& identity : ledger)
      if (identity.key.id == instance.overrides.front().override_id) identity.retired_by = operation;
    instance.overrides.clear();
  } else if (action == ComponentEdit::detach) {
    for (const auto& item : instance.overrides)
      for (auto& identity : ledger)
        if (identity.key.id == item.override_id) identity.retired_by = operation;
    root.kind = ObjectKind::kGroup;
    root.content = GroupContent{};
    for (auto& identity : ledger) {
      if (identity.key.id != ids.instance && identity.key.id != ids.materialized) continue;
      identity.role = IdentityRole::kObject;
      identity.current_owner.reset();
      identity.current_path.reset();
    }
    change.objects.push_back({child->id, {}, *child});
  } else return {};
  if (root != *live) change.objects.push_back({root.id, *live, root});
  std::sort(change.objects.begin(), change.objects.end(), [](const auto& a, const auto& b) {
    return a.object_id < b.object_id;
  });
  auto normalized = normalizeOperation(Operation{operation, owner.documentId_, 1, 1, std::move(change)});
  if (!normalized.ok() || !owner.ownsSemanticReadView(view)) return {};
  CanvasEditingRuntime::FirstFrameReservation request{normalized.value, owner.nextObjectIdentityOrdinal_,
      owner.nextHistoryOperationOrdinal_, nextObject, nextOperation, owner.multiSelectionPermissionRevision_};
  struct Guard final {
    CanvasEditingRuntime& owner;
    ~Guard() { owner.reservedFirstFrame_ = nullptr; owner.emptyFrameRequestActive_ = false; }
  } guard{owner};
  owner.emptyFrameRequestActive_ = true;
  owner.reservedFirstFrame_ = &request;
  if (!owner.history_.executeUndoable(request.operation) || !request.committed) return {};
  return owner.lastAppliedCommit_->commit_stamp;
} catch (...) { return {}; }

std::optional<foundation::ObjectId> CanvasEditingRuntime::createEmptyFrame(
    const semantic::FrameContentV1& frame, const semantic::OrderKey& order,
    const semantic::Transform2D& transform) noexcept try {
  if (std::this_thread::get_id() != ownerThread_) return std::nullopt;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
  if (canvas::qualification::observing(fc08Qualification_)) return std::nullopt;
  canvas::qualification::FaultScope fault{fc08Qualification_.get()};
#endif
  const auto key = order.bytes();
  if (emptyFrameRequestActive_ || frameRecoveryActive_ || frameCompensationActive_ || designIdReserved() || !operationNamespaceBound_ ||
      !textReady() || explicitIntentActive_ || appearanceSession_ || !readOnlyObjects_.empty() ||
      semanticObjects_.size() != 0 || semanticObjects_.designState() ||
      semanticGeneration_.current().value() != 0 || canonicalCommitClock_.lastCommittedOrdinal().value() != 0 ||
      canonicalCommitClock_.runtimeEpoch().value() == 0 || submittedOperationCount_ != 0 ||
      history_.canUndo() || history_.canRedo() || !resourceManifestPort_ ||
      resourceManifestPort_->schema_version != 1 || !resourceManifestPort_->entries.empty() ||
      !resourceManifestPort_->retired_entries.empty() || !frame.children.empty() ||
      key.size() != 1 || key.front() != 1) return std::nullopt;
  const auto view = captureSemanticReadView();
  if (!view || !ownsSemanticReadView(*view)) return std::nullopt;

  // Reserve bounded ordinals locally. Neither owner counter changes on
  // rejection, cancellation, resource invalidation or allocation failure.
  auto nextObject = nextObjectIdentityOrdinal_;
  foundation::ObjectId objectId{};
  for (unsigned attempt = 0; attempt < 4096 && nextObject != 0 &&
       nextObject != std::numeric_limits<std::uint64_t>::max(); ++attempt) {
    auto candidate = foundation::ObjectId::fromUint64(nextObject++);
    candidate.bytes[15] = 0x4FU;
    for (std::size_t i = 0; i < candidate.bytes.size(); ++i) candidate.bytes[i] ^= operationNamespace_.bytes[i];
    if (!candidate.isZero() && !semanticObjects_.contains(candidate)) { objectId = candidate; break; }
  }
  auto nextOperation = nextHistoryOperationOrdinal_;
  semantic::OperationId operationId{};
  for (unsigned attempt = 0; attempt < 4096 && nextOperation != 0 &&
       nextOperation != std::numeric_limits<std::uint64_t>::max(); ++attempt) {
    const auto candidate = localOperationIdentity(nextOperation++);
    if (!candidate.isZero() && !semantic::internal::AcceptedOperationAccess::find(appliedOperations_, candidate)) {
      operationId = candidate; break;
    }
  }
  if (objectId.isZero() || operationId.isZero() || !ownsSemanticReadView(*view)) return std::nullopt;
  semantic::ObjectRecord object;
  object.id = objectId; object.kind = semantic::ObjectKind::kFrame; object.kind_version = 1;
  object.placement.order_key = order; object.transform = transform; object.content = frame;
  semantic::internal::IdentityRecord identity;
  identity.key = {semantic::internal::IdentityScope::kDocument, objectId, {}, {}};
  identity.origin.creation_operation = operationId;
  identity.origin.initial_role = semantic::internal::IdentityRole::kObject;
  identity.role = semantic::internal::IdentityRole::kObject;
  semantic::EditDesignStateOpV1 edit;
  edit.after.emplace(); edit.after->document_identities.push_back(identity);
  edit.objects.push_back({objectId, std::nullopt, object});
  const semantic::Operation candidate{operationId, documentId_, 1, 1, std::move(edit)};
  auto normalized = semantic::normalizeOperation(candidate);
  if (!normalized.ok() || !ownsSemanticReadView(*view)) return std::nullopt;
  FirstFrameReservation request{normalized.value, nextObjectIdentityOrdinal_, nextHistoryOperationOrdinal_,
      nextObject, nextOperation, multiSelectionPermissionRevision_};
  struct RequestGuard final {
    CanvasEditingRuntime& owner;
    ~RequestGuard() { owner.reservedFirstFrame_ = nullptr; owner.emptyFrameRequestActive_ = false; }
  } guard{*this};
  emptyFrameRequestActive_ = true;
  reservedFirstFrame_ = &request;
  if (!history_.executeUndoable(request.operation) || !request.committed) return std::nullopt;
  return objectId;
} catch (...) { return std::nullopt; }

std::optional<foundation::ObjectId> CanvasEditingRuntime::createProgrammaticShape(
    std::uint32_t kind, double x, double y, double width, double height,
    const runtime::CanvasAppearance& style, std::optional<foundation::ObjectId> requestedId) noexcept {
  if (!textReady() || explicitIntentActive_ || appearanceSession_ || kind<1 || kind>5 ||
      !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height) ||
      std::abs(x)>1e7 || std::abs(y)>1e7 || width<=0 || height<=0 || width>1e7 || height>1e7 ||
      !validAppearance(style)) return std::nullopt;
  try {
    semantic::ObjectRecord object;
    object.id=requestedId ? *requestedId : allocateTextIdentity();
    if (requestedId && semanticObjects_.contains(*requestedId)) return std::nullopt;
    if (object.id.isZero()) return std::nullopt;
    object.kind=semantic::ObjectKind::kShape;
    object.kind_version=shapeCreationVersion(kind);
    object.content=semantic::ShapeContent{kind,width,height};
    object.transform.tx=x; object.transform.ty=y;
    object.properties=appearanceProperties(style,true);
    auto order=semanticObjects_.lastChildOrderBytes(std::nullopt);
    if (!nextSiblingOrderKey(order)) return std::nullopt;
    object.placement.order_key=semantic::OrderKey(std::move(order));
    const auto forward=allocateOperationId(), inverse=allocateOperationId();
    if (forward.isZero() || inverse.isZero()) return std::nullopt;
    if (!applyLocalHistoryOperation({forward,documentId_,1,1,semantic::InsertObjectsOp{{object}}},
          {inverse,documentId_,1,1,semantic::DeleteObjectsOp{{object.id}}})) return std::nullopt;
    return object.id;
  } catch (...) { return std::nullopt; }
}

bool CanvasEditingRuntime::insertProgrammaticRoundStroke(const runtime::ProgrammaticRoundStrokeInsert& request) noexcept {
  if (!textReady() || explicitIntentActive_ || appearanceSession_ || request.objectId.isZero() ||
      request.generation!=semanticGeneration().value() || semanticObjects_.contains(request.objectId) ||
      !foundation::validInkBrushConfig(request.brush,true) || request.brush.family!=foundation::InkFamily::kRound ||
      request.knots.empty() || request.knots.size()>262144 ||
      !std::all_of(request.transform.begin(),request.transform.end(),[](double x){return std::isfinite(x) && std::abs(x)<=1e7;}) ||
      !std::all_of(request.knots.begin(),request.knots.end(),[](const auto& k){return std::isfinite(k.x)&&std::isfinite(k.y)&&std::abs(k.x)<=1e7&&std::abs(k.y)<=1e7;})) return false;
  try {
    semantic::ObjectRecord object;
    object.id=request.objectId; object.kind=semantic::ObjectKind::kVectorStroke; object.kind_version=3;
    object.content=semantic::CompactStrokeContent{{request.brush,request.seed,request.knots}};
    const auto& m=request.transform; object.transform={m[0],m[1],m[2],m[3],m[4],m[5]};
    auto order=semanticObjects_.lastChildOrderBytes(std::nullopt);
    if (!nextSiblingOrderKey(order)) return false;
    object.placement.order_key=semantic::OrderKey(std::move(order));
    const auto forward=allocateOperationId(), inverse=allocateOperationId();
    if (forward.isZero() || inverse.isZero()) return false;
    return applyLocalHistoryOperation({forward,documentId_,1,3,semantic::AddStrokeOp{object}},
      {inverse,documentId_,1,1,semantic::DeleteObjectsOp{{object.id}}});
  } catch (...) { return false; }
}

std::optional<foundation::ObjectId> CanvasEditingRuntime::submitProgrammaticStroke(
    const foundation::InkBrushConfig& config, std::span<const ink::BrushSample> samples,
    std::optional<foundation::ObjectId> requestedId) noexcept {
  if (closed_ || std::this_thread::get_id() != ownerThread_ || publicationCallbackActive_ ||
      !textReady() || explicitIntentActive_ || appearanceSession_ ||
      !foundation::validInkBrushConfig(config, true) ||
      config.family != foundation::InkFamily::kRound || samples.empty() || samples.size() > 262144)
    return std::nullopt;
  try {
    std::uint64_t sequence = 0, time = 0;
    for (std::size_t index = 0; index < samples.size(); ++index) {
      const auto& sample = samples[index];
      if (!std::isfinite(sample.x) || !std::isfinite(sample.y) || std::abs(sample.x)>1e7 || std::abs(sample.y)>1e7 ||
          sample.sequence <= sequence || (sequence && sample.timestampNs < time) ||
          (sample.pressurePresent && (!std::isfinite(sample.pressure) || sample.pressure < 0 || sample.pressure > 1)) ||
          (sample.terminal && index + 1 != samples.size())) return std::nullopt;
      sequence = sample.sequence;
      time = sample.timestampNs;
    }
    const auto ordinal = localOperationOrdinal();
    if (!ordinal) return std::nullopt;
    ink::BrushPackage package;
    package.profileId = "round-regular";
    package.compactConfig = config;
    ink::BrushSession session(ordinal, ink::resolveBrushState(package, 0x4500ULL + ordinal));
    ink::BrushPreviewDelta unused;
    ink::BrushCommitIntent intent;
    if (!session.begin() || session.append(samples, {}, unused) != ink::BrushSessionError::kNone ||
        session.seal(intent) != ink::BrushSessionError::kNone || !BrushCommitAdapter::valid(intent, package))
      return std::nullopt;
    const auto objectId = requestedId ? *requestedId : allocateObjectIdentity(foundation::ObjectId::fromUint64(ordinal));
    if (requestedId && semanticObjects_.contains(*requestedId)) return std::nullopt;
    const auto inverseId = allocateOperationId();
    if (objectId.isZero() || inverseId.isZero()) return std::nullopt;
    auto forward = BrushCommitAdapter::build(intent, package, ordinal, documentId_,
                                             localOperationIdentity(ordinal), objectId);
    // Keep the same compact-stroke codec verification and encoded publication
    // path as interactive brush commits before any canonical mutation.
    const auto encoded = semantic::SemanticCodec::encodeProtobufOperation(forward);
    if (!encoded.ok()) return std::nullopt;
    const auto decoded = semantic::SemanticCodec::decodeProtobufOperation(encoded.bytes);
    if (!decoded.ok()) return std::nullopt;
    const auto* add = std::get_if<semantic::AddStrokeOp>(&decoded.operation.payload);
    const auto* stroke = add ? std::get_if<semantic::CompactStrokeContent>(&add->object.content) : nullptr;
    if (!stroke || stroke->stroke.config != config || stroke->stroke.seed != intent.seed ||
        stroke->stroke.knots != intent.knots) return std::nullopt;
    semantic::Operation inverse{inverseId, documentId_, 1, 1, semantic::DeleteObjectsOp{{objectId}}};
    if (!applyLocalHistoryOperation(std::move(forward), std::move(inverse), encoded.bytes)) return std::nullopt;
    return objectId;
  } catch (...) {
    return std::nullopt;
  }
}

bool CanvasEditingRuntime::beginBrushSession(std::uint64_t pointerId,
                                          std::uint32_t profile) noexcept {
  if (closed_ || std::this_thread::get_id() != ownerThread_ || publicationCallbackActive_) return false;
  const auto profileId = profile == 1U ? "vector-solid-v1"
      : profile == 2U ? "marker-flat-v1"
      : profile == 3U ? "chalk-grain-v1" : profile == 4U ? "membrane-v1" : "";
  if (*profileId == '\0') return false;
  const auto loaded = brushCatalog_.loadDefault(profileId,
      profileId == selectedBrushProfile_ ? selectedBrushRevision_ : 1U);
  if (!loaded) return false;
  return beginBrushSession(pointerId, loaded.package, 0x4500ULL + pointerId);
}

bool CanvasEditingRuntime::beginBrushSession(std::uint64_t pointerId,
                                          const ink::BrushPackage& package,
                                          std::uint64_t seed) noexcept {
  if (closed_ || std::this_thread::get_id() != ownerThread_ || publicationCallbackActive_) return false;
  std::lock_guard lock(previewStateMutex_);
  if (pointerId == 0U ||
      (package.profileId != "vector-solid-v1" && package.profileId != "marker-flat-v1" &&
       package.profileId != "chalk-grain-v1" && package.profileId != "membrane-v1" && !package.compactConfig) ||
      package.packageId.empty() ||
      brushSessions_.contains(pointerId)) return false;
  auto capturedPackage = package;
  capturedPackage.vector.size = inkSize_;
  capturedPackage.paint.red = inkRed_;
  capturedPackage.paint.green = inkGreen_;
  capturedPackage.paint.blue = inkBlue_;
  capturedPackage.paint.alpha = inkAlpha_;
  capturedPackage.paint.opacity = inkOpacity_;
  if(capturedPackage.compactConfig&&inkBrushConfig_)capturedPackage.compactConfig=inkBrushConfig_;
  if(capturedPackage.compactConfig){auto& c=*capturedPackage.compactConfig;c.size=inkSize_;c.opacity=inkOpacity_;c.color={inkRed_,inkGreen_,inkBlue_,inkAlpha_};}
  auto state = ink::resolveBrushState(capturedPackage, seed);
  brushPackageDigest_ = ink::brushPackageCanonicalDigest(package);
  brushResolvedStateDigest_ = kFnvOffset;
  brushResolvedStateDigest_ = hashBytes(brushResolvedStateDigest_, package.packageId.data(),
                                        package.packageId.size());
  brushResolvedStateDigest_ = hashValue(brushResolvedStateDigest_, package.revision);
  brushResolvedStateDigest_ = hashValue(brushResolvedStateDigest_, quantize(package.vector.size));
  brushResolvedStateDigest_ = hashValue(brushResolvedStateDigest_, quantize(package.vector.thinning));
  brushResolvedStateDigest_ = hashValue(brushResolvedStateDigest_, quantize(package.vector.smoothing));
  brushResolvedStateDigest_ = hashValue(brushResolvedStateDigest_, quantize(package.vector.streamline));
  brushResolvedStateDigest_ = hashValue(brushResolvedStateDigest_, state.seed);
  auto session = std::make_unique<ink::BrushSession>(pointerId, std::move(state));
  if (!session->begin()) return false;
  if (!platformPresentedInk_ && displayOwner_ && !reserveDisplay(pointerId, DisplayKind::kBrush)) return false;
  if (brushSessions_.empty() && !brushPreviewAwaitingHandoff()) presentedBrushViewport_.reset();
  brushSessions_.emplace(pointerId, std::move(session));
  brushSessionPackages_[pointerId] = capturedPackage;
  brushSessionSeeds_[pointerId] = seed;
  brushPreviews_.erase(pointerId);
  if (platformPresentedInk_) return true;
  if (previewController_ != nullptr)
    previewController_->setPresentationStyle(inkPreviewStyle(inkPreviewColor_, boardColorMode_));
  if (arcPreviewSink_ != nullptr) {
    ink::BrushPreviewDelta initial;
    const auto disposition = arcPreviewSink_->begin(
        ink::PreviewIdentity{1U, pointerId, 1U}, initial);
    if (disposition == ink::PreviewSubmitResult::kRejected) {
      brushSessions_.erase(pointerId);
      brushSessionPackages_.erase(pointerId);
      brushSessionSeeds_.erase(pointerId);
      return false;
    }
  }
  if (previewProvider_ == nullptr || previewController_ == nullptr ||
      !previewController_->begin(1U, pointerId, 1U, previewProvider_->generation())) {
    if (arcPreviewSink_ != nullptr)
      (void)arcPreviewSink_->cancel(ink::PreviewIdentity{1U, pointerId, 1U});
    brushSessions_.erase(pointerId);
    brushSessionPackages_.erase(pointerId);
    brushSessionSeeds_.erase(pointerId);
    brushPreviews_.erase(pointerId);
    return false;
  }
  // begin() replaces the contour when the host reuses a pointer. An old
  // presentation deadline must never retire its new contact.
  for (std::size_t i = 0; i < heldBrushCount_; ++i) {
    if (heldBrushPreviews_[i].session != pointerId) continue;
    heldBrushPreviews_[i] = heldBrushPreviews_[--heldBrushCount_];
    break;
  }
  return true;
}

bool CanvasEditingRuntime::selectTool(ToolMode mode) noexcept {
  if (closed_ || !brushSessions_.empty()) return false;
  dispatchRuntime_.cancelAll();
  toolMode_ = mode;
  if (mode == ToolMode::kObjectEraser || mode == ToolMode::kPartialEraser)
    eraserMode_ = static_cast<std::uint32_t>(mode);
  panTool_ = false;
  cancelPlacementCreation();
  creationMode_ = false;
  creations_.clear();
  creationClickOrigins_.clear();creationSiblingPrototypes_.clear();
  (void)clearCreationHover();
  creationFences_.clear();
  quickConnectorStarts_.clear();
  return true;
}

bool CanvasEditingRuntime::setPanTool(bool enabled) noexcept {
  if (!brushSessions_.empty() || !eraserTraces_.empty() || !keyedStrokeIds_.empty()) return false;
  dispatchRuntime_.cancelAll();
  (void)clearCreationHover();
  panTool_ = enabled;
  cancelPlacementCreation();
  creationMode_ = false;
  creations_.clear();
  creationClickOrigins_.clear();creationSiblingPrototypes_.clear();
  (void)clearCreationHover();
  creationFences_.clear();
  quickConnectorStarts_.clear();
  if (enabled) {
    toolMode_ = ToolMode::kBrush;
    if (selectionMode_) (void)setSelectionMode(false);
  }
  return true;
}

bool CanvasEditingRuntime::idleBrushTool() const noexcept {
  return toolMode_ == ToolMode::kBrush && !panTool_ && !selectionMode_ && !textTool_ &&
      !creationMode_ && !creationHover_ && !selectionView_ && !selectedObjectCount() &&
      !selectionTransformActive() && !regionSelectionActive() && !editingPointer_.valid() &&
      !connectorHover_ && acquisitionClickPointers_.empty() && quickConnectorStarts_.empty() &&
      brushSessions_.empty() && eraserTraces_.empty() && keyedStrokeIds_.empty();
}

bool CanvasEditingRuntime::setSelectionMode(bool enabled) noexcept {
  if (!brushSessions_.empty() || !eraserTraces_.empty() || !keyedStrokeIds_.empty()) {
    return false;
  }
  // Selecting another preset requests selection-off even when an idle pen
  // already owns the tool. Cancelling empty selection sessions would submit
  // identical canonical pixels and fence the new pen's first preview.
  if (!enabled && idleBrushTool()) return true;
  if (selectionMode_ != enabled) {
    connectorHover_.reset();
    if (sectionTitleEditor_) { sectionTitleEditor_.reset(); markCanonicalPresentationDirty(); }
    dispatchRuntime_.cancelAll();
    coordinator_->reset();viewportController_->endGesture();
    resetTextTap();
  }
  (void)clearCreationHover();
  selectionMode_ = enabled;
  if (enabled) {
    cancelPlacementCreation();
    creationMode_ = false;
    creations_.clear();
  creationClickOrigins_.clear();creationSiblingPrototypes_.clear();
  (void)clearCreationHover();
    creationFences_.clear();
  }
  if (!enabled) { cancelSelectionTransform(); cancelRegionSelection(); acquisitionClickPointers_.clear(); selectionView_.reset(); }
  if (enabled) panTool_=false;
  if (!enabled) quickConnectorStarts_.clear();
  canonicalPresentationDirty_ = true;
  return true;
}

bool CanvasEditingRuntime::selectAtViewPoint(float x, float y) noexcept {
  if (!selectionMode_ || runtimeSceneHost_ == nullptr ||
      !std::isfinite(x) || !std::isfinite(y)) return false;
  const auto content = viewportController_->viewToContent(x, y);
  const auto tested = selectionPointHits({content.first,content.second});
  if (!tested) return false;
  const auto& ids = tested.value().frontToBack;
  return selectPointRoot(ids.empty() ? foundation::ObjectId{} : resolveSelectionRoot(ids.front()));
}

bool CanvasEditingRuntime::selectPointRoot(foundation::ObjectId selectedId) noexcept {
  if (selectedId.isZero()) {
    selection_.cancel();
    selectionView_.reset();
    snapGuides_.clear();
    canonicalPresentationDirty_ = true;
    return true;
  }
  const bool selected = selection_.click(selectedId);
  if (selected) {
    snapGuides_.clear();
    canonicalPresentationDirty_ = true;
  }
  return selected && renderSelectionOverlay();
}

CanvasEditingRuntime::DisplayRecord* CanvasEditingRuntime::findDisplay(std::uint64_t session,DisplayKind kind) noexcept {
  for(auto& r:displayRecords_)if(r.serial&&r.session==session&&r.kind==kind)return &r;
  return nullptr;
}
CanvasEditingRuntime::DisplayRecord* CanvasEditingRuntime::reserveDisplay(std::uint64_t session,DisplayKind kind) noexcept {
  if(!session||nextDisplaySerial_==0||findDisplay(session,kind))return nullptr;
  for(auto& r:displayRecords_)if(!r.serial){
    r={};r.serial=nextDisplaySerial_++;r.session=session;r.kind=kind;r.key=displayInputKey_;
    r.document=documentId_;r.view=viewId_.value();r.surface=surface_.generation;r.metrics=surface_.metricsGeneration;
    r.resource=presentationResourceEpoch_;r.camera=cameraGeneration();
    // Content revisions restart for a new brush session. Its display lifetime
    // must still differ from a previous GPU capture using the same pointer.
    if(kind==DisplayKind::kBrush)++previewDisplayRevision_;
    AXIOM_IF_EVENT("display_admit serial=%llu session=%llu source=%llu pointer=%llu contactgen=%llu camera=%llu surface=%llu",(unsigned long long)r.serial,(unsigned long long)r.session,(unsigned long long)r.key.source,(unsigned long long)r.key.pointer,(unsigned long long)r.key.generation,(unsigned long long)r.camera,(unsigned long long)r.surface);
    G5_OBSERVE(g5::Kind::Admission,g5::Tag::display_record,true,r.serial,r.session,static_cast<unsigned>(kind),r.key.source,r.key.pointer,r.key.generation,r.view,r.surface,r.metrics,r.resource,r.camera);
    return &r;
  }
  return nullptr;
}
void CanvasEditingRuntime::cancelDisplay(std::uint64_t session,DisplayKind kind) noexcept {
  if(auto* r=findDisplay(session,kind);r&&!r->sealed){
    if(kind==DisplayKind::kBrush)++previewDisplayRevision_;
    AXIOM_IF_EVENT("display_cancel serial=%llu session=%llu",(unsigned long long)r->serial,(unsigned long long)r->session);
    G5_OBSERVE(g5::Kind::Terminal,g5::Tag::display_record,true,r->serial,3);*r={};
  }
}
void CanvasEditingRuntime::sealDisplay(DisplayRecord& r,const semantic::CanonicalCommitRecord& commit,foundation::ObjectId object) noexcept {
  // Contiguous brush appends preserve previous strokes. Undo, erasure
  // and other edits invalidate their overlays at the next opportunity.
  if (heldBrushCount_ && r.kind == DisplayKind::kBrush && heldBrushGeneration_ == commit.before_generation)
    heldBrushGeneration_ = commit.after_generation;
  r.sealed=true;r.operation=commit.operation_id;r.commit=commit.commit_stamp;r.semantic=commit.after_generation;
  r.scene=sceneRevision();r.object=object;
  AXIOM_IF_EVENT("display_seal serial=%llu session=%llu commit=%llu semantic=%llu scene=%llu",(unsigned long long)r.serial,(unsigned long long)r.session,(unsigned long long)r.commit.ordinal.value(),(unsigned long long)r.semantic.value(),(unsigned long long)r.scene);
  G5_OBSERVE(g5::Kind::Commit,g5::Tag::display_record,true,r.serial,r.session,g5::word(r.operation,0),g5::word(r.operation,1),r.commit.runtime_epoch.value(),r.commit.ordinal.value(),r.semantic.value(),r.scene);
}
void CanvasEditingRuntime::freezeDisplayRoster(const render::FramePlan& plan) noexcept {
  const render::RuntimeFrameIdentity identity{plan.frame.viewId,plan.frame.frameId,plan.frame.sceneReadToken.value(),plan.frame.sceneGeneration.value(),plan.frame.surfaceGeneration,plan.frame.metricsGeneration};
  if(exactDisplayRoster_.frozen&&exactDisplayRoster_.frame==identity)return;
  exactDisplayRoster_={};auto& roster=exactDisplayRoster_;roster.frame=identity;roster.document=documentId_;
  roster.provider=activeSurfaceProvider();roster.resource=presentationResourceEpoch_;roster.camera=plan.frame.camera.generation.value();
  for(auto& r:displayRecords_)if(r.serial&&r.sealed&&r.document==documentId_&&r.view==viewId_.value()&&
      r.commit.runtime_epoch==canonicalCommitClock_.runtimeEpoch()&&r.semantic<=plan.frame.sceneGeneration){
    if(r.semantic==plan.frame.sceneGeneration)r.scene=plan.frame.sceneReadToken.value();
    roster.serials[roster.count]=r.serial;
    const bool own=r.semantic==plan.frame.sceneGeneration&&r.surface==plan.frame.surfaceGeneration.value()&&r.metrics==plan.frame.metricsGeneration.value()&&r.resource==roster.resource;
    roster.outcomes[roster.count++]=own&&r.kind==DisplayKind::kErase?0:r.kind==DisplayKind::kBrush&&!sceneCoordinator_->runtimeScene().find(r.object)?2:1;
  }
  roster.frozen=true;
  G5_OBSERVE(g5::Kind::Basis,g5::Tag::display_roster,true,identity.frameId.value(),identity.documentRevision,identity.sceneGeneration,identity.surfaceGeneration.value(),identity.metricsGeneration.value(),roster.count,roster.resource,roster.camera);
  for(std::size_t i=0;i<roster.count;++i)G5_OBSERVE(g5::Kind::Basis,g5::Tag::display_roster,true,identity.frameId.value(),roster.serials[i]);
}
bool CanvasEditingRuntime::bindDisplayWork(const DisplayWorkBasis& work,const render::RuntimeFrameIdentity& frame) noexcept {
  auto& r=submittedDisplayRoster_;
  if(!r.frozen||r.frame!=frame||r.document!=documentId_||r.provider!=activeSurfaceProvider()||r.resource!=presentationResourceEpoch_||
      work.runtime!=displayOwner_||!work.runtime||!work.lifetime||!work.attachment||!work.work)return false;
  if(r.bound)return r.work==work;
  r.work=work;r.bound=true;
  G5_OBSERVE(g5::Kind::Submit,g5::Tag::display_roster,true,frame.frameId.value(),work.runtime,work.lifetime,work.attachment,work.work,r.count);
  return true;
}
void CanvasEditingRuntime::completeDisplayWork(const DisplayWorkBasis& work,const render::RuntimeFrameIdentity& frame) noexcept {
  auto& roster=submittedDisplayRoster_;
  if(!roster.bound||roster.work!=work||roster.frame!=frame||!lastPresentedCanonicalFrame_||*lastPresentedCanonicalFrame_!=frame||
      roster.document!=documentId_||roster.provider!=activeSurfaceProvider()||roster.resource!=presentationResourceEpoch_||
      frame.surfaceGeneration.value()!=surface_.generation||frame.metricsGeneration.value()!=surface_.metricsGeneration||
      roster.camera!=cameraGeneration()||!lastPresentedCanonicalFrameState_||lastPresentedCanonicalFrameState_->camera.generation.value()!=roster.camera)return;
  std::lock_guard providerLock(previewProviderMutex_);
  std::lock_guard lock(previewStateMutex_);
  for(std::size_t i=0;i<roster.count;++i)for(auto& r:displayRecords_)if(r.serial==roster.serials[i]&&r.sealed){
    if(r.kind==DisplayKind::kBrush&&arcPreviewSink_){
      const auto pending=pendingCanonicalIdentities_.find(r.session);
      if(pending!=pendingCanonicalIdentities_.end()){
        const auto& identity=pending->second;
        const auto terminal=arcPreviewSink_->cancel({identity.documentEpoch,identity.session,identity.sessionGeneration});
        if(terminal==ink::PreviewSubmitResult::kRejected){
          canonicalPresentationDirty_=true;
          G5_OBSERVE(g5::Kind::Terminal,g5::Tag::display_record,true,r.serial,5);
          continue;
        }
      }
    }
    // A successor is a display replacement, never CanonicalVisible for r.
    G5_OBSERVE(g5::Kind::Complete,g5::Tag::display_record,true,r.serial,roster.outcomes[i],work.runtime,work.lifetime,work.attachment,work.work,frame.frameId.value(),g5::word(r.operation,0),g5::word(r.operation,1),r.commit.runtime_epoch.value(),r.commit.ordinal.value());
    if(r.kind==DisplayKind::kBrush){
      if(previewController_&&previewProvider_)(void)previewController_->retireSession(r.session,previewProvider_->generation());
      AXIOM_IF_EVENT("display_retire serial=%llu session=%llu reason=%u",(unsigned long long)r.serial,(unsigned long long)r.session,1U);
      pendingCanonicalIdentities_.erase(r.session);
      ++previewDisplayRevision_;previewDisplayDirty_=previewActive();
    }
    if(r.kind==DisplayKind::kErase)skiaRenderer_.retireCpuPendingHandoff(r.session);
    r={};
  }
  roster={};
}
void CanvasEditingRuntime::coverBrushDisplays(const render::FramePlan& plan) noexcept {
  if(!platformPresentationDeferred_||plan.frame.sceneGeneration!=semanticGeneration_.current()||plan.frame.sceneReadToken.value()!=sceneRevision()||
      plan.frame.surfaceGeneration.value()!=surface_.generation||plan.frame.metricsGeneration.value()!=surface_.metricsGeneration||
      plan.frame.camera.generation.value()!=cameraGeneration()||plan.referenceDrawList.viewportClip!=foundation::WorldRect{0,0,surface_.logicalWidth,surface_.logicalHeight})return;
  for(auto& r:displayRecords_)if(r.serial&&r.sealed&&!r.covered&&r.kind==DisplayKind::kBrush&&r.document==documentId_&&r.semantic<=plan.frame.sceneGeneration){
    // An offscreen/removed object is represented by the full current projection
    // as absence. Otherwise the actual immutable object must be in this plan.
    const auto* record=sceneCoordinator_->runtimeScene().find(r.object);
    bool represented=!record||!(record->worldBounds.left<plan.frame.worldViewport.right&&record->worldBounds.right>plan.frame.worldViewport.left&&record->worldBounds.top<plan.frame.worldViewport.bottom&&record->worldBounds.bottom>plan.frame.worldViewport.top);
    for(const auto& entry:plan.referenceDrawList.entries)if(entry.record.objectId==r.object)represented=true;
    if(!represented)continue;
    r.covered=true;++previewDisplayRevision_;previewDisplayDirty_=true;
    AXIOM_IF_EVENT("display_covered serial=%llu session=%llu frame=%llu semantic=%llu camera=%llu",(unsigned long long)r.serial,(unsigned long long)r.session,(unsigned long long)plan.frame.frameId.value(),(unsigned long long)plan.frame.sceneGeneration.value(),(unsigned long long)plan.frame.camera.generation.value());
    G5_OBSERVE(g5::Kind::Stage,g5::Tag::display_record,true,r.serial,4,plan.frame.frameId.value(),plan.frame.sceneGeneration.value(),plan.frame.sceneReadToken.value());
  }
}
void CanvasEditingRuntime::cancelDisplayDemands() noexcept {
  for(auto& r:displayRecords_)if(r.serial){G5_OBSERVE(g5::Kind::Terminal,g5::Tag::display_record,true,r.serial,3);r={};}
  exactDisplayRoster_={};submittedDisplayRoster_={};++previewDisplayRevision_;previewDisplayDirty_=false;
}
void CanvasEditingRuntime::observeApplied(const semantic::Operation& operation,semantic::ApplyResult&& result) noexcept {
  G5_SCOPE(g5Scope,g5::Tag::observer,g5::Purpose::none);
  if(result.disposition!=semantic::ApplyDisposition::kApplied||!result.commit_record)return;
  auto& commit=*result.commit_record;
  G5_OBSERVE(g5::Kind::Commit,g5::Tag::canonical_commit,true,g5::word(operation.document_id,0),g5::word(operation.document_id,1),g5::word(operation.id,0),g5::word(operation.id,1),commit.before_generation.value(),commit.after_generation.value(),commit.commit_stamp.runtime_epoch.value(),commit.commit_stamp.ordinal.value());
  selection_.onChangeSet(commit.change_set);if(selection_.primary().isZero())selectionView_.reset();
  lastAppliedCommit_=std::move(commit);
  if(localOperationSink_&&semantic::localBridgePublicationDisposition(*lastAppliedCommit_)==semantic::LocalBridgePublicationDisposition::kEligible&&!publicationCallbackActive_){
    publicationCallbackActive_=true;localOperationSink_->applied(operation,*lastAppliedCommit_);publicationCallbackActive_=false;
  }
}

void CanvasEditingRuntime::observeApplied(const semantic::Operation& operation,
                                           const semantic::ApplyResult& result) noexcept {
  G5_SCOPE(g5Scope,g5::Tag::observer,g5::Purpose::none);

  if (result.disposition != semantic::ApplyDisposition::kApplied || !result.commit_record) return;
  G5_OBSERVE(g5::Kind::Commit,g5::Tag::canonical_commit,true,g5::word(operation.document_id,0),g5::word(operation.document_id,1),g5::word(operation.id,0),g5::word(operation.id,1),result.commit_record->before_generation.value(),result.commit_record->after_generation.value(),result.commit_record->commit_stamp.runtime_epoch.value(),result.commit_record->commit_stamp.ordinal.value());
  selection_.onChangeSet(result.commit_record->change_set);
  if(selection_.primary().isZero())selectionView_.reset();
  lastAppliedCommit_ = *result.commit_record;
  if (localOperationSink_ != nullptr &&
      semantic::localBridgePublicationDisposition(*result.commit_record) ==
          semantic::LocalBridgePublicationDisposition::kEligible) {
    if (publicationCallbackActive_) return;
    publicationCallbackActive_ = true;
    localOperationSink_->applied(operation, *result.commit_record);
    publicationCallbackActive_ = false;
  }
}

semantic::ApplyResult CanvasEditingRuntime::applyExternalOperation(
    const semantic::Operation& operation, semantic::ApplySource source) {
  if (cpuPendingBusy() || closed_ || !surface_.available || std::this_thread::get_id() != ownerThread_ || publicationCallbackActive_ || designIdReserved()) return {};
  if ((source != semantic::ApplySource::kRemoteSync && source != semantic::ApplySource::kRestoreReplay) ||
      operation.document_id != documentId_) return {};
  const auto result = operationEngine_.apply(operation, source, semanticObjects_,
      *resourceManifestPort_, appliedOperations_, semanticGeneration_, canonicalCommitClock_);
  if (result.disposition == semantic::ApplyDisposition::kApplied && result.commit_record) {
    const semantic::SemanticReadView view(semanticObjects_, semanticGeneration_.current(), resourceManifestPort_);
    const canvas::SceneCommitInput input(result.commit_record->before_generation,
        result.commit_record->after_generation, view, &result.commit_record->change_set);
    (void)sceneCoordinator_->apply(*sceneCompiler_, input);
    observeApplied(operation, result);
    if (operation.kind() == semantic::OperationKind::kUpdateResourceManifest) {
      refreshResourceManifestServices();
    }
    canonicalPresentationDirty_ = true;
  }
  return result;
}

bool CanvasEditingRuntime::setDocumentBackground(const foundation::DocumentBackground& value) {
  if (!foundation::validDocumentBackground(value) || !competingCanonicalAdmission() ||
      explicitIntentActive_ || !historySceneReady() || !snapshotCaptureReady() ||
      (interaction_->textSession() &&
       interaction_->textSession()->read().phase != runtime::TextPhase::kClosed)) return false;
  if (semanticObjects_.documentBackground() == value) return true;
  semantic::Operation operation{allocateOperationId(), documentId_, 1, 1,
      semantic::SetDocumentBackgroundOp{value}};
  return history_.executeUndoable(operation);
}

bool CanvasEditingRuntime::canonicalWriteAdmission() const noexcept {
  return !closed_ && !surfaceTransitionActive_ && surface_.available &&
         std::this_thread::get_id() == ownerThread_ && !publicationCallbackActive_ &&
         (!designIdReserved() || frameCompensationActive_);
}

bool CanvasEditingRuntime::beginExplicitIntent() noexcept {
  return beginExplicitIntentInternal(false);
}

bool CanvasEditingRuntime::beginExplicitIntentInternal(bool selectingTheme) noexcept {
  if (explicitIntentActive_ || !competingCanonicalAdmission() ||
      !(selectingTheme ? themeSceneReady() : historySceneReady()) ||
      historyPublicationPending_ || !resourceManifestPort_ || !sceneCoordinator_ || !sceneCompiler_)
    return false;
  explicitIntentActive_ = true;
  return true;
}

bool CanvasEditingRuntime::prepareExplicitIntent(std::span<const semantic::Operation> operations) {
  if (prepareExplicitIntentInternal(operations, true)) return true;
  abortExplicitIntent();
  return false;
}

bool CanvasEditingRuntime::prepareGroupedExplicitIntent(
    semantic::ObjectId groupId, std::span<const semantic::Operation> operations) {
  return prepareGroupedExplicitIntent(groupId, operations.empty() ? semantic::ObjectId{} :
                                      operations.front().id.value(), operations);
}

bool CanvasEditingRuntime::beginIntentGroup(semantic::ObjectId groupId) noexcept try {
  if (closed_ || explicitIntentActive_ || publicationCallbackActive_ || groupId.isZero() ||
      intentGroups_.size()>=128U || intentGroups_.contains(groupId)) return false;
  return intentGroups_.emplace(groupId,runtime::ProgrammaticIntentGroup{}).second;
} catch (const std::bad_alloc&) { return false; }

bool CanvasEditingRuntime::canAppendIntentGroup(semantic::ObjectId groupId, semantic::ObjectId batchId) const noexcept {
  const auto found=intentGroups_.find(groupId);
  if(found==intentGroups_.end() || found->second.closed || found->second.batches.size()>=4096U || batchId.isZero())return false;
  const auto& batches=found->second.batches;
  if(std::any_of(batches.begin(),batches.end(),[batchId](const auto& value){return value.batchId==batchId;}))return false;
  const bool committed=std::any_of(batches.begin(),batches.end(),[](const auto& value){return !value.commits.empty();});
  return !committed || history_.containsAppliedGroup(groupId);
}

bool CanvasEditingRuntime::prepareGroupedExplicitIntent(
    semantic::ObjectId groupId, semantic::ObjectId batchId,
    std::span<const semantic::Operation> operations) try {
  if (!explicitIntentActive_ || groupId.isZero() || batchId.isZero() ||
      operations.empty() || operations.size()>4096U) {
    abortExplicitIntent(); return false;
  }
  auto found=intentGroups_.find(groupId);
  if (found==intentGroups_.end()) {
    if (intentGroups_.size()>=128U) { abortExplicitIntent(); return false; }
    found=intentGroups_.emplace(groupId,runtime::ProgrammaticIntentGroup{}).first;
  }
  auto& group=found->second;
  if (!canAppendIntentGroup(groupId,batchId)) {
    abortExplicitIntent(); return false;
  }
  if (!prepareExplicitIntentInternal(operations,true,groupId)) { abortExplicitIntent(); return false; }
  runtime::ProgrammaticIntentBatch batch;batch.batchId=batchId;batch.commits.reserve(explicitIntent_->records().size());
  for (const auto& record:explicitIntent_->records())
    batch.commits.push_back({record.operation_id.value(),record.commit_stamp.runtime_epoch.value(),
                             record.commit_stamp.ordinal.value(),record.after_generation.value()});
  group.batches.reserve(group.batches.size()+1U);
  pendingIntentGroup_=groupId;pendingIntentBatch_=std::move(batch);
  return true;
} catch (const std::bad_alloc&) {
  abortExplicitIntent(); return false;
}

std::optional<runtime::ProgrammaticIntentGroup> CanvasEditingRuntime::readIntentGroup(semantic::ObjectId groupId) const {
  if (closed_ || explicitIntentActive_ || publicationCallbackActive_) return std::nullopt;
  const auto found=intentGroups_.find(groupId);
  if (found==intentGroups_.end()) return std::nullopt;
  auto result=found->second;result.historyApplied=history_.containsAppliedGroup(groupId);return result;
}

bool CanvasEditingRuntime::finishIntentGroup(semantic::ObjectId groupId) noexcept {
  if (closed_ || explicitIntentActive_ || publicationCallbackActive_) return false;
  const auto found=intentGroups_.find(groupId);
  if (found==intentGroups_.end()) return false;
  found->second.closed=true;return true;
}

std::optional<CanvasEditingRuntime::AdoptionEvidence> CanvasEditingRuntime::prepareAdoptionEvidence(
    const semantic::Operation& operation, const semantic::ObjectStore& post) const try {
  using namespace semantic;
  const auto* edit = std::get_if<EditDesignStateOpV1>(&operation.payload);
  const auto view = captureSemanticReadView();
  if (!edit || edit->before || !edit->after || !view || !ownsSemanticReadView(*view) ||
      view->designStateStatus() != DesignStateReadStatus::kAbsent || !post.designState() ||
      operation.document_id != documentId_ || operation.id.isZero() || !resourceManifestPort_ ||
      acceptedAdoptionEvidence_ || !readOnlyObjects_.empty() || view->size() > 1414) return std::nullopt;
  constexpr std::size_t limit = 16U * 1024U * 1024U, workLimit = 2000000U;
  std::size_t bytes = 0, nodes = 0, paragraphs = 0, runs = 0;
  const auto& state = *edit->after;
  const bool component = !state.definitions.empty();
  if (component && (view->size() || post.size() != 1 || edit->objects.size() != 1 ||
      !edit->objects.front().after || !semantic::internal::componentOccurrence(
          state, *edit->objects.front().after, *resourceManifestPort_))) return std::nullopt;
  if (state.version != 1 || !state.variables.empty() || !state.modes.empty() ||
      state.active_mode_id || !state.bindings.empty() || !state.local_overrides.empty() || !state.ranges.empty() ||
      state.document_identities.size() > 65535 || state.scoped_identities.size() > 65535) return std::nullopt;
  nodes = 3U * (state.document_identities.size() + state.scoped_identities.size());
  for (const auto* records : {&state.document_identities, &state.scoped_identities})
    for (const auto& identity : *records)
      if (!component && (identity.origin.initial_path || identity.origin.copy_source || identity.current_path)) return std::nullopt;
  if (post.designState() != edit->after) return std::nullopt;
  const auto charge = [&](std::size_t n) { if (n > limit - bytes) return false; bytes += n; return true; };
  const auto node = [&] { if (nodes == workLimit) return false; ++nodes; return charge(1024); };
  bool valid = true;
  if (!semantic::internal::ObjectScan::visit(*view, [&](const ObjectRecord& object) {
    if (!node() || !charge(object.placement.order_key.bytes().size()) ||
        !object.properties.entries.empty() || !object.erase_masks.empty()) return valid = false;
    const auto* text = std::get_if<RichTextContent>(&object.content);
    if (object.kind == ObjectKind::kGroup && std::holds_alternative<GroupContent>(object.content)) return true;
    if (object.kind == ObjectKind::kShape) {
      const auto* shape = std::get_if<ShapeContent>(&object.content);
      return shape && !shape->label ? true : (valid = false);
    }
    if (object.kind != ObjectKind::kRichText || !text) return valid = false;
    if (text->document.paragraphs.size() > 65535 - paragraphs) return valid = false;
    paragraphs += text->document.paragraphs.size();
    for (const auto& paragraph : text->document.paragraphs) {
      if (!node() || paragraph.runs.size() > 65535 - runs) return valid = false;
      runs += paragraph.runs.size();
      for (const auto& run : paragraph.runs) if (!node() || !charge(run.text.size())) return valid = false;
    }
    return true;
  }) || !valid || !ownsSemanticReadView(*view)) return std::nullopt;
  // Bound the exact inventory checks, including hierarchy permission walks.
  const auto objectCount = view->size();
  if (objectCount && objectCount > (workLimit - nodes) / objectCount / 32U) return std::nullopt;
  nodes += 32U * objectCount * objectCount;
  if (objectCount > (workLimit - nodes) / 128U) return std::nullopt;
  nodes += 128U * objectCount;
  if (objectCount && state.document_identities.size() > (workLimit - nodes) / objectCount) return std::nullopt;
  nodes += objectCount * state.document_identities.size();
  if (paragraphs && state.scoped_identities.size() > (workLimit - nodes) / paragraphs) return std::nullopt;
  const auto adopted = [](const semantic::internal::IdentityRecord& identity, semantic::internal::IdentityRole role) {
    return identity.role == role && identity.origin.initial_role == role &&
        identity.origin.kind == semantic::internal::IdentityOriginKind::kAdopted && identity.origin.adoption_basis &&
        !identity.origin.creation_operation && !identity.retired_by && !identity.origin.copy_source &&
        !identity.origin.initial_owner && !identity.origin.initial_path && !identity.current_owner && !identity.current_path;
  };
  AdoptionEvidence evidence;
  evidence.document = documentId_; evidence.operation = operation.id; evidence.generation = semanticGeneration_.current();
  evidence.ordinal = canonicalCommitClock_.lastCommittedOrdinal().value();
  evidence.resourceEpoch = presentationResourceEpoch_; evidence.manifest = resourceManifestPort_;
  evidence.manifestRevision = resourceManifestPort_->manifest_revision;
  evidence.before.reserve(objectCount);
  if (!semantic::internal::ObjectScan::visit(*view, [&](const ObjectRecord& object) {
    const auto* after = post.find(object.id);
    if (!after || *after != object || !textWritable(object.id)) return valid = false;
    std::size_t matches = 0;
    for (const auto& identity : state.document_identities)
      if (identity.key.scope == semantic::internal::IdentityScope::kDocument && identity.key.id == object.id &&
          !identity.key.owner && !identity.key.text_container && adopted(identity, semantic::internal::IdentityRole::kObject)) ++matches;
    if (matches != 1) return valid = false;
    if (const auto* text = std::get_if<RichTextContent>(&object.content)) for (const auto& paragraph : text->document.paragraphs) {
      matches = 0;
      const TextContainer container{TextContainerKind::kTextObject, {}, {}};
      for (const auto& identity : state.scoped_identities)
        if (identity.key.scope == semantic::internal::IdentityScope::kParagraph && identity.key.id == paragraph.id &&
            identity.key.owner == object.id && identity.key.text_container == container &&
            adopted(identity, semantic::internal::IdentityRole::kParagraph)) ++matches;
      if (matches != 1) return valid = false;
    }
    evidence.before.push_back(object);
    return true;
  }) || !valid || !ownsSemanticReadView(*view)) return std::nullopt;
  const auto inverseBudget = semantic::internal::prepareDesignHistoryInverseBudget(operation, semanticObjects_, post);
  if (inverseBudget.issue != semantic::internal::DesignHistoryInverseBudgetIssue::kReady ||
      !inverseBudget.inverse_wire_bytes || !ownsSemanticReadView(*view)) return std::nullopt;
  evidence.inverseWireBytes = inverseBudget.inverse_wire_bytes;
  return evidence;
} catch (const std::bad_alloc&) { return std::nullopt; }

bool CanvasEditingRuntime::adoptionPreimageCurrent(const AdoptionEvidence& evidence) const try {
  const auto view = captureSemanticReadView();
  if (!view || !ownsSemanticReadView(*view) || evidence.document != documentId_ ||
      evidence.generation != semanticGeneration_.current() || evidence.ordinal != canonicalCommitClock_.lastCommittedOrdinal().value() ||
      evidence.resourceEpoch != presentationResourceEpoch_ || evidence.manifest != resourceManifestPort_ ||
      evidence.manifestRevision != resourceManifestPort_->manifest_revision || view->size() != evidence.before.size() ||
      view->designStateStatus() != semantic::DesignStateReadStatus::kAbsent) return false;
  std::size_t index = 0;
  const bool visited = semantic::internal::ObjectScan::visit(*view, [&](const semantic::ObjectRecord& object) {
    return index < evidence.before.size() && object == evidence.before[index++];
  });
  return visited && index == evidence.before.size() && ownsSemanticReadView(*view);
} catch (...) { return false; }

void CanvasEditingRuntime::retainCommittedAdoptionEvidence(std::optional<AdoptionEvidence>& pending,
    const semantic::Operation& operation, const semantic::CanonicalCommitRecord& record) noexcept {
  if (!pending || acceptedAdoptionEvidence_ || pending->operation != operation.id || pending->document != operation.document_id ||
      record.operation_id != operation.id || record.source != semantic::ApplySource::kLocalInteraction ||
      record.before_generation != pending->generation || pending->generation.value() == std::numeric_limits<std::uint64_t>::max() ||
      record.after_generation.value() != pending->generation.value() + 1U ||
      pending->ordinal == std::numeric_limits<std::uint64_t>::max() ||
      record.commit_stamp.ordinal.value() != pending->ordinal + 1U ||
      record.commit_stamp.runtime_epoch != canonicalCommitClock_.runtimeEpoch())
    std::terminate();
  const auto* published = semantic::internal::AcceptedOperationAccess::find(appliedOperations_, operation.id);
  if (!published || published->id != operation.id || published->document_id != operation.document_id ||
      published->schema_version != operation.schema_version || published->payload_version != operation.payload_version ||
      published->payload != operation.payload) std::terminate();
  static_assert(std::is_nothrow_move_constructible_v<AdoptionEvidence>);
  acceptedAdoptionEvidence_.emplace(std::move(*pending));
  pending.reset();
}

// Only the closed nested profile has three document identities. The
// semantic engine validates the complete profile before we route delivery.
static bool nestedFrameDelivery(const semantic::Operation& operation) noexcept {
  const auto* edit = std::get_if<semantic::EditDesignStateOpV1>(&operation.payload);
  return edit && edit->after && edit->after->document_identities.size() == 3;
}

bool CanvasEditingRuntime::prepareExplicitIntentInternal(
    std::span<const semantic::Operation> operations, bool recordHistory,
    std::optional<semantic::ObjectId> groupId, bool theme) try {
  if (!explicitIntentActive_ || explicitIntent_ || operations.empty() || !competingCanonicalAdmission())
    return false;
  for (const auto& op : operations) if (op.document_id != documentId_) return false;
  const bool design = std::any_of(operations.begin(), operations.end(), [](const auto& op) {
    return op.kind() == semantic::OperationKind::kEditDesignState;
  });
  if (design && (!recordHistory || groupId || operations.size() != 1 || !resourceManifestPort_)) return false;
  const auto designView = design ? captureSemanticReadView() : std::nullopt;
  if (design && (!designView || !ownsSemanticReadView(*designView))) return false;
  if (theme && !design) return false;
  auto prepared = theme ? operationEngine_.prepareThemeIntent(operations.front(), semanticObjects_,
      *resourceManifestPort_, appliedOperations_, semanticGeneration_, canonicalCommitClock_)
      : operationEngine_.prepareIntent(operations,
      recordHistory ? semantic::ApplySource::kLocalInteraction : semantic::ApplySource::kUndoRedo,
      semanticObjects_, *resourceManifestPort_, appliedOperations_, semanticGeneration_, canonicalCommitClock_);
  if (!prepared) return false;
  std::optional<AdoptionEvidence> adoption;
  for (const auto& plan : prepared->plans()) {
    if (const auto* edit = std::get_if<semantic::EditDesignStateOpV1>(&plan.operation.payload); edit && !edit->before) {
      if (!recordHistory || groupId || prepared->plans().size() != 1) return false;
      if (theme) {
        // The theme profile creates all identities in a pristine document.
        // No legacy adoption evidence is needed or synthesized.
        if (semanticObjects_.size() || semanticObjects_.designState() || acceptedAdoptionEvidence_) return false;
        continue;
      }
      adoption = prepareAdoptionEvidence(plan.operation, prepared->postState());
      if (!adoption) return false;
    }
  }
  std::vector<std::unique_ptr<semantic::StagedObjectView>> stages;
  stages.push_back(std::make_unique<semantic::StagedObjectView>(semanticObjects_));
  std::vector<semantic::Operation> forwards, inverses;
  std::vector<HistoryExpectation> beforeExpectations, afterExpectations;
  internal::IntentSceneChanges sceneChanges;
  std::optional<EditorHistory::PreparedDesignHistoryReservation> designHistory;
  if (design) {
    if (prepared->plans().size() != 1 || prepared->records().size() != 1) return false;
    auto reservation = history_.prepareDesignHistoryReservation(prepared->plans().front(),
        {semanticObjects_, appliedOperations_, resourceManifestPort_}, prepared->postState(),
        semanticGeneration_.current(), true);
    if (!reservation) return false;
    designHistory.emplace(std::move(*reservation));
  }
  if (!design) for (const auto& plan : prepared->plans()) {
    const auto& before = *stages.back();
    auto after = std::make_unique<semantic::StagedObjectView>(static_cast<const semantic::ObjectStore&>(before));
    for (const auto& record : plan.creates) if (!after->stageCreate(record)) return false;
    for (const auto& record : plan.replacements) if (!after->stageReplace(record)) return false;
    for (const auto& id : plan.deletes) if (!after->stageDelete(id)) return false;
    if (plan.design_state) after->stageDesignState(*plan.design_state);
    auto command = prepareUndoableCommand(plan, {before, appliedOperations_, resourceManifestPort_}, *after);
    if (!command) return false;
    forwards.push_back(command->forward);
    inverses.push_back(std::move(command->inverse));
    for (auto& item : command->before) {
      if (item.aspect == HistoryAspect::kDesignState) {
        const auto& original = semanticObjects_.designState();
        item.designState = original ? std::make_shared<const semantic::DesignStateV1>(*original) : nullptr;
      } else {
        const auto* original = semanticObjects_.find(item.objectId);
        item.record = original ? std::optional<semantic::ObjectRecord>(*original) : std::nullopt;
      }
      beforeExpectations.push_back(std::move(item));
    }
    for (auto& item : command->after) {
      if (item.aspect == HistoryAspect::kDesignState) {
        const auto& final = prepared->postState().designState();
        item.designState = final ? std::make_shared<const semantic::DesignStateV1>(*final) : nullptr;
      } else {
        const auto* final = prepared->postState().find(item.objectId);
        item.record = final ? std::optional<semantic::ObjectRecord>(*final) : std::nullopt;
      }
      afterExpectations.push_back(std::move(item));
    }
    stages.push_back(std::move(after));
  }
  std::reverse(inverses.begin(), inverses.end());
  for (const auto& record : prepared->records()) sceneChanges.append(record.change_set);
  const auto first = prepared->records().front().before_generation;
  const auto last = prepared->records().back().after_generation;
  const auto merged = std::move(sceneChanges).finish(first, last);
  const semantic::SemanticReadView finalView(prepared->postState(), last, resourceManifestPort_);
  const SceneCommitInput input(first, last, finalView, &merged);
  std::optional<EditorHistory::PreparedEntry> entry;
  if (recordHistory && !design) {
    entry = groupId
        ? history_.prepareGroupedIntentRecord(*groupId, std::move(forwards), std::move(inverses),
              std::move(beforeExpectations), std::move(afterExpectations), semanticObjects_, prepared->postState())
        : history_.prepareIntentRecord(std::move(forwards), std::move(inverses),
              std::move(beforeExpectations), std::move(afterExpectations));
    if (!entry) return false;
  }
  if (design && nestedFrameDelivery(operations.front())) {
    if (!theme || !sessionFramePublication_) return false;
  } else if (localOperationSink_) {
    if (theme) publicationCallbackActive_ = true;
    const bool ready = localOperationSink_->preparePublication(operations);
    if (theme) publicationCallbackActive_ = false;
    if (!ready || (theme && (!explicitIntentActive_ || !ownsSemanticReadView(*designView)))) return false;
  }
  if (theme && !prepareThemeScene(prepared->postState(), *resourceManifestPort_, &merged)) return false;
  if (!theme && !sceneCoordinator_->prepareIntent(*sceneCompiler_, input)) {
      if (localOperationSink_)
          localOperationSink_->abortPreparedPublication();
      return false;
  }
  if (design && (!ownsSemanticReadView(*designView) || !sceneCoordinator_->intentBasisMatches())) {
      if (localOperationSink_) localOperationSink_->abortPreparedPublication();
      sceneCoordinator_->abortIntent();
      return false;
  }
  explicitIntentHistory_ = std::move(entry);
  if (design) {
    explicitDesignHistory_.emplace(std::move(*designHistory));
    explicitDesignBasis_ = DesignIntentBasis{documentId_, semanticGeneration_.current(),
        canonicalCommitClock_.lastCommittedOrdinal().value(), presentationResourceEpoch_,
        resourceManifestPort_->manifest_revision, surface_.generation, resourceManifestPort_};
  }
  pendingAdoptionEvidence_ = std::move(adoption);
  explicitIntent_ = std::move(prepared);
  return true;
} catch (const std::bad_alloc&) {
    if (localOperationSink_)
        localOperationSink_->abortPreparedPublication();
    return false;
}

bool CanvasEditingRuntime::commitExplicitIntent() noexcept {
  static_assert(std::is_nothrow_move_constructible_v<runtime::ProgrammaticIntentBatch>);
  const bool design = explicitDesignHistory_.has_value();
  if (!explicitIntentActive_ || !explicitIntent_ || (design == explicitIntentHistory_.has_value()) ||
      !competingCanonicalAdmission() || !sceneCoordinator_->intentBasisMatches()) {
    abortExplicitIntent();
    return false;
  }
  if (pendingAdoptionEvidence_ &&
      (acceptedAdoptionEvidence_ || !adoptionPreimageCurrent(*pendingAdoptionEvidence_))) {
    abortExplicitIntent();
    return false;
  }
  if (design && (!explicitDesignBasis_ || explicitIntent_->plans().size() != 1 ||
      explicitIntent_->records().size() != 1 || explicitDesignBasis_->document != documentId_ ||
      explicitDesignBasis_->generation != semanticGeneration_.current() ||
      explicitDesignBasis_->ordinal != canonicalCommitClock_.lastCommittedOrdinal().value() ||
      explicitDesignBasis_->resourceEpoch != presentationResourceEpoch_ ||
      explicitDesignBasis_->surfaceGeneration != surface_.generation ||
      explicitDesignBasis_->manifest != resourceManifestPort_ || !resourceManifestPort_ ||
      explicitDesignBasis_->manifestRevision != resourceManifestPort_->manifest_revision)) {
    abortExplicitIntent();
    return false;
  }
  runtime::ProgrammaticIntentGroup* group=nullptr;
  if (pendingIntentGroup_) {
    const auto found=intentGroups_.find(*pendingIntentGroup_);
    if (found==intentGroups_.end() || found->second.closed || !pendingIntentBatch_ ||
        found->second.batches.size()==found->second.batches.capacity()) {
      abortExplicitIntent();return false;
    }
    group=&found->second;
  }
  publicationCallbackActive_ = true;
  if (design) {
    bool checked = false;
    try {
      checked = history_.checkDesignHistoryReservation(*explicitDesignHistory_, explicitIntent_->plans().front(),
          {semanticObjects_, appliedOperations_, resourceManifestPort_}, explicitIntent_->postState(),
          semanticGeneration_.current());
    } catch (...) { checked = false; }
    if (!checked) {
      publicationCallbackActive_ = false;
      abortExplicitIntent();
      return false;
    }
  }
  // Reserve the actual Session queue node after all rollback-capable Scene
  // and History checks. General operation callbacks cannot prove custody.
  auto* const session = sessionFramePublication_;
  const bool nested = design && nestedFrameDelivery(explicitIntent_->plans().front().operation);
  if (nested) {
    const auto& operation = explicitIntent_->plans().front().operation;
    const auto& record = explicitIntent_->records().front();
    bool reserved = false, current = false;
    try {
      const auto outgoing = semantic::SemanticCodec::encodeProtobufOperation(operation);
      reserved = outgoing.ok() && session && session->context_ && session->prepare_ && session->current_ &&
          session->consume_ && session->abort_ && multiSelectionPermissionAllowed_ && readOnlyObjects_.empty() &&
          session->prepare_(session->context_, operation, outgoing.bytes, semantic::ApplySource::kLocalInteraction);
      current = reserved && session->current_(session->context_, operation, outgoing.bytes, record) &&
          sessionFramePublication_ == session && sceneCoordinator_->intentBasisMatches() &&
          record.before_generation == semanticGeneration_.current() &&
          record.commit_stamp.runtime_epoch == canonicalCommitClock_.runtimeEpoch() &&
          record.commit_stamp.ordinal.value() == canonicalCommitOrdinal() + 1U;
    } catch (...) { current = false; }
    if (!current) {
      if (reserved) session->abort_(session->context_);
      publicationCallbackActive_ = false;
      abortExplicitIntent();
      return false;
    }
  }
  if (!operationEngine_.commitIntent(*explicitIntent_, semanticGeneration_, canonicalCommitClock_)) {
    if (nested) session->abort_(session->context_);
    publicationCallbackActive_ = false;
    abortExplicitIntent();
    return false;
  }
  if (pendingAdoptionEvidence_) {
    // The engine publishes its reserved ledger node in the same no-fail
    // commit. Evidence is retained only for that exact published operation.
    const auto& plans = explicitIntent_->plans();
    const auto& records = explicitIntent_->records();
    if (plans.size() != 1 || records.size() != 1) std::terminate();
    retainCommittedAdoptionEvidence(pendingAdoptionEvidence_, plans.front().operation, records.front());
  }
  if (group) group->batches.push_back(std::move(*pendingIntentBatch_));
  pendingIntentGroup_.reset();pendingIntentBatch_.reset();
  if (design) {
    const auto& record = explicitIntent_->records().front();
    const auto* published = semantic::internal::AcceptedOperationAccess::find(appliedOperations_, record.operation_id);
    if (!published) std::terminate();
    history_.commitDesignHistoryReservation(std::move(*explicitDesignHistory_), record, *published);
    explicitDesignHistory_.reset();
    explicitDesignBasis_.reset();
  } else {
    history_.commitPrepared(std::move(*explicitIntentHistory_));
    explicitIntentHistory_.reset();
  }
  sceneCoordinator_->commitIntent();
  const auto& records = explicitIntent_->records();
  const auto& plans = explicitIntent_->plans();
  for (std::size_t i = 0; i < records.size(); ++i) {
    selection_.onChangeSet(records[i].change_set);
    if (nested)
      session->consume_(session->context_, records[i]);
    else if (localOperationSink_ && semantic::localBridgePublicationDisposition(records[i]) ==
        semantic::LocalBridgePublicationDisposition::kEligible)
      localOperationSink_->applied(plans[i].operation, records[i]);
    ++submittedOperationCount_;
  }
  lastAppliedCommit_ = explicitIntent_->takeLastRecord();
  explicitIntent_.reset();
  explicitIntentActive_ = false;
  canonicalPresentationDirty_ = true;
  publicationCallbackActive_ = false;
  return true;
}

void CanvasEditingRuntime::abortExplicitIntent() noexcept {
    if (localOperationSink_)
        localOperationSink_->abortPreparedPublication();
    if (sceneCoordinator_)
        sceneCoordinator_->abortIntent();
    explicitIntent_.reset();
    pendingAdoptionEvidence_.reset();
    explicitIntentHistory_.reset();
    explicitDesignHistory_.reset();
    explicitDesignBasis_.reset();
    pendingIntentGroup_.reset();
    pendingIntentBatch_.reset();
    explicitIntentActive_ = false;
}

bool CanvasEditingRuntime::submitHistoryIntent(std::span<const semantic::Operation> operations,
    std::span<const HistoryExpectation> expectations, EditorHistory::IntentCommit commit,
    void* commitContext) {
  if (!historyExpectationsMatch(semanticObjects_, expectations) || !beginExplicitIntent()) return false;
  if (!prepareExplicitIntentInternal(operations, false) || !sceneCoordinator_->intentBasisMatches() ||
      !canonicalWriteAdmission()) { abortExplicitIntent(); return false; }
  // A delete can expand to children or dependent connectors. Only objects
  // captured by this history intent may be removed by its compensation.
  // Checking the prepared plans also handles objects introduced earlier in
  // the same staged intent, without applying any part of the intent.
  for (const auto& plan : explicitIntent_->plans())
    for (const auto id : plan.deletes)
      if (std::none_of(expectations.begin(), expectations.end(), [id](const auto& item) {
            return item.objectId == id && item.aspect != HistoryAspect::kDocumentBackground &&
                item.aspect != HistoryAspect::kDesignState;
          })) { abortExplicitIntent(); return false; }
  publicationCallbackActive_ = true;
  if (!operationEngine_.commitIntent(*explicitIntent_, semanticGeneration_, canonicalCommitClock_)) {
    publicationCallbackActive_ = false; abortExplicitIntent(); return false;
  }
  commit(commitContext);
  sceneCoordinator_->commitIntent();
  const auto& records = explicitIntent_->records();
  const auto& plans = explicitIntent_->plans();
  for (std::size_t i = 0; i < records.size(); ++i) {
    selection_.onChangeSet(records[i].change_set);
    if (localOperationSink_ && semantic::localBridgePublicationDisposition(records[i]) ==
        semantic::LocalBridgePublicationDisposition::kEligible)
      localOperationSink_->applied(plans[i].operation, records[i]);
    ++submittedOperationCount_;
  }
  lastAppliedCommit_ = explicitIntent_->takeLastRecord();
  explicitIntent_.reset();
  explicitIntentActive_ = false;
  canonicalPresentationDirty_ = true;
  publicationCallbackActive_ = false;
  return true;
}

bool CanvasEditingRuntime::restoredFrameCurrent() const noexcept {
  return restoredFrameRevision_ && runtimeSceneHost_ && sceneCoordinator_ && semanticObjects_.designState() &&
      runtimeSceneHost_->revision().value() == *restoredFrameRevision_ &&
      runtimeSceneHost_->semanticGeneration() == semanticGeneration_.current() &&
      sceneCoordinator_->runtimeScene().generation() == semanticGeneration_.current() &&
      !sceneCoordinator_->publicationGate_.transactionActive && resourceManifestPort_ &&
      resourceManifestPort_->entries.empty() && resourceManifestPort_->retired_entries.empty() &&
      history_.entries_.empty() && !acceptedAdoptionEvidence_ && !historyPublicationPending_;
}

bool CanvasEditingRuntime::restoredFrameReadable() const noexcept {
  return std::this_thread::get_id() == ownerThread_ && !closed_ && surface_.available &&
      !publicationCallbackActive_ && !resourceSceneInvalid_ && restoredFrameCurrent();
}

bool CanvasEditingRuntime::snapshotCaptureReady() const noexcept {
  return competingCanonicalAdmission() && (historySceneReady() || restoredFrameReadable()) &&
      editingIdle();
}

bool CanvasEditingRuntime::textReady() const noexcept {
  return competingCanonicalAdmission() && historySceneReady() && editingIdle();
}

bool CanvasEditingRuntime::editingIdle() const noexcept {
  return brushSessions_.empty() && eraserTraces_.empty() && keyedStrokeIds_.empty() &&
         creations_.empty() && !textCreation_ && panPointers_.empty() && dispatchRuntime_.activeCount()==0 && !selectionTransformActive() && !tableResize_;
}
bool CanvasEditingRuntime::textWritable(semantic::ObjectId id) const noexcept {
  const auto* current=pendingObject(id);
  for(std::size_t count=0;current && count<=semanticObjects_.size();++count) {
    if (readOnlyObjects_.contains(current->id)) return false;
    for(const auto& entry:current->properties.entries) {
      if(entry.field_id==2 && std::holds_alternative<bool>(entry.value) && std::get<bool>(entry.value))return false;
      if(entry.field_id==1 && std::holds_alternative<bool>(entry.value) && !std::get<bool>(entry.value))return false;
    }
    if(!current->placement.parent_id)return true;
    current=semanticObjects_.find(*current->placement.parent_id);
  }
  return false;
}
semantic::ObjectId CanvasEditingRuntime::allocateTextIdentity() {
  while(nextTextIdentity_!=0) {
    auto legacyId=foundation::ObjectId::fromUint64(nextTextIdentity_++);legacyId.bytes[15]=0xF2;
    const auto id=allocateObjectIdentity(legacyId);
    if(id.isZero())return {};
    if (!semanticObjects_.contains(id) && !semanticObjects_.containsRichTextParagraph(id)) return id;
  }return {};
}
semantic::PrepareResult CanvasEditingRuntime::prepareTextOperation(const semantic::Operation& operation) const {
  return operationEngine_.prepare(operation,{semanticObjects_,appliedOperations_,resourceManifestPort_});
}

bool CanvasEditingRuntime::applyResourceManifestOperation(const semantic::Operation& operation) noexcept {
  if (!competingCanonicalAdmission() || !resourceManifestPort_ ||
      operation.kind() != semantic::OperationKind::kUpdateResourceManifest) return false;
  G5_SCOPE(g5Publication,g5::Tag::publication_prepare,g5::Purpose::none);
  PublicationReservation publication(localOperationSink_, operation);
  G5_SCOPE_END(g5Publication);
  if (!publication)
      return false;
  const auto applied = operationEngine_.apply(operation, semantic::ApplySource::kLocalCommand,
      semanticObjects_, *resourceManifestPort_, appliedOperations_, semanticGeneration_, canonicalCommitClock_);
  if (applied.disposition != semantic::ApplyDisposition::kApplied) return false;
  if (applied.commit_record && sceneCoordinator_ && sceneCompiler_) {
    const semantic::SemanticReadView view(semanticObjects_, semanticGeneration_.current(), resourceManifestPort_);
    const canvas::SceneCommitInput input(applied.commit_record->before_generation,
        applied.commit_record->after_generation, view, &applied.commit_record->change_set);
    (void)sceneCoordinator_->apply(*sceneCompiler_, input);
  }
  observeApplied(operation, applied);
  ++submittedOperationCount_;
  refreshResourceManifestServices();
  canonicalPresentationDirty_ = true;
  return true;
}

bool CanvasEditingRuntime::applyLocalHistoryOperation(
    semantic::Operation forward, semantic::Operation inverse,
    std::span<const std::uint8_t> verifiedBytes) noexcept {
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
  if (canvas::qualification::observing(fc08Qualification_)) return false;
  canvas::qualification::FaultScope fc08Scope{fc08Qualification_.get()};
#endif
  if (!competingCanonicalAdmission()) return false;
  if (!historySceneReady() || forward.id.isZero()) return false;
  if (interaction::isContainerCommand(forward, semanticObjects_)) return history_.executeUndoable(forward);
  if (inverse.id.isZero()) return false;
  const auto prepared=operationEngine_.prepare(forward,{semanticObjects_,appliedOperations_,resourceManifestPort_});
  if(prepared.disposition!=semantic::PrepareDisposition::kPrepared || !prepared.plan) return false;
  interaction::HistoryAspect aspect=interaction::HistoryAspect::kWholeRecord;
  if(forward.kind()==semantic::OperationKind::kSetTransforms) aspect=interaction::HistoryAspect::kTransform;
  if(forward.kind()==semantic::OperationKind::kSetObjectSize) aspect=interaction::HistoryAspect::kSize;
  if(forward.kind()==semantic::OperationKind::kSetPlacements) aspect=interaction::HistoryAspect::kPlacement;
  if(forward.kind()==semantic::OperationKind::kPatchProperties) aspect=interaction::HistoryAspect::kProperties;
  if(forward.kind()==semantic::OperationKind::kEditTable) aspect=interaction::HistoryAspect::kRichTextContent;
  if(forward.kind()==semantic::OperationKind::kEditRichText) aspect=interaction::HistoryAspect::kRichTextContent;
  std::vector<interaction::HistoryExpectation> before,after;
  const auto capture=[&](semantic::ObjectId id,const semantic::ObjectRecord* post) {
    const auto* prior=semanticObjects_.find(id);
    std::vector<std::uint32_t> fields;
    if(const auto* patches=std::get_if<semantic::PatchPropertiesOp>(&forward.payload))
      for(const auto& patch:patches->patches)if(patch.object_id==id)fields.push_back(patch.field_id);
    before.push_back({id,prior?std::optional<semantic::ObjectRecord>(*prior):std::nullopt,aspect,fields});
    after.push_back({id,post?std::optional<semantic::ObjectRecord>(*post):std::nullopt,aspect,fields});
  };
  for(const auto& object:prepared.plan->creates)capture(object.id,&object);
  for(const auto& object:prepared.plan->replacements)capture(object.id,&object);
  for(const auto id:prepared.plan->deletes)capture(id,nullptr);
  auto historyEntry=history_.prepareRecord(forward,{inverse},std::move(before),std::move(after));
  if(!historyEntry) return false;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
  const canvas::qualification::ApplyContext fc08Context{fc08Qualification_.get(), this,
      semanticGeneration_.current().value(), canonicalCommitClock_.lastCommittedOrdinal().value(),
      canvas::qualification::kApplyPlan | canvas::qualification::kHistoryEntry};
  if (canvas::qualification::notify(&fc08Context, canvas::qualification::Point::kCmdAdmitted, forward)) return false;
#endif
  PublicationReservation publication(localOperationSink_, forward, verifiedBytes);
  if (!publication)
      return false;
  const auto applied = resourceManifestPort_
      ? operationEngine_.apply(forward, semantic::ApplySource::kLocalInteraction, semanticObjects_, *resourceManifestPort_, appliedOperations_, semanticGeneration_, canonicalCommitClock_)
      : operationEngine_.apply(forward, semantic::ApplySource::kLocalInteraction, semanticObjects_, appliedOperations_, semanticGeneration_, canonicalCommitClock_);
  if (applied.disposition != semantic::ApplyDisposition::kApplied) return false;
  history_.commitPrepared(std::move(*historyEntry));
  if (applied.commit_record.has_value() && sceneCoordinator_ != nullptr &&
      sceneCompiler_ != nullptr) {
    const semantic::SemanticReadView view(semanticObjects_, semanticGeneration_.current(), resourceManifestPort_);
    const canvas::SceneCommitInput input(applied.commit_record->before_generation,
        applied.commit_record->after_generation, view, &applied.commit_record->change_set);
    const auto sync = sceneCoordinator_->apply(*sceneCompiler_, input);
    if (sync && sync.value().independentInkInsert) {
      const auto& receipt = sync.value();
      const auto beforeGeneration = applied.commit_record->before_generation.value();
      const auto afterGeneration = applied.commit_record->after_generation.value();
      skiaRenderer_.noteIndependentInkInsert(applied.commit_record->change_set.objects().front().object_id,
          *receipt.independentInkInsert, beforeGeneration,
          receipt.apply.beforeRevision.value(), afterGeneration, receipt.apply.afterRevision.value());
      // This projection has no orthogonal connector job to restart.
      // A borrowed route source is refreshed on the next transform preview.
      if (connectorRoutingGeneration_ == beforeGeneration && connectorRoutingQueue_.empty() &&
          !connectorRoutingPending_ && !connectorRoutingJob_ && !connectorPreviewRouting_ && !endpointDrag_)
        connectorRoutingGeneration_ = afterGeneration;
    }
  }
  observeApplied(forward, applied);
  ++submittedOperationCount_;
  canonicalPresentationDirty_ = true;
  return true;
}

bool CanvasEditingRuntime::applyTextOperation(semantic::Operation forward,
                                               semantic::Operation inverse) {
  if (const auto* table=std::get_if<semantic::EditTableOp>(&forward.payload);
      table && table->action==semantic::TableEditKind::kText) {
    auto fitted=table->replacement;
    if (!growTableTextRow(table->object_id,table->expected,fitted)) return false;
    if (fitted!=table->replacement) {
      const semantic::Operation resize{allocateOperationId(),documentId_,1,1,
          semantic::EditTableOp{table->object_id,semantic::TableEditKind::kResize,table->replacement,std::move(fitted)}};
      const std::array operations{forward,resize};
      if (!beginExplicitIntent()) return false;
      // Both existing operation kinds stay strict. The existing intent owner
      // prepares their final scene, publication reservation and one History.
      if (!prepareExplicitIntent(operations) || !commitExplicitIntent()) return false;
      return true;
    }
  }
  const auto* edit = std::get_if<semantic::EditRichTextOp>(&forward.payload);
  const bool isTextEdit = edit != nullptr;
  const auto target = edit ? edit->object_id : semantic::ObjectId{};
  if (!applyLocalHistoryOperation(std::move(forward), std::move(inverse))) return false;
  if (!isTextEdit) return true;
  const auto* updated = semanticObjects_.find(target);
  if (updated && updated->kind == semantic::ObjectKind::kShape)
    (void)expandShapeLabel(target);
  return true;
}

bool CanvasEditingRuntime::setSelectedObjectSize(double width, double height) noexcept {
  if (selectedObjectCount()!=1U) return false;
  if (selection_.primary().isZero() || !std::isfinite(width) || !std::isfinite(height) ||
      width <= 0.0 || height <= 0.0) return false;
  const auto* before = semanticObjects_.find(selection_.primary());
  if (before == nullptr) return false;
  for (const auto& entry : before->properties.entries)
    if (entry.field_id == 0x00000002U && std::get_if<bool>(&entry.value) != nullptr &&
        std::get<bool>(entry.value)) return false;
  const auto* shape = std::get_if<semantic::ShapeContent>(&before->content);
  const auto* sticky = std::get_if<semantic::StickyContent>(&before->content);
  if (shape == nullptr && sticky == nullptr) return false;
  const double nextSide = sticky == nullptr ? 0.0 : std::max(width, height);
  const double priorWidth = sticky == nullptr ? shape->width : sticky->width;
  const double priorHeight = sticky == nullptr ? shape->height : sticky->height;
  const auto forwardId = allocateOperationId(), inverseId = allocateOperationId();
  if (forwardId.isZero() || inverseId.isZero()) return false;
  return applyLocalHistoryOperation(
      {forwardId, documentId_, 1U, 1U,
       semantic::SetObjectSizeOp{{{before->id, sticky == nullptr ? width : nextSide,
                                    sticky == nullptr ? height : nextSide}}}},
      {inverseId, documentId_, 1U, 1U,
       semantic::SetObjectSizeOp{{{before->id, priorWidth, priorHeight}}}});
}

std::optional<semantic::Transform2D> CanvasEditingRuntime::fittedShapeLabelTransform(
    const semantic::ObjectRecord& record) {
  const auto* shape = std::get_if<semantic::ShapeContent>(&record.content);
  if (!textLayoutService_ || !shape || shape->shape_kind < 1U || shape->shape_kind > 5U)
    return {};
  if (!shape->label) return record.transform;
  const auto& content = *shape->label;
  bool hasText = content.document.paragraphs.size() > 1;
  for (const auto& paragraph : content.document.paragraphs)
    for (const auto& run : paragraph.runs) hasText = hasText || !run.text.empty();
  if (!hasText) return record.transform;
  const auto layout = textLayoutService_->resolveShapeNatural(record.id, content, *shape,
                                                               record.transform);
  if (!layout || !layout->diagnostics.empty()) return {};
  const float sy = std::max(0.001F, std::hypot(static_cast<float>(record.transform.c),
                                                static_cast<float>(record.transform.d)));
  const double currentWorldHeight = shape->height * sy;
  const double availableTextHeight = layout->localBounds.bottom - layout->labelOffsetY;
  if (!std::isfinite(availableTextHeight) || availableTextHeight <= 0.0) return {};
  const double verticalInset = shape->shape_kind == 2U ? 0.70710678 :
                              (shape->shape_kind == 3U || shape->shape_kind == 4U) ? 0.5 : 1.0;
  constexpr double padding = 16.0;
  const double requiredWorldHeight =
      (availableTextHeight + padding) / verticalInset;
  if (requiredWorldHeight <= currentWorldHeight + 0.5) return record.transform;
  const double scaleY = requiredWorldHeight / currentWorldHeight;
  auto transform = record.transform;
  transform.c *= scaleY; transform.d *= scaleY;
  // Keep the bottom edge anchored; extending the local Y basis moves only
  // the top edge toward negative canvas Y.
  transform.tx += (record.transform.c - transform.c) * shape->height;
  transform.ty += (record.transform.d - transform.d) * shape->height;
  return transform;
}

bool CanvasEditingRuntime::expandShapeLabel(semantic::ObjectId id) {
  if (!canonicalWriteAdmission() || !textWritable(id)) return false;
  const auto* before = semanticObjects_.find(id);
  if (!before) return false;
  if (before->kind == semantic::ObjectKind::kRichText && before->placement.parent_id) {
    const auto* parent = semanticObjects_.find(*before->placement.parent_id);
    if (parent != nullptr && parent->kind == semantic::ObjectKind::kSticky) {
      id = parent->id;
      before = parent;
    }
  }
  auto presentation=*before;
  if(const auto* world=sceneCoordinator_->runtimeScene().find(before->id))presentation.transform=world->transform;
  if (before->kind == semantic::ObjectKind::kSticky) {
    const auto objects = semanticObjects_.allObjects();
    const auto child = std::find_if(objects.begin(), objects.end(), [&](const auto& value) {
      return value.kind == semantic::ObjectKind::kRichText && value.placement.parent_id &&
          *value.placement.parent_id == id;
    });
    const auto* sticky = std::get_if<semantic::StickyContent>(&before->content);
    if (child == objects.end() || sticky == nullptr || !textLayoutService_) return false;
    const double originalWidth = sticky->width;
    const double originalHeight = sticky->height;
    const auto* rich = std::get_if<semantic::RichTextContent>(&child->content);
    if (rich == nullptr) return false;
    // Measure using the exact Sticky presentation used for painting. Grow in
    // bounded passes until ellipsis is no longer required.
    double side = std::max(originalWidth, originalHeight);
    constexpr int kMaxExpansionPasses = 10;
    constexpr double kMaxStickySide = 16384.0;
    for (int pass = 0; pass < kMaxExpansionPasses; ++pass) {
      const semantic::StickyContent candidateSticky{side, side};
      const auto candidateLayout = textLayoutService_->resolveStickyLabel(
          child->id, *rich, candidateSticky, false, presentation.transform);
      if (!candidateLayout || !candidateLayout->diagnostics.empty()) return false;
      if (!candidateLayout->overflow) break;
      const double demandWidth = std::max(
          0.0, static_cast<double>(candidateLayout->localBounds.right - candidateLayout->localBounds.left));
      const double demandHeight = std::max(
          0.0, static_cast<double>(candidateLayout->localBounds.bottom - candidateLayout->localBounds.top));
      const double next = std::max({side * 1.5, demandWidth + 24.0, demandHeight + 24.0});
      if (!std::isfinite(next) || next <= side + 0.5) return false;
      side = std::min(kMaxStickySide, next);
    }
    if (side <= originalWidth + 0.5 && side <= originalHeight + 0.5) return true;
    const auto forwardId = allocateOperationId(), inverseId = allocateOperationId();
    if (forwardId.isZero() || inverseId.isZero()) return false;
    // Grow the Sticky from its top-left anchor toward +X/+Y. The unchanged
    // transform keeps the text, connectors, and selection chrome aligned.
    semantic::Operation sizeForward{
        forwardId, documentId_, 1U, 1U,
        semantic::SetObjectSizeOp{{{id, side, side}}}};
    semantic::Operation sizeInverse{
        inverseId, documentId_, 1U, 1U,
        semantic::SetObjectSizeOp{{{id, originalWidth, originalHeight}}}};
    if (!applyLocalHistoryOperation(std::move(sizeForward), std::move(sizeInverse))) return false;
    return true;
  }
  auto transform = fittedShapeLabelTransform(presentation);
  if (!transform) return false;
  if (*transform == presentation.transform) return true;
  if(before->placement.parent_id) {
    const auto* parent=sceneCoordinator_->runtimeScene().find(*before->placement.parent_id);
    semantic::Transform2D inverse{};
    if(!parent||!scene::inverseTransform(parent->transform,inverse))return false;
    transform=scene::composeTransform(inverse,*transform);
  }
  const auto forwardId = allocateOperationId(), inverseId = allocateOperationId();
  if (forwardId.isZero() || inverseId.isZero()) return false;
  return applyLocalHistoryOperation(
      {forwardId, documentId_, 1U, 1U, semantic::SetTransformsOp{{{id, *transform}}}},
      {inverseId, documentId_, 1U, 1U, semantic::SetTransformsOp{{{id, before->transform}}}});
}

bool CanvasEditingRuntime::patchSelectedProperty(std::uint32_t fieldId,
                                               semantic::PropertyValue value) noexcept {
  if (selectedObjectCount()!=1U) return false;
  if (selection_.primary().isZero() ||
      (selectedObjectLocked() && !(fieldId == 2U && std::get_if<bool>(&value) && !std::get<bool>(value)))) return false;
  const auto* before = semanticObjects_.find(selection_.primary());
  if (before == nullptr) return false;
  const auto it = std::find_if(before->properties.entries.begin(), before->properties.entries.end(),
      [fieldId](const auto& entry) { return entry.field_id == fieldId; });
  const auto forwardId = allocateOperationId(), inverseId = allocateOperationId();
  if (forwardId.isZero() || inverseId.isZero()) return false;
  semantic::PropertyPatch inversePatch{before->id, fieldId,
      it == before->properties.entries.end() ? semantic::PropertyPatchAction::kClear
                                              : semantic::PropertyPatchAction::kSet,
      it == before->properties.entries.end() ? std::variant<std::monostate, semantic::PropertyValue>{}
                                             : std::variant<std::monostate, semantic::PropertyValue>{it->value}};
  return applyLocalHistoryOperation(
      {forwardId, documentId_, 1U, 1U,
       semantic::PatchPropertiesOp{{{before->id, fieldId, semantic::PropertyPatchAction::kSet, value}}}},
      {inverseId, documentId_, 1U, 1U, semantic::PatchPropertiesOp{{inversePatch}}});
}

bool CanvasEditingRuntime::unlockSelectedObjects() noexcept {
  return patchSelectedProperty(0x00000002U, semantic::PropertyValue{false});
}

bool CanvasEditingRuntime::setFutureAppearance(const runtime::CanvasAppearance& appearance) noexcept {
  if(!validAppearance(appearance))return false;
  if(!futureAppearance_.fillEnabled&&appearance.fillEnabled)futureStyle_.fillKind=runtime::AppearanceFill::kSolid;
  futureAppearance_=appearance;(void)clearCreationHover(); return true;
}
bool CanvasEditingRuntime::setSelectedAppearance(const runtime::CanvasAppearance& appearance) noexcept {
  if (selectedObjectCount()!=1U) return false;
  const auto* before=semanticObjects_.find(selection_.primary());
  if(!before || selectedObjectLocked() || !validAppearance(appearance) ||
      (before->kind!=semantic::ObjectKind::kShape && before->kind!=semantic::ObjectKind::kConnector && before->kind!=semantic::ObjectKind::kSticky))return false;
  semantic::PatchPropertiesOp forward,inverse;
  auto desiredProperties = appearanceProperties(appearance,before->kind!=semantic::ObjectKind::kConnector);
  if(before->kind==semantic::ObjectKind::kSticky&&std::none_of(before->properties.entries.begin(),before->properties.entries.end(),[](const auto& p){return p.field_id==0x102U;}))desiredProperties.entries.push_back({0x102U,semantic::SketchStyleV1{1,allocateSketchSeed(),1,false}});
  for (auto& entry : desiredProperties.entries) {
    if(entry.field_id==0x100U&&appearance.fillEnabled)for(const auto& old:before->properties.entries)if(old.field_id==0x100U)if(const auto* f=std::get_if<semantic::FillStyleValue>(&old.value))if(const auto* pattern=std::get_if<semantic::PatternFillV1>(f)){auto p=*pattern;p.color={appearance.fill.r,appearance.fill.g,appearance.fill.b,appearance.fill.a};entry.value=semantic::FillStyleValue{p};}
    if (entry.field_id == 0x101U && appearance.strokeEnabled) {
      const auto current = std::find_if(before->properties.entries.begin(),
          before->properties.entries.end(), [](const auto& item) { return item.field_id == 0x101U; });
      if (current != before->properties.entries.end()) {
        const auto* currentStyle = std::get_if<semantic::StrokeStyleValue>(&current->value);
        if (currentStyle != nullptr && std::holds_alternative<semantic::SolidStroke>(*currentStyle)) {
          auto merged = std::get<semantic::SolidStroke>(std::get<semantic::StrokeStyleValue>(entry.value));
          const auto& preserved = std::get<semantic::SolidStroke>(*currentStyle);
          merged.cap = preserved.cap;
          merged.join = preserved.join;
          merged.dash = preserved.dash;
          entry.value = semantic::StrokeStyleValue{std::move(merged)};
        }
      }
    }
    forward.patches.push_back({before->id,entry.field_id,semantic::PropertyPatchAction::kSet,entry.value});
    const auto prior=std::find_if(before->properties.entries.begin(),before->properties.entries.end(),
        [&](const auto& item){return item.field_id==entry.field_id;});
    inverse.patches.push_back({before->id,entry.field_id,
      prior==before->properties.entries.end()?semantic::PropertyPatchAction::kClear:semantic::PropertyPatchAction::kSet,
      prior==before->properties.entries.end()?std::variant<std::monostate,semantic::PropertyValue>{}:
                                             std::variant<std::monostate,semantic::PropertyValue>{prior->value}});
  }
  const auto f=allocateOperationId(),i=allocateOperationId();
  return applyLocalHistoryOperation({f,documentId_,1,1,std::move(forward)},
      {i,documentId_,1,1,std::move(inverse)});
}
bool CanvasEditingRuntime::setSelectedStrokeWidth(double width) noexcept {
  if (selectedObjectCount()!=1U) return false;
  if (!std::isfinite(width) || width <= 0.0 || selection_.primary().isZero() || selectedObjectLocked()) return false;
  const auto* before = semanticObjects_.find(selection_.primary());
  if (before == nullptr) return false;
  const auto it = std::find_if(before->properties.entries.begin(), before->properties.entries.end(),
      [](const auto& entry) { return entry.field_id == 0x101U; });
  if (it == before->properties.entries.end()) return false;
  const auto* style = std::get_if<semantic::StrokeStyleValue>(&it->value);
  if (style == nullptr || !std::holds_alternative<semantic::SolidStroke>(*style)) return false;
  auto patched = std::get<semantic::SolidStroke>(*style);
  if (patched.width == width) return true;
  const auto forwardId = allocateOperationId(), inverseId = allocateOperationId();
  if (forwardId.isZero() || inverseId.isZero()) return false;
  patched.width = width;
  semantic::PropertyPatch forwardPatch{before->id, 0x101U,
      semantic::PropertyPatchAction::kSet,
      semantic::PropertyValue{semantic::StrokeStyleValue{patched}}};
  semantic::PropertyPatch inversePatch{before->id, 0x101U,
      semantic::PropertyPatchAction::kSet, it->value};
  semantic::PatchPropertiesOp forwardPayload;
  forwardPayload.patches.push_back(std::move(forwardPatch));
  semantic::PatchPropertiesOp inversePayload;
  inversePayload.patches.push_back(std::move(inversePatch));
  return applyLocalHistoryOperation(
      {forwardId, documentId_, 1U, 1U, std::move(forwardPayload)},
      {inverseId, documentId_, 1U, 1U, std::move(inversePayload)});
}
bool CanvasEditingRuntime::selectedObjectLocked() const noexcept {
  for(const auto id:selection_.selected()) {
    if(sceneCoordinator_)if(const auto* derived=sceneCoordinator_->runtimeScene().find(id))
      if(propertyBool(derived->properties,2U,false))return true;
    const auto* object=semanticObjects_.find(id);
    if(object && propertyBool(object->properties,2U,false))return true;
  }
  return false;
}
std::optional<semantic::ObjectRecord> CanvasEditingRuntime::selectedObjectRecord() const {
  if (selectedObjectCount()!=1U) return std::nullopt;
  const auto* object=semanticObjects_.find(selection_.primary());
  return object ? std::optional<semantic::ObjectRecord>(*object) : std::nullopt;
}
bool CanvasEditingRuntime::setSelectedTransform(const semantic::Transform2D& transform) noexcept {
  if(pendingLocalEnabled()&&selectedObjectCount()==1U){semantic::Transform2D world=transform;const auto* record=pendingObject(selection_.primary());if(!record)return false;if(record->placement.parent_id){const auto parent=pendingPose(*record->placement.parent_id);if(!parent)return false;world=scene::composeTransform(*parent,transform);}return enqueuePendingTransform({{{selection_.primary(),world}}});}
  if (selectedObjectCount()!=1U) return false;
  const auto* before=semanticObjects_.find(selection_.primary());
  if(!before || selectedObjectLocked()) return false;
  const auto forward=allocateOperationId(),inverse=allocateOperationId();
  return applyLocalHistoryOperation({forward,documentId_,1,1,semantic::SetTransformsOp{{{before->id,transform}}}},
      {inverse,documentId_,1,1,semantic::SetTransformsOp{{{before->id,before->transform}}}});
}
std::optional<bool> CanvasEditingRuntime::orderProgrammaticObjects(const std::vector<foundation::ObjectId>& ids,bool front) noexcept {
  if (!textReady() || explicitIntentActive_ || appearanceSession_ || ids.empty()) return std::nullopt;
  try {
    const auto* first=semanticObjects_.find(ids.front());if(!first)return std::nullopt;
    auto siblings=semanticObjects_.children(first->placement.parent_id);
    std::unordered_set<foundation::ObjectId,foundation::ObjectIdHash> chosen(ids.begin(),ids.end());
    if(chosen.size()!=ids.size())return std::nullopt;
    std::vector<semantic::ObjectRecord> selected;
    for(const auto& sibling:siblings)if(chosen.contains(sibling.id)) {
      if(!textWritable(sibling.id))return std::nullopt;selected.push_back(sibling);
    }
    if(selected.size()!=ids.size())return std::nullopt;
    const auto selectedAt=[&](std::size_t i){return chosen.contains(siblings[i].id);};
    bool already=true;
    for(std::size_t i=0;i<selected.size();++i)already=already&&selectedAt(front?siblings.size()-1-i:i);
    if(already)return false;
    semantic::SetPlacementsOp forward,inverse;
    auto keyBytes=(front?siblings.back():siblings.front()).placement.order_key.bytes();
    std::vector<std::uint8_t> cursor(keyBytes.begin(),keyBytes.end());
    for(std::size_t i=0;i<selected.size();++i) {
      const auto& object=selected[front?i:selected.size()-1-i];
      if(front) {if(!nextSiblingOrderKey(cursor))return std::nullopt;}
      else if(!previousSiblingOrderKey(cursor))return std::nullopt;
      auto placement=object.placement;placement.order_key=semantic::OrderKey(cursor);
      forward.items.push_back({object.id,std::move(placement)});inverse.items.push_back({object.id,object.placement});
    }
    const auto f=allocateOperationId(),u=allocateOperationId();if(f.isZero()||u.isZero())return std::nullopt;
    if(!applyLocalHistoryOperation({f,documentId_,1,1,std::move(forward)}, {u,documentId_,1,1,std::move(inverse)}))return std::nullopt;
    return true;
  } catch (...) {return std::nullopt;}
}
bool CanvasEditingRuntime::setSelectedOrder(bool front) noexcept {
  if (selectedObjectCount()!=1U) return false;
  const auto* before=semanticObjects_.find(selection_.primary());
  if(!before || selectedObjectLocked()) return false;
  auto siblings=semanticObjects_.children(before->placement.parent_id);
  if(siblings.size()<2) return true;
  auto placement=before->placement;
  if(front) {
    const auto bytes=siblings.back().placement.order_key.bytes();
    std::vector<std::uint8_t> key(bytes.begin(),bytes.end());
    if (!nextSiblingOrderKey(key)) return false;
    placement.order_key=semantic::OrderKey(std::move(key));
  } else {
    const auto bytes=siblings.front().placement.order_key.bytes();
    std::vector<std::uint8_t> key(bytes.begin(),bytes.end());
    if(!previousSiblingOrderKey(key)) return false;
    placement.order_key=semantic::OrderKey(std::move(key));
  }
  const auto forward=allocateOperationId(),inverse=allocateOperationId();
  return applyLocalHistoryOperation({forward,documentId_,1,1,semantic::SetPlacementsOp{{{before->id,placement}}}},
      {inverse,documentId_,1,1,semantic::SetPlacementsOp{{{before->id,before->placement}}}});
}
bool CanvasEditingRuntime::deleteSelectedObjects() noexcept {
  if(selection_.primary().isZero() || selectedObjectLocked()) return false;
  if(const auto section=removeSelectedSections())return section->failure==runtime::SectionFailure::kNone;
  try {
    return deleteObjectBatch({selection_.selected().begin(), selection_.selected().end()});
  } catch (const std::bad_alloc&) { return false; }
}

bool CanvasEditingRuntime::clearCanvas() noexcept {
  if (!competingCanonicalAdmission() || !keyedStrokeIds_.empty() ||
      !brushSessions_.empty() || !eraserTraces_.empty()) return false;
  try {
    const auto roots = semanticObjects_.children(std::nullopt);
    if (roots.empty()) return true;
    std::vector<foundation::ObjectId> ids;
    ids.reserve(roots.size());
    for (const auto& root : roots) ids.push_back(root.id);
    return deleteObjectBatch(std::move(ids));
  } catch (const std::bad_alloc&) { return false; }
}

bool CanvasEditingRuntime::clearInk() noexcept {
  if (!textReady() || explicitIntentActive_) return false;
  try {
    auto strokes = semanticObjects_.inkStrokeIds();
    if (strokes.empty()) return true;
    // Never bypass a lock on a stroke or one of its ancestors.
    for (const auto id : strokes) if (!textWritable(id)) return false;
    return deleteObjectBatch(std::move(strokes), false);
  } catch (const std::bad_alloc&) { return false; }
}

bool CanvasEditingRuntime::deleteObjectBatch(std::vector<foundation::ObjectId> ids, bool allowCascade, bool clearSelection) {
  const auto requested = ids.size();
  const auto forwardId=allocateOperationId(),inverseId=allocateOperationId();
  semantic::Operation operation{forwardId,documentId_,1,1,
      semantic::DeleteObjectsOp{std::move(ids)}};
  const auto plan=operationEngine_.prepare(operation,{semanticObjects_,appliedOperations_,resourceManifestPort_});
  if(plan.disposition!=semantic::PrepareDisposition::kPrepared || !plan.plan) return false;
  // The delete closure includes the requested IDs. Reject any extra child or connector.
  if (!allowCascade && plan.plan->deletes.size() != requested) return false;
  semantic::RestoreObjectsOp inverse;
  for(const auto id:plan.plan->deletes) {
    const auto* object=semanticObjects_.find(id); if(!object) return false;
    inverse.objects.push_back(*object);
  }
  if(!applyLocalHistoryOperation(std::move(operation),{inverseId,documentId_,1,1,std::move(inverse)})) return false;
  if (clearSelection) { selection_.cancel(); selectionView_.reset(); }
  return true;
}

bool CanvasEditingRuntime::toggleSelectionAtViewPoint(float x, float y) noexcept {
  if (!selectionMode_ || runtimeSceneHost_ == nullptr ||
      !std::isfinite(x) || !std::isfinite(y)) return false;
  const auto content = viewportController_->viewToContent(x, y);
  const auto tested = selectionPointHits({content.first,content.second});
  if (!tested || tested.value().frontToBack.empty()) return false;
  auto selectedId = tested.value().frontToBack.front();
  selectedId=resolveSelectionRoot(selectedId);
  if(selectedId.isZero()||!selection_.toggle(selectedId)) return false;
  snapGuides_.clear();
  canonicalPresentationDirty_ = true;
  if (selection_.primary().isZero()) {
    selectionView_.reset();
    return true;
  }
  return renderSelectionOverlay();
}

// The toolbar, frame and drag anchors all refer to the selected roots in
// world coordinates. During a gesture the live poses take precedence.
std::optional<foundation::WorldRect> CanvasEditingRuntime::multiSelectionBounds() const noexcept {
  if (!historySceneReady() || !sceneCoordinator_ || selectedObjectCount() < 2U) return {};
  std::optional<foundation::WorldRect> result;
  for (const auto id : selection_.selected()) {
    const auto* record = sceneCoordinator_->runtimeScene().find(id);
    if (!record) return {};
    const auto* live = transformOverrides_.find(id);
    const auto pending = !live && pendingLocalEnabled() ? pendingPose(id) : std::nullopt;
    const auto& pose = live ? *live : pending ? *pending : record->transform;
    const auto bounds = pose == record->transform ? interactionBounds(*record)
        : transformedBounds(record->kind == semantic::ObjectKind::kSection || usesDerivedAppearance(record->properties)
                            ? record->geometryBounds : record->visualBounds, pose);
    if (!bounds.isFiniteAndOrdered()) return {};
    result = result ? foundation::unionRects(*result, bounds) : bounds;
  }
  return result;
}

void CanvasEditingRuntime::previewMultiDescendant(RuntimeSceneRecord& record) const noexcept {
  // A selected root owns its descendants. Apply the same world delta once,
  // including the scale of nested groups and sticky labels.
  auto parent = record.placement.parent_id;
  for (std::size_t depth = 0; parent && depth <= semanticObjects_.size(); ++depth) {
    if (transformOverrides_.find(*parent)) {
      record.transform = scene::composeTransform(editingMultiDelta_, record.transform);
      record.worldBounds = transformedBounds(record.visualBounds, record.transform);
      return;
    }
    const auto* node = semanticObjects_.find(*parent);
    parent = node ? node->placement.parent_id : std::nullopt;
  }
}

bool CanvasEditingRuntime::renderSelectionOverlay() noexcept {
  if (!historySceneReady()) { selectionView_.reset(); return false; }
  if (sectionTitleEditor_ && !sectionTitleEditorCurrent()) {
    sectionTitleEditor_.reset();
    markCanonicalPresentationDirty();
  }
  if (regionSelection_.active()&&regionSelection_.context()!=regionContext()) {
    cancelRegionSelection();regionQueryStatus_=runtime::SelectionQueryStatus::kStale;
  }
  if (regionSelectionActive()||selectedObjectCount()>1U||panTool_||
      (selectionMode_&&selection_.groupScope()&&selection_.primary().isZero())||
      (selectionMode_&&selectionAcquisitionMode_!=runtime::CanvasSelectionMode::kPoint)) return renderAcquisitionOverlay();
  const bool connectorCreation = creationMode_ &&
      (creationPreset_ == CreationPreset::kLine || creationPreset_ == CreationPreset::kArrow);
  if ((!selectionMode_ && !connectorCreation) || selection_.primary().isZero() ||
      sceneCoordinator_ == nullptr || surface_.width == 0U || surface_.height == 0U) {
    selectionView_.reset();
    return false;
  }
  const auto pendingRecord=pendingSceneRecord(selection_.primary());
  const auto* record = pendingRecord?&*pendingRecord:sceneCoordinator_->runtimeScene().find(selection_.primary());
  if (record == nullptr || !record->worldBounds.isFiniteAndOrdered()) {
    selectionView_.reset();
    return false;
  }
  std::optional<canvas::RuntimeSceneRecord> appearanceRecord;
  if (appearanceSession_ && appearanceSessionCurrent()) {
    appearanceRecord = *record;
    if (applyAppearanceToRecord(*appearanceRecord)) record = &*appearanceRecord;
  }
  const auto viewport = viewportController_->state();
  const float zoom = viewport.scale > 0.0F && std::isfinite(viewport.scale)
      ? viewport.scale : 1.0F;
  const auto center = foundation::WorldPoint{
      (surface_.logicalWidth * 0.5F - viewport.translationX) / zoom,
      (surface_.logicalHeight * 0.5F - viewport.translationY) / zoom};
  const auto frame = render::FrameState{
      viewId_,
      render::CameraState{center, zoom, 0.0F,
                          render::CameraGeneration{cameraGeneration()}},
      foundation::WorldRect{-1.0e9F, -1.0e9F, 1.0e9F, 1.0e9F},
      render::SurfaceMetrics{surface_.logicalWidth, surface_.logicalHeight,
                             surface_.width, surface_.height,
                             surface_.devicePixelRatio, surface_.displayScale},
      semanticGeneration_.current(), runtimeSceneHost_->revision(),
      render::SurfaceGeneration{surface_.generation},
      render::MetricsGeneration{surface_.metricsGeneration},
      render::FrameId{nextCanonicalFrameId()},
      foundation::WorldRect{0.0F, 0.0F, surface_.logicalWidth,
                            surface_.logicalHeight}};
  std::vector<render::AttachmentPointGeometry> previousAttachmentPoints;
  if (selectionView_ != nullptr && selectionView_->editingOverlay().selectedObject() == record->objectId)
    previousAttachmentPoints = selectionView_->editingOverlay().attachmentPoints();
  selectionView_ = std::make_unique<render::RenderViewRuntime>(frame);
  const auto cropBounds = imageCropPresentation_
      ? std::optional(canvas::scene::computeBounds(*imageCropPresentation_)) : std::nullopt;
  std::vector<render::AttachmentPointGeometry> attachmentPoints;
  const bool hasAttachmentPorts = !imageCropPresentation_ &&
      semantic::isConnectableObjectKind(record->kind, record->kindVersion) && textWritable(record->objectId);
  if (hasAttachmentPorts && !transformDrag_.active()) {
    for (const auto portCenter : attachmentPortCenters(*record)) {
      const bool hovered = std::any_of(previousAttachmentPoints.begin(), previousAttachmentPoints.end(),
          [&](const auto& point) {
            const float dx = point.center.x - portCenter.x, dy = point.center.y - portCenter.y;
            return point.hovered && dx*dx + dy*dy <= 4.0F*4.0F;
          });
      attachmentPoints.push_back({portCenter, true, hovered});
    }
  }
  const bool sketchChrome=usesDerivedAppearance(record->properties);
  auto overlayBounds=cropBounds ? cropBounds->visual : sketchChrome?record->geometryBounds:record->visualBounds;
  if(record->kind==semantic::ObjectKind::kSection)overlayBounds=record->geometryBounds;
  if(sectionBoundaryDrag_) {
    const auto& b=sectionBoundaryDrag_->preview.boundary;
    overlayBounds={static_cast<float>(b.x),static_cast<float>(b.y),static_cast<float>(b.x+b.width),static_cast<float>(b.y+b.height)};
  }
  auto frameStyle = record->kind==semantic::ObjectKind::kConnector ? render::SelectionFrameStyle::kConnector : render::SelectionFrameStyle::kTight;
  if (record->kind == semantic::ObjectKind::kTable || record->kind == semantic::ObjectKind::kShape ||
      record->kind == semantic::ObjectKind::kSticky)
    frameStyle = render::SelectionFrameStyle::kPadded;
  const auto* previewPose=transformOverrides_.find(record->objectId);
  const auto& pose=previewPose ? *previewPose : record->transform;
  const bool canTransform = !selectedObjectLocked() && !sectionTitleEditorCurrent();
  const bool canRotate = canTransform && !imageCropPresentation_ &&
      record->kind != semantic::ObjectKind::kTable && record->kind != semantic::ObjectKind::kSection;
  const bool updated = selectionView_->editingOverlay().update(render::EditingOverlayInput{
      record->objectId, overlayBounds, pose,
      true, false, transformDrag_.active(),
      render::HandleCapabilities{canTransform && record->kind!=semantic::ObjectKind::kConnector, canTransform && record->kind!=semantic::ObjectKind::kConnector, canRotate && record->kind!=semantic::ObjectKind::kConnector},
      snapGuides_, attachmentPoints, frameStyle});
  if(updated)connectorFeedback(selectionView_->editingOverlay());
  if (updated) appendGroupScopeOutline(selectionView_->editingOverlay());
  if (updated) ++selectionOverlayUpdates_;
  return updated;
}

void CanvasEditingRuntime::cancelSelectionTransform() noexcept {
  clearEndpointEdit();connectorHover_.reset();
  cancelPendingLocal(editingPointer_);editingPendingBasis_.reset();
  sectionBoundaryDrag_.reset();
  transformDrag_.cancel();
  editingMultiInitial_.clear();
  snapResolver_.reset();
  snapCandidateCount_ = 0;
  snapGuides_.clear();
  if (selectionMode_ && !selection_.primary().isZero()) {
    (void)renderSelectionOverlay();
  }
  editingPointer_ = {};
  editingChanged_ = false;
  canonicalPresentationDirty_ = true;
}

bool CanvasEditingRuntime::selectionPointer(std::uint64_t pointer, input::PointerPhase phase,
                                         float x, float y) noexcept {
  const auto key = editingPointer_.valid() && editingPointer_.pointer == pointer
      ? editingPointer_ : input::PointerKey{~std::uint64_t{0}, pointer, 1U};
  return selectionPointer(key, phase, x, y);
}

bool CanvasEditingRuntime::hoverSelectionAtViewPoint(float x,float y) noexcept {
  bool changed=false;
  // The last preview handoff may have released the overlay even though its
  // selection is still painted on the canonical canvas. Restore hit geometry
  // on demand, without forcing a frame for a cursor-only change.
  if (selectionMode_ && !panTool_ && !selection_.primary().isZero() && !regionSelectionActive() &&
      !selectionTransformActive() && x>=0 && y>=0 &&
      (!selectionView_ || selectionView_->editingOverlay().viewGeneration()!=cameraGeneration()))
    (void)renderSelectionOverlay();
  const auto prior=connectorHover_;
  connectorHover_.reset();
  if(std::isfinite(x)&&std::isfinite(y)&&x>=0&&y>=0&&!endpointDrag_ && !creationActive()) {
    if(creationMode_&&creationPreset_==CreationPreset::kArrow)connectorHover_=connectorAttachmentAt(x,y,prior).attachment;
    else if(selectionMode_&&selectionView_&&selectionView_->editingOverlay().connectorGrips) {
      const auto* record=semanticObjects_.find(selection_.primary());
      if(record)if(const auto* c=std::get_if<semantic::ConnectorContent>(&record->content)){
        const auto& grips=*selectionView_->editingOverlay().connectorGrips;
        for(unsigned n=0;n<2;++n)if(std::hypot(x-grips[n].center.x,y-grips[n].center.y)<=10)
          if(const auto* a=std::get_if<semantic::AttachedEndpoint>(&(n?c->end:c->start).value))connectorHover_=*a;
      }
    }
  }
  try { changed=updateCreationHover(x,y)||prior!=connectorHover_; }
  catch(const std::bad_alloc&) {changed=clearCreationHover();}
  const bool connector=creationMode_&&(creationPreset_==CreationPreset::kLine||creationPreset_==CreationPreset::kArrow);
  if((selectionMode_||connector)&&selectionView_) {
    for(auto& point:selectionView_->editingOverlay().mutableAttachmentPoints()) {
      const bool hovered=std::isfinite(x)&&std::isfinite(y)&&std::hypot(point.center.x-x,point.center.y-y)<=12;
      changed=changed||point.hovered!=hovered;point.hovered=hovered;
    }
  }
  if(changed){canonicalPresentationDirty_=true;
    if(platformPresentationDeferred_)transientOverlayDirty_=true;
    else (void)G5_CALL(g5::Tag::transient,g5::Purpose::transient,presentTransientOverlayFrame(nextCanonicalFrameId()));}
  return changed;
}

bool CanvasEditingRuntime::selectionPointer(const input::PointerKey& key, input::PointerPhase phase,
                                         float x, float y) noexcept {
  return selectionPointer(key, phase, x, y, std::nullopt);
}

bool CanvasEditingRuntime::selectionPointer(const input::PointerKey& key, input::PointerPhase phase,
                                           float x, float y, std::optional<foundation::ObjectId> downRoot,bool touch) noexcept {
  if (!selectionMode_ || !key.valid()) return false;
#if defined(AXIOM_G5_UR0_DIAGNOSTICS)
  const auto observePose=[&]()noexcept{if(!g5::enabled())return;const auto id=selection_.primary();if(id.isZero())return;
    const auto* t=transformOverrides_.find(id);if(!t&&sceneCoordinator_){if(const auto* record=sceneCoordinator_->runtimeScene().find(id))t=&record->transform;}
    if(t)g5::emit(g5::Kind::Stage,g5::Tag::transient,{g5::word(id,0),g5::word(id,1),key.generation,cameraGeneration(),g5::bits(t->a),g5::bits(t->b),g5::bits(t->c),g5::bits(t->d),g5::bits(t->tx),g5::bits(t->ty),sceneRevision(),semanticGeneration_.current().value()},true);
  };
  struct ObservePoseExit{const decltype(observePose)& callback;~ObservePoseExit(){callback();}} observePoseExit{observePose};
#endif

  if (quickConnectorStarts_.contains(key)) {
    const bool accepted = creationPointer(key, phase, x, y,touch);
    if (phase == input::PointerPhase::kUp || phase == input::PointerPhase::kCancel || !accepted)
      quickConnectorStarts_.erase(key);
    return accepted;
  }
  if (phase == input::PointerPhase::kCancel) {
    if (editingPointer_ == key) cancelSelectionTransform();
    (void)clearTransientOverlay();
    return true;
  }
  if (!std::isfinite(x) || !std::isfinite(y)) {
    if (editingPointer_ == key) cancelSelectionTransform();
    return false;
  }
  const auto world = viewportController_->viewToContent(x, y);
  if (phase == input::PointerPhase::kDown && selectedObjectCount() > 1U) {
    auto* text = interaction_ ? interaction_->textSession() : nullptr;
    if (editingPointer_.valid() || !multiSelectionPermissionAllowed_ || !canonicalWriteAdmission() ||
        !historySceneReady() || imageCropPresentation_ || creationActive() ||
        !brushSessions_.empty() || !eraserTraces_.empty() || !panPointers_.empty() ||
        (text && text->read().phase != runtime::TextPhase::kClosed)) return false;
    try {
      for (const auto id : selection_.selected())
        if (selection_.resolveHit(id, semanticObjects_).isZero()) return false;
      const auto roots = selection_.resolveRoots(selection_.selected(), semanticObjects_);
      if (!roots || roots->empty() || !sceneCoordinator_) return false;
      const auto bounds = multiSelectionBounds();
      if (!bounds || roots->size() != selectedObjectCount()) return false;
      std::vector<std::pair<foundation::ObjectId, semantic::Transform2D>> initial;
      initial.reserve(roots->size());
      for (const auto id : *roots) {
        const auto* record = sceneCoordinator_->runtimeScene().find(id);
        if (!record || !textWritable(id)) return false;
        initial.emplace_back(id, pendingLocalEnabled() ? pendingPose(id).value_or(record->transform) : record->transform);
      }
      if (!reservePendingLocal(key, "transform")) return false;
      if (!transformDrag_.begin(initial)) { cancelPendingLocal(key); return false; }
      editingMultiInitial_ = std::move(initial);
      editingPointer_ = key;
      editingHandle_ = selectionOverlay() ? selectionOverlay()->hitTest({x,y}) : render::HandleKind::kNone;
      editingLocalBounds_ = *bounds;
      editingMultiDelta_ = {};
      editingDownWorld_ = {world.first, world.second}; editingDropWorld_ = editingDownWorld_;
      editingGeneration_ = semanticGeneration_.current(); editingCameraGeneration_ = cameraGeneration();
      editingMetricsGeneration_ = surface_.metricsGeneration; editingSurfaceGeneration_ = surface_.generation;
      editingSelectionRevision_ = selection_.revision(); editingPermissionRevision_ = multiSelectionPermissionRevision_;
      editingChanged_ = false;
      (void)G5_CALL(g5::Tag::transient,g5::Purpose::transient,presentTransientOverlayFrame(nextCanonicalFrameId()));
      return true;
    } catch (const std::bad_alloc&) { cancelSelectionTransform(); return false; }
  }
  if (key == editingPointer_ && !editingMultiInitial_.empty() && transformDrag_.active()) {
    if ((editingGeneration_ != semanticGeneration_.current()&&!pendingTransformBasisCompatible()) || editingCameraGeneration_ != cameraGeneration() ||
        editingMetricsGeneration_ != surface_.metricsGeneration || editingSurfaceGeneration_ != surface_.generation ||
        editingSelectionRevision_ != selection_.revision() || !multiSelectionPermissionAllowed_ ||
        editingPermissionRevision_ != multiSelectionPermissionRevision_ || imageCropPresentation_ ||
        (interaction_ && interaction_->textSession() &&
         interaction_->textSession()->read().phase != runtime::TextPhase::kClosed)) {
      cancelSelectionTransform(); return false;
    }
    try {
      const double dx = world.first - editingDownWorld_.x, dy = world.second - editingDownWorld_.y;
      // Rebuild from the down poses so the opposite corner stays fixed, even
      // after many events or when the pointer grabbed the edge of a grip.
      semantic::Transform2D delta{1, 0, 0, 1, dx, dy};
      if (editingHandle_ == render::HandleKind::kRotation) {
        const auto& box = editingLocalBounds_;
        const double cx = (box.left + box.right)*0.5, cy = (box.top + box.bottom)*0.5;
        const double angle = std::atan2(world.second-cy,world.first-cx) -
                             std::atan2(editingDownWorld_.y-cy,editingDownWorld_.x-cx);
        const double c=std::cos(angle), s=std::sin(angle);
        delta = {c,s,-s,c,cx*(1-c)+cy*s,cy*(1-c)-cx*s};
      } else if (editingHandle_ != render::HandleKind::kNone) {
        using H = render::HandleKind;
        const bool left = editingHandle_ == H::kTopLeft || editingHandle_ == H::kBottomLeft;
        const bool top = editingHandle_ == H::kTopLeft || editingHandle_ == H::kTopRight;
        const auto& box = editingLocalBounds_;
        const double ax = left ? box.right : box.left, ay = top ? box.bottom : box.top;
        const double vx = (left ? box.left : box.right) - ax, vy = (top ? box.top : box.bottom) - ay;
        const double length2 = vx * vx + vy * vy;
        const double scale = length2 > 1e-12
            ? std::clamp(1.0 + (dx * vx + dy * vy) / length2, 0.01, 100.0) : 1.0;
        delta = {scale, 0, 0, scale, ax * (1 - scale), ay * (1 - scale)};
      }
      auto values = editingMultiInitial_;
      for (auto& item : values) item.second = scene::composeTransform(delta, item.second);
      editingChanged_ = delta != semantic::Transform2D{};
      if (!transformDrag_.preview(values)) { cancelSelectionTransform(); return false; }
      editingMultiDelta_ = delta;
      (void)renderSelectionOverlay(); canonicalPresentationDirty_ = true;
      (void)G5_CALL(g5::Tag::transient,g5::Purpose::transient,presentTransientOverlayFrame(nextCanonicalFrameId()));
      if (phase == input::PointerPhase::kUp) {
        const bool accepted = !editingChanged_ || transformDrag_.commit();
        const bool handoff = accepted && editingChanged_;
        if (handoff) { transientOverlayHandoffPending_ = true; if (previewProvider_) previewProvider_->setOverlayVisible(!platformPresentationDeferred_); }
        cancelSelectionTransform();
        if (!handoff) (void)clearTransientOverlay();
        return accepted;
      }
      return true;
    } catch (const std::bad_alloc&) { cancelSelectionTransform(); return false; }
  }
  if(sectionBoundaryDrag_)return sectionBoundaryPointer(key,phase,x,y);
  if (phase == input::PointerPhase::kDown) {
    if (editingPointer_.valid()) return true;
    (void)renderSelectionOverlay();
    const auto* overlay = selectionOverlay();
    if (overlay != nullptr) {
      const auto& points=overlay->attachmentPoints();
      for (std::size_t port=0; port<points.size(); ++port) {
        const float dx = points[port].center.x - x;
        const float dy = points[port].center.y - y;
        if (dx * dx + dy * dy > 16.0F * 16.0F) continue;
        if (!textWritable(selection_.primary())) return false;
        creationPreset_ = CreationPreset::kArrow;
        quickConnectorStarts_.emplace(key,semantic::AttachedEndpoint{
            selection_.primary(),semantic::StablePortAnchor{static_cast<std::uint32_t>(port+1)}});
        if (creationPointer(key, phase, x, y,touch)) return true;
        quickConnectorStarts_.erase(key);
        return false;
      }
    }
    editingHandle_ = selectionOverlay() == nullptr ? render::HandleKind::kNone
        : selectionOverlay()->hitTest({x,y});
    if (editingHandle_ == render::HandleKind::kNone && !downRoot) {
      const auto hit = selectionPointHits({world.first, world.second});
      if (hit) {
        const auto& ids = hit.value().frontToBack;
        downRoot = ids.empty() ? foundation::ObjectId{} : resolveSelectionRoot(ids.front());
      }
    }
    if (editingHandle_ == render::HandleKind::kNone &&
        (!downRoot || downRoot->isZero() || *downRoot != selection_.primary())) {
      const bool selected = downRoot && selectPointRoot(*downRoot);
      const auto* acquired = pendingObject(selection_.primary());
      // A Group is the target of the original Down on any of its members.
      // Start the same whole-Group drag immediately instead of requiring a
      // second gesture after selection. Preserve the existing behavior for
      // all other object kinds and for failed/empty acquisition.
      if (!selected || !acquired || acquired->kind != semantic::ObjectKind::kGroup) {
        editingPointer_ = key;
        (void)G5_CALL(g5::Tag::transient,g5::Purpose::transient,presentTransientOverlayFrame(nextCanonicalFrameId()));
        return true;
      }
    }
    const auto* object = pendingObject(selection_.primary());
    if (object == nullptr) return false;
    if(const auto* wire=std::get_if<semantic::ConnectorContent>(&object->content); wire &&
       (std::holds_alternative<semantic::AttachedEndpoint>(wire->start.value) ||
        std::holds_alternative<semantic::AttachedEndpoint>(wire->end.value))) {
        editingPointer_=key;return true;
    }
    if (propertyBool(object->properties, 2U, false)) return true;
    auto bounds = canvas::computeBounds(*object);
    const auto pendingRecord=pendingSceneRecord(object->id);
    const auto* projected=pendingRecord?&*pendingRecord:sceneCoordinator_->runtimeScene().find(object->id);
    const auto t = projected?projected->transform:object->transform;
    if(projected&&object->kind==semantic::ObjectKind::kGroup) {bounds.geometry=projected->geometryBounds;bounds.visual=projected->visualBounds;bounds.world=projected->worldBounds;}
    if (!bounds.finite || std::abs(t.a*t.d-t.b*t.c) < 1e-12) return false;
    if(object->kind==semantic::ObjectKind::kSection&&editingHandle_!=render::HandleKind::kNone&&editingHandle_!=render::HandleKind::kRotation) {
      const auto content=std::get<semantic::SectionContent>(object->content);
      sectionBoundaryDrag_=SectionBoundaryDrag{object->id,content,content,t,
          semanticGeneration().value(),cameraGeneration(),surface_.metricsGeneration,true};
      editingPointer_=key;editingDownWorld_={world.first,world.second};
      (void)G5_CALL(g5::Tag::transient,g5::Purpose::transient,presentTransientOverlayFrame(nextCanonicalFrameId()));return true;
    }
    const std::array targets{std::pair{object->id,t}};
    if(!reservePendingLocal(key,"transform"))return false;
    if (!transformDrag_.begin(targets)) {cancelPendingLocal(key);return false;}
    editingPendingBasis_=pendingSceneRecord(object->id);
    editingPointer_ = key;
    editingInitial_ = t;
    editingLocalBounds_ = object->kind==semantic::ObjectKind::kSection || usesDerivedAppearance(object->properties)
        ? bounds.geometry : bounds.visual;
    editingDownWorld_ = {world.first,world.second};
    editingGeneration_ = semanticGeneration_.current();
    editingCameraGeneration_=cameraGeneration();editingMetricsGeneration_=surface_.metricsGeneration;
    editingSurfaceGeneration_=surface_.generation;editingSelectionRevision_=selection_.revision();
    editingDropWorld_={world.first,world.second};
    editingChanged_ = false;
    (void)G5_CALL(g5::Tag::transient,g5::Purpose::transient,presentTransientOverlayFrame(nextCanonicalFrameId()));
    return true;
  }
  if (key != editingPointer_) return true;
  if (transformDrag_.active()) {
    if ((editingGeneration_ != semanticGeneration_.current()&&!pendingTransformBasisCompatible()) || editingCameraGeneration_!=cameraGeneration() ||
        editingMetricsGeneration_!=surface_.metricsGeneration || editingSurfaceGeneration_!=surface_.generation ||
        editingSelectionRevision_!=selection_.revision()) {
      cancelSelectionTransform(); return false;
    }
    const auto tap=textTapContacts_.find(key);
    const bool textClick=tap!=textTapContacts_.end() &&
        tap->second.selectedObject==selection_.primary() &&
        std::hypot(x-tap->second.x,y-tap->second.y)<=RegionSelectionSession::kDragThreshold;
    if (editingHandle_==render::HandleKind::kNone && !editingChanged_ &&
        ((world.first==editingDownWorld_.x && world.second==editingDownWorld_.y) || textClick)) {
      // Snapping belongs to actual drags. A stationary click must not align a
      // Sticky to its own RichText child or turn text entry into a Transform op.
      if (phase==input::PointerPhase::kUp) {
        cancelSelectionTransform();
        (void)clearTransientOverlay();
      }
      return true;
    }
    editingDropWorld_={world.first,world.second};
    const auto& t = editingInitial_;
    semantic::Transform2D next=t;
    using H=render::HandleKind;
    const bool left=editingHandle_==H::kLeft||editingHandle_==H::kTopLeft||editingHandle_==H::kBottomLeft;
    const bool right=editingHandle_==H::kRight||editingHandle_==H::kTopRight||editingHandle_==H::kBottomRight;
    const bool top=editingHandle_==H::kTop||editingHandle_==H::kTopLeft||editingHandle_==H::kTopRight;
    const bool bottom=editingHandle_==H::kBottom||editingHandle_==H::kBottomLeft||editingHandle_==H::kBottomRight;
    const auto* selectedObject = pendingObject(selection_.primary());
    const bool uniformResize = selectedObject &&
        ((selectedObject->kind == semantic::ObjectKind::kImage && (left || right || top || bottom)) ||
         (selectedObject->kind == semantic::ObjectKind::kGroup && (left || right) && (top || bottom)));
    const auto& box = editingLocalBounds_;
    // On a side drag keep the opposite edge's midpoint fixed. On a corner
    // drag the diagonally opposite corner remains fixed.
    const double ax = uniformResize && !(left || right) ? (box.left + box.right) * 0.5 :
                      left ? box.right : box.left;
    const double ay = uniformResize && !(top || bottom) ? (box.top + box.bottom) * 0.5 :
                      top ? box.bottom : box.top;
    double sx=1.0, sy=1.0;
    if (editingHandle_ == render::HandleKind::kNone) {
      next.tx += world.first-editingDownWorld_.x;
      next.ty += world.second-editingDownWorld_.y;
    } else if (editingHandle_ == render::HandleKind::kRotation) {
      const double cx=(editingLocalBounds_.left+editingLocalBounds_.right)*0.5;
      const double cy=(editingLocalBounds_.top+editingLocalBounds_.bottom)*0.5;
      const double wx=t.a*cx+t.c*cy+t.tx, wy=t.b*cx+t.d*cy+t.ty;
      const double angle=std::atan2(world.second-wy,world.first-wx) -
          std::atan2(editingDownWorld_.y-wy,editingDownWorld_.x-wx);
      // Preserve the exact initial transform for a no-op release. Computing
      // center + (translation - center) can introduce rounding-only edits.
      if (angle != 0.0) {
        const double c=std::cos(angle),s=std::sin(angle);
        next={c*t.a-s*t.b,s*t.a+c*t.b,c*t.c-s*t.d,s*t.c+c*t.d,
              wx+c*(t.tx-wx)-s*(t.ty-wy),wy+s*(t.tx-wx)+c*(t.ty-wy)};
      }
    } else {
      const double det=t.a*t.d-t.b*t.c;
      const double dx=world.first-editingDownWorld_.x,dy=world.second-editingDownWorld_.y;
      const double localDx=(t.d*dx-t.c*dy)/det, localDy=(-t.b*dx+t.a*dy)/det;
      const double width=editingLocalBounds_.right-editingLocalBounds_.left;
      const double height=editingLocalBounds_.bottom-editingLocalBounds_.top;
      sx=(left||right)&&width>1e-6 ? std::clamp(1.0+localDx/(left?-width:width),0.01,100.0):1.0;
      sy=(top||bottom)&&height>1e-6 ? std::clamp(1.0+localDy/(top?-height:height),0.01,100.0):1.0;
      if (uniformResize) {
        // Project the pointer displacement onto the transformed handle axis.
        // Both dimensions track the same factor even after cropping or rotation.
        const double spanX = left ? -width : right ? width : 0.0;
        const double spanY = top ? -height : bottom ? height : 0.0;
        const double vx = t.a * spanX + t.c * spanY, vy = t.b * spanX + t.d * spanY;
        const double squaredLength = vx * vx + vy * vy;
        sx = sy = squaredLength > 1e-12 ?
            std::clamp(1.0 + (dx * vx + dy * vy) / squaredLength, 0.01, 100.0) : 1.0;
      } else if (selectedObject != nullptr && selectedObject->kind == semantic::ObjectKind::kSticky) {
        const double uniform = std::max(sx, sy);
        sx = uniform;
        sy = uniform;
      }
      next={t.a*sx,t.b*sx,t.c*sy,t.d*sy,t.tx+t.a*ax*(1-sx)+t.c*ay*(1-sy),
                                         t.ty+t.b*ax*(1-sx)+t.d*ay*(1-sy)};
    }
    if (sceneCoordinator_ != nullptr) {
      const auto viewport = viewportController_->state();
      const auto sourceWorld = transformedBounds(editingLocalBounds_, next);
      const float zoom = viewport.scale > 0.0F && std::isfinite(viewport.scale)
          ? viewport.scale : 1.0F;
      const bool layoutMove = editingHandle_ == H::kNone && selectedObject && !isInkKind(selectedObject->kind);
      // Look across the gap between neighbouring objects. The resolver still
      // engages only when the two edge or centre coordinates are within 6 px.
      const float snapWorldRadius = (layoutMove ? kLayoutSnapReachLogicalPx :
          interaction::SnapResolver::kEngageThresholdLogicalPx) / zoom;
      const canvas::foundation::WorldRect queryBounds{
          sourceWorld.left - snapWorldRadius,
          sourceWorld.top - snapWorldRadius,
          sourceWorld.right + snapWorldRadius,
          sourceWorld.bottom + snapWorldRadius};
      std::vector<interaction::SnapTarget> targets;
      const auto queried = runtimeSceneHost_->query(canvas::SceneQuery{queryBounds});
      if (queried) {
        targets.reserve(queried.value().backToFront.size());
      }
      const auto movesWithSelection=[&](std::optional<semantic::ObjectId> id){
        while(id){
          if(*id==selection_.primary())return true;
          const auto* ancestor=semanticObjects_.find(*id);
          id=ancestor?ancestor->placement.parent_id:std::nullopt;
        }
        return false;
      };
      if (queried) for (const auto objectId : queried.value().backToFront) {
        const auto* record = sceneCoordinator_->runtimeScene().find(objectId);
        if (!record || movesWithSelection(record->objectId))continue;
        if(const auto* c=std::get_if<semantic::ConnectorContent>(&record->content.get())){
          const auto follows=[&](const auto& endpoint){
            const auto* a=std::get_if<semantic::AttachedEndpoint>(&endpoint.value);
            return a&&movesWithSelection(a->target_object_id);
          };
          // Its route moves with the dragged target and cannot be a stationary alignment guide.
          if(follows(c->start)||follows(c->end))continue;
        }
        targets.push_back({record->objectId, viewBounds(interactionBounds(*record), viewport),
                           false, transformOverrides_.find(record->objectId) != nullptr,
                           layoutMove && isInkKind(record->kind)});
      }
      const auto resolved = snapResolver_.resolve(
          interaction::SnapSource{viewBounds(sourceWorld, viewport)}, targets, 1.0F);
      snapCandidateCount_ = resolved.candidatesExamined;
      snapGuides_.clear();
      const auto appendGuide = [&](const auto& guide) {
        if (!guide.has_value()) return;
        if (guide->axis == interaction::SnapGuideAxis::kVertical) {
          snapGuides_.push_back({render::SnapGuideAxis::kVertical,
                                 {guide->position, guide->spanStart},
                                 {guide->position, guide->spanEnd}});
        } else {
          snapGuides_.push_back({render::SnapGuideAxis::kHorizontal,
                                 {guide->spanStart, guide->position},
                                 {guide->spanEnd, guide->position}});
        }
      };
      const float scale = viewport.scale > 0.0F ? viewport.scale : 1.0F;
      const auto featureValue = [](const foundation::WorldRect& rect,
                                   interaction::SnapFeatureKind feature,
                                   bool horizontal) {
        const double minimum = horizontal ? rect.left : rect.top;
        const double maximum = horizontal ? rect.right : rect.bottom;
        if (feature == interaction::SnapFeatureKind::kCenter) {
          return (minimum + maximum) * 0.5;
        }
        return feature == interaction::SnapFeatureKind::kMinEdge ? minimum : maximum;
      };
      const auto rebuildScaled = [&](double sxValue, double syValue) {
        return semantic::Transform2D{
            t.a * sxValue, t.b * sxValue, t.c * syValue, t.d * syValue,
            t.tx + t.a * ax * (1.0 - sxValue) + t.c * ay * (1.0 - syValue),
            t.ty + t.b * ax * (1.0 - sxValue) + t.d * ay * (1.0 - syValue)};
      };
      double snappedSx = sx;
      double snappedSy = sy;
      const auto solveScaleForSnap = [&](const interaction::SnapCandidate& candidate,
                                         bool horizontal, double& factor) {
        const auto current = transformedBounds(editingLocalBounds_,
            rebuildScaled(snappedSx, snappedSy));
        const double currentValue = featureValue(current, candidate.sourceFeature, horizontal);
        const double targetValue = currentValue +
            static_cast<double>(candidate.correction) / static_cast<double>(scale);
        const double epsilon = 1.0e-4;
        const double probe = std::clamp(factor + epsilon, 0.01, 100.0);
        const auto probed = horizontal
            ? transformedBounds(editingLocalBounds_, rebuildScaled(probe, snappedSy))
            : transformedBounds(editingLocalBounds_, rebuildScaled(snappedSx, probe));
        const double derivative =
            (featureValue(probed, candidate.sourceFeature, horizontal) - currentValue) /
            (probe - factor);
        if (!std::isfinite(derivative) || std::abs(derivative) < 1.0e-8) return;
        factor = std::clamp(factor + (targetValue - currentValue) / derivative,
                            0.01, 100.0);
      };
      const bool resizeX = left || right;
      const bool resizeY = top || bottom;
      if (uniformResize) {
        // Uniform scaling moves every world-space bounds feature along a ray
        // from the fixed anchor. Choose the snap requiring the least scale change.
        const auto candidateScale = [&](const auto& candidate, bool horizontal) -> std::optional<double> {
          if (!candidate) return {};
          const double anchor = horizontal ? t.a*ax+t.c*ay+t.tx : t.b*ax+t.d*ay+t.ty;
          const double span = featureValue(sourceWorld, candidate->sourceFeature, horizontal) - anchor;
          if (std::abs(span) < 1e-6) return {};
          const double factor = sx * (1.0 + candidate->correction / (scale * span));
          if (factor < 0.01 || factor > 100.0) return {};
          return factor;
        };
        const auto xScale = candidateScale(resolved.x, true);
        const auto yScale = candidateScale(resolved.y, false);
        const double factor = xScale && (!yScale || std::abs(*xScale-sx) <= std::abs(*yScale-sx))
            ? *xScale : yScale.value_or(sx);
        snappedSx = snappedSy = factor;
        if (xScale && std::abs(*xScale-factor) < 1e-9) appendGuide(resolved.xGuide);
        if (yScale && std::abs(*yScale-factor) < 1e-9) appendGuide(resolved.yGuide);
      } else {
        appendGuide(resolved.xGuide);
        appendGuide(resolved.yGuide);
        if (resolved.x.has_value()) {
          if (resizeX) solveScaleForSnap(*resolved.x, true, snappedSx);
          else next.tx += resolved.x->correction / scale;
        }
        if (resolved.y.has_value()) {
          if (resizeY) solveScaleForSnap(*resolved.y, false, snappedSy);
          else next.ty += resolved.y->correction / scale;
        }
      }
      if (resizeX || resizeY) next = rebuildScaled(snappedSx, snappedSy);
    }
    editingChanged_ = !(next==editingInitial_);
    if(cpuPending_)++cpuPending_->revision;
    const std::array values{std::pair{selection_.primary(),next}};
    if (!transformDrag_.preview(values)) { cancelSelectionTransform(); return false; }
    // Refresh the transient overlay immediately so a guide appears/disappears
    // in the same interaction frame as the resolved snap, without waiting for
    // a canonical operation or a later unrelated repaint.
    (void)renderSelectionOverlay();
  canonicalPresentationDirty_ = true;
    (void)G5_CALL(g5::Tag::transient,g5::Purpose::transient,presentTransientOverlayFrame(nextCanonicalFrameId()));
    if (phase == input::PointerPhase::kUp) {
      const bool accepted=!editingChanged_ || transformDrag_.commit();
      const bool needsHandoff = accepted && editingChanged_;
      if (needsHandoff) {
        transientOverlayHandoffPending_ = true;
        if (previewProvider_ != nullptr) previewProvider_->setOverlayVisible(!platformPresentationDeferred_);
      }
      cancelSelectionTransform();
      // A click on an already selected Shape draws an opaque transient copy,
      // but creates no canonical commit/handoff. Retire that no-op preview so
      // subsequent text/preedit frames cannot remain hidden beneath it.
      if (!needsHandoff) (void)clearTransientOverlay();
      return accepted;
    }
  }
  if (phase == input::PointerPhase::kUp) {
    editingPointer_={};
    (void)clearTransientOverlay();
  }
  return true;
}

interaction::SubmitResult CanvasEditingRuntime::submit(const semantic::SetTransformsOp& transforms) {
  if(pendingLocalEnabled())return enqueuePendingTransform(transforms)?interaction::SubmitResult::acceptedResult():interaction::SubmitResult::rejected();
  if (!editingMultiInitial_.empty()) {
    if (!multiSelectionPermissionAllowed_ || editingPermissionRevision_ != multiSelectionPermissionRevision_ ||
        editingGeneration_ != semanticGeneration_.current() || editingSelectionRevision_ != selection_.revision() ||
        !historySceneReady() || transforms.items.size() != editingMultiInitial_.size())
      return interaction::SubmitResult::rejected();
    try {
      const auto roots = selection_.resolveRoots(selection_.selected(), semanticObjects_);
      if (!roots || roots->size() != transforms.items.size()) return interaction::SubmitResult::rejected();
      auto local = transforms;
      for (auto& item : local.items) {
        if (std::find(roots->begin(), roots->end(), item.object_id) == roots->end() || !textWritable(item.object_id))
          return interaction::SubmitResult::rejected();
        const auto* before = semanticObjects_.find(item.object_id);
        if (!before) return interaction::SubmitResult::rejected();
        if (before->placement.parent_id) {
          const auto* parent = sceneCoordinator_->runtimeScene().find(*before->placement.parent_id);
          semantic::Transform2D inverseParent{};
          if (!parent || !scene::inverseTransform(parent->transform, inverseParent)) return interaction::SubmitResult::rejected();
          item.transform = scene::composeTransform(inverseParent, item.transform);
        }
      }
      const auto operationId = allocateOperationId();
      if (operationId.isZero() || !beginExplicitIntent()) return interaction::SubmitResult::rejected();
      const semantic::Operation operation{operationId, documentId_, 1U, 1U, std::move(local)};
      if (!prepareExplicitIntent(std::span<const semantic::Operation>(&operation, 1U)) || !commitExplicitIntent())
        return interaction::SubmitResult::rejected();
      return interaction::SubmitResult::acceptedResult();
    } catch (const std::bad_alloc&) { if (explicitIntentActive_) abortExplicitIntent(); return interaction::SubmitResult::rejected(); }
  }
  if (transforms.items.size()!=1U || !historySceneReady() ||
      editingGeneration_!=semanticGeneration_.current()) return interaction::SubmitResult::rejected();
  const auto* before=semanticObjects_.find(transforms.items.front().object_id);
  if (before==nullptr || before->id!=selection_.primary() || selectedObjectLocked()) return interaction::SubmitResult::rejected();
  if(editingHandle_==render::HandleKind::kNone && transformDrag_.active())
    if(const auto drop=tryCommitSectionDrop(transforms,editingDropWorld_))return *drop;
  const auto forwardId=allocateOperationId(), inverseId=allocateOperationId();
  if (forwardId.isZero() || inverseId.isZero()) return interaction::SubmitResult::rejected();
  auto localTransforms=transforms;
  if(before->placement.parent_id) {
    const auto* parent=sceneCoordinator_->runtimeScene().find(*before->placement.parent_id);
    semantic::Transform2D inverseParent{};
    if(!parent||!scene::inverseTransform(parent->transform,inverseParent))return interaction::SubmitResult::rejected();
    localTransforms.items.front().transform=scene::composeTransform(inverseParent,transforms.items.front().transform);
  }
  const semantic::Operation operation{forwardId,documentId_,1U,1U,localTransforms};
  semantic::Operation inverse{inverseId,documentId_,1U,1U,
      semantic::SetTransformsOp{{{before->id,before->transform}}}};
  return applyLocalHistoryOperation(operation, std::move(inverse))
      ? interaction::SubmitResult::acceptedResult() : interaction::SubmitResult::rejected();
}

bool CanvasEditingRuntime::selectBrushProfile(std::string_view profileId,
                                           std::uint32_t revision) noexcept {
  if (!brushSessions_.empty()) return false;
  const auto loaded = brushCatalog_.loadDefault(profileId, revision);
  if (!loaded) return false;
  selectedBrushProfile_ = std::string(profileId);
  selectedBrushRevision_ = revision;
  inkBrushConfig_=loaded.package.compactConfig;
  if (!inkSizeOverride_) inkSize_ = static_cast<float>(loaded.package.vector.size);
  if (!inkColorOverride_) {
    inkRed_ = static_cast<float>(loaded.package.paint.red);
    inkGreen_ = static_cast<float>(loaded.package.paint.green);
    inkBlue_ = static_cast<float>(loaded.package.paint.blue);
    inkAlpha_ = static_cast<float>(loaded.package.paint.alpha);
  }
  if (!inkOpacityOverride_) inkOpacity_ = static_cast<float>(loaded.package.paint.opacity);
  return true;
}

bool CanvasEditingRuntime::setInkOptions(float size, float red, float green, float blue,
                                      float alpha, float opacity) noexcept {
  if (!std::isfinite(size) || size <= 0.0F || !std::isfinite(red) ||
      !std::isfinite(green) || !std::isfinite(blue) || !std::isfinite(alpha) ||
      !std::isfinite(opacity) || red < 0.0F || red > 1.0F || green < 0.0F ||
      green > 1.0F || blue < 0.0F || blue > 1.0F || alpha < 0.0F || alpha > 1.0F ||
      opacity < 0.0F || opacity > 1.0F || !brushSessions_.empty()) return false;
  inkSize_ = size;
  inkRed_ = red;
  inkGreen_ = green;
  inkBlue_ = blue;
  inkAlpha_ = alpha;
  inkOpacity_ = opacity;
  inkSizeOverride_ = true;
  inkColorOverride_ = true;
  inkOpacityOverride_ = true;
  return true;
}

void CanvasEditingRuntime::clearInkSizeOverride() noexcept { inkSizeOverride_ = false; }
std::optional<foundation::InkBrushConfig> CanvasEditingRuntime::inkBrushConfig() const noexcept {
  auto config=inkBrushConfig_;
  if(config){config->size=inkSize_;config->opacity=inkOpacity_;config->color={inkRed_,inkGreen_,inkBlue_,inkAlpha_};}
  return config;
}
bool CanvasEditingRuntime::configureInkBrush(const foundation::InkBrushConfig& config) noexcept {
  if(closed_||std::this_thread::get_id()!=ownerThread_||publicationCallbackActive_||!foundation::validInkBrushConfig(config))return false;
  inkBrushConfig_=config;
  const bool preserveRoundPreset = config.family == foundation::InkFamily::kRound &&
      ((selectedBrushProfile_ == "round-handdrawn" && selectedBrushRevision_ >= 5 &&
        config.roundMode == foundation::InkRoundMode::kHanddrawn && config.algorithmVersion == 4) ||
       (selectedBrushProfile_ == "round-regular" && selectedBrushRevision_ == 5 &&
        config.roundMode == foundation::InkRoundMode::kRegular && config.algorithmVersion == 2));
  const bool preserveHighlighterPreset = selectedBrushProfile_ == "highlighter-compact-v1" &&
      selectedBrushRevision_ == 1 && config.family == foundation::InkFamily::kMarker && config.algorithmVersion == 4;
  const bool preserveFountainPreset = selectedBrushProfile_ == "fountain-pen-v1" &&
      config.family == foundation::InkFamily::kRound && config.algorithmVersion == 4;
  const bool preservePencilPreset = selectedBrushProfile_ == "pencil-compact-v1" && config.version == 3 &&
      config.family == foundation::InkFamily::kRound && config.roundMode == foundation::InkRoundMode::kHanddrawn &&
      (config.algorithmVersion == 4 || config.materialVersion == 8);
  const bool preserveLaserPreset = selectedBrushProfile_ == "laser-transient" &&
      selectedBrushRevision_ >= 2 && config.family == foundation::InkFamily::kLaser;
  const bool preserveChalkPreset = selectedBrushProfile_ == "chalk-compact-v1" && selectedBrushRevision_ >= 5 &&
      config.family == foundation::InkFamily::kChalk && config.materialVersion == 7;
  const bool preserveCrayonPreset = selectedBrushProfile_ == "crayon-wax-v1" &&
      config.family == foundation::InkFamily::kCrayon &&
      ((selectedBrushRevision_ == 6 && config.materialVersion == 6) ||
       (selectedBrushRevision_ >= 7 && config.materialVersion == 9));
  if (!preserveRoundPreset && !preserveHighlighterPreset && !preserveFountainPreset && !preservePencilPreset &&
      !preserveLaserPreset && !preserveChalkPreset && !preserveCrayonPreset) {
    selectedBrushProfile_=config.family==foundation::InkFamily::kLaser?"laser-transient":
      config.family==foundation::InkFamily::kMarker?"marker-compact-v1":
      config.family==foundation::InkFamily::kChalk?"chalk-compact-v1":
      config.family==foundation::InkFamily::kCrayon?"crayon-wax-v1":
      config.family==foundation::InkFamily::kWatercolor?"watercolor-lite-v1":
      config.roundMode==foundation::InkRoundMode::kRegular?"round-regular":"round-handdrawn";
    selectedBrushRevision_=config.algorithmVersion==5 && config.materialVersion==9 ? 7 :
        config.algorithmVersion==6 && config.materialVersion==10 ? 4 :
        config.algorithmVersion==6 && config.materialVersion==7 ? 4 :
        config.algorithmVersion==5 && config.materialVersion==6 ? 5 :
        config.algorithmVersion==5 && config.materialVersion==5 ? 4 :
        (config.algorithmVersion==5||config.algorithmVersion==6)?3:config.algorithmVersion==4?4:config.algorithmVersion==3?3:config.algorithmVersion==2?2:1;
  }
  inkSize_=static_cast<float>(config.size);inkOpacity_=static_cast<float>(config.opacity);
  inkRed_=static_cast<float>(config.color[0]);inkGreen_=static_cast<float>(config.color[1]);inkBlue_=static_cast<float>(config.color[2]);inkAlpha_=static_cast<float>(config.color[3]);
  return true;
}
void CanvasEditingRuntime::advanceLaserPresentation(std::uint64_t now) noexcept {
  std::vector<std::pair<std::uint64_t,bool>> previous;
  for(const auto& [id,trail]:transientTrails_.trails())previous.push_back({id,!trail.points.empty()});
  (void)transientTrails_.tick(now);
  if(!previewController_||!previewProvider_)return;
  for(const auto& [id,visible]:previous){
    const auto found=transientTrails_.trails().find(id);
    if(found==transientTrails_.trails().end()){(void)previewController_->retireSession(id,previewProvider_->generation());continue;}
    const auto& trail=found->second;
    if(trail.points.empty()&&!visible)continue; // no idle redraw loop
    ink::BrushPreviewDelta delta;delta.revision=++laserRevision_;
    delta.hasPaint=true;delta.red=float(trail.config.color[0]);delta.green=float(trail.config.color[1]);
    delta.blue=float(trail.config.color[2]);delta.alpha=float(trail.config.color[3]);delta.opacity=float(trail.config.opacity);
    if(!trail.points.empty())delta.fadingTrail=transientTrails_.sample(id,now);
    const auto viewport=viewportController_->state();
    (void)previewController_->updateForSession(id,delta,viewport.scale,viewport.translationX,viewport.translationY);
  }
}
void CanvasEditingRuntime::finishObjectEraseFeedback(std::uint64_t pointerId,bool cancel) noexcept {
  if(objectEraseCandidates_.erase(pointerId)){
    canonicalPresentationDirty_=true;transientOverlayDirty_=objectEraseFeedbackActive();
  }
  if(cancel)transientTrails_.cancel(pointerId);else (void)transientTrails_.end(pointerId);
}
void CanvasEditingRuntime::clearInkColorOverride() noexcept { inkColorOverride_ = false; }
std::uint64_t CanvasEditingRuntime::reserveCpuWorkerGrant(std::uint64_t executor,std::size_t bytes)noexcept{
  if(closed_||publicationCallbackActive_||std::this_thread::get_id()!=ownerThread_)return 0;
  return skiaRenderer_.reserveCpuWorkerGrant(executor,bytes);
}
bool CanvasEditingRuntime::releaseCpuWorkerGrant(std::uint64_t executor,std::uint64_t token)noexcept{
  if(publicationCallbackActive_||std::this_thread::get_id()!=ownerThread_)return false;
  return skiaRenderer_.releaseCpuWorkerGrant(executor,token);
}
std::size_t CanvasEditingRuntime::cpuWorkerGrantBytes()const noexcept{return skiaRenderer_.cpuWorkerGrantBytes();}
void CanvasEditingRuntime::clearInkOpacityOverride() noexcept { inkOpacityOverride_ = false; }

bool CanvasEditingRuntime::setEraserDiameterLogicalPx(float diameter) noexcept {
  if (!std::isfinite(diameter) || diameter <= 0.0F || !eraserTraces_.empty()) return false;
  eraserDiameterLogicalPx_ = diameter;
  return true;
}

bool CanvasEditingRuntime::setEraserMode(std::uint32_t mode) noexcept {
  if (mode != 1U && mode != 2U) return false;
  if (!brushSessions_.empty() || !eraserTraces_.empty()) return false;
  eraserMode_ = mode;
  toolMode_ = mode == 1U ? ToolMode::kObjectEraser : ToolMode::kPartialEraser;
  panTool_ = false;
  return true;
}

bool CanvasEditingRuntime::setEraserOptions(std::uint32_t mode, float diameter) noexcept {
  if (mode != 1U && mode != 2U) return false;
  if (!std::isfinite(diameter) || diameter <= 0.0F ||
      !brushSessions_.empty() || !eraserTraces_.empty()) return false;
  eraserMode_ = mode;
  eraserDiameterLogicalPx_ = diameter;
  toolMode_ = mode == 1U ? ToolMode::kObjectEraser : ToolMode::kPartialEraser;
  panTool_ = false;
  return true;
}

std::optional<CanvasEditingRuntime::InkDefaults> CanvasEditingRuntime::brushCatalogDefaults(
    std::string_view profile, std::uint32_t revision) const noexcept {
  const auto loaded = brushCatalog_.loadDefault(profile, revision);
  if (!loaded) return std::nullopt;
  const auto& paint = loaded.package.paint;
  return InkDefaults{static_cast<float>(loaded.package.vector.size),
                     static_cast<float>(paint.red), static_cast<float>(paint.green),
                     static_cast<float>(paint.blue), static_cast<float>(paint.alpha),
                     static_cast<float>(paint.opacity)};
}

bool CanvasEditingRuntime::eraserBegin(std::uint64_t pointerId) noexcept {
  G5_SCOPE(g5Scope,g5::Tag::eraser_begin,g5::Purpose::none);

  if (std::this_thread::get_id() != ownerThread_ || publicationCallbackActive_) return false;
  if(closed_||!canonicalWriteAdmission()||!surface_.available||!activeSurfaceProvider()||
      toolMode_==ToolMode::kBrush||!pointerId||eraserTraces_.contains(pointerId)||!recoverHistoryScene())return false;
  if(!platformPresentationDeferred_){
  // A selection/creation frame uses the same transient provider as the
  // eraser. Hide and clear that frame before starting a new eraser session;
  // otherwise a just-moved Shape can remain composited at its former
  // position for one refresh while the canonical frame is handed off.
  if (previewProvider_ != nullptr) previewProvider_->setOverlayVisible(false);
  if (transientOverlayDirty_ || selectionOverlay() != nullptr) {
    (void)clearTransientOverlay();
  }
  // A transform commit leaves the canonical surface dirty until the platform
  // render pump presents it. Do that handoff before starting an eraser so the
  // overlay cannot expose the shape's former location for one frame.
  if (canonicalPresentationDirty_ && surface_.available && activeSurfaceProvider() != nullptr) {
    if (!G5_CALL(g5::Tag::canonical,g5::Purpose::canonical,presentCanonicalFrame(nextCanonicalFrameId(), 0.0, false))) return false;
  }
  if (toolMode_ == ToolMode::kBrush || pointerId == 0U || eraserTraces_.contains(pointerId)) return false;
  // A prior brush/eraser handoff may have left a retained contour while its
  // canonical frame was presented through the local raster provider. Clear
  // that stale transient before starting a new eraser session.
  if (previewController_ != nullptr && previewController_->active() &&
      previewProvider_ != nullptr) {
    std::vector<std::uint64_t> staleSessions;
    for(const auto& contour:previewController_->geometry().contours)staleSessions.push_back(contour.session);
    for(const auto session:staleSessions) {
      (void)previewController_->cancelSession(session);
      (void)previewController_->retireSession(session,previewProvider_->generation());
    }
    previewProvider_->setOverlayVisible(false);
  }
  }
  skiaRenderer_.discardEraseQueryPreparation();
  if(!reserveDisplay(pointerId,DisplayKind::kErase))return false;
  std::lock_guard lock(previewStateMutex_);
  liveErasePreview_.reset();
  eraserTraces_[pointerId] = {};
  if(!reserveCpuPendingContact(pointerId)){eraserTraces_.erase(pointerId);cancelDisplay(pointerId,DisplayKind::kErase);return false;}
  eraserPreviewRevisions_[pointerId] = 0U;
  if(toolMode_==ToolMode::kPartialEraser) {
    // Partial erase owns replacement frames, never an empty ARC contour.
    // A dirty ARC begin with revision zero would reject deferred frame work.
    if(canonicalWriteAdmission()&&activeSurfaceProvider()!=nullptr)return true;
    eraserTraces_.erase(pointerId);eraserPreviewRevisions_.erase(pointerId);return false;
  }
  if (previewController_ == nullptr || previewProvider_ == nullptr ||
      !previewController_->begin(1U, pointerId, 1U, previewProvider_->generation())) {
    eraserTraces_.erase(pointerId);
    eraserPreviewRevisions_.erase(pointerId);
    return false;
  }
  if(toolMode_==ToolMode::kObjectEraser){
    foundation::InkBrushConfig trail;trail.family=foundation::InkFamily::kLaser;
    const auto zoom=viewportController_->state().scale;
    trail.color={.45,.45,.45,1};trail.size=6.0/zoom;trail.opacity=.65;
    trail.laserFadeMs=240;trail.laserTailLength=110.0/zoom;
    if(!transientTrails_.begin(pointerId,trail, /*roundCorners=*/false, /*taperedWidth=*/false)){(void)eraserCancel(pointerId);return false;}
    objectEraseCandidates_[pointerId]={};
  }
  return true;
}

bool CanvasEditingRuntime::eraserSample(std::uint64_t pointerId, double x, double y,
                                     bool renderPreview) noexcept {
  std::lock_guard lock(previewStateMutex_);
  const auto it = eraserTraces_.find(pointerId);
  if (it == eraserTraces_.end() || !std::isfinite(x) || !std::isfinite(y)) return false;
  if(toolMode_==ToolMode::kPartialEraser&&cpuPending_&&cpuPending_->enabled&&it->second.size()>=8193){
    cpuPending_->error="ACTIVE_TRACE_CAPACITY_CANCELLED";
    (void)eraserCancel(pointerId);return false;
  }
  it->second.push_back({static_cast<float>(x), static_cast<float>(y)});
  ++erasePresentationInputRevision_;
  G5_OBSERVE(g5::Kind::Stage,g5::Tag::eraser_revision,true,pointerId,it->second.size(),cameraGeneration(),semanticGeneration_.current().value(),sceneRevision(),surface_.generation,surface_.metricsGeneration);
  if(toolMode_==ToolMode::kObjectEraser){
    auto& candidates=objectEraseCandidates_[pointerId];const auto count=candidates.size();
    if(runtimeSceneHost_){
      const auto tested=runtimeSceneHost_->hitTest(canvas::HitTestRequest{
          {float(x),float(y)},eraserDiameterLogicalPx_*.5F,
          canvas::HitTestFilter{static_cast<canvas::HitTestKindMask>(
              static_cast<std::uint32_t>(canvas::HitTestKindMask::kVectorStroke)|
              static_cast<std::uint32_t>(canvas::HitTestKindMask::kDabStroke)),false},64U});
      if(tested)for(const auto id:tested.value().frontToBack)candidates.insert(id);
    }
    const auto now=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    if(!transientTrails_.append(pointerId,x,y,now))return false;
    advanceLaserPresentation(now);
    if(candidates.size()!=count){
      transientOverlayDirty_=true;
      if(!platformPresentationDeferred_)(void)G5_CALL(g5::Tag::transient,g5::Purpose::transient,presentTransientOverlayFrame(nextCanonicalFrameId()));
    }
    return !renderPreview||platformPresentationDeferred_||previewController_->renderIfDirty(previewController_->presentationStyle());
  }
  // Only disposable per-frame records receive masks; canonical state stays
  // unchanged until Up. Full-scene replacement reveals the actual backdrop.
  transientOverlayDirty_=true;
  if(renderPreview&&!platformPresentationDeferred_)
    return G5_CALL(g5::Tag::transient,g5::Purpose::transient,presentTransientOverlayFrame(nextCanonicalFrameId()));
  return true;
}

std::optional<std::vector<foundation::ObjectId>> CanvasEditingRuntime::applyProgrammaticErasePath(
    std::span<const foundation::WorldPoint> path, double diameter, bool* locked) noexcept {
  if (locked) *locked = false;
  if (!textReady() || explicitIntentActive_ || appearanceSession_ || path.empty() || path.size() > 8192 ||
      !std::isfinite(diameter) || diameter <= 0 || diameter > 4096) return std::nullopt;
  for (const auto point : path)
    if (!std::isfinite(point.x) || !std::isfinite(point.y) ||
        std::abs(point.x) > 1e7 || std::abs(point.y) > 1e7) return std::nullopt;
  try {
    auto targets = partialEraseTargets(path, diameter * .5, true, true, locked);
    if (!targets) return std::nullopt;
    std::vector<foundation::ObjectId> affected;
    semantic::RemoveEraseMasksOp remove;
    for (auto& item : *targets) {
      affected.push_back(item.object_id);
      semantic::EraseMaskRemoveItem inverse;
      inverse.object_id = item.object_id;
      for (auto& mask : item.masks) {
        mask.id = allocateTextIdentity();
        if (mask.id.isZero()) return std::nullopt;
        inverse.mask_ids.push_back(mask.id);
      }
      remove.items.push_back(std::move(inverse));
    }
    std::sort(affected.begin(), affected.end());
    if (affected.empty()) return affected;
    const auto ordinal = localOperationOrdinal();
    const auto inverseId = allocateOperationId();
    if (!ordinal || inverseId.isZero()) return std::nullopt;
    semantic::Operation forward{localOperationIdentity(ordinal), documentId_, 1, 1,
                                semantic::AddEraseMasksOp{std::move(*targets)}};
    semantic::Operation inverse{inverseId, documentId_, 1, 1, std::move(remove)};
    if (!applyLocalHistoryOperation(std::move(forward), std::move(inverse))) return std::nullopt;
    return affected;
  } catch (...) {
    return std::nullopt;
  }
}

bool CanvasEditingRuntime::eraserFinish(std::uint64_t pointerId) noexcept {
  G5_SCOPE(g5Scope,g5::Tag::eraser_up,g5::Purpose::none);

  if (std::this_thread::get_id() != ownerThread_ || publicationCallbackActive_) return false;
  std::lock_guard lock(previewStateMutex_);
  // The frozen trace still needs the last visible candidate set until
  // the worker returns. A new contact or terminal intent releases it.
  if(freezeCpuPendingContact(pointerId))return true;
  liveErasePreview_.reset();
  bool committed=false;
  try {
  const bool objectEraser=toolMode_==ToolMode::kObjectEraser;
  if(objectEraser)finishObjectEraseFeedback(pointerId,false);
  const auto it = eraserTraces_.find(pointerId);
  if (it == eraserTraces_.end()) {AXIOM_ERASE_REJECT("missing_trace");return false;}
  if (!canonicalWriteAdmission() || !recoverHistoryScene()) {AXIOM_ERASE_REJECT("write_admission");return false;}
  if (it->second.empty() || runtimeSceneHost_ == nullptr) {
    eraserTraces_.erase(it);
    eraserPreviewRevisions_.erase(pointerId);
    return false;
  }
  std::unordered_set<foundation::ObjectId, foundation::ObjectIdHash> hit;
  std::optional<std::vector<semantic::EraseMaskAddItem>> partial;
  if(!objectEraser) {
    G5_SCOPE(g5Exact,g5::Tag::exact_prepare,g5::Purpose::none);
    UR2D_PHASE(upExact,exact);
    partial=partialEraseTargets(it->second, eraserDiameterLogicalPx_ * .5, true);
    UR2D_END(upExact);
    G5_SCOPE_END(g5Exact);
    if(!partial){AXIOM_ERASE_REJECT("exact_targets");(void)eraserCancel(pointerId);return false;}
    for(const auto& item:*partial)hit.insert(item.object_id);
  } else {
  for (const auto& point : it->second) {
    const auto tested = runtimeSceneHost_->hitTest(canvas::HitTestRequest{
        point, eraserDiameterLogicalPx_ * 0.5F, canvas::HitTestFilter{static_cast<canvas::HitTestKindMask>(
            static_cast<std::uint32_t>(canvas::HitTestKindMask::kVectorStroke) |
            static_cast<std::uint32_t>(canvas::HitTestKindMask::kDabStroke)), false}, 64U});
    if (!tested) {
      eraserTraces_.erase(it);
      eraserPreviewRevisions_.erase(pointerId);
      return false;
    }
    for (const auto id : tested.value().frontToBack) hit.insert(id);
  }
  }
  return applyEraserCommit(pointerId,std::move(hit),std::move(partial),objectEraser);
  } catch(const std::bad_alloc&) {
    if(committed)return true;
    (void)eraserCancel(pointerId);return false;
  }
}

bool CanvasEditingRuntime::commitPartialEraseItems(std::uint64_t session,std::vector<semantic::EraseMaskAddItem> items)noexcept{
 try{std::unordered_set<foundation::ObjectId,foundation::ObjectIdHash> hits;
 for(const auto& item:items)hits.insert(item.object_id);
 return applyEraserCommit(session,std::move(hits),std::move(items),false);
 }catch(...){return false;}
}
bool CanvasEditingRuntime::applyEraserCommit(std::uint64_t pointerId,
 std::unordered_set<foundation::ObjectId,foundation::ObjectIdHash> hit,
 std::optional<std::vector<semantic::EraseMaskAddItem>> partial,bool objectEraser)noexcept{
 bool committed=false;try{
  canonicalPresentationDirty_=true;
  if (hit.empty()) {
    eraserTraces_.erase(pointerId);
    eraserPreviewRevisions_.erase(pointerId);
    cancelDisplay(pointerId,DisplayKind::kErase);
    return true;
  }
  semantic::Operation operation;
  const auto operationOrdinal = localOperationOrdinal();
  if (operationOrdinal == 0U) return false;
  operation.id = localOperationIdentity(operationOrdinal);
  operation.document_id = documentId_;
  operation.schema_version = 1U;
  operation.payload_version = 1U;
  if (objectEraser) {
    semantic::DeleteObjectsOp payload;
    payload.object_ids.assign(hit.begin(), hit.end());
    std::sort(payload.object_ids.begin(), payload.object_ids.end());
    operation.payload = std::move(payload);
  } else {
    semantic::AddEraseMasksOp maskPayload;
    maskPayload.items=std::move(*partial);
    for(auto& item:maskPayload.items)for(auto& mask:item.masks) {
      mask.id=allocateTextIdentity();if(mask.id.isZero()){(void)eraserCancel(pointerId);return false;}
    }
    operation.payload = std::move(maskPayload);
  }
  semantic::Operation inverse;
  inverse.id = allocateOperationId();
  if (inverse.id.isZero()) return false;
  inverse.document_id = documentId_;
  inverse.schema_version = 1U;
  inverse.payload_version = 1U;
  if (objectEraser) {
    semantic::RestoreObjectsOp restore;
    for (const auto id : std::get<semantic::DeleteObjectsOp>(operation.payload).object_ids) {
      const auto* record = semanticObjects_.find(id);
      if (record != nullptr) restore.objects.push_back(*record);
    }
    inverse.payload = std::move(restore);
  } else {
    semantic::RemoveEraseMasksOp remove;
    for (const auto& item : std::get<semantic::AddEraseMasksOp>(operation.payload).items) {
      semantic::EraseMaskRemoveItem target;
      target.object_id = item.object_id;
      for (const auto& mask : item.masks) target.mask_ids.push_back(mask.id);
      remove.items.push_back(std::move(target));
    }
    inverse.payload = std::move(remove);
  }
  auto* display=findDisplay(pointerId,DisplayKind::kErase);
  if(!display){(void)eraserCancel(pointerId);return false;}
  UR2D_PHASE(upHistory,history);
  G5_SCOPE(g5HistoryRecord,g5::Tag::history_prepare,g5::Purpose::none);
  auto historyEntry=history_.prepareRecord(operation,{std::move(inverse)},{},{});
  G5_SCOPE_END(g5HistoryRecord);
  UR2D_END(upHistory);
  if(!historyEntry){(void)eraserCancel(pointerId);return false;}
  UR2D_PHASE(upPublication,publication);
  G5_SCOPE(g5Publication,g5::Tag::publication_prepare,g5::Purpose::none);
  PublicationReservation publication(localOperationSink_, operation);
  G5_SCOPE_END(g5Publication);
  UR2D_END(upPublication);
  if (!publication) {
      AXIOM_ERASE_REJECT("publication_reservation");
      (void)eraserCancel(pointerId);
      return false;
  }
  UR2D_PHASE(upApply,apply);
  G5_SCOPE(g5Apply,g5::Tag::semantic_apply,g5::Purpose::none);
  auto applied = operationEngine_.apply(operation, semantic::ApplySource::kLocalInteraction,
      semanticObjects_, appliedOperations_, semanticGeneration_, canonicalCommitClock_);
  G5_SCOPE_END(g5Apply);
  UR2D_END(upApply);
  eraserTraces_.erase(pointerId);
  eraserPreviewRevisions_.erase(pointerId);
  if (applied.disposition != semantic::ApplyDisposition::kApplied) {cancelDisplay(pointerId,DisplayKind::kErase);AXIOM_ERASE_REJECT("semantic_apply");return false;}
  committed=true;
  UR2D_PHASE(upFinalize,finalize);
  G5_SCOPE(g5Finalize,g5::Tag::history_finalize,g5::Purpose::none);
  history_.commitPrepared(std::move(*historyEntry));
  sealDisplay(*display,*applied.commit_record);
  G5_SCOPE_END(g5Finalize);
  UR2D_END(upFinalize);
  UR2D_PHASE(upObserver,observer);
  G5_SCOPE(g5ObserveApplied,g5::Tag::observer,g5::Purpose::none);
  observeApplied(operation,std::move(applied));
  G5_SCOPE_END(g5ObserveApplied);
  UR2D_END(upObserver);
  ++submittedOperationCount_;
  if (lastAppliedCommit_.has_value() && sceneCoordinator_ != nullptr && sceneCompiler_ != nullptr) {
    semantic::SemanticReadView view(semanticObjects_, semanticGeneration_.current());
    canvas::SceneCommitInput input(lastAppliedCommit_->before_generation,
                                   lastAppliedCommit_->after_generation, view,
                                   &lastAppliedCommit_->change_set);
    // Semantic acceptance is final. Scene is derived and can recover at the
    // next frame; a failed projection must not lose the accepted history.
    UR2D_PHASE(upScene,scene);
    (void)sceneCoordinator_->apply(*sceneCompiler_, input);
    UR2D_END(upScene);
  }
  canonicalPresentationDirty_ = true;
  if (!platformPresentationDeferred_) {
    // Semantic acceptance is already complete. A failed derived present must
    // not skip preview cleanup; the next frame may recover the Scene while the
    // eraser overlay is retired immediately.
    (void)G5_CALL(g5::Tag::canonical,g5::Purpose::canonical,presentCanonicalFrame(nextCanonicalFrameId(), 0.0, false));
  }
  return true;
 }catch(const std::bad_alloc&){if(committed)return true;(void)eraserCancel(pointerId);return false;}
}

bool CanvasEditingRuntime::eraserCancel(std::uint64_t pointerId) noexcept {
  std::lock_guard lock(previewStateMutex_);
  skiaRenderer_.discardEraseQueryPreparation();
  if(toolMode_==ToolMode::kObjectEraser)finishObjectEraseFeedback(pointerId,true);
  canonicalPresentationDirty_=true;
  transientOverlayDirty_=false;
  cancelDisplay(pointerId,DisplayKind::kErase);
  liveErasePreview_.reset();
  const bool erased = eraserTraces_.erase(pointerId) != 0U;
  if (erased) skiaRenderer_.discardEraseOverview();
  cancelCpuPendingContact(pointerId);
  eraserPreviewRevisions_.erase(pointerId);
  // Hide the platform overlay before any clear/retire present. DirectComposition
  // can otherwise expose the last white eraser frame for one refresh interval.
  if (toolMode_!=ToolMode::kPartialEraser && previewProvider_ != nullptr) previewProvider_->setOverlayVisible(false);
  if (toolMode_!=ToolMode::kPartialEraser && previewController_ != nullptr && previewController_->active()) {
    if (!previewController_->cancelSession(pointerId) || previewProvider_ == nullptr ||
        !previewController_->retireSession(pointerId, previewProvider_->generation())) return false;
  }
  if (toolMode_!=ToolMode::kPartialEraser && previewProvider_ != nullptr) previewProvider_->setOverlayVisible(false);
  return erased;
}

bool CanvasEditingRuntime::appendBrushSample(std::uint64_t pointerId, double x, double y,
                                          double pressure, std::uint64_t sequence,
                                          bool predicted, bool renderPreview) noexcept {
  const ink::BrushSample sample{x, y, pressure, true, sequence,sequence,true};
  return predicted
      ? appendBrushSamples(pointerId, {}, std::span<const ink::BrushSample>(&sample, 1), renderPreview)
      : appendBrushSamples(pointerId, std::span<const ink::BrushSample>(&sample, 1), {}, renderPreview);
}

bool CanvasEditingRuntime::appendBrushSamples(
    std::uint64_t pointerId, std::span<const ink::BrushSample> confirmed,
    std::span<const ink::BrushSample> predicted, bool renderPreview) noexcept {
  std::lock_guard lock(previewStateMutex_);
  const auto it = brushSessions_.find(pointerId);
  if (it == brushSessions_.end()) return false;
  ink::BrushPreviewDelta delta;
  const auto error = it->second->append(confirmed, predicted, delta);
  if (error != ink::BrushSessionError::kNone) { AXIOM_ANDROID_DIAG("BrushSession append error=%d confirmed=%zu predicted=%zu", static_cast<int>(error), confirmed.size(), predicted.size()); return false; }
  if (platformPresentedInk_) return true;
  if (arcPreviewSink_ != nullptr) {
    const ink::PreviewIdentity identity{1U, pointerId, 1U};
    const auto disposition = arcPreviewSink_->update(identity, delta);
    if (disposition == ink::PreviewSubmitResult::kRejected) return false;
  }
  const auto viewport = viewportController_->state();
  if (previewController_ == nullptr ||
      !previewController_->updateForSession(pointerId, delta, viewport.scale,
                                  viewport.translationX,
                                  viewport.translationY)) { AXIOM_ANDROID_DIAG("preview update failed rev=%llu active=%d state_rev=%llu gen=%llu geom_gen=%llu geom_rev=%llu", static_cast<unsigned long long>(delta.revision), previewController_ != nullptr && previewController_->active() ? 1 : 0, previewController_ == nullptr ? 0ULL : static_cast<unsigned long long>(previewController_->state().contentRevision), previewProvider_ == nullptr ? 0ULL : static_cast<unsigned long long>(previewProvider_->generation()), previewController_ == nullptr ? 0ULL : static_cast<unsigned long long>(previewController_->geometry().surfaceGeneration.value()), previewController_ == nullptr ? 0ULL : static_cast<unsigned long long>(previewController_->geometry().revision)); return false; }
  if (renderPreview && !platformPresentationDeferred_ &&
      !previewController_->renderIfDirty(previewController_->presentationStyle())) { AXIOM_ANDROID_DIAG("preview render failed rev=%llu", static_cast<unsigned long long>(delta.revision)); return false; }
  brushPreviews_[pointerId] = std::move(delta.outline);
  brushPreviewDigest_ = hashOutline(brushPreviews_[pointerId]);
  return true;
}

bool CanvasEditingRuntime::setBoardColorMode(foundation::BoardColorMode mode) noexcept {
  using foundation::BoardColorMode;
  if (std::this_thread::get_id() != ownerThread_ || closed_ || publicationCallbackActive_ ||
      (mode != BoardColorMode::kLight && mode != BoardColorMode::kDark)) return false;
  std::lock_guard lock(previewStateMutex_);
  if (mode == boardColorMode_) return true;
  boardColorMode_ = mode;
  // Drop retained pixels and queued plans even on colored paper, where the
  // background and the document revision can both match the previous frame.
  skiaRenderer_.invalidatePresentationResources();
  // Keep the resource stamps of in-flight stroke handoffs intact.
  invalidateCanonicalPixels();
  if (creationActive() || selectionTransformActive() || regionSelectionActive() ||
      objectEraseFeedbackActive() || partialEraseFeedbackActive()) transientOverlayDirty_ = true;
  if (previewController_) {
    auto style = previewController_->presentationStyle();
    style.colorMode = mode;
    previewController_->setPresentationStyle(style);
    ++previewDisplayRevision_;
  }
  return true;
}

bool CanvasEditingRuntime::setInkPreviewHoldMs(std::uint32_t ms) noexcept {
  if (std::this_thread::get_id() != ownerThread_ || closed_ || publicationCallbackActive_ || ms > 1000)
    return false;
  std::lock_guard lock(previewStateMutex_);
  brushPreviewHoldOverride_ = std::chrono::milliseconds{ms};
  return true;
}

bool CanvasEditingRuntime::setInkPreviewColor(std::optional<runtime::RgbaColor> color) noexcept {
  if (std::this_thread::get_id() != ownerThread_ || closed_ || publicationCallbackActive_ ||
      (color && !validColor(*color))) return false;
  std::lock_guard lock(previewStateMutex_);
  if (color == inkPreviewColor_) return true;
  inkPreviewColor_ = color;
  if (!platformPresentedInk_ && !brushSessions_.empty() && previewController_ && previewController_->active()) {
    previewController_->setPresentationStyle(inkPreviewStyle(color, boardColorMode_));
    // The sample revision is unchanged. Invalidate captures that carry the old paint.
    ++previewDisplayRevision_;
  }
  return true;
}

bool CanvasEditingRuntime::presentBrushPreview() noexcept {
  G5_SCOPE(g5Scope,g5::Tag::preview,g5::Purpose::preview);

  std::lock_guard lock(previewStateMutex_);
  return previewController_ != nullptr &&
      previewController_->renderIfDirty(previewController_->presentationStyle());
}

bool CanvasEditingRuntime::brushPreviewAwaitingHandoff() const noexcept {
  if (!platformPresentationDeferred_ || !brushSessions_.empty()) return false;
  return !pendingCanonicalIdentities_.empty() ||
      (cpuPending_ && std::any_of(cpuPending_->slots.begin(), cpuPending_->slots.end(), [](const auto& intent) {
        return intent && intent->serial && intent->kind == CpuPendingEraseState::Kind::Brush;
      }));
}

void CanvasEditingRuntime::recordSubmittedViewport(const render::WorldToViewAffine& viewport) noexcept {
  const auto& previous = presentedBrushViewport_ ? presentedBrushViewport_ : submittedViewport_;
  if (previous != viewport && previewActive() && brushPreviewAwaitingHandoff()) {
    ++previewDisplayRevision_;
    previewDisplayDirty_ = true;
  }
  submittedViewport_ = viewport;
  presentedBrushViewport_.reset();
}

bool CanvasEditingRuntime::capturePreviewPresentation(
    PreviewPresentationCapture& capture) noexcept {
  std::lock_guard lock(previewStateMutex_);
  if (previewController_ == nullptr || !previewController_->active() ||
      (!previewController_->state().dirty&&!previewDisplayDirty_)) return false;
  capture.geometry = previewController_->geometry();
  // A live stroke may already have followed a zoom that the canvas has
  // not covered yet. Conversely, a gesture after pen-up may only be a
  // request. Keep the last visible position until a canvas submission.
  const auto& visible = presentedBrushViewport_ ? presentedBrushViewport_ : submittedViewport_;
  if (visible && brushPreviewAwaitingHandoff()) {
    const auto& view = *visible;
    if (view.a > 0 && view.a == view.d && view.b == 0 && view.c == 0)
      capture.geometry.viewport = {float(view.a), float(view.tx), float(view.ty)};
  }
  capture.displayRevision=previewDisplayRevision_;
  for(const auto& r:displayRecords_)if(r.serial&&r.sealed&&r.covered&&r.kind==DisplayKind::kBrush){
    std::erase_if(capture.geometry.contours,[&](const auto& c){return c.session==r.session;});
    if(capture.geometry.session==r.session){capture.geometry.outline.clear();capture.geometry.dabs.clear();}
  }
  capture.visible=!capture.geometry.contours.empty()||!capture.geometry.outline.empty()||!capture.geometry.dabs.empty();
  capture.style = previewController_->presentationStyle();
  capture.contentRevision = previewController_->state().contentRevision;
  capture.surfaceGeneration = previewController_->state().generation;
  return true;
}

bool CanvasEditingRuntime::renderPreviewPresentation(
    const PreviewPresentationCapture& capture,
    std::uint64_t* presentCount) noexcept {
  previewPresentationRetryable_ = false;
  std::lock_guard renderLock(previewRenderMutex_);
  std::lock_guard providerLock(previewProviderMutex_);
  render::SkiaSurfaceProvider* provider = nullptr;
  {
    std::lock_guard stateLock(previewStateMutex_);
    if (previewController_ == nullptr || !previewController_->active() ||
        previewProvider_ == nullptr ||
        previewProvider_->generation() != capture.surfaceGeneration||capture.displayRevision!=previewDisplayRevision_) return false;
    provider = previewProvider_;
  }
  const auto result = capture.visible?previewRenderer_.renderPreview(*provider,capture.geometry,capture.style):
      previewRenderer_.clearPreview(*provider,render::SurfaceGeneration{capture.surfaceGeneration});
  previewPresentationRetryable_ = result.code == render::BackendSubmissionCode::kRetry;
  if (result.code != render::BackendSubmissionCode::kAccepted) return false;
  // Windows deferred presentation submits the preview directly from the
  // platform render pump, bypassing PreviewSurfaceController::renderIfDirty.
  // Make the successfully submitted frame visible at this boundary; the
  // later UI-thread acknowledgement only records the presentation receipt
  // and must not be the sole visibility transition because CanonicalVisible
  // can race that message.
  AXIOM_IF_EVENT("preview_submit visible=%u revision=%llu display=%llu surface=%llu count=%llu",unsigned(capture.visible),(unsigned long long)capture.contentRevision,(unsigned long long)capture.displayRevision,(unsigned long long)capture.surfaceGeneration,(unsigned long long)provider->presentCount());
  provider->setOverlayVisible(capture.visible);
  if (presentCount != nullptr) *presentCount = provider->presentCount();
  return true;
}

bool CanvasEditingRuntime::retirePresentedBrush(std::uint64_t session) noexcept {
  // Called under the preview locks after an exact platform-qualified handoff.
  // Leave transparent ink on the immediate path to avoid doubling its opacity.
  const auto hold = brushPreviewHold();
  if (hold.count() <= 0 || !platformPresentationDeferred_ ||
      inkAlpha_ < 1.0F || inkOpacity_ < 1.0F || heldBrushCount_ == heldBrushPreviews_.size() ||
      (heldBrushCount_ && (heldBrushGeneration_ != semanticGeneration_.current() ||
                           heldBrushCamera_ != cameraGeneration()))) {
    return previewController_->retireSession(session, previewProvider_->generation());
  }
  heldBrushGeneration_ = semanticGeneration_.current();
  heldBrushCamera_ = cameraGeneration();
  heldBrushPreviews_[heldBrushCount_++] = {session, std::chrono::steady_clock::now() + hold};
  return true;
}

bool CanvasEditingRuntime::serviceBrushPreviewHolds(std::chrono::steady_clock::time_point now) noexcept {
  if (!heldBrushCount_) return false;
  std::lock_guard providerLock(previewProviderMutex_);
  std::lock_guard stateLock(previewStateMutex_);
  // A new setting applies at the next handoff. Already-held strokes own their deadlines.
  const bool keep = heldBrushGeneration_ == semanticGeneration_.current() &&
      heldBrushCamera_ == cameraGeneration() && toolMode_ == ToolMode::kBrush &&
      !panTool_ && !selectionMode_ && !textTool_ && !creationMode_;
  for (std::size_t i = 0; i < heldBrushCount_;) {
    const auto& held = heldBrushPreviews_[i];
    if (keep && now < held.until) {
      ++i;
      continue;
    }
    if (previewController_ && previewProvider_ &&
        previewController_->retireSession(held.session, previewProvider_->generation())) {
      ++previewDisplayRevision_;
      previewDisplayDirty_ = previewActive();
    }
    heldBrushPreviews_[i] = heldBrushPreviews_[--heldBrushCount_];
  }
  return heldBrushCount_ != 0;
}

bool CanvasEditingRuntime::acknowledgePreviewPresentation(
    const PreviewPresentationCapture& capture, std::uint64_t presentCount) noexcept {
  std::lock_guard providerLock(previewProviderMutex_);
  std::lock_guard stateLock(previewStateMutex_);
  if (previewController_ == nullptr || previewProvider_ == nullptr ||
      previewProvider_->generation() != capture.surfaceGeneration||capture.displayRevision!=previewDisplayRevision_) return false;
  const bool accepted = previewController_->markPresented(
      capture.contentRevision, capture.surfaceGeneration, presentCount);
  AXIOM_IF_EVENT("preview_ack accepted=%u visible=%u revision=%llu display=%llu",unsigned(accepted),unsigned(capture.visible),(unsigned long long)capture.contentRevision,(unsigned long long)capture.displayRevision);
  if (accepted) {
    previewDisplayDirty_ = false;
    previewProvider_->setOverlayVisible(capture.visible);
    if (capture.visible && (!brushSessions_.empty() || brushPreviewAwaitingHandoff())) {
      const auto& v = capture.geometry.viewport;
      presentedBrushViewport_ = render::WorldToViewAffine{v.scale, 0, 0, v.scale, v.translationX, v.translationY};
    } else {
      presentedBrushViewport_.reset();
    }
  }
  if (!accepted || pendingCanonicalIdentities_.empty()) {
    return accepted;
  }
  const auto* canonical = lastSubmittedCanonicalFrame_.has_value()
      ? &*lastSubmittedCanonicalFrame_ : lastPresentedCanonicalFrame_.has_value()
          ? &*lastPresentedCanonicalFrame_ : nullptr;
  const auto* canonicalState = lastSubmittedCanonicalFrameState_ != nullptr
      ? lastSubmittedCanonicalFrameState_.get()
      : lastPresentedCanonicalFrameState_.get();
  if (canonical == nullptr || canonicalState == nullptr) return accepted;
  const bool canonicalQualified = presentedSemanticGeneration_.value() ==
      canonical->sceneGeneration && presentedSurfaceGeneration_ == canonical->surfaceGeneration &&
      presentedMetricsGeneration_ == canonical->metricsGeneration;
  if (!canonicalQualified || !previewController_->active()||canonicalState->camera.generation.value()!=cameraGeneration()) return accepted;
  std::vector<std::uint64_t> retired;
  for (const auto& [pointer, handoffIdentity] : pendingCanonicalIdentities_) {
    const auto* display=findDisplay(pointer,DisplayKind::kBrush);
    if(displayOwner_&&(!display||!display->sealed||display->semantic.value()!=canonical->sceneGeneration||display->surface!=canonical->surfaceGeneration.value()||display->metrics!=canonical->metricsGeneration.value()||display->resource!=presentationResourceEpoch_))continue;

    if (canonicalVisibilitySink_ != nullptr) {
      const auto handoff = canonicalVisibilitySink_->canonicalVisible(
          handoffIdentity, *canonicalState);
      if (handoff == ink::HandoffResult::kRejected) return false;
      if (handoff != ink::HandoffResult::kAccepted) continue;
    }
    if (!retirePresentedBrush(handoffIdentity.session)) {
      return false;
    }
    AXIOM_IF_EVENT("display_retire serial=%llu session=%llu reason=%u",(unsigned long long)(display?display->serial:0),(unsigned long long)pointer,2U);
    retired.push_back(pointer);
    if(auto* own=findDisplay(pointer,DisplayKind::kBrush)) {
      [[maybe_unused]] const auto& work=submittedDisplayRoster_.work;
      G5_OBSERVE(g5::Kind::Complete,g5::Tag::display_record,true,own->serial,0,work.runtime,work.lifetime,work.attachment,work.work,submittedDisplayRoster_.frame.frameId.value(),g5::word(own->operation,0),g5::word(own->operation,1),own->commit.runtime_epoch.value(),own->commit.ordinal.value());
      *own={};
    }
  }
  for (const auto pointer : retired) pendingCanonicalIdentities_.erase(pointer);
  return accepted;
}

void CanvasEditingRuntime::setPreviewOverlayVisible(bool visible) noexcept {
  std::lock_guard providerLock(previewProviderMutex_);
  if (previewProvider_ != nullptr) previewProvider_->setOverlayVisible(visible);
}

void CanvasEditingRuntime::setPlatformPresentationDeferred(bool deferred) noexcept {
  platformPresentationDeferred_ = deferred;
  if (previewController_ != nullptr) previewController_->setPresentationDeferred(deferred);
}

bool CanvasEditingRuntime::finishBrushSession(std::uint64_t pointerId) noexcept {
  if (std::this_thread::get_id() != ownerThread_ || publicationCallbackActive_) return false;
  std::lock_guard lock(previewStateMutex_);
  const auto it = brushSessions_.find(pointerId);
  if (it == brushSessions_.end()) return false;
  if (!competingCanonicalAdmission()&&!pendingLocalEnabled()) return false;
  AXIOM_ANDROID_DIAG("finish begin pointer=%llu objects=%zu scene_gen=%llu", static_cast<unsigned long long>(pointerId), semanticObjects_.size(), static_cast<unsigned long long>(semanticGeneration_.current().value()));
  ink::BrushCommitIntent intent;
  if (it->second->seal(intent) != ink::BrushSessionError::kNone) return false;
  brushSealedOutlineDigest_ = intent.compactConfig ? hashCompactKnots(intent.knots)
                                                   : hashOutline(intent.outline);
  const auto& package = brushSessionPackages_.at(pointerId);
  if (!intent.compactConfig) {
    const auto seed = brushSessionSeeds_.at(pointerId);
    ink::BrushSession replay(pointerId, ink::resolveBrushState(package, seed));
    ink::BrushPreviewDelta replayPreview;
    ink::BrushCommitIntent replayIntent;
    if (!replay.begin() || replay.append(intent.confirmed, {}, replayPreview) != ink::BrushSessionError::kNone ||
        replay.seal(replayIntent) != ink::BrushSessionError::kNone) return false;
    brushReplayDigest_ = hashOutline(replayIntent.outline);
    if (brushReplayDigest_ != brushSealedOutlineDigest_) return false;
    const bool usesDabs = (package.profileId == "chalk-grain-v1" &&
                           package.revision >= 2U && package.revision <= 4U) ||
                          package.profileId == "membrane-v1";
    if (usesDabs && replayIntent.dabDigest != intent.dabDigest) return false;
  }
  if (!BrushCommitAdapter::valid(intent, package)) return false;
  const auto operationId = localOperationOrdinal();
  if (operationId == 0U) return false;
  const auto objectId = allocateObjectIdentity(foundation::ObjectId::fromUint64(operationId));
  if (objectId.isZero()) return false;
  auto operation = BrushCommitAdapter::build(
      intent, package, operationId, documentId_, localOperationIdentity(operationId), objectId);
  std::vector<std::uint8_t> verifiedBytes;
  if (intent.compactConfig) {
    // Compact replay starts from persisted effective pressure, never from raw
    // device samples or the live simulator. Verify the actual codec boundary.
    auto encoded = semantic::SemanticCodec::encodeProtobufOperation(operation);
    if (!encoded.ok()) return false;
    const auto decoded = semantic::SemanticCodec::decodeProtobufOperation(encoded.bytes);
    if (!decoded.ok()) return false;
    const auto* stroke = std::get_if<semantic::AddStrokeOp>(&decoded.operation.payload);
    const auto* content = stroke ? std::get_if<semantic::CompactStrokeContent>(&stroke->object.content) : nullptr;
    if (!content || content->stroke.config != *intent.compactConfig ||
        content->stroke.seed != intent.seed || content->stroke.knots != intent.knots) return false;
    brushReplayDigest_ = hashCompactKnots(content->stroke.knots);
    if (brushReplayDigest_ != brushSealedOutlineDigest_) return false;
    verifiedBytes = std::move(encoded.bytes);
  }
  brushDigest_ = hashValue(hashValue(hashValue(kFnvOffset, brushSealedOutlineDigest_),
                                     brushReplayDigest_), intent.revision);
  semantic::Operation inverse;
  inverse.id = allocateOperationId();
  if (inverse.id.isZero()) return false;
  inverse.document_id = documentId_;
  inverse.schema_version = 1U;
  inverse.payload_version = 1U;
  inverse.payload = semantic::DeleteObjectsOp{{objectId}};
  if(pendingLocalEnabled()){
    for(auto& pending:cpuPending_->slots)if(pending&&!pending->serial&&pending->kind==CpuPendingEraseState::Kind::Brush&&pending->key==displayInputKey_){
      auto quota=skiaRenderer_.reserveCpuPendingMetadata(intent.knots.capacity()*sizeof(foundation::InkKnot)+intent.outline.capacity()*sizeof(ink::reference::StrokeOutlinePoint)+65536);if(!quota)return false;
      pending->prefixMetadata = std::move(*quota);
      pending->creates.push_back(std::get<semantic::AddStrokeOp>(operation.payload).object);
      pending->brush = std::move(operation);
      pending->brushInverse = std::move(inverse);
      if (localOperationSink_ && verifiedBytes.size() <= pending->brushWire.size()) {
        std::copy(verifiedBytes.begin(), verifiedBytes.end(), pending->brushWire.begin());
        pending->brushWireSize = verifiedBytes.size();
      }
      pending->session = pointerId;
      pending->platformPresentedInk = platformPresentedInk_;
      pending->serial = ++cpuPending_->nextSerial;
      pending->phase = CpuPendingEraseState::Phase::Ready;
      ++cpuPending_->admitted;
      ++cpuPending_->revision;
      cpuPending_->lastAdmitted = pending->serial;
      brushSessions_.erase(it);brushSessionPackages_.erase(pointerId);brushSessionSeeds_.erase(pointerId);brushPreviews_.erase(pointerId);transientOverlayDirty_=true;canonicalPresentationDirty_=true;return true;
    }
    return false;
  }
  auto historyEntry=history_.prepareRecord(operation,{std::move(inverse)},{},{});
  if(!historyEntry){(void)cancelBrushSession(pointerId);return false;}
  // Reserve map node and buckets before apply; insertion after commit cannot
  // allocate. No placeholder pending handoff is exposed during preparation.
  decltype(pendingCanonicalIdentities_)::node_type handoffNode;
  if (!platformPresentedInk_) {
    decltype(pendingCanonicalIdentities_) stagedHandoff;
    stagedHandoff.emplace(pointerId, ink::CanonicalHandoffIdentity{});
    handoffNode = stagedHandoff.extract(pointerId);
    pendingCanonicalIdentities_.reserve(pendingCanonicalIdentities_.size() + 1);
  }
  G5_SCOPE(g5Publication,g5::Tag::publication_prepare,g5::Purpose::none);
  PublicationReservation publication(localOperationSink_, operation, verifiedBytes);
  G5_SCOPE_END(g5Publication);
  if (!publication) {
      (void)cancelBrushSession(pointerId);
      return false;
  }
  const auto applied = operationEngine_.apply(
      operation, semantic::ApplySource::kLocalInteraction, semanticObjects_,
      appliedOperations_, semanticGeneration_, canonicalCommitClock_);
  if (applied.disposition != semantic::ApplyDisposition::kApplied) {
    return false;
  }
  observeApplied(operation, applied);
  history_.commitPrepared(std::move(*historyEntry));
  if(auto* r=findDisplay(pointerId,DisplayKind::kBrush))sealDisplay(*r,*applied.commit_record,objectId);
  ++submittedOperationCount_;
  if (applied.commit_record.has_value() && sceneCoordinator_ != nullptr &&
      sceneCompiler_ != nullptr) {
    semantic::SemanticReadView view(semanticObjects_, semanticGeneration_.current());
    canvas::SceneCommitInput sceneInput(
        applied.commit_record->before_generation,
        applied.commit_record->after_generation,
        view, &applied.commit_record->change_set);
    const auto synchronized = sceneCoordinator_->apply(*sceneCompiler_, sceneInput);
    AXIOM_ANDROID_DIAG("scene apply pointer=%llu ok=%d objects=%zu scene_gen=%llu", static_cast<unsigned long long>(pointerId), synchronized ? 1 : 0, semanticObjects_.size(), static_cast<unsigned long long>(semanticGeneration_.current().value()));
  }
  // Resume an interrupted camera's feedback without restarting its quiet
  // interval. Time spent writing counts towards settling. A new camera move
  // will reset the timer, and exact preparation remains cooperative.
  if (platformPresentationDeferred_ && !platformPresentedInk_ && navigationRequested_ && navigationExactPreparation_) {
    navigationActive_ = true;
    navigationSubmittedGeneration_ = 0;
  } else {
    navigationRequested_=false;navigationActive_=false;
  }
  canonicalPresentationDirty_ = true;
  if (!platformPresentedInk_ && applied.commit_record.has_value()) {
    const ink::CanonicalHandoffIdentity identity{
        1U, pointerId, 1U, applied.commit_record->operation_id,
        applied.commit_record->commit_stamp,
        render::SurfaceGeneration{previewProvider_ == nullptr
                                      ? surface_.generation
                                      : previewProvider_->generation()}};
    if (canonicalVisibilitySink_ != nullptr &&
        canonicalVisibilitySink_->canonicalCommitted(identity, *applied.commit_record) ==
            ink::HandoffResult::kRejected) {
      // ARC is derived; the already applied Operation remains accepted.
    }
    lastCanonicalIdentity_ = identity;
    handoffNode.mapped()=identity;pendingCanonicalIdentities_.insert(std::move(handoffNode));
  }
  // The semantic commit is now authoritative; submit its scene immediately
  // so platform hosts do not need a second input event to complete the
  // canonical-visible handoff.
  // The Android presenter performs the first canonical frame when pixels are
  // requested; the semantic commit itself only records the handoff. This
  // keeps the PresentationTracker frame identity single-owner.
  brushSessions_.erase(it);
  brushSessionPackages_.erase(pointerId);
  brushSessionSeeds_.erase(pointerId);
  brushPreviews_.erase(pointerId);
  // Canonical visibility is emitted after the next successful canonical
  // present. Keep preview state alive until that receipt arrives.
  return true;
}

bool CanvasEditingRuntime::cancelBrushSession(std::uint64_t pointerId) noexcept {
  std::lock_guard lock(previewStateMutex_);
  const auto it = brushSessions_.find(pointerId);
  if (it == brushSessions_.end()) return false;
  it->second->cancel();
  cancelPendingLocal(displayInputKey_);
  cancelDisplay(pointerId,DisplayKind::kBrush);
  brushSessions_.erase(it);
  brushSessionPackages_.erase(pointerId);
  brushSessionSeeds_.erase(pointerId);
  brushPreviews_.erase(pointerId);
  if (platformPresentedInk_) return true;
  bool cleaned = true;
  if (arcPreviewSink_ != nullptr)
    cleaned = arcPreviewSink_->cancel(ink::PreviewIdentity{1U, pointerId, 1U}) !=
        ink::PreviewSubmitResult::kRejected && cleaned;
  if (previewController_ != nullptr && previewProvider_ != nullptr) {
    cleaned = previewController_->cancelSession(pointerId) && cleaned;
    cleaned = previewController_->retireSession(pointerId, previewProvider_->generation()) && cleaned;
    if (!platformPresentationDeferred_)
      cleaned = previewController_->renderIfDirty(previewController_->presentationStyle()) && cleaned;
  }
  return cleaned;
}

std::vector<render::BrushRenderPoint> CanvasEditingRuntime::brushRenderPoints() const {
  auto result = committedBrushPoints_;
  for (const auto& [pointer, outline] : brushPreviews_) {
    (void)pointer;
    for (const auto& point : outline) {
      result.push_back({static_cast<float>(point.x), static_cast<float>(point.y),
                        1.0F, 0.0F, 0.7F, 1U});
    }
  }
  return result;
}

interaction::ContactDisposition CanvasEditingRuntime::pointerDisposition(
    const input::PointerKey& key) const noexcept {
  return coordinator_->disposition(key);
}

bool CanvasEditingRuntime::invalidateViewportChange(std::uint64_t previousGeneration) noexcept {
  const auto viewport = viewportController_->state();
  if (previewController_ != nullptr && previewController_->active() &&
      !previewController_->updateViewport(viewport.scale, viewport.translationX,
                                          viewport.translationY)) return false;
  if (previousGeneration == cameraGeneration()) return true;
  ++previewDisplayRevision_;
  previewDisplayDirty_ = previewActive();
  if (submittedDisplayRoster_.bound && submittedDisplayRoster_.camera != cameraGeneration()) {
    G5_OBSERVE(g5::Kind::Terminal,g5::Tag::display_roster,true,submittedDisplayRoster_.frame.frameId.value(),3,cameraGeneration());
    submittedDisplayRoster_.bound = false;
  }
  navigationRequested_ = true;
  // Quiet time belongs to the camera change, including opportunities spent
  // drawing pending editing feedback. First postcommit eligibility must not
  // start another complete quiet interval for this unchanged camera.
  navigationCameraGeneration_ = cameraGeneration();
  navigationChangedAt_ = std::chrono::steady_clock::now();
  navigationActive_ = true;
  if (partialEraseFeedbackActive()) transientOverlayDirty_ = true;
  G5_OBSERVE(g5::Kind::Stage,g5::Tag::navigation_basis,true,cameraGeneration(),semanticGeneration_.current().value(),sceneRevision(),surface_.generation,surface_.metricsGeneration,g5::bits(viewport.scale),g5::bits(viewport.translationX),g5::bits(viewport.translationY));
  return true;
}

bool CanvasEditingRuntime::applyViewportNavigation(
    const interaction::ViewportNavigationSample& sample) noexcept {
  std::lock_guard lock(previewStateMutex_);
  const auto previousCameraGeneration=cameraGeneration();
  if (viewportController_ == nullptr ||
      !viewportController_->applyNavigation(sample)) {
    return false;
  }

  if (previousCameraGeneration == cameraGeneration()) return true;
  if (!invalidateViewportChange(previousCameraGeneration)) return false;
  if (surface_.available && activeSurfaceProvider() != nullptr) {
    if (platformPresentationDeferred_) {
      canonicalPresentationDirty_ = true;
      return true;
    }
    return G5_CALL(g5::Tag::canonical,g5::Purpose::canonical,presentCanonicalFrame(nextCanonicalFrameId(), 0.0, false));
  }
  return true;
}

bool CanvasEditingRuntime::setViewportZoomAt(float zoom, float anchorX,
                                          float anchorY) noexcept {
  std::lock_guard lock(previewStateMutex_);
  const auto previousCameraGeneration=cameraGeneration();
  if (!viewportController_ || !viewportController_->zoomAt(zoom, anchorX, anchorY)) return false;
  if (previousCameraGeneration == cameraGeneration()) return true;
  if (!invalidateViewportChange(previousCameraGeneration)) return false;
  if (surface_.available && activeSurfaceProvider() != nullptr) {
    if (platformPresentationDeferred_) {
      canonicalPresentationDirty_ = true;
      return true;
    }
    return G5_CALL(g5::Tag::canonical,g5::Purpose::canonical,presentCanonicalFrame(nextCanonicalFrameId(), 0.0, false));
  }
  return true;
}

bool CanvasEditingRuntime::fitViewportToContent(
    const std::optional<foundation::WorldRect>& requestedTarget) noexcept {
  std::lock_guard lock(previewStateMutex_);
  const auto previousCameraGeneration = cameraGeneration();
  if (viewportController_ == nullptr || surface_.width == 0U || surface_.height == 0U) {
    return false;
  }
  std::optional<foundation::WorldRect> target = requestedTarget;
  if (!target.has_value() && sceneCoordinator_ != nullptr) {
    if (!historySceneReady()) return false;
    // Fit the same complete derived scene used for drawing. The compatibility
    // Scene's staged publication bounds can describe only the latest update
    // (or unresolved Connector geometry), rather than the document extent.
    target = documentViewBounds(sceneCoordinator_->runtimeScene());
  }
  if (!target.has_value()) return false;
  const auto fit = interaction::computeViewportFit(
      target, surface_.logicalWidth, surface_.logicalHeight,
      0.0F, 1.0F);
  if (!fit.accepted) return false;
  const float translationX = surface_.logicalWidth * 0.5F - fit.zoom * fit.centerX;
  const float translationY = surface_.logicalHeight * 0.5F - fit.zoom * fit.centerY;
  if (!viewportController_->setCamera(fit.zoom, translationX, translationY)) return false;
  if (!invalidateViewportChange(previousCameraGeneration)) return false;
  if (surface_.available && activeSurfaceProvider() != nullptr) {
    if (platformPresentationDeferred_) {
      canonicalPresentationDirty_ = true;
      return true;
    }
    return G5_CALL(g5::Tag::canonical,g5::Purpose::canonical,presentCanonicalFrame(nextCanonicalFrameId(), 0.0, false));
  }
  return true;
}

bool CanvasEditingRuntime::fitViewportToSelection() noexcept {
  if (!historySceneReady() || selection_.primary().isZero() || sceneCoordinator_ == nullptr) return false;
  std::optional<foundation::WorldRect> bounds;
  for (auto id:selection_.selected()) {
    const auto* record=sceneCoordinator_->runtimeScene().find(id);
    if (!record||!record->worldBounds.isFiniteAndOrdered()) return false;
    bounds=bounds?foundation::unionRects(*bounds,record->worldBounds):record->worldBounds;
  }
  return bounds&&fitViewportToContent(*bounds);
}

bool CanvasEditingRuntime::fitViewportToObject(foundation::ObjectId objectId) noexcept {
  if (!historySceneReady() || objectId.isZero() || sceneCoordinator_ == nullptr) return false;
  const auto* record = sceneCoordinator_->runtimeScene().find(objectId);
  if (record == nullptr) return false;
  return fitViewportToContent(record->worldBounds);
}

bool CanvasEditingRuntime::commitStroke(std::uint64_t strokeId,
                                     std::uint64_t operationId) noexcept {
  if (std::this_thread::get_id() != ownerThread_ || publicationCallbackActive_) return false;
  const auto committedPoints = preview_->snapshot().confirmed;
  const auto finished = ink_->finish();
  if (!finished.has_value()) return false;
  const auto operation = legacyStrokeOperation(*finished, operationId);
  if (!interaction_->commit(strokeId, interaction::OperationRequest{operationId, operation})) return false;
  if (!committedPoints.empty()) committedStrokes_.push_back(committedPoints);
  preview_->cancel();
  return true;
}

semantic::Operation CanvasEditingRuntime::legacyStrokeOperation(
    const ink::StrokeRecord& stroke, std::uint64_t operationId) const {
  semantic::ObjectRecord object{};
  object.id = foundation::ObjectId::fromUint64(stroke.id);
  object.kind = semantic::ObjectKind::kVectorStroke;
  object.kind_version = 1;
  // Legacy/native stroke commits share the same top drawing lane as the
  // BrushCommitAdapter.  Keeping this path in the old low lane makes a line
  // render underneath a subsequently created shape even though the current
  // brush path is ordered correctly.
  object.placement.order_key = semantic::OrderKey{{0xFFU,
      static_cast<std::uint8_t>(1U + (stroke.id % 254U))}};
  semantic::StrokeRecord content{};
  content.brush.brush_family_id = 1;
  content.brush.brush_version = 1;
  content.brush.nominal_size = 1;
  content.brush.opacity = 1;
  content.brush.color = {0, 0, 0, 1};
  semantic::VectorStrokeData data;
  for (const auto& point : stroke.points) data.samples.push_back({{point.x, point.y}, 1, {0, 0}});
  content.data = std::move(data);
  object.content = semantic::VectorStrokeContent{std::move(content)};
  return {semantic::OperationId{foundation::ObjectId::fromUint64(operationId)}, documentId_,
          1, 1, semantic::InsertObjectsOp{{std::move(object)}}};
}

interaction::SubmitResult CanvasEditingRuntime::submit(
    const interaction::OperationRequest& request) {
  if (!competingCanonicalAdmission())
    return interaction::SubmitResult::rejected();
  if (request.operationId == 0U) return interaction::SubmitResult::rejected();
  // Identity alone carries no semantic intent. Legacy Ink supplies its
  // actual confirmed VectorStroke; ordinary BrushSession uses its adapter.
  if (!request.operation.has_value()) return interaction::SubmitResult::rejected();
  const auto& operation = *request.operation;
  if (operation.document_id != documentId_ ||
      operation.id != semantic::OperationId(canvas::foundation::ObjectId::fromUint64(request.operationId)))
    return interaction::SubmitResult::rejected();
  G5_SCOPE(g5Publication,g5::Tag::publication_prepare,g5::Purpose::none);
  PublicationReservation publication(localOperationSink_, operation);
  G5_SCOPE_END(g5Publication);
  if (!publication)
      return interaction::SubmitResult::rejected();
  const auto applied = operationEngine_.apply(
      operation, semantic::ApplySource::kLocalInteraction, semanticObjects_,
      appliedOperations_, semanticGeneration_, canonicalCommitClock_);
  if (applied.disposition != semantic::ApplyDisposition::kApplied &&
      applied.disposition != semantic::ApplyDisposition::kAlreadyApplied) {
    return interaction::SubmitResult::rejected();
  }
  // A duplicate operation is idempotently accepted by the semantic engine,
  // but it is not a new local document revision and must not advance the
  // host's product revision counter.
  if (applied.disposition == semantic::ApplyDisposition::kApplied) {
    if (applied.commit_record.has_value() && sceneCoordinator_ != nullptr && sceneCompiler_ != nullptr) {
      const semantic::SemanticReadView view(semanticObjects_, semanticGeneration_.current());
      const canvas::SceneCommitInput input(applied.commit_record->before_generation,
          applied.commit_record->after_generation, view, &applied.commit_record->change_set);
      (void)sceneCoordinator_->apply(*sceneCompiler_, input);
    }
    ++submittedOperationCount_;
    observeApplied(operation, applied);
  }
    canonicalPresentationDirty_ = true;
  return interaction::SubmitResult::acceptedResult();
}

interaction::SubmitResult CanvasEditingRuntime::submitConditional(
    std::span<const semantic::Operation> operations, semantic::ApplySource source,
    std::span<const interaction::HistoryExpectation> expectations) {
  for(const auto& operation:operations)if(const auto* text=std::get_if<semantic::EditRichTextOp>(&operation.payload))
    if(!textWritable(text->object_id))return interaction::SubmitResult::rejected();
  if(!interaction::historyExpectationsMatch(semanticObjects_,expectations))
    return interaction::SubmitResult::rejected();
  // Resolve the actual deletion closure in this same owner phase. A remote
  // child or dependent connector that was not part of the captured postimage
  // makes compensation conflict, before any canonical apply or publication.
  for(const auto& operation:operations)if(operation.kind()==semantic::OperationKind::kDeleteObjects && !expectations.empty()) {
    const auto plan=operationEngine_.prepare(operation,{semanticObjects_,appliedOperations_,resourceManifestPort_});
    if(!plan.plan || plan.disposition!=semantic::PrepareDisposition::kPrepared)
      return interaction::SubmitResult::rejected();
    for(const auto id:plan.plan->deletes)
      if(std::none_of(expectations.begin(),expectations.end(),[id](const auto& item){
           return item.objectId==id && item.record.has_value();})) return interaction::SubmitResult::rejected();
  }
  return submit(operations,source);
}

const semantic::AppliedOperationView* CanvasEditingRuntime::acceptedOperations() const noexcept {
  if (closed_ || std::this_thread::get_id() != ownerThread_) return nullptr;
  return &appliedOperations_;
}

struct CanvasEditingRuntime::DesignIdReservationState final {
  const CanvasEditingRuntime* owner = nullptr;
  const interaction::HistorySubmitPort::DesignOperationIdReservation* token = nullptr;
  semantic::DocumentId document{};
  semantic::SemanticGeneration generation{};
  semantic::OperationId operation{};
  const semantic::ResourceManifest* manifest = nullptr;
  std::uint64_t initialOrdinal = 0, nextOrdinal = 0, ledgerOrdinal = 0, epoch = 0, permission = 0;
  std::uint64_t resourceEpoch = 0, manifestRevision = 0, surfaceGeneration = 0, historyRevision = 0, sceneRevision = 0;
  std::size_t historyCursor = 0, historySize = 0;
  std::atomic<bool> active{true};
};

class CanvasEditingRuntime::DesignIdReservation final : public interaction::HistorySubmitPort::DesignOperationIdReservation {
 public:
  explicit DesignIdReservation(const std::shared_ptr<DesignIdReservationState>& state) noexcept
      : state_(state), id_(state->operation) {}
  ~DesignIdReservation() noexcept override {
    if (const auto state = state_.lock(); state && state->token == this) state->active.store(false, std::memory_order_release);
  }
  semantic::OperationId id() const noexcept override { return id_; }
 private:
  std::weak_ptr<DesignIdReservationState> state_;
  semantic::OperationId id_{};
};

bool CanvasEditingRuntime::designIdReserved() const noexcept {
  return designIdReservation_ && designIdReservation_->active.load(std::memory_order_acquire);
}

bool CanvasEditingRuntime::validDesignIdReservation(
    const interaction::HistorySubmitPort::DesignOperationIdReservation& token) const noexcept {
  const auto& state = designIdReservation_;
  return std::this_thread::get_id() == ownerThread_ && state && state->active.load(std::memory_order_acquire) && state->owner == this &&
      state->token == &token && token.id() == state->operation && !closed_ && surface_.available &&
      state->document == documentId_ && state->generation == semanticGeneration_.current() &&
      state->permission == multiSelectionPermissionRevision_ && state->initialOrdinal == nextHistoryOperationOrdinal_ && state->ledgerOrdinal == canonicalCommitClock_.lastCommittedOrdinal().value() &&
      state->epoch == canonicalCommitClock_.runtimeEpoch().value() && state->manifest == resourceManifestPort_ &&
      resourceManifestPort_ && state->manifestRevision == resourceManifestPort_->manifest_revision &&
      state->resourceEpoch == presentationResourceEpoch_ && state->surfaceGeneration == surface_.generation &&
      state->historyRevision == history_.historyRevision_ && state->historyCursor == history_.cursor_ &&
      state->historySize == history_.entries_.size() && runtimeSceneHost_ && state->sceneRevision == runtimeSceneHost_->revision().value() &&
      !resourceSceneInvalid_ && !semantic::internal::AcceptedOperationAccess::find(appliedOperations_, state->operation);
}

std::unique_ptr<interaction::HistorySubmitPort::DesignOperationIdReservation>
CanvasEditingRuntime::reserveDesignCompensationId() noexcept try {
  if (!canonicalWriteAdmission() || !operationNamespaceBound_ || designIdReserved() || emptyFrameRequestActive_ ||
      frameRecoveryActive_ || frameCompensationActive_ || explicitIntentActive_ || historyPublicationPending_ ||
      cpuPendingBusy() || !resourceManifestPort_ || !runtimeSceneHost_ || !historySceneReady()) return {};
  const auto view = captureSemanticReadView();
  if (!view || !ownsSemanticReadView(*view)) return {};
  auto ordinal = nextHistoryOperationOrdinal_;
  semantic::OperationId id{};
  for (unsigned attempt = 0; attempt < 4096 && ordinal && ordinal != std::numeric_limits<std::uint64_t>::max(); ++attempt) {
    const auto candidate = localOperationIdentity(ordinal++);
    if (!candidate.isZero() && !semantic::internal::AcceptedOperationAccess::find(appliedOperations_, candidate)) {
      id = candidate; break;
    }
  }
  if (id.isZero() || !ownsSemanticReadView(*view)) return {};
  auto state = std::make_shared<DesignIdReservationState>();
  state->owner = this; state->document = documentId_; state->generation = semanticGeneration_.current(); state->operation = id;
  state->permission = multiSelectionPermissionRevision_;
  state->manifest = resourceManifestPort_; state->initialOrdinal = nextHistoryOperationOrdinal_; state->nextOrdinal = ordinal;
  state->ledgerOrdinal = canonicalCommitClock_.lastCommittedOrdinal().value(); state->epoch = canonicalCommitClock_.runtimeEpoch().value();
  state->resourceEpoch = presentationResourceEpoch_; state->manifestRevision = resourceManifestPort_->manifest_revision;
  state->surfaceGeneration = surface_.generation; state->historyRevision = history_.historyRevision_;
  state->historyCursor = history_.cursor_; state->historySize = history_.entries_.size(); state->sceneRevision = runtimeSceneHost_->revision().value();
  auto token = std::make_unique<DesignIdReservation>(state);
  state->token = token.get();
  designIdReservation_ = std::move(state);
  return token;
} catch (...) { return {}; }

std::optional<semantic::Operation> CanvasEditingRuntime::constructReservedDesignHistoryInverse(
    const semantic::Operation& original, const interaction::HistorySubmitPort::DesignOperationIdReservation& token) {
  if (!validDesignIdReservation(token) || frameCompensationActive_) return std::nullopt;
  struct Lane final { bool& active; explicit Lane(bool& value) noexcept : active(value) { active = true; }
    ~Lane() { active = false; } } lane(frameCompensationActive_);
  std::optional<semantic::Operation> candidate;
  const auto* edit = std::get_if<semantic::EditDesignStateOpV1>(&original.payload);
  if (edit && edit->inverse_of_operation_id) {
    if (!acceptedAdoptionEvidence_ || !acceptedAdoptionEvidence_->before.empty() || history_.entries_.size() != 1 ||
        history_.cursor_ != 0 || !history_.entries_.front().acceptedUndoId ||
        *history_.entries_.front().acceptedUndoId != original.id ||
        *edit->inverse_of_operation_id != acceptedAdoptionEvidence_->operation ||
        original.document_id != documentId_) return std::nullopt;
    bool retired = true;
    if (!withFirstFrameRecovery(+[](void* value, const semantic::ObjectRecord* object,
        const semantic::DesignStateV1&, const semantic::ResourceManifest&, semantic::DocumentId,
        semantic::SemanticGeneration, std::uint64_t, std::uint64_t) noexcept {
          return *static_cast<bool*>(value) && object == nullptr;
        }, &retired)) return std::nullopt;
    const auto* published = semantic::internal::AcceptedOperationAccess::find(appliedOperations_, original.id);
    if (!published || published->document_id != original.document_id || published->schema_version != original.schema_version ||
        published->payload_version != original.payload_version || published->payload != original.payload) return std::nullopt;
    const auto legacy = std::span<const semantic::ObjectRecord>{acceptedAdoptionEvidence_->before};
    candidate = semantic::internal::constructAcceptedIdentityInverse(original, semanticObjects_, token.id(), appliedOperations_, legacy);
    if (candidate && semantic::internal::preflightIdentityTransition(*candidate, appliedOperations_, legacy).issue !=
        semantic::internal::IdentityPreflightIssue::kNeedsFinalValidation) return std::nullopt;
  } else candidate = constructDesignHistoryInverse(original, token.id());
  if (!validDesignIdReservation(token)) return std::nullopt;
  return candidate;
}

interaction::HistorySubmitPort::DesignSubmitDisposition CanvasEditingRuntime::submitReservedDesignCompensation(
    const semantic::Operation& operation, std::span<const interaction::HistoryExpectation> expectations,
    interaction::HistorySubmitPort::DesignOperationIdReservation& token,
    interaction::HistorySubmitPort::DesignCommit commit, void* context) noexcept {
  using Disposition = interaction::HistorySubmitPort::DesignSubmitDisposition;
  if (!validDesignIdReservation(token) || reservedCompensationSubmit_ || operation.id != token.id()) return Disposition::kRejected;
  struct Lane final { bool& active; explicit Lane(bool& value) noexcept : active(value) { active = true; }
    ~Lane() { active = false; } } lane(reservedCompensationSubmit_);
  // The owner consumes this exact token inside publishFrameIntent, after
  // the Engine commit and before the History cursor advances.
  return submitDesignCompensation(operation, expectations, commit, context);
}

std::optional<semantic::Operation> CanvasEditingRuntime::constructDesignHistoryInverse(
    const semantic::Operation& original, semantic::OperationId inverseId) {
  // This is a candidate builder, not an admission or a publication. Until the
  // shared pre-allocation byte budget and full history/scene gates are wired,
  // only inspect a bounded, two-present-state, single childless Frame shape.
  // The current identity helper follows accepted inverse links by copying
  // ledger entries; without a bound on those entries, redo remains closed.
  if (!competingCanonicalAdmission() || explicitIntentActive_ || historyPublicationPending_ ||
      !readOnlyObjects_.empty() || original.document_id != documentId_ || inverseId.isZero() ||
      ((!designIdReserved() || !frameCompensationActive_ || designIdReservation_->operation != inverseId) &&
       (nextHistoryOperationOrdinal_ == (std::uint64_t{1} << 63U) ||
        inverseId != localOperationIdentity(nextHistoryOperationOrdinal_ - 1U)))) return std::nullopt;
  const auto view = captureSemanticReadView();
  if (!view || !ownsSemanticReadView(*view)) return std::nullopt;
  const auto* edit = std::get_if<semantic::EditDesignStateOpV1>(&original.payload);
  if (!edit || !edit->after || edit->inverse_of_operation_id ||
      !edit->text_transitions.empty() || edit->objects.size() != 1) return std::nullopt;
  const auto tinyState = [](const semantic::DesignStateV1& state) {
    if (state.version != 1 || !state.definitions.empty() || !state.variables.empty() ||
        !state.modes.empty() || state.active_mode_id || !state.bindings.empty() ||
        !state.local_overrides.empty() || !state.ranges.empty() || !state.scoped_identities.empty() ||
        state.document_identities.size() > 1) return false;
    for (const auto& identity : state.document_identities)
      if (identity.origin.initial_path || identity.origin.copy_source || identity.current_path) return false;
    return true;
  };
  const auto tinyFrame = [](const std::optional<semantic::ObjectRecord>& image) {
    if (!image) return true;
    const auto* frame = std::get_if<semantic::FrameContentV1>(&image->content);
    return image->kind == semantic::ObjectKind::kFrame && frame && frame->children.empty() &&
        image->properties.entries.empty() && image->erase_masks.empty() &&
        image->placement.order_key.bytes().size() <= 64U;
  };
  const bool component = resourceManifestPort_ && semantic::internal::firstComponent(original, *resourceManifestPort_);
  if (!component && (!tinyFrame(edit->objects.front().before) || !tinyFrame(edit->objects.front().after))) return std::nullopt;
  if (edit->before && (!tinyState(*edit->before) || !tinyState(*edit->after))) return std::nullopt;
  if (!edit->before) {
    const auto& state = *edit->after;
    if (!acceptedAdoptionEvidence_ || acceptedAdoptionEvidence_->operation != original.id ||
        acceptedAdoptionEvidence_->document != documentId_ || !acceptedAdoptionEvidence_->inverseWireBytes ||
        acceptedAdoptionEvidence_->generation.value() == std::numeric_limits<std::uint64_t>::max() ||
        semanticGeneration_.current().value() != acceptedAdoptionEvidence_->generation.value() + 1U ||
        acceptedAdoptionEvidence_->ordinal == std::numeric_limits<std::uint64_t>::max() ||
        canonicalCommitClock_.lastCommittedOrdinal().value() != acceptedAdoptionEvidence_->ordinal + 1U ||
        acceptedAdoptionEvidence_->resourceEpoch != presentationResourceEpoch_ ||
        acceptedAdoptionEvidence_->manifest != resourceManifestPort_ || !resourceManifestPort_ ||
        acceptedAdoptionEvidence_->manifestRevision != resourceManifestPort_->manifest_revision ||
        (!component && !state.definitions.empty()) || !state.variables.empty() || !state.modes.empty() || state.active_mode_id ||
        !state.bindings.empty() || !state.local_overrides.empty() || !state.ranges.empty() ||
        state.document_identities.size() > 8192 || state.scoped_identities.size() > 8192 ||
        edit->objects.front().before || !edit->objects.front().after ||
        semanticObjects_.size() != acceptedAdoptionEvidence_->before.size() + 1U) return std::nullopt;
    for (const auto* records : {&state.document_identities, &state.scoped_identities})
      for (const auto& identity : *records)
        if (!component && (identity.origin.initial_path || identity.origin.copy_source || identity.current_path)) return std::nullopt;
    for (const auto& old : acceptedAdoptionEvidence_->before) {
      const auto* actual = semanticObjects_.find(old.id);
      if (!actual || *actual != old || !textWritable(old.id)) return std::nullopt;
    }
  }
  // Check the real published entry without copying it. Otherwise an untrusted
  // small claim could cause the helper's find() to copy a large ledger entry
  // before it discovers that the claim differs.
  const auto* published = semantic::internal::AcceptedOperationAccess::find(appliedOperations_, original.id);
  if (!published || published->id != original.id || published->document_id != original.document_id ||
      published->schema_version != original.schema_version || published->payload_version != original.payload_version ||
      published->payload != original.payload ||
      semantic::internal::AcceptedOperationAccess::find(appliedOperations_, inverseId)) return std::nullopt;
  const auto& transition = edit->objects.front();
  if (semanticObjects_.find(transition.object_id) && !textWritable(transition.object_id)) return std::nullopt;
  for (const auto* image : {&transition.before, &transition.after})
    if (*image && (*image)->placement.parent_id && !textWritable(*(*image)->placement.parent_id)) return std::nullopt;
  auto candidate = edit->before
      ? semantic::internal::constructAcceptedIdentityInverse(original, semanticObjects_, inverseId, appliedOperations_)
      : semantic::internal::constructAcceptedIdentityInverse(original, semanticObjects_, inverseId, appliedOperations_,
          std::span<const semantic::ObjectRecord>{acceptedAdoptionEvidence_->before});
  if (!edit->before && candidate) {
    // The precommit sample and real ID have the same nonzero Id128 wire width;
    // still measure the real candidate before admission and require equality.
    const auto actual = semantic::SemanticCodec::measureProtobufOperation(*candidate);
    if (!actual.ok() || actual.bytes != acceptedAdoptionEvidence_->inverseWireBytes) return std::nullopt;
  }
  if (!ownsSemanticReadView(*view)) return std::nullopt;
  return candidate;
}

std::optional<semantic::SemanticGeneration> CanvasEditingRuntime::historyAdmissionGeneration() const noexcept {
  // This is an owner-thread observation for History's plan check, not an
  // admission or publication capability. It remains available while the
  // owner holds its non-reentrant publication lane.
  if (std::this_thread::get_id() != ownerThread_) return std::nullopt;
  if (closed_ || surfaceTransitionActive_ || !surface_.available || !resourceManifestPort_ ||
      historyPublicationPending_) return std::nullopt;
  return semanticGeneration_.current();
}

bool CanvasEditingRuntime::publishFrameIntent(semantic::PreparedOperationIntent& intent,
    interaction::HistorySubmitPort::DesignCommit commit, void* context,
    std::optional<AdoptionEvidence>* adoption) noexcept {
  auto* handoff = history_.designHandoff_;
  auto* const session = sessionFramePublication_;
  if (!handoff || handoff->commit != commit || handoff->context != context ||
      !session || !session->consume_ || !multiSelectionPermissionAllowed_ ||
      !canonicalWriteAdmission() || !sceneCoordinator_->intentBasisMatches() ||
      intent.plans().size() != 1 || intent.records().size() != 1) return false;
  const auto& operation = intent.plans().front().operation;
  const auto& expected = handoff->operation;
  const auto& record = intent.records().front();
  if (operation.id != expected.id || operation.document_id != expected.document_id ||
      operation.schema_version != expected.schema_version || operation.payload_version != expected.payload_version ||
      operation.payload != expected.payload || record.operation_id != operation.id ||
      record.before_generation != semanticGeneration_.current() ||
      record.commit_stamp.runtime_epoch != canonicalCommitClock_.runtimeEpoch() ||
      record.commit_stamp.ordinal.value() != canonicalCommitClock_.lastCommittedOrdinal().value() + 1U ||
      semantic::internal::AcceptedOperationAccess::find(appliedOperations_, operation.id)) return false;
  auto* request = reservedFirstFrame_;
  const bool continuation = adoption && !*adoption;
  if (adoption) {
    if (continuation != acceptedAdoptionEvidence_.has_value() || handoff->token || !request || request->committed ||
        &expected != &request->operation || request->permission != multiSelectionPermissionRevision_ ||
        request->objectBasis != nextObjectIdentityOrdinal_ || request->operationBasis != nextHistoryOperationOrdinal_ ||
        history_.cursor_ != history_.entries_.size() || history_.entries_.capacity() <= history_.cursor_ ||
        continuation != (history_.cursor_ != 0) ||
        record.source != semantic::ApplySource::kLocalInteraction) return false;
  } else if (!history_.designCompensationActive_ || !acceptedAdoptionEvidence_ || !reservedCompensationSubmit_ ||
      !handoff->token || !validDesignIdReservation(*handoff->token) || handoff->token->id() != operation.id ||
      history_.emittedOperationIds_.size() == history_.emittedOperationIds_.capacity() ||
      record.source != semantic::ApplySource::kUndoRedo) return false;

  if (!handoff->check(context, record, operation)) return false;
  // All owners have reserved their storage. Engine is the last rejectable
  // step. Nothing below it encodes, allocates a node or polls an external sink.
  struct Lane { bool& active; ~Lane() { active = false; } } lane{publicationCallbackActive_};
  publicationCallbackActive_ = true;
  if (!operationEngine_.commitIntent(intent, semanticGeneration_, canonicalCommitClock_)) return false;
  if (adoption) {
    static_assert(std::is_nothrow_move_constructible_v<AdoptionEvidence>);
    if (!continuation) acceptedAdoptionEvidence_.emplace(std::move(**adoption));
    nextObjectIdentityOrdinal_ = request->nextObject;
    nextHistoryOperationOrdinal_ = request->nextOperation;
    request->committed = true;
  } else {
    nextHistoryOperationOrdinal_ = designIdReservation_->nextOrdinal;
    designIdReservation_->active.store(false, std::memory_order_release);
  }
  handoff->sealedRecord = &record;
  handoff->sealedOperation = &operation;
  commit(context, record, operation);
  handoff->sealedRecord = nullptr;
  handoff->sealedOperation = nullptr;
  sceneCoordinator_->commitIntent();
  firstFrameRecoveryProof_ = FirstFrameRecoveryProof{documentId_, record.after_generation,
      acceptedAdoptionEvidence_->operation, resourceManifestPort_, presentationResourceEpoch_,
      resourceManifestPort_->manifest_revision, record.commit_stamp.ordinal.value(), record.commit_stamp.runtime_epoch.value(),
      history_.historyRevision_, runtimeSceneHost_->revision().value(), history_.cursor_};
  ++submittedOperationCount_;
  canonicalPresentationDirty_ = true;
  lastAppliedCommit_ = intent.takeLastRecord();
  session->consume_(session->context_, *lastAppliedCommit_);
  return true;
}

interaction::HistorySubmitPort::DesignSubmitDisposition CanvasEditingRuntime::submitDesignAdmitted(
    const semantic::Operation& operation, semantic::OperationAdmission& admission,
    interaction::HistorySubmitPort::DesignCommit commit, void* context) noexcept try {
  using Disposition = interaction::HistorySubmitPort::DesignSubmitDisposition;
  if (std::this_thread::get_id() != ownerThread_) return Disposition::kRejected;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
  if (canvas::qualification::observing(fc08Qualification_)) return Disposition::kRejected;
  canvas::qualification::FaultScope fault{fc08Qualification_.get()};
#endif
  if (historyPublicationPending_ ||
      explicitIntentActive_ || !competingCanonicalAdmission() ||
      !commit || !context || operation.document_id != documentId_ || operation.id.isZero() ||
      operation.kind() != semantic::OperationKind::kEditDesignState) return Disposition::kRejected;
  const auto view = captureSemanticReadView();
  if (!view || !ownsSemanticReadView(*view)) return Disposition::kRejected;
  const auto basisOrdinal = canonicalCommitClock_.lastCommittedOrdinal();
  const auto basisEpoch = canonicalCommitClock_.runtimeEpoch();
  const auto* const basisSink = localOperationSink_;
  const auto historySize = history_.size();
  const auto historyRevision = history_.historyRevision_;
  const auto historyCursor = history_.cursor_;
  const auto* published = semantic::internal::AcceptedOperationAccess::find(appliedOperations_, operation.id);
  if (published) {
    // The ledger holds canonical operations. Conservatively accept only an
    // exact canonical repeat; no allocation, admission or callback occurs.
    const bool same = published->id == operation.id && published->document_id == operation.document_id &&
        published->schema_version == operation.schema_version &&
        published->payload_version == operation.payload_version && published->payload == operation.payload;
    return same && ownsSemanticReadView(*view) ? Disposition::kAlreadyApplied : Disposition::kRejected;
  }
  if (!sceneCoordinator_ || !sceneCompiler_ || !historySceneReady()) return Disposition::kRejected;
  // Keep the original Frame preparation probe available. A component
  // must originate from the synchronous private owner request even to stage.
  if (!semantic::internal::boundedFirstEmptyFrameInput(operation) &&
      (!reservedFirstFrame_ || &operation != &reservedFirstFrame_->operation)) return Disposition::kRejected;
  // Only this Runtime can request private design staging.
  // Its non-reentrant lane reserves the real store/ledger changes, and the
  // borrowed post-state and ChangeSet are tied to that one prepared intent.
  publicationCallbackActive_ = true;
  std::unique_ptr<semantic::PreparedOperationIntent> prepared;
  try {
    prepared = operationEngine_.prepareFirstFrameIntent(operation, semanticObjects_, *resourceManifestPort_,
        appliedOperations_, semanticGeneration_, canonicalCommitClock_);
  } catch (...) {
    publicationCallbackActive_ = false;
    return Disposition::kRejected;
  }
  publicationCallbackActive_ = false;
  if (!prepared || !ownsSemanticReadView(*view) || !canonicalWriteAdmission() || historyPublicationPending_ ||
      canonicalCommitClock_.lastCommittedOrdinal() != basisOrdinal || canonicalCommitClock_.runtimeEpoch() != basisEpoch ||
      prepared->plans().size() != 1 ||
      prepared->records().size() != 1) return Disposition::kRejected;
  const auto& plan = prepared->plans().front();
  const auto& record = prepared->records().front();
  const auto& post = prepared->postState();
  const auto& edit = std::get<semantic::EditDesignStateOpV1>(operation.payload);
  const bool continuation = edit.before.has_value();
  if (continuation != acceptedAdoptionEvidence_.has_value() || !edit.after ||
      plan.operation.payload != operation.payload || post.designState() != edit.after) return Disposition::kRejected;
  bool observed = false;
  const scene::internal::FirstFrameRead staged(*view, *prepared, canonicalCommitClock_, publicationCallbackActive_);
  if (continuation) {
    if (edit.before != semanticObjects_.designState() || edit.before->definitions.size() != 1 ||
        historyCursor != historySize || !historyCursor || !record.change_set.designStateChanged() ||
        record.before_generation != semanticGeneration_.current() || record.operation_id != operation.id ||
        record.source != semantic::ApplySource::kLocalInteraction || record.commit_stamp.runtime_epoch != basisEpoch ||
        record.commit_stamp.ordinal.value() != basisOrdinal.value() + 1 ||
        record.change_set.objects().size() != edit.objects.size()) return Disposition::kRejected;
    for (const auto& item : edit.objects)
      if (!item.after || !post.find(item.object_id) || *post.find(item.object_id) != *item.after) return Disposition::kRejected;
    observed = true;
  } else {
    if (plan.operation.id != operation.id || plan.operation.document_id != documentId_ ||
        plan.creates.size() != 1 || !plan.design_state || !*plan.design_state ||
        record.before_generation != semanticGeneration_.current() ||
        record.source != semantic::ApplySource::kLocalInteraction || record.commit_stamp.runtime_epoch != basisEpoch ||
        record.commit_stamp.ordinal.value() != basisOrdinal.value() + 1U ||
        !record.change_set.designStateChanged() || !post.designState() ||
        *post.designState() != **plan.design_state || post.size() != 1 ||
        !post.find(plan.creates.front().id) || *post.find(plan.creates.front().id) != plan.creates.front())
      return Disposition::kRejected;
    observed = staged.inspect([&](const semantic::DesignStateV1& state, const semantic::ObjectRecord& object,
        const semantic::ChangeSet& changes, semantic::SemanticGeneration before, semantic::SemanticGeneration after) {
      if (&state != &*post.designState() || &object != post.find(plan.creates.front().id) ||
          &changes != &record.change_set || before != record.before_generation || after != record.after_generation ||
          changes.objects().size() != 1 || changes.objects().front().object_id != object.id ||
          changes.objects().front().flags != semantic::SemanticChangeFlags::kCreated) return false;
      semantic::internal::observeIntentPrepare(130U, 0U);
      return true;
    });
  }
  if (!observed || !ownsSemanticReadView(*view) || !canonicalWriteAdmission() ||
      historyPublicationPending_ || !historySceneReady() || history_.size() != historySize ||
      history_.historyRevision_ != historyRevision || history_.cursor_ != historyCursor ||
      canonicalCommitClock_.lastCommittedOrdinal() != basisOrdinal || canonicalCommitClock_.runtimeEpoch() != basisEpoch ||
      semantic::internal::AcceptedOperationAccess::find(appliedOperations_, operation.id)) return Disposition::kRejected;
  // Do not disturb an existing preparation owned by another lane. Once this
  // call starts Scene preparation, abort it on every uncommitted exit.
  if (sceneCoordinator_->intentScene_ || sceneCoordinator_->intentRuntime_ ||
      sceneCoordinator_->publicationGate_.transactionActive) return Disposition::kRejected;
  struct SceneRollback final {
    IncrementalRuntimeCoordinator& coordinator;
    ~SceneRollback() { coordinator.abortIntent(); }
  } rollback{*sceneCoordinator_};
  // FirstFrameRead::inspect has already returned. Scene performs its own
  // single inspection; nesting it inside the previous callback would reject.
  if (continuation || plan.creates.front().kind == semantic::ObjectKind::kComponentInstance) {
    if (!sceneCoordinator_->prepareComponentProjection(*sceneCompiler_, post, *resourceManifestPort_,
            record.after_generation)) return Disposition::kRejected;
  } else if (!sceneCoordinator_->prepareFirstFrameIntent(staged)) return Disposition::kRejected;
  publicationCallbackActive_ = true;
  semantic::internal::observeIntentPrepare(131U, 0U);
  publicationCallbackActive_ = false;
  if (!ownsSemanticReadView(*view) || !canonicalWriteAdmission() || historyPublicationPending_ ||
      !historySceneReady() || history_.size() != historySize || history_.historyRevision_ != historyRevision ||
      history_.cursor_ != historyCursor || canonicalCommitClock_.lastCommittedOrdinal() != basisOrdinal ||
      canonicalCommitClock_.runtimeEpoch() != basisEpoch ||
      semantic::internal::AcceptedOperationAccess::find(appliedOperations_, operation.id) ||
      !sceneCoordinator_->intentBasisMatches()) return Disposition::kRejected;
  // Only the owner-created value request can reach History admission. A
  // caller-supplied plan, ID, or admission object cannot establish that
  // authority, even if its contents happen to pass the graph audit.
  const auto* reserved = reservedFirstFrame_ ? &reservedFirstFrame_->operation : nullptr;
  if (!emptyFrameRequestActive_ || !reserved || reserved->id != plan.operation.id ||
      reserved->document_id != plan.operation.document_id || reserved->schema_version != plan.operation.schema_version ||
      reserved->payload_version != plan.operation.payload_version || reserved->payload != plan.operation.payload)
    return Disposition::kRejected;
  // This is only an owned precommit candidate, including the genuine empty
  // preimage. It must not enter acceptedAdoptionEvidence_ unless the engine
  // has published the exact canonical operation into the real ledger.
  auto adoption = continuation ? std::optional<AdoptionEvidence>{} : prepareAdoptionEvidence(plan.operation, post);
  const auto validBasis = [&] {
    if (!continuation) return adoption && !acceptedAdoptionEvidence_ && adoptionPreimageCurrent(*adoption);
    return acceptedAdoptionEvidence_ && acceptedAdoptionEvidence_->document == documentId_ &&
        acceptedAdoptionEvidence_->manifest == resourceManifestPort_ &&
        acceptedAdoptionEvidence_->manifestRevision == resourceManifestPort_->manifest_revision &&
        acceptedAdoptionEvidence_->resourceEpoch == presentationResourceEpoch_ &&
        semanticObjects_.designState() == edit.before && historySceneReady();
  };
  if (!validBasis()) return Disposition::kRejected;
  {
    struct Lane final { bool& active; explicit Lane(bool& flag) noexcept : active(flag) { active = true; }
      ~Lane() { active = false; } } lane(publicationCallbackActive_);
    semantic::internal::observeIntentPrepare(136U, 0U);
  }
  if (!validBasis() || !ownsSemanticReadView(*view) || !canonicalWriteAdmission() ||
      historyPublicationPending_ || !sceneCoordinator_->intentBasisMatches()) return Disposition::kRejected;
  bool historyAdmitted = false;
  {
    struct AdmissionLane final {
      bool& active;
      explicit AdmissionLane(bool& flag) noexcept : active(flag) { active = true; }
      ~AdmissionLane() { active = false; }
    } lane(publicationCallbackActive_);
    historyAdmitted = admission.admit(plan, {semanticObjects_, appliedOperations_, resourceManifestPort_}, post);
    if (historyAdmitted) semantic::internal::observeIntentPrepare(132U, 0U);
  }
  if (!historyAdmitted || !ownsSemanticReadView(*view) || !canonicalWriteAdmission() || historyPublicationPending_ ||
      !historySceneReady() || history_.size() != historySize || history_.historyRevision_ != historyRevision ||
      history_.cursor_ != historyCursor || canonicalCommitClock_.lastCommittedOrdinal() != basisOrdinal ||
      canonicalCommitClock_.runtimeEpoch() != basisEpoch ||
      semantic::internal::AcceptedOperationAccess::find(appliedOperations_, operation.id) ||
      !sceneCoordinator_->intentBasisMatches()) return Disposition::kRejected;
  // This fixed-size source graph has already passed the Semantic input
  // preflight. Build the actual canonical outgoing bytes before any write;
  // retain them only within this owner scope and discard on every exit.
  const auto outgoing = semantic::SemanticCodec::encodeProtobufOperation(plan.operation);
  constexpr std::size_t maxBridgeBytes = 32U * 1024U * 1024U;
  if (!outgoing.ok() || outgoing.bytes.empty() || outgoing.bytes.size() > maxBridgeBytes ||
      semantic::SemanticCodec::preflightOperationBytes(outgoing.bytes) != semantic::SemanticError::kNone)
    return Disposition::kRejected;
  {
    struct PublicationLane final {
      bool& active;
      explicit PublicationLane(bool& flag) noexcept : active(flag) { active = true; }
      ~PublicationLane() { active = false; }
    } lane(publicationCallbackActive_);
    semantic::internal::observeIntentPrepare(133U, 0U);
  }
  if (!ownsSemanticReadView(*view) || !canonicalWriteAdmission() || historyPublicationPending_ ||
      !historySceneReady() || localOperationSink_ != basisSink || history_.size() != historySize ||
      history_.historyRevision_ != historyRevision || history_.cursor_ != historyCursor ||
      canonicalCommitClock_.lastCommittedOrdinal() != basisOrdinal || canonicalCommitClock_.runtimeEpoch() != basisEpoch ||
      semantic::internal::AcceptedOperationAccess::find(appliedOperations_, operation.id) ||
      !sceneCoordinator_->intentBasisMatches()) return Disposition::kRejected;
  // Only the bound private Session can reserve a queue node here. The general
  // sink's optional prepare method does not prove no-allocation custody.
  auto* const session = sessionFramePublication_;
  if (!session || !session->context_ || !session->prepare_ || !session->current_ ||
      !session->abort_ || !session->consume_) return Disposition::kRejected;
  {
    struct Lane final { bool& active; explicit Lane(bool& flag) noexcept : active(flag) { active = true; }
      ~Lane() { active = false; } } lane(publicationCallbackActive_);
    if (!session->prepare_(session->context_, plan.operation, outgoing.bytes,
                           semantic::ApplySource::kLocalInteraction)) return Disposition::kRejected;
  }
  auto abort = [this, session](void*) noexcept {
    publicationCallbackActive_ = true;
    session->abort_(session->context_);
    publicationCallbackActive_ = false;
  };
  std::unique_ptr<void, decltype(abort)> reservation(session->context_, abort);
  bool current = false;
  {
    struct Lane final { bool& active; explicit Lane(bool& flag) noexcept : active(flag) { active = true; }
      ~Lane() { active = false; } } lane(publicationCallbackActive_);
    semantic::internal::observeIntentPrepare(134U, 0U);
    current = session->current_(session->context_, plan.operation, outgoing.bytes, record);
  }
  if (!current || sessionFramePublication_ != session || !validBasis() || !ownsSemanticReadView(*view) ||
      !canonicalWriteAdmission() || historyPublicationPending_ || !historySceneReady() || localOperationSink_ != basisSink ||
      history_.size() != historySize || history_.historyRevision_ != historyRevision || history_.cursor_ != historyCursor ||
      canonicalCommitClock_.lastCommittedOrdinal() != basisOrdinal || canonicalCommitClock_.runtimeEpoch() != basisEpoch ||
      semantic::internal::AcceptedOperationAccess::find(appliedOperations_, operation.id) ||
      !sceneCoordinator_->intentBasisMatches()) return Disposition::kRejected;
  if (!publishFrameIntent(*prepared, commit, context, &adoption)) return Disposition::kRejected;
  (void)reservation.release();
  return Disposition::kApplied;
} catch (...) {
  // No canonical mutation or callback has occurred on any path above.
  return interaction::HistorySubmitPort::DesignSubmitDisposition::kRejected;
}

interaction::HistorySubmitPort::DesignSubmitDisposition CanvasEditingRuntime::submitDesignCompensation(
    const semantic::Operation& operation, std::span<const interaction::HistoryExpectation> expectations,
    interaction::HistorySubmitPort::DesignCommit commit, void* context) noexcept try {
  using Disposition = interaction::HistorySubmitPort::DesignSubmitDisposition;
  if (std::this_thread::get_id() != ownerThread_) return Disposition::kRejected;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
  if (canvas::qualification::observing(fc08Qualification_)) return Disposition::kRejected;
  canvas::qualification::FaultScope fault{fc08Qualification_.get()};
#endif
  if (closed_ || frameCompensationActive_ || frameRecoveryActive_ || emptyFrameRequestActive_ ||
      (designIdReserved() && !reservedCompensationSubmit_) ||
      publicationCallbackActive_ || explicitIntentActive_ || historyPublicationPending_ || !commit || !context ||
      operation.id.isZero() || operation.document_id != documentId_ ||
      operation.kind() != semantic::OperationKind::kEditDesignState) return Disposition::kRejected;
  const auto view = captureSemanticReadView();
  if (!view || !ownsSemanticReadView(*view)) return Disposition::kRejected;
  const auto* edit = std::get_if<semantic::EditDesignStateOpV1>(&operation.payload);
  const auto tinyState = [](const std::optional<semantic::DesignStateV1>& state) {
    if (!state || state->version != 1 || !state->definitions.empty() || !state->variables.empty() ||
        !state->modes.empty() || state->active_mode_id || !state->bindings.empty() || !state->local_overrides.empty() ||
        !state->ranges.empty() || !state->scoped_identities.empty() || state->document_identities.size() != 1) return false;
    const auto& identity = state->document_identities.front();
    return !identity.origin.initial_path && !identity.origin.copy_source && !identity.current_path;
  };
  const auto tinyObject = [](const std::optional<semantic::ObjectRecord>& object) {
    if (!object) return true;
    const auto* frame = std::get_if<semantic::FrameContentV1>(&object->content);
    return object->kind == semantic::ObjectKind::kFrame && object->kind_version == 1 && frame && frame->children.empty() &&
        !object->placement.parent_id && object->placement.order_key.bytes().size() == 1 &&
        object->placement.order_key.bytes().front() == 1 && object->properties.entries.empty() && object->erase_masks.empty();
  };
  if (!edit || !edit->inverse_of_operation_id || !edit->before || !edit->after ||
      !edit->text_transitions.empty() || edit->objects.size() != 1 || !resourceManifestPort_) return Disposition::kRejected;
  const auto validImage = [&](const auto& state, const auto& object) {
    if (state->document_identities.size() == 4)
      return object ? semantic::internal::componentOccurrence(*state, *object, *resourceManifestPort_).has_value()
                    : semantic::internal::retiredComponent(*state, *resourceManifestPort_);
    return tinyState(state) && tinyObject(object);
  };
  if (!validImage(edit->before, edit->objects.front().before) ||
      !validImage(edit->after, edit->objects.front().after)) return Disposition::kRejected;
  if (const auto* published = semantic::internal::AcceptedOperationAccess::find(appliedOperations_, operation.id)) {
    if (!acceptedAdoptionEvidence_ || acceptedAdoptionEvidence_->document != documentId_ ||
        history_.entries_.size() != 1 || !history_.entries_.front().admissionRequired) return Disposition::kRejected;
    const auto& entry = history_.entries_.front();
    const bool knownCompensation = (entry.acceptedUndoId && *entry.acceptedUndoId == operation.id) ||
        (entry.latestCommitted.size() == 1 && entry.latestCommitted.front() == operation.id);
    const bool same = published->id == operation.id && published->document_id == operation.document_id &&
        published->schema_version == operation.schema_version && published->payload_version == operation.payload_version &&
        published->payload == operation.payload;
    return knownCompensation && same && ownsSemanticReadView(*view) ? Disposition::kAlreadyApplied : Disposition::kRejected;
  }
  // Only the one owner-held History entry can provide expectations. The
  // caller cannot authorize a compensation by supplying equivalent values.
  if (!acceptedAdoptionEvidence_ || !acceptedAdoptionEvidence_->before.empty() ||
      acceptedAdoptionEvidence_->document != documentId_ || history_.entries_.size() != 1 ||
      history_.cursor_ > 1 || !history_.entries_.front().admissionRequired || !historySceneReady() ||
      !sceneCoordinator_ || !resourceManifestPort_ || nextHistoryOperationOrdinal_ == 0 ||
      (designIdReserved() ? designIdReservation_->operation != operation.id :
          operation.id != localOperationIdentity(nextHistoryOperationOrdinal_ - 1U))) return Disposition::kRejected;
  const bool undo = history_.cursor_ == 1;
  const auto& entry = history_.entries_.front();
  const auto& ownedExpectations = undo ? entry.after : entry.before;
  if (ownedExpectations.empty() || expectations.data() != ownedExpectations.data() ||
      expectations.size() != ownedExpectations.size() || !interaction::historyExpectationsMatch(semanticObjects_, expectations))
    return Disposition::kRejected;
  const auto origin = undo ? acceptedAdoptionEvidence_->operation :
      (entry.acceptedUndoId ? *entry.acceptedUndoId : semantic::OperationId{});
  if (origin.isZero() || *edit->inverse_of_operation_id != origin ||
      (!undo && (entry.latestCommitted.size() != 1 || entry.latestCommitted.front() != origin))) return Disposition::kRejected;
  const auto* original = semantic::internal::AcceptedOperationAccess::find(appliedOperations_, origin);
  if (!original || original->document_id != documentId_) return Disposition::kRejected;
  const auto ordinal = canonicalCommitClock_.lastCommittedOrdinal();
  const auto epoch = canonicalCommitClock_.runtimeEpoch();
  const auto historyRevision = history_.historyRevision_;
  const auto historyCursor = history_.cursor_;
  const auto sceneRevision = runtimeSceneHost_->revision();
  struct Scope final { bool& active; explicit Scope(bool& flag) noexcept : active(flag) { active = true; }
    ~Scope() { active = false; } } scope(frameCompensationActive_);
  const auto evidenceMatches = [&] {
    bool expectsObject = undo;
    return withFirstFrameRecovery(+[](void* value, const semantic::ObjectRecord* object,
        const semantic::DesignStateV1&, const semantic::ResourceManifest&, semantic::DocumentId,
        semantic::SemanticGeneration, std::uint64_t, std::uint64_t) noexcept {
          return (object != nullptr) == *static_cast<bool*>(value);
        }, &expectsObject) && ownsSemanticReadView(*view);
  };
  if (!evidenceMatches()) return Disposition::kRejected;
  const auto legacy = std::span<const semantic::ObjectRecord>{acceptedAdoptionEvidence_->before};
  const auto candidate = semantic::internal::constructAcceptedIdentityInverse(
      *original, semanticObjects_, operation.id, appliedOperations_, legacy);
  if (!candidate || candidate->id != operation.id || candidate->document_id != operation.document_id ||
      candidate->schema_version != operation.schema_version || candidate->payload_version != operation.payload_version ||
      candidate->payload != operation.payload ||
      semantic::internal::preflightIdentityTransition(operation, appliedOperations_, legacy).issue !=
          semantic::internal::IdentityPreflightIssue::kNeedsFinalValidation || !ownsSemanticReadView(*view))
    return Disposition::kRejected;
  // Only the live History-owned reservation can enter this private Engine
  // preparation. Generic apply and caller-built plans remain closed.
  if (!reservedCompensationSubmit_ || !designIdReserved() || !designIdReservation_->token ||
      !validDesignIdReservation(*designIdReservation_->token)) return Disposition::kRejected;
  std::unique_ptr<semantic::PreparedOperationIntent> staged;
  {
    struct Lane final { bool& active; explicit Lane(bool& flag) noexcept : active(flag) { active = true; }
      ~Lane() { active = false; } } lane(publicationCallbackActive_);
    staged = operationEngine_.prepareFirstFrameCompensationIntent(operation, semanticObjects_, *resourceManifestPort_,
        appliedOperations_, semanticGeneration_, canonicalCommitClock_, legacy);
  }
  if (!staged || staged->plans().size() != 1 || staged->records().size() != 1 ||
      !designIdReserved() || !designIdReservation_->token ||
      !validDesignIdReservation(*designIdReservation_->token) || !ownsSemanticReadView(*view)) return Disposition::kRejected;
  const auto& stagedPlan = staged->plans().front();
  const auto& stagedRecord = staged->records().front();
  const auto& post = staged->postState();
  const auto& transition = edit->objects.front();
  const auto* postObject = post.find(transition.object_id);
  if (stagedPlan.operation.id != operation.id || stagedPlan.operation.payload != operation.payload ||
      !stagedPlan.design_state || *stagedPlan.design_state != edit->after || post.designState() != edit->after ||
      post.size() != (transition.after ? 1U : 0U) ||
      (transition.after ? (!postObject || *postObject != *transition.after) : postObject != nullptr) ||
      stagedRecord.source != semantic::ApplySource::kUndoRedo || stagedRecord.operation_id != operation.id ||
      stagedRecord.before_generation != semanticGeneration_.current() ||
      stagedRecord.after_generation.value() != stagedRecord.before_generation.value() + 1U ||
      stagedRecord.commit_stamp.runtime_epoch != epoch || stagedRecord.commit_stamp.ordinal.value() != ordinal.value() + 1U ||
      !stagedRecord.change_set.designStateChanged()) return Disposition::kRejected;
  {
    struct Lane final { bool& active; explicit Lane(bool& flag) noexcept : active(flag) { active = true; }
      ~Lane() { active = false; } } lane(publicationCallbackActive_);
    semantic::internal::observeIntentPrepare(142U, 0U);
  }
  if (!designIdReserved() || !designIdReservation_->token || !validDesignIdReservation(*designIdReservation_->token) || !ownsSemanticReadView(*view) ||
      history_.historyRevision_ != historyRevision || history_.cursor_ != historyCursor ||
      canonicalCommitClock_.lastCommittedOrdinal() != ordinal || canonicalCommitClock_.runtimeEpoch() != epoch)
    return Disposition::kRejected;
  if (sceneCoordinator_->intentScene_ || sceneCoordinator_->intentRuntime_ ||
      sceneCoordinator_->publicationGate_.transactionActive || !historySceneReady()) return Disposition::kRejected;
  const auto currentBasis = [&] {
    return designIdReserved() && designIdReservation_->token && validDesignIdReservation(*designIdReservation_->token) &&
        ownsSemanticReadView(*view) && history_.historyRevision_ == historyRevision && history_.cursor_ == historyCursor &&
        canonicalCommitClock_.lastCommittedOrdinal() == ordinal && canonicalCommitClock_.runtimeEpoch() == epoch &&
        runtimeSceneHost_->revision() == sceneRevision && historySceneReady() && sceneCoordinator_->intentBasisMatches() &&
        interaction::historyExpectationsMatch(semanticObjects_, expectations);
  };
  struct Rollback {
    IncrementalRuntimeCoordinator& owner;
    ~Rollback() { owner.abortIntent(); }
  } rollback{*sceneCoordinator_};
  const scene::internal::FirstFrameRead read(*view, *staged, canonicalCommitClock_, publicationCallbackActive_);
  const bool sceneReady = edit->after->document_identities.size() == 4
      ? sceneCoordinator_->prepareComponentProjection(*sceneCompiler_, post, *resourceManifestPort_, stagedRecord.after_generation)
      : sceneCoordinator_->prepareFirstFrameCompensation(read);
  if (!sceneReady || !currentBasis()) return Disposition::kRejected;
  {
    Scope lane(publicationCallbackActive_);
    semantic::internal::observeIntentPrepare(144U, 0U);
  }
  if (!currentBasis()) return Disposition::kRejected;
  const auto outgoing = semantic::SemanticCodec::encodeProtobufOperation(operation);
  constexpr std::size_t maxBridgeBytes = 32U * 1024U * 1024U;
  if (!outgoing.ok() || outgoing.bytes.empty() || outgoing.bytes.size() > maxBridgeBytes ||
      semantic::SemanticCodec::preflightOperationBytes(outgoing.bytes) != semantic::SemanticError::kNone ||
      !ownsSemanticReadView(*view) || !historySceneReady()) return Disposition::kRejected;
  auto* const session = sessionFramePublication_;
  if (!session || !session->context_ || !session->prepare_ || !session->current_ || !session->abort_ || !session->consume_)
    return Disposition::kRejected;
  {
    struct Lane final { bool& active; explicit Lane(bool& flag) noexcept : active(flag) { active = true; }
      ~Lane() { active = false; } } lane(publicationCallbackActive_);
    if (!session->prepare_(session->context_, operation, outgoing.bytes, semantic::ApplySource::kUndoRedo))
      return Disposition::kRejected;
  }
  auto abort = [this, session](void*) noexcept {
    publicationCallbackActive_ = true; session->abort_(session->context_); publicationCallbackActive_ = false;
  };
  std::unique_ptr<void, decltype(abort)> reservation(session->context_, abort);
  bool current = false;
  {
    struct Lane final { bool& active; explicit Lane(bool& flag) noexcept : active(flag) { active = true; }
      ~Lane() { active = false; } } lane(publicationCallbackActive_);
    semantic::internal::observeIntentPrepare(137U, 0U);
    current = session->current_(session->context_, operation, outgoing.bytes, stagedRecord);
  }
  if (!current || sessionFramePublication_ != session || !canonicalWriteAdmission() ||
      !currentBasis() || !evidenceMatches() || !currentBasis()) return Disposition::kRejected;
  if (!publishFrameIntent(*staged, commit, context, nullptr)) return Disposition::kRejected;
  (void)reservation.release();
  return Disposition::kApplied;
} catch (...) {
  return interaction::HistorySubmitPort::DesignSubmitDisposition::kRejected;
}

interaction::SubmitResult CanvasEditingRuntime::submitAdmitted(
    const semantic::Operation& operation, semantic::ApplySource source,
    semantic::OperationAdmission& admission) {
  if (historyPublicationPending_ || !competingCanonicalAdmission() || !historySceneReady() ||
      (source != semantic::ApplySource::kLocalInteraction && source != semantic::ApplySource::kUndoRedo) ||
      operation.document_id != documentId_ ||
      !interaction::supportsUndoableCommand(operation.kind())) return interaction::SubmitResult::rejected();
  G5_SCOPE(g5Publication,g5::Tag::publication_prepare,g5::Purpose::none);
  PublicationReservation publication(localOperationSink_, operation);
  G5_SCOPE_END(g5Publication);
  if (!publication)
      return interaction::SubmitResult::rejected();
  auto* commandAdmission = &admission;
#if defined(AXIOM_FC08_QUALIFICATION_HOOKS)
  class QualifiedAdmission final : public semantic::OperationAdmission {
    semantic::OperationAdmission& inner_;
    canvas::qualification::ApplyContext context_;
    bool forward_;
   public:
    QualifiedAdmission(semantic::OperationAdmission& inner, canvas::qualification::ApplyContext context, bool forward)
      : inner_(inner), context_(context), forward_(forward) {}
    bool admit(const semantic::PreparedApplyPlan& plan, const semantic::StatefulValidationContext& before,
        const semantic::StagedObjectView& after) override {
      if (!inner_.admit(plan,before,after)) return false;
      return !forward_ || !canvas::qualification::notify(&context_, canvas::qualification::Point::kCmdAdmitted, plan.operation);
    }
  } qualified(admission, {fc08Qualification_.get(), this, semanticGeneration_.current().value(),
      canonicalCommitClock_.lastCommittedOrdinal().value(),
      canvas::qualification::kApplyPlan | canvas::qualification::kHistoryEntry},
      source == semantic::ApplySource::kLocalInteraction);
  commandAdmission = &qualified;
#endif
  auto applied = resourceManifestPort_
      ? operationEngine_.apply(operation, source, semanticObjects_, *resourceManifestPort_, appliedOperations_, semanticGeneration_, canonicalCommitClock_, commandAdmission)
      : operationEngine_.apply(operation, source, semanticObjects_, appliedOperations_, semanticGeneration_, canonicalCommitClock_, commandAdmission);
  if (applied.disposition == semantic::ApplyDisposition::kAlreadyApplied)
    return interaction::SubmitResult::acceptedResult();
  if (applied.disposition != semantic::ApplyDisposition::kApplied) return interaction::SubmitResult::rejected();
  // Canonical is committed. A derived publication failure is recovered by the
  // existing Scene owner; it must not reject the retained History intention.
  static_assert(std::is_nothrow_move_assignable_v<semantic::CanonicalCommitRecord>);
  static_assert(std::is_nothrow_move_constructible_v<semantic::CanonicalCommitRecord>);
  // One owned record serves both the outcome and pending Scene publication.
  // Moving it cannot allocate after canonical commit, while preserving the
  // existing single-command observer order.
  lastAppliedCommit_ = std::move(*applied.commit_record);
  historyPublicationPending_ = true;
  const auto& commit = *lastAppliedCommit_;
  selection_.onChangeSet(commit.change_set);
  if (selection_.primary().isZero()) selectionView_.reset();
  if (localOperationSink_ != nullptr &&
      semantic::localBridgePublicationDisposition(commit) ==
          semantic::LocalBridgePublicationDisposition::kEligible && !publicationCallbackActive_) {
    publicationCallbackActive_ = true;
    localOperationSink_->applied(operation, commit);
    publicationCallbackActive_ = false;
  }
  ++submittedOperationCount_;
  canonicalPresentationDirty_ = true;
  return interaction::SubmitResult::acceptedResult();
}

void CanvasEditingRuntime::publishAdmitted() noexcept {
  if(sectionDefersPublication_)return;
  if (!historyPublicationPending_ || !lastAppliedCommit_) return;
  historyPublicationPending_ = false;
  const auto& commit = *lastAppliedCommit_;
  // The Scene owner can call observers synchronously. Prevent reentrant
  // canonical writes while it consumes the retained commit record.
  const bool previouslyPublishing = publicationCallbackActive_;
  publicationCallbackActive_ = true;
  try {
    if (sceneCoordinator_ && sceneCompiler_) {
      const semantic::SemanticReadView view(semanticObjects_, semanticGeneration_.current(), resourceManifestPort_);
      const canvas::SceneCommitInput input(commit.before_generation,
          commit.after_generation, view, &commit.change_set);
      (void)sceneCoordinator_->apply(*sceneCompiler_, input);
    }
  } catch (const std::bad_alloc&) { /* Applied is retained; the existing owner recovers on next frame. */ }
  publicationCallbackActive_ = previouslyPublishing;
}

semantic::OperationId CanvasEditingRuntime::allocateOperationId() {
  if (emptyFrameRequestActive_ || frameRecoveryActive_ || frameCompensationActive_ || publicationCallbackActive_ || designIdReserved()) return {};
  while (nextHistoryOperationOrdinal_ != 0U) {
    const auto id = localOperationIdentity(nextHistoryOperationOrdinal_++);
    if (!id.isZero() && !appliedOperations_.find(id).has_value()) return id;
  }
  return {};
}

semantic::OperationId CanvasEditingRuntime::localOperationIdentity(std::uint64_t ordinal) const noexcept {
  auto id = foundation::ObjectId::fromUint64(ordinal);
  for (std::size_t index = 0; index < id.bytes.size(); ++index)
    id.bytes[index] ^= operationNamespace_.bytes[index];
  return semantic::OperationId{id};
}

foundation::ObjectId CanvasEditingRuntime::allocateObjectIdentity(foundation::ObjectId legacyIdentity) noexcept {
  if (!operationNamespaceBound_) return legacyIdentity;
  while (nextObjectIdentityOrdinal_ != 0U) {
    auto id = foundation::ObjectId::fromUint64(nextObjectIdentityOrdinal_++);
    // Separate generated objects/paragraphs from the operation ordinal domain.
    // Composition supplies fresh entropy on every open, including restore.
    id.bytes[15] = 0x4FU;
    for (std::size_t index = 0; index < id.bytes.size(); ++index)
      id.bytes[index] ^= operationNamespace_.bytes[index];
    if (!id.isZero() && !semanticObjects_.contains(id)) return id;
  }
  return {};
}

std::uint64_t CanvasEditingRuntime::localOperationOrdinal() const noexcept {
  // Preserve the existing low-ID/order-key sequence for ordinary drawings;
  // the compatibility port can consume arbitrary identities independently.
  auto ordinal = static_cast<std::uint64_t>(submittedOperationCount_ + 1U);
  while (ordinal != 0U && ordinal < (std::uint64_t{1} << 63U)) {
    const auto id = foundation::ObjectId::fromUint64(ordinal);
    const auto operationId = localOperationIdentity(ordinal);
    if (!operationId.isZero() && !appliedOperations_.find(operationId).has_value() &&
        !semanticObjects_.contains(id)) return ordinal;
    ++ordinal;
  }
  return 0U;
}

bool CanvasEditingRuntime::withFirstFrameRecovery(FirstFrameRecoveryCallback callback, void* context) noexcept try {
  if (std::this_thread::get_id() != ownerThread_ || !callback || !context || !canonicalWriteAdmission() ||
      explicitIntentActive_ || historyPublicationPending_ || resourceSceneInvalid_ || !resourceManifestPort_ ||
      resourceManifestPort_->schema_version != 1 || !resourceManifestPort_->entries.empty() ||
      !resourceManifestPort_->retired_entries.empty() || !acceptedAdoptionEvidence_ ||
      !acceptedAdoptionEvidence_->before.empty() || acceptedAdoptionEvidence_->document != documentId_ ||
      acceptedAdoptionEvidence_->manifest != resourceManifestPort_ ||
      acceptedAdoptionEvidence_->manifestRevision != resourceManifestPort_->manifest_revision ||
      acceptedAdoptionEvidence_->resourceEpoch != presentationResourceEpoch_ ||
      !acceptedAdoptionEvidence_->inverseWireBytes || history_.entries_.size() != 1) return false;
  const auto view = captureSemanticReadView();
  if (!view || !ownsSemanticReadView(*view) || !view->designState() ||
      acceptedAdoptionEvidence_->generation.value() > std::numeric_limits<std::uint64_t>::max() - 3U ||
      acceptedAdoptionEvidence_->ordinal > std::numeric_limits<std::uint64_t>::max() - 3U) return false;
  const auto ordinal = canonicalCommitClock_.lastCommittedOrdinal();
  const auto epoch = canonicalCommitClock_.runtimeEpoch();
  const auto revision = history_.historyRevision_;
  const auto cursor = history_.cursor_;
  const auto& entry = history_.entries_.front();
  const auto* forward = semantic::internal::AcceptedOperationAccess::find(appliedOperations_, acceptedAdoptionEvidence_->operation);
  const bool component = forward && semantic::internal::firstComponent(*forward, *resourceManifestPort_);
  if (!forward || forward->document_id != documentId_ || (!component && !semantic::internal::boundedFirstEmptyFrameInput(*forward)) ||
      !entry.admissionRequired || entry.forward.id != forward->id || entry.forward.document_id != forward->document_id ||
      entry.forward.schema_version != forward->schema_version || entry.forward.payload_version != forward->payload_version ||
      entry.forward.payload != forward->payload) return false;
  const auto& edit = std::get<semantic::EditDesignStateOpV1>(forward->payload);
  const auto& state = *view->designState();
  if (!component && (state.version != 1 || !state.definitions.empty() || !state.variables.empty() || !state.modes.empty() ||
      state.active_mode_id || !state.bindings.empty() || !state.local_overrides.empty() || !state.ranges.empty() ||
      !state.scoped_identities.empty() || state.document_identities.size() != 1)) return false;
  const semantic::ObjectRecord* object = nullptr;
  const auto at = [&](std::uint64_t step) {
    return semanticGeneration_.current().value() == acceptedAdoptionEvidence_->generation.value() + step &&
        ordinal.value() == acceptedAdoptionEvidence_->ordinal + step;
  };
  if (cursor == 1 && !entry.acceptedUndoId && view->size() == 1 && (at(1) || at(3))) {
    object = view->find(edit.objects.front().object_id);
    if (!object || *object != *edit.objects.front().after || state != *edit.after) return false;
    if (at(1) && !entry.latestCommitted.empty()) return false;
  } else if (cursor != 0 || !entry.acceptedUndoId || view->size() != 0 || !at(2)) return false;

  // After a redo, the latest accepted operation points at the accepted
  // inverse. Verify both links and all images before recovering the Scene.
  if (!at(1)) {
    if (entry.latestCommitted.size() != 1) return false;
    const auto latest = entry.latestCommitted.front();
    auto inverseId = entry.acceptedUndoId;
    const semantic::EditDesignStateOpV1* redo = nullptr;
    if (at(3)) {
      const auto* operation = semantic::internal::AcceptedOperationAccess::find(appliedOperations_, latest);
      if (!operation || operation->id != latest || operation->document_id != documentId_ ||
          operation->schema_version != 1 || operation->payload_version != 1) return false;
      redo = std::get_if<semantic::EditDesignStateOpV1>(&operation->payload);
      if (!redo || !redo->inverse_of_operation_id || redo->objects != edit.objects ||
          redo->after != edit.after || !redo->text_transitions.empty()) return false;
      inverseId = redo->inverse_of_operation_id;
    } else if (latest != *inverseId) return false;
    const auto* inverse = semantic::internal::AcceptedOperationAccess::find(appliedOperations_, *inverseId);
    const auto* inverseEdit = inverse ? std::get_if<semantic::EditDesignStateOpV1>(&inverse->payload) : nullptr;
    auto retired = *edit.after;
    retired.definitions.clear();
    for (auto& identity : retired.document_identities) identity.retired_by = *inverseId;
    if (!inverse || inverse->document_id != documentId_ || inverse->id != *inverseId ||
        inverse->schema_version != 1 || inverse->payload_version != 1 ||
        !inverseEdit || inverseEdit->inverse_of_operation_id != forward->id || !inverseEdit->text_transitions.empty() ||
        inverseEdit->objects.size() != 1 || inverseEdit->before != edit.after || inverseEdit->after != retired ||
        (redo ? redo->before != inverseEdit->after : state != retired) ||
        inverseEdit->objects.front().object_id != edit.objects.front().object_id ||
        inverseEdit->objects.front().before != edit.objects.front().after || inverseEdit->objects.front().after)
      return false;
  }
  bool accepted = false;
  {
    struct Lane final { bool& active; explicit Lane(bool& value) noexcept : active(value) { active = true; }
      ~Lane() { active = false; } } lane(publicationCallbackActive_);
    accepted = callback(context, object, state, *resourceManifestPort_, documentId_, semanticGeneration_.current(),
                        presentationResourceEpoch_, resourceManifestPort_->manifest_revision);
  }
  return accepted && ownsSemanticReadView(*view) && canonicalCommitClock_.lastCommittedOrdinal() == ordinal &&
      canonicalCommitClock_.runtimeEpoch() == epoch && history_.historyRevision_ == revision && history_.cursor_ == cursor &&
      history_.entries_.size() == 1 && !resourceSceneInvalid_;
} catch (...) { return false; }

bool CanvasEditingRuntime::historySceneReady() const noexcept {
  if (resourceSceneInvalid_ || !runtimeSceneHost_ || !sceneCoordinator_ ||
      runtimeSceneHost_->semanticGeneration() != semanticGeneration_.current() ||
      sceneCoordinator_->runtimeScene().generation() != semanticGeneration_.current()) return false;
  if (!semanticObjects_.designState()) return true;
  if (closed_ || !surface_.available || std::this_thread::get_id() != ownerThread_ || frameRecoveryActive_ || historyPublicationPending_ ||
      publicationCallbackActive_ || sceneCoordinator_->publicationGate_.transactionActive || !firstFrameRecoveryProof_ ||
      !acceptedAdoptionEvidence_ || !resourceManifestPort_) return false;
  const auto& proof = *firstFrameRecoveryProof_;
  return proof.document == documentId_ && proof.generation == semanticGeneration_.current() &&
      proof.origin == acceptedAdoptionEvidence_->operation && proof.manifest == resourceManifestPort_ &&
      proof.resourceEpoch == presentationResourceEpoch_ && proof.manifestRevision == resourceManifestPort_->manifest_revision &&
      proof.ordinal == canonicalCommitClock_.lastCommittedOrdinal().value() &&
      proof.epoch == canonicalCommitClock_.runtimeEpoch().value() && proof.historyRevision == history_.historyRevision_ &&
      proof.historyCursor == history_.cursor_ && (history_.entries_.size() == 1 ||
          (!semanticObjects_.designState()->definitions.empty() && history_.entries_.size() == history_.cursor_)) &&
      proof.sceneRevision == runtimeSceneHost_->revision().value();
}

bool CanvasEditingRuntime::recoverHistoryScene() noexcept {
  if (publicationCallbackActive_ || frameRecoveryActive_ || frameCompensationActive_ || emptyFrameRequestActive_) return false;
  if (historySceneReady()) return true;
  if (sceneCoordinator_ == nullptr || sceneCompiler_ == nullptr) return false;
  if (semanticObjects_.designState()) {
    // A present or empty design root alone cannot authorize a projection.
    firstFrameRecoveryProof_.reset();
    if (frameRecoveryActive_ || emptyFrameRequestActive_ || publicationCallbackActive_ ||
        sceneCoordinator_->intentScene_ || sceneCoordinator_->intentRuntime_ ||
        sceneCoordinator_->publicationGate_.transactionActive || !runtimeSceneHost_) return false;
    const auto view = captureSemanticReadView();
    if (!view || !ownsSemanticReadView(*view)) return false;
    const auto ordinal = canonicalCommitClock_.lastCommittedOrdinal();
    const auto epoch = canonicalCommitClock_.runtimeEpoch();
    const auto historyRevision = history_.historyRevision_;
    const auto historyCursor = history_.cursor_;
    const auto sceneRevision = runtimeSceneHost_->revision().value();
    struct RecoveryGuard final {
      CanvasEditingRuntime& owner;
      bool committed = false;
      explicit RecoveryGuard(CanvasEditingRuntime& value) noexcept : owner(value) { owner.frameRecoveryActive_ = true; }
      ~RecoveryGuard() { if (!committed) owner.sceneCoordinator_->abortIntent(); owner.frameRecoveryActive_ = false; }
    } guard(*this);
    const auto size = history_.entries_.size();
    if (!size || !view->designState()) return false;
    bool prepared = false;
    if (view->designState()->document_identities.size() >= 4 && size > 1) {
      // Recovery requires accepted History for this exact live branch.
      if (!acceptedAdoptionEvidence_ || historyCursor != size || !resourceManifestPort_ ||
          acceptedAdoptionEvidence_->document != documentId_ || acceptedAdoptionEvidence_->manifest != resourceManifestPort_ ||
          acceptedAdoptionEvidence_->manifestRevision != resourceManifestPort_->manifest_revision ||
          acceptedAdoptionEvidence_->resourceEpoch != presentationResourceEpoch_ ||
          history_.entries_.front().forward.id != acceptedAdoptionEvidence_->operation ||
          ordinal.value() != size || semanticGeneration_.current().value() != size) return false;
      const auto& entry = history_.entries_.back();
      const auto* accepted = semantic::internal::AcceptedOperationAccess::find(appliedOperations_, entry.forward.id);
      if (!entry.admissionRequired || !accepted || accepted->document_id != documentId_ ||
          accepted->payload != entry.forward.payload || !interaction::historyExpectationsMatch(semanticObjects_, entry.after))
        return false;
      struct Lane { bool& active; ~Lane() { active = false; } } lane{publicationCallbackActive_};
      publicationCallbackActive_ = true;
      prepared = sceneCoordinator_->prepareComponentProjection(*sceneCompiler_, semanticObjects_,
          *resourceManifestPort_, semanticGeneration_.current());
      if (prepared) semantic::internal::observeIntentPrepare(135U, 0U);
    } else prepared = withFirstFrameRecovery(+[](void* context, const semantic::ObjectRecord* object,
        const semantic::DesignStateV1& state, const semantic::ResourceManifest& manifest,
        semantic::DocumentId document, semantic::SemanticGeneration generation,
        std::uint64_t resourceEpoch, std::uint64_t manifestRevision) noexcept {
      auto& owner = *static_cast<CanvasEditingRuntime*>(context);
      const bool ok = state.document_identities.size() == 4 ?
          owner.sceneCoordinator_->prepareComponentProjection(*owner.sceneCompiler_, owner.semanticObjects_, manifest, generation) :
          owner.sceneCoordinator_->prepareFirstFrameRecovery(object, state, manifest, document,
          generation, resourceEpoch, manifestRevision);
      if (ok) semantic::internal::observeIntentPrepare(135U, 0U);
      return ok;
    }, this);
    if (!prepared || !ownsSemanticReadView(*view) || !canonicalWriteAdmission() || historyPublicationPending_ ||
        resourceSceneInvalid_ || history_.historyRevision_ != historyRevision || history_.cursor_ != historyCursor ||
        history_.entries_.size() != size || canonicalCommitClock_.lastCommittedOrdinal() != ordinal ||
        canonicalCommitClock_.runtimeEpoch() != epoch || sceneCoordinator_->publicationGate_.transactionActive ||
        !sceneCoordinator_->intentBasisMatches()) return false;
    {
      struct Lane final { bool& active; explicit Lane(bool& value) noexcept : active(value) { active = true; }
        ~Lane() { active = false; } } lane(publicationCallbackActive_);
      sceneCoordinator_->commitIntent();
    }
    guard.committed = true;
    if (!ownsSemanticReadView(*view) || !canonicalWriteAdmission() || historyPublicationPending_ || resourceSceneInvalid_ ||
        history_.historyRevision_ != historyRevision || history_.cursor_ != historyCursor || history_.entries_.size() != size ||
        canonicalCommitClock_.lastCommittedOrdinal() != ordinal || canonicalCommitClock_.runtimeEpoch() != epoch ||
        !acceptedAdoptionEvidence_ || !resourceManifestPort_ || sceneCoordinator_->publicationGate_.transactionActive ||
        runtimeSceneHost_->revision().value() <= sceneRevision ||
        runtimeSceneHost_->semanticGeneration() != semanticGeneration_.current() ||
        sceneCoordinator_->runtimeScene().generation() != semanticGeneration_.current()) return false;
    firstFrameRecoveryProof_ = FirstFrameRecoveryProof{documentId_, semanticGeneration_.current(),
        acceptedAdoptionEvidence_->operation, resourceManifestPort_, presentationResourceEpoch_,
        resourceManifestPort_->manifest_revision, ordinal.value(), epoch.value(), historyRevision,
        runtimeSceneHost_->revision().value(), historyCursor};
    guard.owner.frameRecoveryActive_ = false;
    return historySceneReady();
  }
  // A failed resource refresh must be retried by its owner, not hidden by a
  // generation-only recovery. A lagging semantic projection can still be
  // rebuilt so a subsequent resource refresh has a current basis.
  if (resourceSceneInvalid_ && runtimeSceneHost_ &&
      runtimeSceneHost_->semanticGeneration() == semanticGeneration_.current() &&
      sceneCoordinator_->runtimeScene().generation() == semanticGeneration_.current()) return false;
  const semantic::SemanticReadView view(semanticObjects_, semanticGeneration_.current());
  const canvas::SceneCommitInput recovery(semanticGeneration_.current(), view);
  return static_cast<bool>(sceneCoordinator_->recover(*sceneCompiler_, recovery)) && historySceneReady();
}
SnapshotRestoreOutcome CanvasEditingRuntime::restoreSnapshotBeforeSurface(const semantic::SemanticSnapshot& snapshot,
    const semantic::SnapshotBootstrapper::CheckpointBinding& binding,
    semantic::ResourceManifest& manifest) noexcept {
  if (std::this_thread::get_id() != ownerThread_ || closed_ || surface_.available || semanticObjects_.size() != 0U ||
      snapshot.document_id != documentId_ || sceneCoordinator_ == nullptr || sceneCompiler_ == nullptr) return SnapshotRestoreOutcome::kInvalid;
  try {
    if (snapshot.schema_version == 4 && snapshot.design_state &&
        (!snapshot.design_state->modes.empty() || snapshot.design_state->document_identities.size() == 3))
      return restoreTheme(snapshot, binding, manifest);
    auto state = semantic::DocumentRuntimeState::kLoading;
    constexpr auto capability = semantic::SnapshotCapability::kCurrent;
    // Prepare Scene before bootstrapping the canonical store. On any failed
    // checkpoint the same fresh owner must still be usable for another open.
    struct AbortPrepared {
      IncrementalRuntimeCoordinator* owner = nullptr;
      ~AbortPrepared() { if (owner) owner->abortIntent(); }
    } pending;
    if (const auto& root = snapshot.design_state) {
      if (!runtimeSceneHost_ || resourceManifestPort_ != &manifest || semanticObjects_.designState() ||
          !history_.entries_.empty() || acceptedAdoptionEvidence_ || historyPublicationPending_ ||
          sceneCoordinator_->intentScene_ || sceneCoordinator_->intentRuntime_ ||
          sceneCoordinator_->publicationGate_.transactionActive || binding.document != documentId_ ||
          binding.source_revision != snapshot.document_revision || binding.frontier != snapshot.recovery_frontier ||
          binding.checkpoint_digest != snapshot.checkpoint_digest || !semantic::SnapshotCodec::encode(snapshot, capability).ok())
        return SnapshotRestoreOutcome::kInvalid;
      pending.owner = sceneCoordinator_.get();
      const auto* frame = snapshot.objects.empty() ? nullptr : &snapshot.objects.front();
      const auto epoch = presentationResourceEpoch_;
      bool ready = false;
      if (root->document_identities.size() >= 4) {
        semantic::StagedObjectView staged(semanticObjects_);
        staged.stageDesignState(root);
        for (const auto& item : snapshot.objects)
          if (!staged.stageCreate(item)) return SnapshotRestoreOutcome::kInvalid;
        ready = sceneCoordinator_->prepareComponentProjection(
            *sceneCompiler_, staged, snapshot.manifest, semanticGeneration_.current());
      } else ready = sceneCoordinator_->prepareFirstFrameRecovery(frame, *root, snapshot.manifest, documentId_,
              semanticGeneration_.current(), epoch, snapshot.manifest.manifest_revision);
      if (!ready ||
          !sceneCoordinator_->intentBasisMatches() || epoch != presentationResourceEpoch_ ||
          resourceManifestPort_ != &manifest || surface_.available || closed_ || snapshot.document_id != documentId_)
        return SnapshotRestoreOutcome::kSceneFailed;
    }
    const auto restored = semantic::SnapshotBootstrapper::restore(snapshot, capability, state,
        semanticObjects_, manifest, semanticGeneration_, binding);
    if (!restored.restored) return SnapshotRestoreOutcome::kInvalid;
    if (pending.owner) {
      sceneCoordinator_->commitIntent();
      pending.owner = nullptr;
      restoredFrameRevision_ = runtimeSceneHost_->revision().value();
    } else {
      const semantic::SemanticReadView view(semanticObjects_, semanticGeneration_.current(), &manifest);
      const canvas::SceneCommitInput input(semanticGeneration_.current(), view);
      if (!sceneCoordinator_->recover(*sceneCompiler_, input)) return SnapshotRestoreOutcome::kSceneFailed;
    }
    // A restored board often starts at a tightly framed view. Use a finite
    // number of idle opportunities to prepare its first wider viewport.
    restoredNavigationOpportunities_ = semanticObjects_.size() != 0 ? 48U : 0U;
    restoredNearNavigationReady_ = false;
    skiaRenderer_.cancelNavigationOverview();
    restoredOverviewOpportunities_ = semanticObjects_.size() && semanticObjects_.size() <= kMaxOverviewObjects
        ? kMaxOverviewOpportunities : 0;
    canonicalPresentationDirty_ = true;
    return SnapshotRestoreOutcome::kRestored;
  } catch (...) { return SnapshotRestoreOutcome::kSceneFailed; }
}

interaction::SubmitResult CanvasEditingRuntime::submit(
    std::span<const semantic::Operation> operations, semantic::ApplySource source) {
  if (!competingCanonicalAdmission())
    return interaction::SubmitResult::rejected();
  // This host records only one-operation compensation entries. Reject larger
  // batches before mutation; other EditorHistory owners may support them.
  if (operations.size() != 1U || source != semantic::ApplySource::kUndoRedo ||
      !recoverHistoryScene()) return interaction::SubmitResult::rejected();
  for (const auto& operation : operations) {
      G5_SCOPE(g5Publication,g5::Tag::publication_prepare,g5::Purpose::none);
  PublicationReservation publication(localOperationSink_, operation);
  G5_SCOPE_END(g5Publication);
      if (!publication)
          return interaction::SubmitResult::rejected();
      const auto applied = resourceManifestPort_ ? operationEngine_.apply(operation,
                                                                          source,
                                                                          semanticObjects_,
                                                                          *resourceManifestPort_,
                                                                          appliedOperations_,
                                                                          semanticGeneration_,
                                                                          canonicalCommitClock_)
                                                 : operationEngine_.apply(operation,
                                                                          source,
                                                                          semanticObjects_,
                                                                          appliedOperations_,
                                                                          semanticGeneration_,
                                                                          canonicalCommitClock_);
      if (applied.disposition != semantic::ApplyDisposition::kApplied) {
          return interaction::SubmitResult::rejected();
      }
    observeApplied(operation, applied);
    if (applied.commit_record.has_value() && sceneCoordinator_ != nullptr &&
        sceneCompiler_ != nullptr) {
      semantic::SemanticReadView view(semanticObjects_, semanticGeneration_.current());
      canvas::SceneCommitInput input(applied.commit_record->before_generation,
                                     applied.commit_record->after_generation, view,
                                     &applied.commit_record->change_set);
      (void)sceneCoordinator_->apply(*sceneCompiler_, input);
    }
    ++submittedOperationCount_;
  }
  if (!operations.empty()) {
    // Once Semantic has accepted, presentation/projection failure cannot
    // reject that mutation. The next frame recovers the derived Scene.
    if (!platformPresentationDeferred_) {
      (void)G5_CALL(g5::Tag::canonical,g5::Purpose::canonical,presentCanonicalFrame(nextCanonicalFrameId(), 0.0, false));
    }
  }
  return interaction::SubmitResult::acceptedResult();
}

void CanvasEditingRuntime::cancel(std::uint64_t) noexcept {
  ink_->cancel();
  preview_->cancel();
}

void CanvasEditingRuntime::recordPresentation(std::string evidenceKind,
                                            std::size_t pendingHandoffs,
                                            double frameMs) {
  hud_.presentEvidenceKind = std::move(evidenceKind);
  hud_.pendingHandoffCount = pendingHandoffs;
  hud_.frameMs = frameMs;
}

bool CanvasEditingRuntime::stageSurfaceProvider(
    std::string profileId, std::unique_ptr<render::SkiaSurfaceProvider> provider,
    bool preview) noexcept {
  if (closed_ || surfaceTransitionActive_ || std::this_thread::get_id() != ownerThread_ ||
      profileId.empty() || !provider) return false;
  auto info = provider->describe();
  info.profileId = std::move(profileId);
  if (info.metrics.physicalWidth == 0U || info.metrics.physicalHeight == 0U) return false;
  auto& pending = preview ? pendingPreviewProvider_ : pendingCanonicalProvider_;
  pending.emplace(std::move(info), std::move(provider));
  return true;
}

void CanvasEditingRuntime::publishSurfaceBinding() noexcept {
  submittedViewport_.reset();
  presentedBrushViewport_.reset();
  const auto& snapshot = appBinding_->surfaces().lifecycle().current();
  const auto& metrics = snapshot.metrics;
  surface_ = SurfaceBinding{snapshot.surfaceGeneration.value(), snapshot.metricsGeneration.value(),
      metrics.logicalWidth, metrics.logicalHeight, metrics.physicalWidth,
      metrics.physicalHeight, appBinding_->surfaces().lifecycle().available(),
      metrics.devicePixelRatio, metrics.displayScale};
  lifecycle_ = std::make_unique<render::SurfaceLifecycle>(snapshot);
  tracker_ = std::make_unique<render::PresentationTracker>(*lifecycle_);
  frameCoordinator_.invalidate(render::FrameRole::kCanonical);
  frameCoordinator_.invalidate(render::FrameRole::kPreview);
  lastSubmittedCanonicalFrame_.reset();
  lastSubmittedCanonicalFrameState_.reset();
  exactDisplayRoster_={};submittedDisplayRoster_={};
  ++previewDisplayRevision_;previewDisplayDirty_=previewActive();
  for(auto& r:displayRecords_)if(r.serial){G5_OBSERVE(g5::Kind::Terminal,g5::Tag::display_record,true,r.serial,3,surface_.generation,surface_.metricsGeneration);}
  exactDemand_.reset();
  lastPresentedCanonicalFrame_.reset();
  lastPresentedCanonicalFrameState_.reset();
  presentedSurfaceGeneration_ = {};
  presentedMetricsGeneration_ = {};
  canonicalPresentationDirty_ = true;
}

bool CanvasEditingRuntime::commitSurfaceBinding(
    const render::SurfaceMetrics& metrics, bool restoring) noexcept {
  if (closed_ || surfaceTransitionActive_ || std::this_thread::get_id() != ownerThread_ ||
      appBinding_ == nullptr || !std::isfinite(metrics.logicalWidth) ||
      !std::isfinite(metrics.logicalHeight) || metrics.logicalWidth <= 0.0F ||
      metrics.logicalHeight <= 0.0F || metrics.physicalWidth == 0U ||
      metrics.physicalHeight == 0U || !std::isfinite(metrics.devicePixelRatio) ||
      metrics.devicePixelRatio <= 0.0F || !std::isfinite(metrics.displayScale) ||
      metrics.displayScale <= 0.0F) return false;
  const bool unchanged = !restoring && !hasStagedSurfaceProviders() && surface_.available &&
      metrics == appBinding_->surfaces().lifecycle().current().metrics;
  if (unchanged) return true;
  if (appBinding_->surfaces().validateUpdate(metrics, pendingCanonicalProvider_) !=
      render::SurfaceProviderDisposition::kCommitted ||
      (appBinding_->previewSurfaces() &&
       appBinding_->previewSurfaces()->validateUpdate(metrics, pendingPreviewProvider_) !=
           render::SurfaceProviderDisposition::kCommitted)) return false;
  if (editingPointer_.valid()) cancelSelectionTransform();
  std::lock_guard providerLock(previewProviderMutex_);
  std::lock_guard stateLock(previewStateMutex_);
  surfaceTransitionActive_ = true;
  surfaceAbortRequested_ = false;
  std::optional<render::PreviewGeometry> retainedPreview;
  if (previewController_ && previewController_->active()) retainedPreview = previewController_->geometry();
  const auto previewStyle = previewController_ ? previewController_->presentationStyle()
                                               : render::PreviewStyleOverride{};
  // The fallback is also a separate provider. Its initial prepared generation
  // is retained; no repeated resize is used to manufacture an identity.
  if (appBinding_->previewSurfaces() == nullptr) {
    auto provider = std::make_unique<render::TransparentOverlaySkiaSurfaceProvider>();
    if (provider->resize(metrics.physicalWidth, metrics.physicalHeight).code !=
        render::BackendSubmissionCode::kAccepted) {
      surfaceTransitionActive_ = false;
      return false;
    }
    auto info = provider->describe();
    info.profileId = "runtime-preview";
    if (appBinding_->registerPreviewSurfaceProfile({info, std::move(provider)}) !=
        render::SurfaceProviderDisposition::kCommitted) {
      surfaceTransitionActive_ = false;
      return false;
    }
  }
  // GPU snapshots and compact prefix surfaces belong to the old provider
  // context. Release them before a provider resize destroys that context.
  skiaRenderer_.clearRenderCache();
  skiaRenderer_.clearCompactCache();
  previewRenderer_.clearRenderCache();
  previewRenderer_.clearCompactCache();
  skiaRenderer_.serviceResourceRetirements();
  previewRenderer_.serviceResourceRetirements();
  if (restoring && previewRenderer_.compactReleasePending() && previewProvider_ &&
      !appBinding_->previewSurfaces()->lifecycle().available()) {
    // A logical lose may withhold acquire while its context is still live.
    // Revive only its resource generation before resizing/replacing anything;
    // the registry's restoring transaction adopts this actual generation.
    if (previewProvider_->advanceGeneration().code == render::BackendSubmissionCode::kAccepted)
      previewRenderer_.serviceCompactRetirements();
  }
  if (skiaRenderer_.compactReleasePending() || previewRenderer_.compactReleasePending()) {
    surfaceTransitionActive_ = false;
    return false;
  }
  const auto result = appBinding_->updateSurfacePair(metrics,
      pendingCanonicalProvider_, pendingPreviewProvider_, restoring, surface_.generation == 0U,
      [this] { return !closed_ && !surfaceAbortRequested_; });
  surfaceTransitionActive_ = false;
  if (result != render::SurfaceProviderDisposition::kCommitted) {
    pendingCanonicalProvider_.reset();
    pendingPreviewProvider_.reset();
    if (surfaceAbortRequested_ || closed_) appBinding_->invalidateSurfacePair();
    if (!appBinding_->surfaces().lifecycle().available()) {
      surface_.available = false;
      if (lifecycle_) (void)lifecycle_->markLost(viewId_);
      frameCoordinator_.invalidate(render::FrameRole::kCanonical);
      frameCoordinator_.invalidate(render::FrameRole::kPreview);
      lastSubmittedCanonicalFrame_.reset();
      lastSubmittedCanonicalFrameState_.reset();
    }
    return false;
  }
  resetTextTap();
  pendingCanonicalProvider_.reset();
  pendingPreviewProvider_.reset();
  auto* nextPreview = appBinding_->previewSurfaces()->activeProvider();
  if (previewProvider_ != nextPreview || !previewController_) {
    previewProvider_ = nextPreview;
    previewController_ = std::make_unique<render::PreviewSurfaceController>(previewRenderer_, *previewProvider_);
    previewController_->setPresentationDeferred(platformPresentationDeferred_);
    previewController_->setPresentationStyle(previewStyle);
    if (retainedPreview) previewController_->retainGeometry(*retainedPreview);
  } else if (previewController_->active()) {
    (void)previewController_->rebind(previewProvider_->generation());
  }
  previewController_->setSurfaceMetrics(metrics);
  publishSurfaceBinding();
  // Surface metrics change the visible extent, not the Runtime camera.
  return true;
}

bool CanvasEditingRuntime::bindSurface(std::uint32_t width, std::uint32_t height) noexcept {
  return bindSurface(render::SurfaceMetrics{static_cast<float>(width),
      static_cast<float>(height), width, height, 1.0F, 1.0F});
}

bool CanvasEditingRuntime::bindSurface(const render::SurfaceMetrics& metrics,
                                     bool transparentCanvas) noexcept {
  if (!commitSurfaceBinding(metrics, false)) return false;
  transparentCanvas_ = transparentCanvas;
  ++resizeEvents_;
  return true;
}

bool CanvasEditingRuntime::resizeSurface(std::uint32_t width, std::uint32_t height) noexcept {
  return resizeSurface(render::SurfaceMetrics{static_cast<float>(width),
      static_cast<float>(height), width, height, 1.0F, 1.0F});
}

bool CanvasEditingRuntime::resizeSurface(const render::SurfaceMetrics& metrics) noexcept {
  if (!surface_.available || !commitSurfaceBinding(metrics, false)) return false;
  ++resizeEvents_;
  return true;
}

bool CanvasEditingRuntime::loseSurface() noexcept {
  if (closed_ || std::this_thread::get_id() != ownerThread_) return false;
  (void)serviceBrushPreviewHolds(std::chrono::steady_clock::time_point::max());
  sectionTitleEditor_.reset();
  submittedViewport_.reset();
  presentedBrushViewport_.reset();
  exactDisplayRoster_={};submittedDisplayRoster_={};
  ++previewDisplayRevision_;previewDisplayDirty_=previewActive();
  for(auto& r:displayRecords_)if(r.serial){G5_OBSERVE(g5::Kind::Terminal,g5::Tag::display_record,true,r.serial,3,surface_.generation,surface_.metricsGeneration);}
  exactDemand_.reset();
  clearAppearancePreview();
  resetTextTap();
  if (surfaceTransitionActive_) {
    surfaceAbortRequested_ = true;
    surface_.available = false;
    return true;
  }
  if (editingPointer_.valid()) cancelSelectionTransform();
  std::lock_guard providerLock(previewProviderMutex_);
  std::lock_guard stateLock(previewStateMutex_);
  skiaRenderer_.clearRenderCache();
  skiaRenderer_.clearCompactCache();
  previewRenderer_.clearRenderCache();
  previewRenderer_.clearCompactCache();
  skiaRenderer_.serviceResourceRetirements();
  previewRenderer_.serviceResourceRetirements();
  appBinding_->invalidateSurfacePair();
  pendingCanonicalProvider_.reset();
  pendingPreviewProvider_.reset();
  surface_.available = false;
  (void)lifecycle_->markLost(viewId_);
  frameCoordinator_.invalidate(render::FrameRole::kCanonical);
  frameCoordinator_.invalidate(render::FrameRole::kPreview);
  lastSubmittedCanonicalFrame_.reset();
  lastSubmittedCanonicalFrameState_.reset();
  firstFrameRecoveryProof_.reset();
  ++surfaceLostEvents_;
  return true;
}

bool CanvasEditingRuntime::rebindSurface() noexcept {
  if (!appBinding_) return false;
  return rebindSurface(appBinding_->surfaces().lifecycle().current().metrics);
}

bool CanvasEditingRuntime::rebindSurface(const render::SurfaceMetrics& metrics) noexcept {
  if (!commitSurfaceBinding(metrics, true)) return false;
  ++rebindEvents_;
  return true;
}

bool CanvasEditingRuntime::adoptPreparedSurface(const render::SurfaceMetrics& metrics) noexcept {
  return commitSurfaceBinding(metrics, !surface_.available);
}

bool CanvasEditingRuntime::rebindPreviewSurface() noexcept {
  std::lock_guard providerLock(previewProviderMutex_);
  std::lock_guard lock(previewStateMutex_);
  if (appBinding_ == nullptr || previewProvider_ == nullptr ||
      appBinding_->rebindPreviewSurface() !=
          render::SurfaceProviderDisposition::kCommitted) {
    return false;
  }
  return previewController_ == nullptr || !previewController_->active() ||
         previewController_->rebind(previewProvider_->generation());
}

bool CanvasEditingRuntime::registerSurfaceProvider(
    std::string profileId, std::unique_ptr<render::SkiaSurfaceProvider> provider) noexcept {
  return stageSurfaceProvider(std::move(profileId), std::move(provider), false);
}

bool CanvasEditingRuntime::selectCanonicalSurfaceProfile(
    std::string_view profileId, std::uint64_t expectedGeneration,
    render::RenderTargetFormat format) noexcept {
  if (appBinding_ == nullptr || profileId.empty()) return false;
  if (appBinding_->surfaces().lifecycle().current().surfaceGeneration.value() !=
      expectedGeneration) return false;
  if (editingPointer_.valid()) cancelSelectionTransform();
  if (appBinding_->selectRenderProfile(profileId, format) !=
      render::SurfaceProviderDisposition::kCommitted) return false;
  surface_.generation = appBinding_->surfaces().lifecycle().current().surfaceGeneration.value();
  surface_.metricsGeneration = appBinding_->surfaces().lifecycle().current().metricsGeneration.value();
  const auto& accepted = appBinding_->surfaces().activeInfo().metrics;
  surface_.width = accepted.physicalWidth;
  surface_.height = accepted.physicalHeight;
  surface_.logicalWidth = accepted.logicalWidth;
  surface_.logicalHeight = accepted.logicalHeight;
  surface_.devicePixelRatio = accepted.devicePixelRatio;
  surface_.displayScale = accepted.displayScale;
  surface_.available = true;
  return true;
}

bool CanvasEditingRuntime::rebindCanonicalSurface(std::uint64_t expectedGeneration) noexcept {
  if (appBinding_ == nullptr ||
      appBinding_->surfaces().lifecycle().current().surfaceGeneration.value() !=
          expectedGeneration) return false;
  if (editingPointer_.valid()) cancelSelectionTransform();
  if (appBinding_->rebindSurface() != render::SurfaceProviderDisposition::kCommitted) return false;
  surface_.generation = appBinding_->surfaces().lifecycle().current().surfaceGeneration.value();
  surface_.metricsGeneration = appBinding_->surfaces().lifecycle().current().metricsGeneration.value();
  surface_.available = true;
  return true;
}

bool CanvasEditingRuntime::registerPreviewSurfaceProvider(
    std::string profileId, std::unique_ptr<render::SkiaSurfaceProvider> provider) noexcept {
  return stageSurfaceProvider(std::move(profileId), std::move(provider), true);
}

render::SkiaSurfaceProvider* CanvasEditingRuntime::activeSurfaceProvider() noexcept {
  return appBinding_ == nullptr ? nullptr : appBinding_->surfaces().activeProvider();
}

render::SkiaSurfaceProvider* CanvasEditingRuntime::previewSurfaceProvider() noexcept {
  return previewProvider_;
}

render::CanonicalViewportTransform CanvasEditingRuntime::previewViewport() const noexcept {
  return previewController_ == nullptr
      ? render::CanonicalViewportTransform{}
      : previewController_->geometry().viewport;
}

const render::SurfaceRenderState& CanvasEditingRuntime::previewRenderState() const noexcept {
  static const render::SurfaceRenderState unavailable{};
  return previewController_ == nullptr ? unavailable : previewController_->state();
}

std::uint64_t CanvasEditingRuntime::previewSurfaceGeneration() const noexcept {
  return previewProvider_ == nullptr ? 0U : previewProvider_->generation();
}

std::uint64_t CanvasEditingRuntime::previewSubmissionCount() const noexcept {
  return previewProvider_ == nullptr ? 0U : previewProvider_->presentCount();
}

std::uint64_t CanvasEditingRuntime::previewPresentCount() const noexcept {
  return previewProvider_ == nullptr ? 0U : previewProvider_->presentCount();
}

bool CanvasEditingRuntime::previewActive() const noexcept {
  return previewController_ != nullptr && previewController_->active();
}

bool CanvasEditingRuntime::serviceIdleBrushPreview() noexcept {
  if (!platformPresentationDeferred_ || !surface_.available || !inkBrushConfig_ ||
      toolMode_ != ToolMode::kBrush || panTool_ || selectionMode_ || textTool_ || creationMode_ ||
      pendingViewportGesture() || coordinator_->viewportClaimed() || !brushSessions_.empty() ||
      cpuPendingBusy() || previewActive() || !previewProvider_ ||
      !render::supportsCompactOverview(previewProvider_->describe().backend)) return false;
  // The preview context is distinct from the canonical one. A brush
  // used to draw an imported board can still be cold on the input surface.
  return previewRenderer_.prepareMaterialPreview(*previewProvider_, *inkBrushConfig_);
}

bool CanvasEditingRuntime::serviceNavigationPresentation(std::chrono::steady_clock::time_point now, bool& presented,
                                                         bool prepareRestoredView, const render::FramePlan* frozenErasePreview) noexcept {
  G5_SCOPE(g5Scope,g5::Tag::navigation,g5::Purpose::navigation);

  presented=false;
  const bool drawing = prepareRestoredView && previewActive();
  const auto strokeDeadline = now + render::kNavigationOverviewBudget;
  if (drawing && (!restoredOverviewOpportunities_ || brushSessions_.size() != 1 ||
                  !eraserTraces_.empty() || frozenErasePreview ||
                  std::chrono::steady_clock::now() >= strokeDeadline)) return false;
  // A locally submitted canonical frame is already a valid visual source for
  // disposable navigation feedback before platform PresentedFeedback arrives.
  // It never qualifies CanonicalVisible or retires ARC preview state.
  const auto* exact=lastSubmittedCanonicalFrameState_ != nullptr
      ? lastSubmittedCanonicalFrameState_.get()
      : lastPresentedCanonicalFrameState_.get();
#if defined(AXIOM_G5_UR0_DIAGNOSTICS)
  if(g5::enabled()){
    if(exact)g5::emit(g5::Kind::Stage,g5::Tag::navigation,{1,exact->sceneGeneration.value(),exact->sceneReadToken.value(),exact->surfaceGeneration.value(),exact->metricsGeneration.value(),semanticGeneration_.current().value(),sceneRevision(),surface_.generation,surface_.metricsGeneration,cameraGeneration(),pendingCanonicalIdentities_.size(),canonicalPresentationDirty_},true);
    else g5::emit(g5::Kind::Stage,g5::Tag::navigation,{0,semanticGeneration_.current().value(),sceneRevision(),surface_.generation,surface_.metricsGeneration,cameraGeneration()},true);
  }
#endif

  auto* target = activeSurfaceProvider();
  const auto backend = target ? target->describe().backend : render::RenderTargetBackend::kRaster;
  const bool metal = backend == render::RenderTargetBackend::kMetal;
  const bool liveErase = prepareRestoredView && metal && !drawing && !frozenErasePreview &&
      toolMode_ == ToolMode::kPartialEraser && eraserTraces_.size() == 1 && brushSessions_.empty();
  if (prepareRestoredView) {
    // A single active eraser can own both the pending contact and an empty
    // selection view. Prepare only the unchanged backdrop here. Actual
    // presentation still requires the live mask and compatible overlays.
    if (!render::supportsCompactOverview(backend) || !platformPresentationDeferred_ || !surface_.available ||
        (!metal && !restoredNavigationOpportunities_ && !restoredOverviewOpportunities_) ||
        !exact || exact->surfaceGeneration.value() != surface_.generation ||
        exact->metricsGeneration.value() != surface_.metricsGeneration ||
        exact->sceneReadToken.value() != sceneRevision() ||
        exact->camera.generation.value() != cameraGeneration() || canonicalPresentationDirty() ||
        coordinator_->viewportClaimed() || (!drawing && !liveErase && (pendingViewportGesture() || !brushSessions_.empty())) ||
        (!liveErase && selectionOverlay()) || !historySceneReady())
        return false;
  } else {
    // A live preview or its seal changes navigation eligibility, not the cost
    // of rebuilding this camera. Keep exact preparation cooperative until a
    // replacement is submitted, including when input interrupts the settle.
    navigationExactPreparation_=platformPresentationDeferred_ && exact &&
        surface_.available && exact->surfaceGeneration.value()==surface_.generation &&
        exact->metricsGeneration.value()==surface_.metricsGeneration &&
        exact->camera.generation.value()!=cameraGeneration();
    if((!navigationRequested_&&!coordinator_->viewportClaimed())||!surface_.available||!target||!canonicalPresentationDirty_||!recoverHistoryScene()||
        creationActive()||selectionTransformActive()||regionSelectionActive()||
        (selectionOverlay()&&!panTool_&&!coordinator_->viewportClaimed()&&!navigationExactPreparation_)){
      skiaRenderer_.cancelNavigationWork();navigationActive_=false;return false;
    }
    if(!brushSessions_.empty()){
      skiaRenderer_.cancelNavigationWork();navigationActive_=false;return navigationExactPreparation_;
    }
  }
  auto camera=viewportController_->state();
  const auto makeFrame = [&](float zoom, float x, float y) {
    return render::FrameState{viewId_,
      {{(surface_.logicalWidth*.5F-x)/zoom,(surface_.logicalHeight*.5F-y)/zoom},zoom,0,
       render::CameraGeneration{cameraGeneration()}},
      {-x/zoom,-y/zoom,(surface_.logicalWidth-x)/zoom,(surface_.logicalHeight-y)/zoom},
      {surface_.logicalWidth,surface_.logicalHeight,surface_.width,surface_.height,surface_.devicePixelRatio,surface_.displayScale},
      semanticGeneration_.current(),runtimeSceneHost_->revision(),render::SurfaceGeneration{surface_.generation},
      render::MetricsGeneration{surface_.metricsGeneration},render::FrameId{frameIdHighWater_+1},
      {0,0,surface_.logicalWidth,surface_.logicalHeight}};
  };
  const auto eraseIdentity = frozenErasePreview ? eraseDisplayIdentity() : render::TransientDisplayIdentity{};
  // The whole-scene overview keeps a fixed world projection as the user's
  // camera moves. Runtime creates its source once per scene / frozen sweep.
  // A sealed brush is still on the preview surface until handoff. The
  // overview is built from the current Scene only. A submitted navigation
  // frame covers committed ink via coverBrushDisplays below.
  const bool canPrepare = exact && (drawing || !previewActive() || (!frozenErasePreview && brushPreviewAwaitingHandoff()));
  const bool metalOverview = metal && canPrepare &&
      (!frozenErasePreview || (eraseIdentity.contributionCount == 1 && eraserTraces_.empty() &&
          transformOverrides_.empty() && !appearanceSession_ && !endpointDrag_ && cpuPending_->head() &&
          cpuPending_->head()->kind == CpuPendingEraseState::Kind::Erase &&
          cpuPending_->head()->activeSerial == eraseIdentity.contributions.front().session));
  const bool webOverview = backend == render::RenderTargetBackend::kWebGL2 && canPrepare && !frozenErasePreview &&
      (!prepareRestoredView || (restoredOverviewOpportunities_ && lastPresentedCanonicalFrameState_ &&
          lastPresentedCanonicalFrameState_->frameId == exact->frameId));
  if (metalOverview || webOverview) {
    const auto& scene = sceneCoordinator_->runtimeScene();
    const auto bounds = scene.records().size() <= kMaxOverviewObjects ? documentViewBounds(scene) : std::nullopt;
    const auto fit = computeViewportFit(bounds, surface_.logicalWidth, surface_.logicalHeight, 0, 1);
    if (!fit.accepted || !bounds) {
      restoredOverviewOpportunities_ = 0;
    } else {
      // Keep a margin around the fitted view for pans and a separate
      // projection from the fitted exact frame. Spend the overview's fixed
      // pixel budget on the document instead of distant blank space.
      const bool fits = (bounds->right - bounds->left) * fit.zoom < surface_.logicalWidth &&
          (bounds->bottom - bounds->top) * fit.zoom < surface_.logicalHeight;
      const auto zoom = fits ? fit.zoom * (metal ? .9F : 2.F / 3) : fit.zoom / 3;
      const auto projection = makeFrame(zoom, surface_.logicalWidth*.5F-zoom*fit.centerX,
                                      surface_.logicalHeight*.5F-zoom*fit.centerY);
      const auto build = [&](const render::FrameState& frame) -> std::optional<render::FramePlan> {
        const auto visible = render::VisibilityResolver::resolve(frame, *runtimeSceneHost_, scene);
        if (!visible) return {};
        auto source = render::DirectReferenceSource::buildTransient(frame, visible.value(), scene);
        if (!source || (frozenErasePreview && !applyPartialErasePreview(source.value()))) return {};
        const auto plan = render::FramePlanBuilder::build(frame, source.value(), semanticObjects_.documentBackground(), false, false, boardColorMode_);
        if (!plan) return {};
        return plan.value();
      };
      const auto result = skiaRenderer_.prepareNavigationOverview(*target, projection, *bounds,
          foundation::boardBackground(boardColorMode_, documentBackground()), build, eraseIdentity,
          drawing || liveErase ? std::optional{strokeDeadline} : std::nullopt);
      if (prepareRestoredView) {
        if (metal) return result.code == render::BackendSubmissionCode::kRetry;
        if (result.code != render::BackendSubmissionCode::kRetry || !--restoredOverviewOpportunities_)
          restoredOverviewOpportunities_ = 0;
        return restoredOverviewOpportunities_ || restoredNavigationOpportunities_;
      }
    }
  }
  if (prepareRestoredView) {
    if (metal || drawing) return false;
    if (!restoredNavigationOpportunities_) return false;
    --restoredNavigationOpportunities_;
    // Cover the near zoom-out demand before spending idle time farther out.
    const float prewarmScale = restoredNearNavigationReady_ ? .35F : .65F;
    camera.scale *= prewarmScale;
    camera.translationX = camera.translationX * prewarmScale + surface_.logicalWidth * .5F * (1 - prewarmScale);
    camera.translationY = camera.translationY * prewarmScale + surface_.logicalHeight * .5F * (1 - prewarmScale);
  }
  // Decide whether feedback is needed before querying and materializing
  // the viewport. A settling camera may build an exact plan in this same turn.
  const auto generation=cameraGeneration();
  if(!prepareRestoredView&&navigationCameraGeneration_!=generation){
      navigationCameraGeneration_=generation;navigationChangedAt_=now;navigationActive_=true;
  }
  if(!prepareRestoredView&&!navigationActive_)return false;
  // Once navigation is quiet, exact preparation owns convergence. A missing
  // disposable coarse tile must not hold a warm canonical target behind dozens
  // of feedback opportunities. Exact preparation remains cooperative and no
  // incomplete feedback pixels or canonical receipts are published here.
  if(!prepareRestoredView&&!coordinator_->viewportClaimed() && now-navigationChangedAt_>=std::chrono::milliseconds(100)){
      // Pause feedback while exact preparation converges. Keep admitted world
      // progress for the next gesture; Render may reclaim it if exact buffers
      // actually need the space. Invalid scene/surface/source guards still
      // cancel, and no incomplete navigation pixels or receipts are published.
      navigationActive_=false;navigationExactPreparation_=true;return false;
  }
  const bool idlePrewarm=!prepareRestoredView&&!coordinator_->viewportClaimed()&&
      now-navigationChangedAt_>=std::chrono::milliseconds(40);
  if(!prepareRestoredView && navigationSubmittedGeneration_==generation && !skiaRenderer_.navigationWork().pending && !idlePrewarm)return true;
  const auto zoom=camera.scale;
  const auto compositionFrame = makeFrame(zoom, camera.translationX, camera.translationY);
  const auto visible=render::VisibilityResolver::resolve(compositionFrame,*runtimeSceneHost_,sceneCoordinator_->runtimeScene());
  if(!visible)return false;
  auto sources=render::DirectReferenceSource::buildNavigation(compositionFrame,visible.value(),sceneCoordinator_->runtimeScene());
  if(!sources)return false;
  const auto composition = render::FramePlanBuilder::buildShared(
      compositionFrame, std::move(sources.value()), semanticObjects_.documentBackground(),
      transparentCanvas_, false, boardColorMode_);
  if(!composition)return false;
  G5_OBSERVE(g5::Kind::Basis,g5::Tag::navigation_basis,true,cameraGeneration(),semanticGeneration_.current().value(),sceneRevision(),surface_.generation,surface_.metricsGeneration,g5::bits(viewportController_->state().scale),g5::bits(viewportController_->state().translationX),g5::bits(viewportController_->state().translationY));
  if (!frozenErasePreview && selectionOverlay() != nullptr) (void)renderSelectionOverlay();
  // Runtime owns the Scene query and ordered immutable commands. Render asks
  // for whole world tile regions, including its filter gutter.
  const render::NavigationSourceQuery query=[&](const foundation::WorldRect& region,
      std::vector<render::ReferenceTraversalEntry>& entries,render::NavigationSourceDiagnostics& diagnostics){
      const render::FrameState chunkFrame{
          compositionFrame.viewId, compositionFrame.camera, region, compositionFrame.metrics,
          compositionFrame.sceneGeneration, compositionFrame.sceneReadToken,
          compositionFrame.surfaceGeneration, compositionFrame.metricsGeneration,
          compositionFrame.frameId, compositionFrame.viewportClip};
      const auto resolved = render::VisibilityResolver::resolve(
          chunkFrame, *runtimeSceneHost_, sceneCoordinator_->runtimeScene());
      if (!resolved) return false;
      auto visibility = resolved.value();
      const bool rawSceneEmpty=visibility.backToFront.empty();
      // The Scene query already owns ordering and candidate accounting. The
      // resolver adds the renderer-owned GeometryChunk selections without
      // mutating canonical Scene state.
      auto sources=render::DirectReferenceSource::buildNavigation(compositionFrame,visibility,sceneCoordinator_->runtimeScene());
      if(!sources)return false;
      const auto& work=sources.value().diagnostics;
      diagnostics={work.chunkCandidatesExamined,work.chunkIndexNodesVisited,work.chunkIndexFallbacks,
          work.payloadCopyBytes,work.payloadAliases,true,{},false,0,0};
      diagnostics.sceneStamped=true;
      diagnostics.semanticGeneration=chunkFrame.sceneGeneration.value();
      diagnostics.sceneRevision=chunkFrame.sceneReadToken.value();
      if(rawSceneEmpty)diagnostics.sceneEmptyProof=render::NavigationSceneEmptyProof{region,chunkFrame.sceneGeneration.value(),chunkFrame.sceneReadToken.value(),chunkFrame.viewId.value(),chunkFrame.surfaceGeneration.value(),chunkFrame.metricsGeneration.value()};
      entries=std::move(sources.value().entries);
      for (auto& entry : entries) entry.colorMode = boardColorMode_;
      return true;
  };
  // Prove exposed strips using the authoritative Scene object query, not
  // optional geometry chunks or the set of commands a renderer can consume.
  const render::NavigationBackgroundQuery backgroundOnly=[&](const foundation::WorldRect& region){
      const render::FrameState queryFrame{compositionFrame.viewId,compositionFrame.camera,region,compositionFrame.metrics,
          compositionFrame.sceneGeneration,compositionFrame.sceneReadToken,compositionFrame.surfaceGeneration,compositionFrame.metricsGeneration,
          compositionFrame.frameId,compositionFrame.viewportClip};
      const auto visibility=render::VisibilityResolver::resolve(queryFrame,*runtimeSceneHost_);
      return visibility&&visibility.value().backToFront.empty();
  };
  auto& provider = *target;
  const auto presentsBefore = provider.presentCount();
  // Only an untransformed preview of one frozen gesture has a shared world
  // footprint. Object-local masks can move with a competing edit.
  const foundation::WorldRect* frozenWorldHull = nullptr;
  if (eraseIdentity.contributionCount == 1 && eraserTraces_.empty() && transformOverrides_.empty() &&
      !selectionTransformActive() && !appearanceSession_ && !endpointDrag_) {
    const auto* erase = cpuPending_->head();
    if (erase && erase->kind == CpuPendingEraseState::Kind::Erase && erase->frozenWorldHull &&
        erase->activeSerial == eraseIdentity.contributions.front().session)
      frozenWorldHull = &*erase->frozenWorldHull;
  }
  const auto result=skiaRenderer_.renderNavigation(provider,
      {camera.scale,camera.translationX,camera.translationY},compositionFrame,query,idlePrewarm,
      selectionOverlay(),backgroundOnly,composition.value().get(),prepareRestoredView,
      frozenErasePreview, eraseIdentity, frozenWorldHull);
  if (prepareRestoredView) {
    if (result.code != render::BackendSubmissionCode::kAccepted) {
      restoredNavigationOpportunities_ = 0;
    } else if (skiaRenderer_.navigationWork().coverageComplete) {
      if (restoredNearNavigationReady_) restoredNavigationOpportunities_ = 0;
      restoredNearNavigationReady_ = true;
    }
    return restoredNavigationOpportunities_ != 0;
  }
  if (provider.presentCount() != presentsBefore) {
    recordSubmittedViewport({camera.scale, 0, 0, camera.scale,
                             camera.translationX, camera.translationY});
    if (result.code == render::BackendSubmissionCode::kAccepted && skiaRenderer_.navigationWork().coverageComplete)
      coverBrushDisplays(*composition.value());
  }
  AXIOM_IF_EVENT("nc_render role=navigation semantic=%llu scene=%llu camera=%llu code=%u presented=%u pending=%u reason=%s",(unsigned long long)semanticGeneration().value(),(unsigned long long)sceneRevision(),(unsigned long long)cameraGeneration(),unsigned(result.code),unsigned(skiaRenderer_.navigationWork().presented),unsigned(skiaRenderer_.navigationWork().pending),result.message.c_str());
  if(result.code!=render::BackendSubmissionCode::kAccepted){
    if (!frozenErasePreview) navigationActive_=false;
    return false;
  }
  const auto work = skiaRenderer_.navigationWork();
  navigationSubmittedGeneration_=generation;presented=work.presented;
  G5_OBSERVE(g5::Kind::Terminal,g5::Tag::navigation,true,generation,presented,work.pending);
  // A wheel gesture can arrive before the restored view has had an idle
  // frame. Until feedback covers the new view, let cooperative exact work
  // advance in the same owner opportunity.
  const bool waitingForRestoredTiles = restoredNavigationOpportunities_ != 0 && navigationExactPreparation_ &&
      zoom < exact->camera.zoom && !coordinator_->viewportClaimed() && !work.coverageComplete &&
      provider.describe().backend == render::RenderTargetBackend::kWebGL2;
  return !waitingForRestoredTiles;
}

bool CanvasEditingRuntime::presentCanonicalFrame(std::uint64_t frameId,
                                              double frameMs,
                                              bool retirePreview) noexcept {
  G5_SCOPE(g5Scope,g5::Tag::canonical,g5::Purpose::canonical);

  AXIOM_FRAME_TIMING_BEGIN(navigationExactPreparation_,viewId_.value(),frameId,semanticGeneration().value(),sceneRevision(),cameraGeneration(),surface_.generation,surface_.metricsGeneration);
  canonicalPresentationRetryable_ = false;
  AXIOM_ANDROID_DIAG("present begin frame=%llu objects=%zu scene_records=%zu", static_cast<unsigned long long>(frameId), semanticObjects_.size(), sceneCoordinator_ == nullptr ? 0U : sceneCoordinator_->runtimeScene().records().size());
  if (!surface_.available || frameId == 0U) { AXIOM_ANDROID_DIAG("present reject surface=%d frame=%llu", surface_.available ? 1 : 0, static_cast<unsigned long long>(frameId)); return false; }
  if (frameIdHighWater_ == std::numeric_limits<std::uint64_t>::max()) return false;
  if (frameId <= frameIdHighWater_) return false;
  frameIdHighWater_ = frameId;
  if (runtimeSceneHost_ == nullptr || sceneCoordinator_ == nullptr ||
      activeSurfaceProvider() == nullptr) { AXIOM_ANDROID_DIAG("present reject missing deps"); return false; }
  if (!restoredFrameReadable() && !themeSceneReady() && !recoverHistoryScene()) { AXIOM_ANDROID_DIAG("present reject scene generation"); return false; }
  const auto semanticGeneration = semanticGeneration_.current();
  const auto viewport = viewportController_->state();
  const float zoom = viewport.scale > 0.0F && std::isfinite(viewport.scale)
      ? viewport.scale : 1.0F;
  const float centerX = surface_.logicalWidth * 0.5F;
  const float centerY = surface_.logicalHeight * 0.5F;
  // Visibility queries are expressed in world space, while the platform
  // surface bounds are view-space pixels.  Convert all four view corners
  // through the inverse camera transform before querying the Scene.  Using
  // {0,0,width,height} here silently drops strokes whose entire world-space
  // bounds are outside that screen-space rectangle (the Android "only lines
  // crossing the centre become canonical" symptom).
  const auto viewToWorld = [&](float viewX, float viewY) {
    return foundation::WorldPoint{
        (viewX - viewport.translationX) / zoom,
        (viewY - viewport.translationY) / zoom};
  };
  const std::array<foundation::WorldPoint, 4> worldCorners{
      viewToWorld(0.0F, 0.0F), viewToWorld(surface_.logicalWidth, 0.0F),
      viewToWorld(0.0F, surface_.logicalHeight),
      viewToWorld(surface_.logicalWidth, surface_.logicalHeight)};
  foundation::WorldRect worldViewport{worldCorners[0].x, worldCorners[0].y,
                                      worldCorners[0].x, worldCorners[0].y};
  for (std::size_t i = 1; i < worldCorners.size(); ++i) {
    worldViewport.left = std::min(worldViewport.left, worldCorners[i].x);
    worldViewport.top = std::min(worldViewport.top, worldCorners[i].y);
    worldViewport.right = std::max(worldViewport.right, worldCorners[i].x);
    worldViewport.bottom = std::max(worldViewport.bottom, worldCorners[i].y);
  }
  const render::FrameState requestedFrame{
      viewId_,
      render::CameraState{foundation::WorldPoint{
                              (centerX - viewport.translationX) / zoom,
                              (centerY - viewport.translationY) / zoom},
                          zoom, 0.0F,
                              render::CameraGeneration{cameraGeneration()}},
      // ReferenceDrawList's clip is a view-space contract in the current
      // renderer authority. Keep it covering the physical target; the
      // camera above carries the actual pinch transform.
      worldViewport,
       render::SurfaceMetrics{surface_.logicalWidth, surface_.logicalHeight,
                             surface_.width, surface_.height,
                             surface_.devicePixelRatio, surface_.displayScale},
      semanticGeneration, runtimeSceneHost_->revision(),
      render::SurfaceGeneration{surface_.generation},
       render::MetricsGeneration{surface_.metricsGeneration}, render::FrameId{frameId},
      foundation::WorldRect{0.0F, 0.0F, surface_.logicalWidth,
                            surface_.logicalHeight}};
  const auto textState=interaction_->textSession()?interaction_->textSession()->read():runtime::TextEditorSnapshot{};
  const bool retainDemand=platformPresentationDeferred_ &&
      !creationActive() &&
      !selectionTransformActive() && !regionSelectionActive() && !imageCropPresentation_ &&
      !appearanceSession_ && !tableResize_ && brushSessions_.empty() && eraserTraces_.empty() &&
      textState.phase==runtime::TextPhase::kClosed;
  const auto sameDemand=[&](const render::FrameState& a,const render::FrameState& b){
    return a.viewId==b.viewId && a.camera==b.camera && a.worldViewport==b.worldViewport &&
      a.metrics==b.metrics && a.sceneGeneration==b.sceneGeneration && a.sceneReadToken==b.sceneReadToken &&
      a.surfaceGeneration==b.surfaceGeneration && a.metricsGeneration==b.metricsGeneration && a.viewportClip==b.viewportClip;
  };
  if(!retainDemand || !exactDemand_ || exactDemandProvider_!=activeSurfaceProvider() ||
     exactDemandDocument_!=documentId_ || exactDemandResourceEpoch_!=presentationResourceEpoch_ ||
     exactDemandSelectionRevision_!=selection_.revision() ||
     !sameDemand(exactDemand_->frame,requestedFrame) || exactDemand_->background!=foundation::boardBackground(boardColorMode_, documentBackground()))
    exactDemand_.reset();
  // Unsubmitted work retains its original identity and canonical byte digest.
  // Attempts consume new high-water IDs, but no new logical frame is invented.
  const auto& frame=exactDemand_?exactDemand_->frame:requestedFrame;
  if(exactDemand_)AXIOM_FRAME_TIMING_ADD(exact_demand_reuse,1);
  const render::RuntimeFrameCapture canonicalCapture{
      {frame.viewId, frame.frameId, frame.sceneReadToken.value(),
       frame.sceneGeneration.value(), frame.surfaceGeneration, frame.metricsGeneration},
      frame.metrics, render::FrameRole::kCanonical};
  const auto buildDemand=[&]() -> std::shared_ptr<const render::FramePlan> {
  AXIOM_FRAME_TIMING_SCOPE(visibilityTiming,visibility);
  auto visibility = render::VisibilityResolver::resolve(
      frame, *runtimeSceneHost_, sceneCoordinator_->runtimeScene());
  AXIOM_FRAME_TIMING_END(visibilityTiming);
  if (!visibility) { AXIOM_ANDROID_DIAG("present visibility failed"); return {}; }
  // A selected object can be dragged into view from outside the canonical
  // visibility set. Extend only this view's transient traversal, never Scene.
  const auto transientObject = imageCropPresentation_ ? imageCropPresentation_->id : selection_.primary();
  if ((transformDrag_.active() || imageCropPresentation_) &&
      std::find(visibility.value().backToFront.begin(),visibility.value().backToFront.end(),
                transientObject)==visibility.value().backToFront.end() &&
      sceneCoordinator_->runtimeScene().find(transientObject)) {
    auto& ids=visibility.value().backToFront;
    ids.push_back(transientObject);
    std::sort(ids.begin(),ids.end(),[&](auto a,auto b) {
      return runtimeTraversalLess(*sceneCoordinator_->runtimeScene().find(a),
                                  *sceneCoordinator_->runtimeScene().find(b));
    });
    visibility.value().visibleRecords=ids.size();
  }
  if (transformDrag_.active()) {
    auto& ids = visibility.value().backToFront;
    const auto* hierarchyRoot=sceneCoordinator_->runtimeScene().find(selection_.primary());
    for (const auto& candidate : sceneCoordinator_->runtimeScene().records()) {
      if ((!candidate.placement.parent_id || *candidate.placement.parent_id != selection_.primary()) &&
          !(hierarchyRoot&&hierarchyRoot->hierarchyOrder!=0)) continue;
      if (std::find(ids.begin(), ids.end(), candidate.objectId) == ids.end()) ids.push_back(candidate.objectId);
    }
    std::sort(ids.begin(), ids.end(), [&](auto a, auto b) {
      return runtimeTraversalLess(*sceneCoordinator_->runtimeScene().find(a), *sceneCoordinator_->runtimeScene().find(b));
    });
    visibility.value().visibleRecords = ids.size();
  }
  if (transformDrag_.active() && !editingMultiInitial_.empty()) {
    auto& ids = visibility.value().backToFront;
    for (const auto& candidate : sceneCoordinator_->runtimeScene().records()) {
      auto object = candidate.objectId;
      bool descendant = false;
      for (std::size_t depth = 0; depth <= semanticObjects_.size(); ++depth) {
        if (std::any_of(editingMultiInitial_.begin(), editingMultiInitial_.end(),
                        [&](const auto& root) { return root.first == object; })) { descendant = true; break; }
        const auto* record = semanticObjects_.find(object);
        if (!record || !record->placement.parent_id) break;
        object = *record->placement.parent_id;
      }
      if (descendant && std::find(ids.begin(), ids.end(), candidate.objectId) == ids.end()) ids.push_back(candidate.objectId);
    }
    std::sort(ids.begin(), ids.end(), [&](auto a, auto b) {
      return runtimeTraversalLess(*sceneCoordinator_->runtimeScene().find(a), *sceneCoordinator_->runtimeScene().find(b));
    });
    visibility.value().visibleRecords = ids.size();
  }
  if(appearanceSession_&&appearanceSessionCurrent()){
    auto& ids=visibility.value().backToFront;
    for(const auto& o:appearanceSession_->after)if(sceneCoordinator_->runtimeScene().find(o.id)&&std::find(ids.begin(),ids.end(),o.id)==ids.end())ids.push_back(o.id);
    if(appearanceSession_->routingChanged)for(const auto& record:sceneCoordinator_->runtimeScene().records())if(record.kind==semantic::ObjectKind::kConnector&&std::find(ids.begin(),ids.end(),record.objectId)==ids.end())ids.push_back(record.objectId);
    std::sort(ids.begin(),ids.end(),[&](auto a,auto b){return runtimeTraversalLess(*sceneCoordinator_->runtimeScene().find(a),*sceneCoordinator_->runtimeScene().find(b));});visibility.value().visibleRecords=ids.size();
  }
  AXIOM_FRAME_TIMING_SCOPE(referenceTiming,reference_build);
  foundation::ObjectId placeholderTarget = singleSelectionAffordances()?selection_.primary():foundation::ObjectId{};
  if (textState.phase != runtime::TextPhase::kClosed && !textState.token.object.isZero())
    placeholderTarget = textState.token.object;
  // A visible shape's editor affordance below always replaces its paint
  // command and discards the original serialization. Build the same complete
  // traversal without encoding it in that case only.
  const auto& scene = sceneCoordinator_->runtimeScene();
  const auto* placeholder = !placeholderTarget.isZero() && textLayoutService_
      ? scene.find(placeholderTarget) : nullptr;
  const auto& ordered = visibility.value().backToFront;
  const bool replacesLabel = placeholder &&
      std::holds_alternative<semantic::ShapeContent>(placeholder->content.get()) &&
      std::find(ordered.begin(), ordered.end(), placeholderTarget) != ordered.end();
  auto references = replacesLabel
      ? render::DirectReferenceSource::buildTransient(frame, visibility.value(), scene)
      : render::DirectReferenceSource::build(frame, visibility.value(), scene);
  AXIOM_FRAME_TIMING_END(referenceTiming);
  AXIOM_FRAME_TIMING_SCOPE(adaptTiming,presentation_adapt);
  if (!references) { AXIOM_ANDROID_DIAG("present references failed"); return {}; }
  applyAppearancePreview(references.value());
  applyEndpointPreview(references.value());
  if (transformDrag_.active()) for(auto& entry:references.value().entries) {
    if(entry.record.kind!=semantic::ObjectKind::kConnector)continue;
    const auto* object=semanticObjects_.find(entry.record.objectId);
    // Obstacle motion is provisional until release. Only moved connectors or
    // attached targets need a different route in the drag preview.
    if (!object || !connectorFollowsTransformPreview(*object)) continue;
    const auto route=previewConnectorGeometry(*object);
    const auto bounds=scene::computeBounds(*object,nullptr,&route);
    entry.record.derivedGeometry=route;entry.record.geometryBounds=bounds.geometry;
    entry.record.visualBounds=bounds.visual;entry.record.worldBounds=bounds.world;
    G5_OBSERVE(g5::Kind::Counter,g5::Tag::reference_encode,false,2,references.value().canonicalBytes.size());
    references.value().canonicalBytes.clear();references.value().digest.clear();
  }
  // Sticky text follows the Shape label presentation path: the parent owns
  // the clipped text and expand affordance for this frame. The semantic
  // RichText child remains canonical, but is suppressed from drawing here so
  // it cannot drift or produce a second, misplaced button.
  if (textLayoutService_) {
    for (auto& parentEntry : references.value().entries) {
      const auto* sticky = std::get_if<semantic::StickyContent>(&parentEntry.record.content.get());
      if (parentEntry.record.kind != semantic::ObjectKind::kSticky || sticky == nullptr) continue;
      const semantic::RichTextContent* richContent = nullptr;
      render::ReferenceTraversalEntry* childEntryPtr = nullptr;
      for (auto& childEntry : references.value().entries) {
        if (childEntry.record.kind != semantic::ObjectKind::kRichText ||
            !childEntry.record.placement.parent_id ||
            *childEntry.record.placement.parent_id != parentEntry.record.objectId) continue;
        richContent = std::get_if<semantic::RichTextContent>(&childEntry.record.content.get());
        childEntryPtr = &childEntry;
        break;
      }
      if (richContent == nullptr) {
        for (const auto& object : semanticObjects_.allObjects()) {
          if (object.kind != semantic::ObjectKind::kRichText || !object.placement.parent_id ||
              *object.placement.parent_id != parentEntry.record.objectId) continue;
          richContent = std::get_if<semantic::RichTextContent>(&object.content);
          break;
        }
      }
      if (richContent == nullptr) continue;
      const auto layout = textLayoutService_->resolveStickyLabel(
          parentEntry.record.objectId, *richContent, *sticky, true, parentEntry.record.transform);
      parentEntry.command = render::StickyReferenceCommand{
          *sticky, layout, singleSelectionAffordances() && selection_.primary() == parentEntry.record.objectId};
      if (childEntryPtr != nullptr) childEntryPtr->command = render::GroupReferenceCommand{};
      G5_OBSERVE(g5::Kind::Counter,g5::Tag::reference_encode,false,2,references.value().canonicalBytes.size());
    references.value().canonicalBytes.clear();
      references.value().digest.clear();
    }
  }
  // The copy belongs to this frame only. Canonical storage and the shared
  // RuntimeScene retain their original records throughout a drag.
  for (auto& entry: references.value().entries) {
    if (const auto* transform=transformOverrides_.find(entry.record.objectId)) {
      entry.record.transform=*transform;
      entry.record.worldBounds=transformedBounds(entry.record.visualBounds,*transform);
      G5_OBSERVE(g5::Kind::Basis,g5::Tag::transient,true,g5::word(entry.record.objectId,0),g5::word(entry.record.objectId,1),frameId,cameraGeneration(),g5::bits(transform->a),g5::bits(transform->b),g5::bits(transform->c),g5::bits(transform->d),g5::bits(transform->tx),g5::bits(transform->ty),sceneRevision(),semanticGeneration_.current().value());
      if (textLayoutService_) {
        if (const auto* shape = std::get_if<semantic::ShapeContent>(&entry.record.content.get())) {
          const auto layout = textLayoutService_->resolveShape(
              entry.record.objectId, *shape, entry.record.transform,
              entry.record.objectId == selection_.primary());
          entry.record.textLayout = layout;
          entry.command = render::ShapeReferenceCommand{*shape, layout,
              entry.record.objectId == selection_.primary()};
        }
      }
      // Canonical digest/encoding does not describe transient editor pixels.
      G5_OBSERVE(g5::Kind::Counter,g5::Tag::reference_encode,false,2,references.value().canonicalBytes.size());
    references.value().canonicalBytes.clear();
      references.value().digest.clear();
    } else if (!editingMultiInitial_.empty()) {
      previewMultiDescendant(entry.record);
    }
  }
  if (textLayoutService_) {
    for (auto& parentEntry : references.value().entries) {
      const auto* sticky = std::get_if<semantic::StickyContent>(&parentEntry.record.content.get());
      if (parentEntry.record.kind != semantic::ObjectKind::kSticky || sticky == nullptr) continue;
      const semantic::RichTextContent* richContent = nullptr;
      render::ReferenceTraversalEntry* childEntryPtr = nullptr;
      for (auto& childEntry : references.value().entries) {
        if (childEntry.record.kind != semantic::ObjectKind::kRichText ||
            !childEntry.record.placement.parent_id ||
            *childEntry.record.placement.parent_id != parentEntry.record.objectId) continue;
        richContent = std::get_if<semantic::RichTextContent>(&childEntry.record.content.get());
        childEntryPtr = &childEntry;
        break;
      }
      if (richContent == nullptr) {
        for (const auto& object : semanticObjects_.allObjects()) {
          if (object.kind != semantic::ObjectKind::kRichText || !object.placement.parent_id ||
              *object.placement.parent_id != parentEntry.record.objectId) continue;
          richContent = std::get_if<semantic::RichTextContent>(&object.content);
          break;
        }
      }
      if (richContent == nullptr) continue;
      const auto layout = textLayoutService_->resolveStickyLabel(
          parentEntry.record.objectId, *richContent, *sticky, true, parentEntry.record.transform);
        parentEntry.command = render::StickyReferenceCommand{
            *sticky, layout, singleSelectionAffordances() && selection_.primary() == parentEntry.record.objectId};
      if (childEntryPtr != nullptr) childEntryPtr->command = render::GroupReferenceCommand{};
      G5_OBSERVE(g5::Kind::Counter,g5::Tag::reference_encode,false,2,references.value().canonicalBytes.size());
    references.value().canonicalBytes.clear();
      references.value().digest.clear();
    }
  }

  if (!placeholderTarget.isZero() && textLayoutService_) {
    const auto selected = std::find_if(references.value().entries.begin(), references.value().entries.end(),
        [&](const auto& entry) { return entry.record.objectId == placeholderTarget; });
    if (selected != references.value().entries.end()) {
      const auto* shape = std::get_if<semantic::ShapeContent>(&selected->record.content.get());
      if (shape != nullptr) {
        const semantic::RichTextContent empty{};
        const auto& label = shape->label ? *shape->label : empty;
        const auto layout = textLayoutService_->resolveShapeLabel(
            selected->record.objectId, label, *shape, selected->record.transform, true);
        selected->record.textLayout = layout;
        selected->command = render::ShapeReferenceCommand{*shape, layout, true};
        G5_OBSERVE(g5::Kind::Counter,g5::Tag::reference_encode,false,2,references.value().canonicalBytes.size());
    references.value().canonicalBytes.clear();
        references.value().digest.clear();
      }
      if (const auto* sticky = std::get_if<semantic::StickyContent>(&selected->record.content.get())) {
        const auto allObjects = semanticObjects_.allObjects();
        const bool hasChild = std::any_of(allObjects.begin(), allObjects.end(), [&](const auto& candidate) {
              return candidate.kind == semantic::ObjectKind::kRichText &&
                  candidate.placement.parent_id && *candidate.placement.parent_id == selected->record.objectId;
            });
        if (!hasChild) {
          const semantic::RichTextContent empty{};
          const auto stickyLayout = textLayoutService_->resolveStickyLabel(
              selected->record.objectId, empty, *sticky, true, selected->record.transform);
          selected->command = render::StickyReferenceCommand{*sticky, stickyLayout, true};
          G5_OBSERVE(g5::Kind::Counter,g5::Tag::reference_encode,false,2,references.value().canonicalBytes.size());
    references.value().canonicalBytes.clear();
          references.value().digest.clear();
        }
      }
    }
  }
  if(textLayoutService_)for(auto& entry:references.value().entries)if(auto* table=std::get_if<semantic::TableContent>(&entry.record.content.get())){
    if(tableResize_&&entry.record.objectId==tableResize_->object){entry.record.content.update([&](auto& content){auto* editable=std::get_if<semantic::TableContent>(&content);auto& axes=tableResize_->column.isZero()?editable->rows:editable->columns;const auto id=tableResize_->column.isZero()?tableResize_->row:tableResize_->column;for(auto& a:axes)if(a.id==id)a.size=tableResize_->preview;for(std::size_t i=0;i<editable->cells.size();++i)editable->cells[i].text.layout=semantic::RichTextLayout{editable->columns[i%editable->columns.size()].size-12};});table=std::get_if<semantic::TableContent>(&entry.record.content.get());}
    entry.record.textLayout=textLayoutService_->resolveTable(entry.record.objectId,*table);entry.command=render::TableReferenceCommand{scene::ImmutableValue<semantic::TableContent>::alias(entry.record.content),entry.record.textLayout};
  }
  for(auto& entry:references.value().entries)if(auto* command=std::get_if<render::TableReferenceCommand>(&entry.command);command&&selectedObjectCount()==1&&entry.record.objectId==selection_.primary())command->activeCell=semantic::tableCellIndex(command->content,tableRow_,tableColumn_);
  if (interaction_->textSession() && textLayoutService_) {
    if (const auto object = textPresentation()) {
      if(const auto* table=std::get_if<semantic::TableContent>(&object->content))for(auto& entry:references.value().entries)if(entry.record.objectId==object->id){entry.record.content=*table;entry.record.textLayout=textLayoutService_->resolveTable(object->id,*table);entry.command=render::TableReferenceCommand{scene::ImmutableValue<semantic::TableContent>::alias(entry.record.content),entry.record.textLayout};}

      const semantic::RichTextContent* content = std::get_if<semantic::RichTextContent>(&object->content);
      const semantic::ShapeContent* shape = std::get_if<semantic::ShapeContent>(&object->content);
      if (shape != nullptr && shape->label.has_value()) content = &*shape->label;
      if (content != nullptr) {
        std::shared_ptr<const text::TextLayoutSnapshot> layout;
        if (shape != nullptr) {
          layout = textLayoutService_->resolveShapeLabel(object->id, *content, *shape,
                                                         object->transform, true);
        } else if (object->kind == semantic::ObjectKind::kRichText && object->placement.parent_id) {
          const auto* parent = semanticObjects_.find(*object->placement.parent_id);
          if (parent != nullptr) {
            if (const auto* sticky = std::get_if<semantic::StickyContent>(&parent->content))
              layout = textLayoutService_->resolveStickyLabel(object->id, *content, *sticky, true,
                                                              object->transform);
          }
          if (!layout) layout = textLayoutService_->resolve(object->id, *content);
        } else {
          layout = textLayoutService_->resolve(object->id, *content);
        }
        if (layout->diagnostics.empty()) {
          render::ReferenceTraversalEntry entry{};
          entry.record.objectId = object->id;
          entry.record.kind = object->kind;
          entry.record.kindVersion = object->kind_version;
          entry.record.transform = object->transform;
          entry.record.properties = object->properties;
          entry.record.eraseMasks = object->erase_masks;
          entry.record.derivedGeometry = canvas::scene::deriveGeometry(*object);
          entry.record.content = object->content;
          entry.record.textLayout = layout;
          entry.record.placement = object->placement;
          const auto bounds = canvas::scene::computeBounds(
              *object, object->kind == semantic::ObjectKind::kRichText ? layout.get() : nullptr);
          entry.record.geometryBounds = bounds.geometry;
          entry.record.visualBounds = bounds.visual;
          entry.record.worldBounds = bounds.world;
          if (shape != nullptr && shape->label.has_value())
            entry.command = render::ShapeReferenceCommand{*shape, layout, true};
      else if (object->kind == semantic::ObjectKind::kRichText && object->placement.parent_id) {
        const auto* parent = semanticObjects_.find(*object->placement.parent_id);
        const bool stickyChild = parent != nullptr && parent->kind == semantic::ObjectKind::kSticky;
        if (stickyChild) {
          auto existingParent = std::find_if(references.value().entries.begin(),
              references.value().entries.end(), [&](const auto& value) {
                return value.record.objectId == *object->placement.parent_id;
              });
          if (existingParent != references.value().entries.end()) {
            const auto& sticky = std::get<semantic::StickyContent>(parent->content);
            existingParent->command = render::StickyReferenceCommand{
                sticky, layout, singleSelectionAffordances() && selection_.primary() == existingParent->record.objectId};
            G5_OBSERVE(g5::Kind::Counter,g5::Tag::reference_encode,false,2,references.value().canonicalBytes.size());
    references.value().canonicalBytes.clear();
            references.value().digest.clear();
            entry.command = render::GroupReferenceCommand{};
          }
        }
        entry.command = render::RichTextReferenceCommand{*content, layout, stickyChild, stickyChild};
      }
          else
            entry.command = render::RichTextReferenceCommand{*content, layout};
          auto& entries = references.value().entries;
          const auto existing = std::find_if(entries.begin(), entries.end(),
              [&](const auto& value) { return value.record.objectId == object->id; });
          if (existing != entries.end()) *existing = std::move(entry);
          else entries.push_back(std::move(entry));
          G5_OBSERVE(g5::Kind::Counter,g5::Tag::reference_encode,false,2,references.value().canonicalBytes.size());
    references.value().canonicalBytes.clear();
          references.value().digest.clear();
        }
      }
    }
  }
  if (imageCropPresentation_) {
    for (auto& entry : references.value().entries) {
      if (entry.record.objectId != imageCropPresentation_->id) continue;
      entry.record.content = imageCropPresentation_->content;
      const auto bounds = canvas::scene::computeBounds(*imageCropPresentation_);
      entry.record.geometryBounds = bounds.geometry;
      entry.record.visualBounds = bounds.visual;
      entry.record.worldBounds = bounds.world;
      entry.command = render::ImageReferenceCommand{
          std::get<semantic::ImageContent>(imageCropPresentation_->content), true};
      G5_OBSERVE(g5::Kind::Counter,g5::Tag::reference_encode,false,2,references.value().canonicalBytes.size());
    references.value().canonicalBytes.clear();
      references.value().digest.clear();
    }
  }
  // Final Sticky/Shape-equivalent presentation pass. Text-session rendering
  // above may reinsert the canonical RichText child; collapse it back into
  // the Sticky parent immediately before planning so canonical and transient
  // frames have identical pixels and affordance hit geometry.
  if (textLayoutService_) {
    for (auto& parentEntry : references.value().entries) {
      const auto* sticky = std::get_if<semantic::StickyContent>(&parentEntry.record.content.get());
      if (parentEntry.record.kind != semantic::ObjectKind::kSticky || sticky == nullptr) continue;
      for (auto& childEntry : references.value().entries) {
        if (childEntry.record.kind != semantic::ObjectKind::kRichText ||
            !childEntry.record.placement.parent_id ||
            *childEntry.record.placement.parent_id != parentEntry.record.objectId) continue;
        const auto* rich = std::get_if<semantic::RichTextContent>(&childEntry.record.content.get());
        if (rich == nullptr) continue;
        const auto layout = textLayoutService_->resolveStickyLabel(
            childEntry.record.objectId, *rich, *sticky, true, parentEntry.record.transform);
      parentEntry.command = render::StickyReferenceCommand{
          *sticky, layout, singleSelectionAffordances() && selection_.primary() == parentEntry.record.objectId};
        childEntry.command = render::GroupReferenceCommand{};
        G5_OBSERVE(g5::Kind::Counter,g5::Tag::reference_encode,false,2,references.value().canonicalBytes.size());
    references.value().canonicalBytes.clear();
        references.value().digest.clear();
        break;
      }
    }
  }
  applyContainerPreview(references.value());
  applySectionTitleEditor(references.value());
  AXIOM_FRAME_TIMING_END(adaptTiming);
  auto plan = render::FramePlanBuilder::buildShared(frame, std::move(references.value()),
      semanticObjects_.documentBackground(), transparentCanvas_, false, boardColorMode_);
  if (!plan) { AXIOM_ANDROID_DIAG("present plan failed"); return {}; }
  return std::move(plan.value());
  };
  const auto plan=exactDemand_?exactDemand_:buildDemand();
  if(!plan)return false;
  if(retainDemand){
    exactDemand_=plan;exactDemandProvider_=activeSurfaceProvider();exactDemandDocument_=documentId_;
    exactDemandResourceEpoch_=presentationResourceEpoch_;
    exactDemandSelectionRevision_=selection_.revision();
  }
  const bool connectorCreation = creationMode_ &&
      (creationPreset_ == CreationPreset::kLine || creationPreset_ == CreationPreset::kArrow);
  if (selectionMode_ || connectorCreation || panTool_) (void)renderSelectionOverlay();
  if (creationActive() && creationPreview().valid) {
    if (!selectionView_) selectionView_ = std::make_unique<render::RenderViewRuntime>(frame);
    std::vector<render::SnapGuideGeometry> guides;
    for (const auto& guide : creationPreview().guides) {
      const auto screen = [&](float x, float y) {
        return render::ScreenPoint{x * zoom + viewport.translationX, y * zoom + viewport.translationY};
      };
      if (guide.axis == interaction::SnapGuideAxis::kVertical)
        guides.push_back({render::SnapGuideAxis::kVertical, screen(guide.position, guide.spanStart),
                         screen(guide.position, guide.spanEnd)});
      else guides.push_back({render::SnapGuideAxis::kHorizontal, screen(guide.spanStart, guide.position),
                            screen(guide.spanEnd, guide.position)});
    }
    auto previewRecord = creationPreview().record;
    if (auto* connector = std::get_if<semantic::ConnectorContent>(&previewRecord.content)) {
      if (std::holds_alternative<semantic::AttachedEndpoint>(connector->start.value))
        connector->start.value = semantic::FreePointEndpoint{{creationPreview().start.x,
                                                               creationPreview().start.y}};
      if (std::holds_alternative<semantic::AttachedEndpoint>(connector->end.value))
        connector->end.value = semantic::FreePointEndpoint{{creationPreview().end.x,
                                                             creationPreview().end.y}};
    }
    const auto route = previewRecord.kind == semantic::ObjectKind::kConnector
        ? std::optional(previewConnectorGeometry(creationPreview().record)) : std::nullopt;
    selectionView_->editingOverlay().setCreationPreview(previewRecord, guides, route);
  } else if (!selectionMode_ && !panTool_ && !(creationMode_ &&
      (creationPreset_ == CreationPreset::kLine || creationPreset_ == CreationPreset::kArrow))) {
    selectionView_.reset();
  }
  if(validCreationHover()) {
    if(!selectionView_)selectionView_=std::make_unique<render::RenderViewRuntime>(frame);
    installCreationHover(selectionView_->editingOverlay());
  } else if(selectionView_)selectionView_->editingOverlay().clearCreationHover();
  if(connectorHover_ || creationActive() || endpointDrag_) {
    if(!selectionView_)selectionView_=std::make_unique<render::RenderViewRuntime>(frame);
    connectorFeedback(selectionView_->editingOverlay());
    if(const auto* sibling=quickConnectorSibling())
      selectionView_->editingOverlay().setCreationHover({*sibling,std::nullopt,std::nullopt});
  }
  if(textState.phase!=runtime::TextPhase::kClosed){
    selectionView_=std::make_unique<render::RenderViewRuntime>(frame);
    const auto geometry=textGeometry({1,viewId_.value(),surface_.metricsGeneration,surface_.generation});
    if(geometry.available){selectionView_->editingOverlay().textCaret=geometry.caret;selectionView_->editingOverlay().textSelection=geometry.selection;}
    selectionView_->editingOverlay().textCaretVisible = textCaretVisible_;
    selectionView_->editingOverlay().textBox = textEditingBox();
  }
  if (textCreation_) {
    selectionView_=std::make_unique<render::RenderViewRuntime>(frame);
    selectionView_->editingOverlay().textBox=textEditingBox();
  }
  freezeDisplayRoster(*plan);
  render::RenderPreparationBudget preparation{};
  // V4 contours can finish many cheap groups inside the same time/coverage
  // allowance. Keep per-group checkpoints without a two-groups-per-RAF floor.
  preparation.maxGroups=64;
  const auto rendered = skiaRenderer_.renderFrame(*activeSurfaceProvider(), *plan,
      selectionOverlay(), platformPresentationDeferred_ ? &preparation : nullptr);
  AXIOM_IF_EVENT("nc_render role=canonical semantic=%llu scene=%llu camera=%llu frame=%llu code=%u max_groups=%llu reason=%s",(unsigned long long)semanticGeneration.value(),(unsigned long long)sceneRevision(),(unsigned long long)cameraGeneration(),(unsigned long long)plan->frame.frameId.value(),unsigned(rendered.code),(unsigned long long)preparation.maxGroups,rendered.message.c_str());
  if (rendered.code != render::BackendSubmissionCode::kAccepted) {
    canonicalPresentationRetryable_ = rendered.code == render::BackendSubmissionCode::kRetry;
    AXIOM_FRAME_TIMING_OUTCOME(canonicalPresentationRetryable_?"retry":"rejected");
    if (canonicalPresentationRetryable_) {
      canonicalPresentationDirty_ = true;
      // A restored board can take many opportunities to show its first
      // frame. Prepare one offscreen material step between Metal retries,
      // before the user can start writing on the first visible frame.
      if (!lastSubmittedCanonicalFrameState_ && !lastPresentedCanonicalFrameState_ &&
          activeSurfaceProvider()->describe().backend == render::RenderTargetBackend::kMetal)
        (void)serviceIdleBrushPreview();
    } else exactDemand_.reset();
    AXIOM_ANDROID_DIAG("present skia failed: %s framegen=%llu providergen=%llu",
                       rendered.message.c_str(),
                       static_cast<unsigned long long>(frame.surfaceGeneration.value()),
                       static_cast<unsigned long long>(activeSurfaceProvider()->generation()));
    return false;
  }
  recordSubmittedViewport(plan->referenceDrawList.worldToView);
  // The Web compositor sees both layers from this owner turn. Suppress the
  // local overlay once the accepted replacement includes the brush. Session
  // retirement still requires platform-qualified presentation feedback.
  // With a non-zero hold, leave opaque ink visible through the GPU
  // fence. Its per-stroke deadline starts at the matching presentation.
  if (activeSurfaceProvider()->describe().backend == render::RenderTargetBackend::kWebGL2 &&
      (brushPreviewHold().count() == 0 || inkAlpha_ < 1.0F || inkOpacity_ < 1.0F))
    coverBrushDisplays(*plan);
  exactDemand_.reset();
  // Publish the replacement identity only after the provider accepts it. A
  // busy backbuffer must not invalidate feedback for the last submitted
  // frame; successful newer submissions retain normal supersession rules.
  if (frameCoordinator_.request(canonicalCapture) != render::RuntimeFrameDisposition::kAccepted)
    return false;
  if (frameCoordinator_.submit(render::FrameRole::kCanonical, frame.frameId, false) !=
      render::RuntimeFrameDisposition::kAccepted) {
    AXIOM_ANDROID_DIAG("frame coordinator rejected canonical submit");
    return false;
  }
  const auto trackerSubmit = tracker_->submit(frame);
  if (trackerSubmit != render::PresentFeedbackDisposition::kSubmitted) { AXIOM_ANDROID_DIAG("present tracker submit failed code=%d framegen=%llu livegen=%llu metrics=%ux%u", static_cast<int>(trackerSubmit), static_cast<unsigned long long>(frame.surfaceGeneration.value()), static_cast<unsigned long long>(lifecycle_->current().surfaceGeneration.value()), frame.metrics.physicalWidth, frame.metrics.physicalHeight); return false; }
  // The renderer/provider submission is intentionally only a local submit
  // observation.  Physical presentation is reported later by the platform
  // through receivePlatformPresented(), with the exact frame identity and
  // independent PresentedFeedback evidence.  Keep the submitted frame bound
  // so stale or unrelated feedback cannot qualify it.
  submittedDisplayRoster_=exactDisplayRoster_;exactDisplayRoster_={};
  lastSubmittedCanonicalFrame_ = canonicalCapture.identity;
  lastSubmittedCanonicalFrameState_ = std::make_unique<render::FrameState>(frame);
  recordPresentation("canonical-submitted", pendingCanonicalIdentities_.size(), frameMs);
  ++canonicalFrameCount_;
  canonicalPresentationDirty_ = false;
  navigationActive_=false;navigationRequested_=false;navigationExactPreparation_=false;navigationCameraGeneration_=cameraGeneration();
  // Creation/selection overlays have no ARC handoff identity. Once their
  // replacement canonical frame has been accepted locally, retire them
  // immediately; brush previews remain gated by platform-qualified feedback
  // through pendingCanonicalIdentities_.
  if (pendingCanonicalIdentities_.empty() && transientOverlayHandoffPending_ &&
      !creationActive() && !selectionTransformActive() && !regionSelectionActive()) {
    (void)clearTransientOverlay();
  }
  // The deterministic local raster host has no separate platform feedback
  // channel. Preserve its established synchronous behavior while deferred
  // platform presenters remain gated by receivePlatformPresented().
  if (!platformPresentationDeferred_ && retirePreview &&
      !pendingCanonicalIdentities_.empty() && previewController_ != nullptr &&
      previewProvider_ != nullptr) {
    for (const auto& [pointer, handoff] : pendingCanonicalIdentities_) {
      static_cast<void>(pointer);
      (void)previewController_->cancelSession(handoff.session);
      (void)previewController_->retireSession(handoff.session, previewProvider_->generation());
    }
    pendingCanonicalIdentities_.clear();
    previewProvider_->setOverlayVisible(false);
  }
  // `retirePreview` remains source-compatible for existing callers, but it is
  // intentionally ignored here.  RuntimeFrameCoordinator can only qualify a
  // handoff after receivePlatformPresented() supplies matching platform facts.
  (void)retirePreview;
  AXIOM_FRAME_TIMING_OUTCOME("accepted");
  return true;
}

std::optional<render::RuntimeFrameIdentity>
CanvasEditingRuntime::lastSubmittedCanonicalFrame() const noexcept {
  return (historySceneReady() || restoredFrameReadable() || themeSceneReady()) ? lastSubmittedCanonicalFrame_ : std::nullopt;
}

bool CanvasEditingRuntime::receivePlatformPresented(
    const render::PresentedFeedback& feedback) noexcept {
  if (std::this_thread::get_id() != ownerThread_ || (!historySceneReady() && !restoredFrameReadable() && !themeSceneReady()) || lifecycle_ == nullptr ||
      tracker_ == nullptr || frameCoordinator_.capture(render::FrameRole::kCanonical) == nullptr ||
      !lastSubmittedCanonicalFrame_.has_value()) {
    return false;
  }
  const auto& identity = *lastSubmittedCanonicalFrame_;
  if (feedback.viewId != identity.viewId || feedback.frameId != identity.frameId ||
      feedback.surfaceGeneration != identity.surfaceGeneration ||
      feedback.metricsGeneration != identity.metricsGeneration) {
    return false;
  }
  if (feedback.outcome == render::PresentOutcome::kDropped &&
      feedback.evidence == render::PresentEvidenceKind::kPlatformQualified) {
    // A skipped drawable leaves the last displayed frame and the pending
    // editing handoffs in place. Reissue the current camera's exact demand.
    frameCoordinator_.invalidate(render::FrameRole::kCanonical);
    lastSubmittedCanonicalFrame_.reset();
    lastSubmittedCanonicalFrameState_.reset();
    submittedDisplayRoster_ = {};
    canonicalPresentationDirty_ = true;
    return true;
  }
  if (tracker_->receive(feedback) != render::PresentFeedbackDisposition::kPresented) {
    return false;
  }
  if (frameCoordinator_.receive({identity, render::FrameRole::kCanonical, true,
                                 render::RuntimePresentEvidence::kPlatformQualified}) !=
      render::RuntimeFrameDisposition::kAccepted) {
    return false;
  }
  const auto* capture = frameCoordinator_.capture(render::FrameRole::kCanonical);
  if (capture == nullptr) return false;
  const auto canonical = capture->identity;
  lastPresentedCanonicalFrame_ = canonical;
  lastPresentedCanonicalFrameState_ =
      std::make_unique<render::FrameState>(*lastSubmittedCanonicalFrameState_);
  recordPresentation("canonical-presented-platform-qualified", pendingCanonicalIdentities_.size(), 0.0);
  presentedSemanticGeneration_ = semantic::SemanticGeneration{canonical.sceneGeneration};
  presentedSurfaceGeneration_ = canonical.surfaceGeneration;
  presentedMetricsGeneration_ = canonical.metricsGeneration;
  bool brushPreviewQualified = false;
  {
    std::lock_guard providerLock(previewProviderMutex_);
    std::lock_guard previewLock(previewStateMutex_);
    if (previewController_ != nullptr && previewController_->active()) {
      const auto& previewState = previewController_->state();
      brushPreviewQualified = !previewState.dirty &&
          previewState.presentCount != 0U &&
          previewState.platformQualifiedRevision == previewState.contentRevision;
    }
  }
  const bool retire = frameCoordinator_.retirePreview(canonical) ||
      brushPreviewQualified;
  if (retire && semanticObjects_.size() != 0U) {
    std::lock_guard providerLock(previewProviderMutex_);
    std::lock_guard previewLock(previewStateMutex_);
    if (previewController_ != nullptr && previewController_->active()&&lastSubmittedCanonicalFrameState_->camera.generation.value()==cameraGeneration()) {
      std::vector<std::uint64_t> retired;
      for (const auto& [pointer, handoffIdentity] : pendingCanonicalIdentities_) {
    const auto* display=findDisplay(pointer,DisplayKind::kBrush);
    if(displayOwner_&&(!display||!display->sealed||display->semantic.value()!=canonical.sceneGeneration||display->surface!=canonical.surfaceGeneration.value()||display->metrics!=canonical.metricsGeneration.value()||display->resource!=presentationResourceEpoch_))continue;

        if (canonicalVisibilitySink_ != nullptr) {
          const auto handoff = canonicalVisibilitySink_->canonicalVisible(
              handoffIdentity, *lastSubmittedCanonicalFrameState_);
          if (handoff == ink::HandoffResult::kRejected) return false;
          if (handoff != ink::HandoffResult::kAccepted) continue;
        }
        if (!retirePresentedBrush(handoffIdentity.session)) {
          return false;
        }
        retired.push_back(pointer);
    if(auto* own=findDisplay(pointer,DisplayKind::kBrush)) {
      [[maybe_unused]] const auto& work=submittedDisplayRoster_.work;
      G5_OBSERVE(g5::Kind::Complete,g5::Tag::display_record,true,own->serial,0,work.runtime,work.lifetime,work.attachment,work.work,submittedDisplayRoster_.frame.frameId.value(),g5::word(own->operation,0),g5::word(own->operation,1),own->commit.runtime_epoch.value(),own->commit.ordinal.value());
      *own={};
    }
      }
      for (const auto pointer : retired) {
        pendingCanonicalIdentities_.erase(pointer);
      }
    }
  }
  // Selection transforms commit through the semantic history lane and do not
  // create a brush/ARC handoff identity. Retire their last transient frame
  // only after this canonical frame has been accepted, so the compositor
  // never exposes the old canonical position between pointer-up and redraw.
  if (retire && !cpuPendingBusy() && !previewActive() && !selectionTransformActive() && !creationActive() && !regionSelectionActive()) {
    (void)clearTransientOverlay();
  }
  if (retire && !cpuPendingBusy() && !previewActive() && transientOverlayHandoffPending_ && pendingCanonicalIdentities_.empty()) {
    (void)clearTransientOverlay();
  }
  lastSubmittedCanonicalFrame_.reset();
  lastSubmittedCanonicalFrameState_.reset();
  return true;
}

bool CanvasEditingRuntime::presentTransientOverlayFrame(std::uint64_t frameId, bool frameOpportunity) noexcept {
  G5_SCOPE(g5Scope,g5::Tag::transient,g5::Purpose::transient);
#if defined(AXIOM_G5_UR0_DIAGNOSTICS)
  if(g5::enabled())for(const auto& [pointer,trace]:eraserTraces_)g5::emit(g5::Kind::Basis,g5::Tag::eraser_revision,{pointer,trace.size(),cameraGeneration(),semanticGeneration_.current().value(),sceneRevision(),surface_.generation,surface_.metricsGeneration},true);
#endif

  // Deferred hosts consume only the latest transform at a display opportunity.
  // Pointer callbacks never build/rasterize a complete transient scene.
  if(platformPresentationDeferred_&&!frameOpportunity){transientOverlayDirty_=true;return true;}
  std::lock_guard renderLock(previewRenderMutex_);
  std::lock_guard providerLock(previewProviderMutex_);
  transientOverlayDirty_ = true;
  if (!surface_.available || frameId == 0U || previewProvider_ == nullptr ||
      runtimeSceneHost_ == nullptr || sceneCoordinator_ == nullptr ||
      (!creationActive() && !selectionTransformActive() && !regionSelectionActive() && !objectEraseFeedbackActive() && !partialEraseFeedbackActive() && !validCreationHover() && !connectorHover_ && selectionOverlay() == nullptr)) {
    return false;
  }
  if (frameIdHighWater_ == std::numeric_limits<std::uint64_t>::max()) return false;
  if (frameId <= frameIdHighWater_) return false;
  frameIdHighWater_ = frameId;
  if (!recoverHistoryScene()) return false;
  const auto viewport = viewportController_->state();
  const float zoom = viewport.scale > 0.0F && std::isfinite(viewport.scale)
      ? viewport.scale : 1.0F;
  const float centerX = surface_.logicalWidth * 0.5F;
  const float centerY = surface_.logicalHeight * 0.5F;
  const auto viewToWorld = [&](float viewX, float viewY) {
    return foundation::WorldPoint{
        (viewX - viewport.translationX) / zoom,
        (viewY - viewport.translationY) / zoom};
  };
  const std::array<foundation::WorldPoint, 4> worldCorners{
      viewToWorld(0.0F, 0.0F),
      viewToWorld(surface_.logicalWidth, 0.0F),
      viewToWorld(0.0F, surface_.logicalHeight),
      viewToWorld(surface_.logicalWidth, surface_.logicalHeight)};
  foundation::WorldRect worldViewport{worldCorners[0].x, worldCorners[0].y,
                                      worldCorners[0].x, worldCorners[0].y};
  for (std::size_t i = 1; i < worldCorners.size(); ++i) {
    worldViewport.left = std::min(worldViewport.left, worldCorners[i].x);
    worldViewport.top = std::min(worldViewport.top, worldCorners[i].y);
    worldViewport.right = std::max(worldViewport.right, worldCorners[i].x);
    worldViewport.bottom = std::max(worldViewport.bottom, worldCorners[i].y);
  }
  // Canonical and preview providers have independent generations. Validate
  // the transient plan against the provider it actually renders into.
  const bool drawsToCanvas = platformPresentationDeferred_ ||
      objectEraseFeedbackActive() || partialEraseFeedbackActive();
  auto* target = drawsToCanvas ? activeSurfaceProvider() : previewProvider_;
  if (target == nullptr) return false;
  const render::FrameState frame{
      viewId_,
      render::CameraState{foundation::WorldPoint{
                              (centerX - viewport.translationX) / zoom,
                              (centerY - viewport.translationY) / zoom},
                          zoom, 0.0F,
                          render::CameraGeneration{cameraGeneration()}},
      worldViewport,
       render::SurfaceMetrics{surface_.logicalWidth, surface_.logicalHeight,
                              surface_.width, surface_.height,
                              surface_.devicePixelRatio,
                              surface_.displayScale},
      semanticGeneration_.current(), runtimeSceneHost_->revision(),
      render::SurfaceGeneration{target->generation()},
       render::MetricsGeneration{surface_.metricsGeneration}, render::FrameId{frameId},
      foundation::WorldRect{0.0F, 0.0F, surface_.logicalWidth,
                            surface_.logicalHeight}};
  const render::RuntimeFrameCapture previewCapture{
      {frame.viewId, frame.frameId, frame.sceneReadToken.value(),
       frame.sceneGeneration.value(), frame.surfaceGeneration, frame.metricsGeneration},
      frame.metrics, render::FrameRole::kPreview};
  if (frameCoordinator_.request(previewCapture) != render::RuntimeFrameDisposition::kAccepted) return false;
  const auto completePreview = [&] {
    if (frameCoordinator_.submit(render::FrameRole::kPreview, frame.frameId, false) !=
        render::RuntimeFrameDisposition::kAccepted) return false;
    if (frameCoordinator_.receive({previewCapture.identity, render::FrameRole::kPreview,
                                   true, render::RuntimePresentEvidence::kApproximate}) !=
        render::RuntimeFrameDisposition::kAccepted) return false;
    transientOverlayDirty_ = false;
    return true;
  };
  const auto eraseIdentity = eraseDisplayIdentity();
  // Reproject the warm Metal overview before expanding a shared sweep into
  // per-object preview masks. Only a single erase can use this path because
  // other queued edits can change object placement, paint order or overlays.
  if (drawsToCanvas && target->describe().backend == render::RenderTargetBackend::kMetal &&
      eraseIdentity.contributionCount == 1 && !creationActive() && !selectionTransformActive() &&
      !regionSelectionActive() && !previewActive() && !validCreationHover() && !textCreation_ &&
      !connectorHover_ && transformOverrides_.empty() && !appearanceSession_ && !endpointDrag_ &&
      std::count_if(cpuPending_->slots.begin(), cpuPending_->slots.end(),
                    [](const auto& slot) { return bool(slot); }) == 1) {
    const auto slot = std::find_if(cpuPending_->slots.begin(), cpuPending_->slots.end(),
                                  [](const auto& value) { return bool(value); });
    const auto& intent = **slot;
    std::span<const foundation::WorldPoint> trace = intent.trace;
    if (!intent.serial) {
      const auto active = eraserTraces_.find(intent.session);
      if (active != eraserTraces_.end()) trace = active->second;
    }
    if (trace.size() == eraseIdentity.contributions.front().samples) {
      const auto empty = [&](const foundation::WorldRect& region) {
        const auto visible = runtimeSceneHost_->query(canvas::SceneQuery{region});
        return visible && visible.value().backToFront.empty();
      };
      const auto segment = [&](std::size_t i) {
        return partialEraseWorldSegment(trace[i], trace[std::min(i+1, trace.size()-1)], intent.radius);
      };
      if (skiaRenderer_.presentLiveEraseOverview(*target, frame,
          {zoom, viewport.translationX, viewport.translationY}, foundation::boardBackground(boardColorMode_, documentBackground()),
          eraseIdentity, selectionOverlay(), empty, segment,
          intent.frozenWorldHull ? &*intent.frozenWorldHull : nullptr)) {
        recordSubmittedViewport({zoom, 0, 0, zoom, viewport.translationX, viewport.translationY});
        return completePreview();
      }
      // Idle work stops during the gesture. Advance a missing backdrop on
      // each move while the regular transient renderer still shows the cut.
      if (!intent.serial && eraserTraces_.contains(intent.session)) {
        bool ignored = false;
        (void)serviceNavigationPresentation(std::chrono::steady_clock::now(), ignored, true);
      }
    }
  }
  auto visibility = render::VisibilityResolver::resolve(
      frame, *runtimeSceneHost_, sceneCoordinator_->runtimeScene());
  if (!visibility) return false;
  if (transformDrag_.active() &&sceneCoordinator_->runtimeScene().find(selection_.primary())&&
      std::find(visibility.value().backToFront.begin(), visibility.value().backToFront.end(),
                selection_.primary()) == visibility.value().backToFront.end()) {
    auto& ids = visibility.value().backToFront;
    ids.push_back(selection_.primary());
    std::sort(ids.begin(), ids.end(), [&](auto a, auto b) {
      return runtimeTraversalLess(*sceneCoordinator_->runtimeScene().find(a),
                                  *sceneCoordinator_->runtimeScene().find(b));
    });
    visibility.value().visibleRecords = ids.size();
  }
  if (transformDrag_.active()) {
    auto& ids = visibility.value().backToFront;
    const auto* hierarchyRoot=sceneCoordinator_->runtimeScene().find(selection_.primary());
    for (const auto& candidate : sceneCoordinator_->runtimeScene().records()) {
      if ((!candidate.placement.parent_id || *candidate.placement.parent_id != selection_.primary()) &&
          !(hierarchyRoot&&hierarchyRoot->hierarchyOrder!=0)) continue;
      if (std::find(ids.begin(), ids.end(), candidate.objectId) == ids.end())
        ids.push_back(candidate.objectId);
    }
    std::sort(ids.begin(), ids.end(), [&](auto a, auto b) {
      return runtimeTraversalLess(*sceneCoordinator_->runtimeScene().find(a),
                                  *sceneCoordinator_->runtimeScene().find(b));
    });
    visibility.value().visibleRecords = ids.size();
  }
  if (transformDrag_.active() && !editingMultiInitial_.empty()) {
    auto& ids = visibility.value().backToFront;
    for (const auto& candidate : sceneCoordinator_->runtimeScene().records()) {
      auto object = candidate.objectId;
      bool descendant = false;
      for (std::size_t depth = 0; depth <= semanticObjects_.size(); ++depth) {
        if (std::any_of(editingMultiInitial_.begin(), editingMultiInitial_.end(),
                        [&](const auto& root) { return root.first == object; })) { descendant = true; break; }
        const auto* record = semanticObjects_.find(object);
        if (!record || !record->placement.parent_id) break;
        object = *record->placement.parent_id;
      }
      if (descendant && std::find(ids.begin(), ids.end(), candidate.objectId) == ids.end()) ids.push_back(candidate.objectId);
    }
    std::sort(ids.begin(), ids.end(), [&](auto a, auto b) {
      return runtimeTraversalLess(*sceneCoordinator_->runtimeScene().find(a), *sceneCoordinator_->runtimeScene().find(b));
    });
    visibility.value().visibleRecords = ids.size();
  }
  if(appearanceSession_&&appearanceSessionCurrent()){
    auto& ids=visibility.value().backToFront;
    for(const auto& o:appearanceSession_->after)if(sceneCoordinator_->runtimeScene().find(o.id)&&std::find(ids.begin(),ids.end(),o.id)==ids.end())ids.push_back(o.id);
    if(appearanceSession_->routingChanged)for(const auto& record:sceneCoordinator_->runtimeScene().records())if(record.kind==semantic::ObjectKind::kConnector&&std::find(ids.begin(),ids.end(),record.objectId)==ids.end())ids.push_back(record.objectId);
    std::sort(ids.begin(),ids.end(),[&](auto a,auto b){return runtimeTraversalLess(*sceneCoordinator_->runtimeScene().find(a),*sceneCoordinator_->runtimeScene().find(b));});visibility.value().visibleRecords=ids.size();
  }
  AXIOM_FRAME_TIMING_SCOPE(transientReferenceTiming,reference_build);
  auto references = render::DirectReferenceSource::buildTransient(
      frame, visibility.value(), sceneCoordinator_->runtimeScene());
  AXIOM_FRAME_TIMING_END(transientReferenceTiming);
  if (!references) return false;
  applyAppearancePreview(references.value());
  applyEndpointPreview(references.value());
  {AXIOM_FRAME_TIMING_SCOPE(adaptTiming,presentation_adapt);
  if(!applyPendingPresentation(references.value()))return false;
  if(!applyPartialErasePreview(references.value()))return false;}
  const auto composeTransform = [](const semantic::Transform2D& parent,
                                   const semantic::Transform2D& child) {
    return semantic::Transform2D{
        parent.a * child.a + parent.c * child.b,
        parent.b * child.a + parent.d * child.b,
        parent.a * child.c + parent.c * child.d,
        parent.b * child.c + parent.d * child.d,
        parent.a * child.tx + parent.c * child.ty + parent.tx,
        parent.b * child.tx + parent.d * child.ty + parent.ty};
  };
  const auto selectedTransform = transformOverrides_.find(selection_.primary());
  const bool acquiringRegion = regionSelectionActive();
  for (auto& entry : references.value().entries) {
    const auto* transform = transformOverrides_.find(entry.record.objectId);
    // Region acquisition adds outlines without adding the primary shape's
    // single-object text affordance to an existing multi-selection.
    const bool selected = !acquiringRegion && entry.record.objectId == selection_.primary();
    if (transform) {
      entry.record.transform = *transform;
      entry.record.worldBounds = transformedBounds(entry.record.visualBounds, *transform);
    }
    if(transform)G5_OBSERVE(g5::Kind::Basis,g5::Tag::transient,true,g5::word(entry.record.objectId,0),g5::word(entry.record.objectId,1),frameId,cameraGeneration(),g5::bits(transform->a),g5::bits(transform->b),g5::bits(transform->c),g5::bits(transform->d),g5::bits(transform->tx),g5::bits(transform->ty),sceneRevision(),semanticGeneration_.current().value());
    if (!transform && !editingMultiInitial_.empty()) previewMultiDescendant(entry.record);
    if (editingMultiInitial_.empty() && selectedTransform && entry.record.placement.parent_id &&
        *entry.record.placement.parent_id == selection_.primary()) {
      // RuntimeScene records for RichText children are already projected into
      // the old parent world transform.  Recompose from the semantic child's
      // local transform, otherwise the old parent is applied twice and the
      // text visibly separates from Sticky while dragging.
      const auto* child = semanticObjects_.find(entry.record.objectId);
      entry.record.transform = child == nullptr
          ? composeTransform(*selectedTransform, entry.record.transform)
          : composeTransform(*selectedTransform, child->transform);
      if (entry.record.kind == semantic::ObjectKind::kRichText) {
        semantic::ObjectRecord childRecord{};
        childRecord.id = entry.record.objectId;
        childRecord.kind = entry.record.kind;
        childRecord.kind_version = entry.record.kindVersion;
        childRecord.placement = entry.record.placement;
        childRecord.transform = entry.record.transform;
        childRecord.content = entry.record.content;
        const auto bounds = scene::computeBounds(childRecord, entry.record.textLayout.get());
        entry.record.geometryBounds = bounds.geometry;
        entry.record.visualBounds = bounds.visual;
        entry.record.worldBounds = bounds.world;
      }
    }
    if (transformDrag_.active() && entry.record.kind == semantic::ObjectKind::kConnector) {
      const auto* connector = semanticObjects_.find(entry.record.objectId);
      if (connector && connectorFollowsTransformPreview(*connector)) {
        const auto route = previewConnectorGeometry(*connector);
        const auto bounds = scene::computeBounds(*connector, nullptr, &route);
        entry.record.derivedGeometry = route;
        entry.record.geometryBounds = bounds.geometry;
        entry.record.visualBounds = bounds.visual;
        entry.record.worldBounds = bounds.world;
      }
    }
    if (transform || selected) {
      if (textLayoutService_) {
        if (const auto* shape = std::get_if<semantic::ShapeContent>(&entry.record.content.get())) {
          const auto layout = textLayoutService_->resolveShape(
              entry.record.objectId, *shape, entry.record.transform, selected);
          entry.record.textLayout = layout;
          entry.command = render::ShapeReferenceCommand{*shape, layout, selected};
        }
      }
    }
  }
  // Apply the same Sticky-as-Shape presentation to the transient drag frame.
  // The parent entry already carries the temporary transform above, so the
  // label scale and button geometry must be rebuilt from that transform
  // before the preview renderer consumes the plan.
  if (textLayoutService_) {
    for (auto& parentEntry : references.value().entries) {
      const auto* sticky = std::get_if<semantic::StickyContent>(&parentEntry.record.content.get());
      if (parentEntry.record.kind != semantic::ObjectKind::kSticky || sticky == nullptr) continue;
      for (auto& childEntry : references.value().entries) {
        if (childEntry.record.kind != semantic::ObjectKind::kRichText ||
            !childEntry.record.placement.parent_id ||
            *childEntry.record.placement.parent_id != parentEntry.record.objectId) continue;
        const auto* rich = std::get_if<semantic::RichTextContent>(&childEntry.record.content.get());
        if (rich == nullptr) continue;
        const auto layout = textLayoutService_->resolveStickyLabel(
            childEntry.record.objectId, *rich, *sticky, true, parentEntry.record.transform);
        parentEntry.command = render::StickyReferenceCommand{
            *sticky, layout, singleSelectionAffordances() && selection_.primary() == parentEntry.record.objectId};
        childEntry.command = render::GroupReferenceCommand{};
        break;
      }
    }
  }
  applyContainerPreview(references.value());
  applySectionTitleEditor(references.value());
  if(objectEraseFeedbackActive()){
    for(auto& entry:references.value().entries)
      for(const auto& [pointer,ids]:objectEraseCandidates_){(void)pointer;if(ids.contains(entry.record.objectId)){entry.presentationOpacity=.2F;break;}}
  }
  const auto plan = render::FramePlanBuilder::buildShared(frame, std::move(references.value()),
      semanticObjects_.documentBackground(), transparentCanvas_, false, boardColorMode_);
  if (!plan) return false;
  const bool connectorCreation = creationMode_ &&
      (creationPreset_ == CreationPreset::kLine || creationPreset_ == CreationPreset::kArrow);
  if (selectionMode_ || connectorCreation || panTool_) (void)renderSelectionOverlay();
  if (creationActive() && creationPreview().valid) {
    if (!selectionView_) selectionView_ = std::make_unique<render::RenderViewRuntime>(frame);
    std::vector<render::SnapGuideGeometry> guides;
    for (const auto& guide : creationPreview().guides) {
      const auto screen = [&](float x, float y) {
        return render::ScreenPoint{x * zoom + viewport.translationX,
                                   y * zoom + viewport.translationY};
      };
      if (guide.axis == interaction::SnapGuideAxis::kVertical) {
        guides.push_back({render::SnapGuideAxis::kVertical,
                          screen(guide.position, guide.spanStart),
                          screen(guide.position, guide.spanEnd)});
      } else {
        guides.push_back({render::SnapGuideAxis::kHorizontal,
                          screen(guide.spanStart, guide.position),
                          screen(guide.spanEnd, guide.position)});
      }
    }
    auto previewRecord = creationPreview().record;
    if (auto* connector = std::get_if<semantic::ConnectorContent>(&previewRecord.content)) {
      if (std::holds_alternative<semantic::AttachedEndpoint>(connector->start.value))
        connector->start.value = semantic::FreePointEndpoint{{creationPreview().start.x,
                                                               creationPreview().start.y}};
      if (std::holds_alternative<semantic::AttachedEndpoint>(connector->end.value))
        connector->end.value = semantic::FreePointEndpoint{{creationPreview().end.x,
                                                             creationPreview().end.y}};
    }
    const auto route = previewRecord.kind == semantic::ObjectKind::kConnector
        ? std::optional(previewConnectorGeometry(creationPreview().record)) : std::nullopt;
    selectionView_->editingOverlay().setCreationPreview(previewRecord, guides, route);
  }
  if(validCreationHover()) {
    if(!selectionView_)selectionView_=std::make_unique<render::RenderViewRuntime>(frame);
    installCreationHover(selectionView_->editingOverlay());
  } else if(selectionView_)selectionView_->editingOverlay().clearCreationHover();
  if(connectorHover_ || creationActive() || endpointDrag_) {
    if(!selectionView_)selectionView_=std::make_unique<render::RenderViewRuntime>(frame);
    connectorFeedback(selectionView_->editingOverlay());
    if(const auto* sibling=quickConnectorSibling())
      selectionView_->editingOverlay().setCreationHover({*sibling,std::nullopt,std::nullopt});
  }
  if (textCreation_) {
    selectionView_=std::make_unique<render::RenderViewRuntime>(frame);
    selectionView_->editingOverlay().textBox=textEditingBox();
  }
  if((objectEraseFeedbackActive()||partialEraseFeedbackActive())&&!selectionView_)selectionView_=std::make_unique<render::RenderViewRuntime>(frame);
  // Deferred editing uses the canonical target's warm cache for approximate
  // full replacement feedback. No SkImage crosses contexts and no canonical
  // receipt is issued until the terminal semantic frame is presented.
  auto& renderer = drawsToCanvas ? skiaRenderer_ : previewRenderer_;
  AXIOM_FRAME_TIMING_SCOPE(transientRenderTiming,render);
  const auto presentsBefore = target->presentCount();
  // The frozen erase preview already contains the cut. Compose it over the
  // navigating scene while the worker verifies the same input. An unqualified
  // or superseded preview still goes through the complete transient renderer.
  bool navigated = false;
  if (drawsToCanvas && platformPresentationDeferred_ && navigationActive_ &&
      cpuPendingBusy() && eraserTraces_.empty() && eraseIdentity.contributionCount) {
    (void)serviceNavigationPresentation(std::chrono::steady_clock::now(), navigated, false, plan.value().get());
  }
  const auto rendered = navigated ? render::BackendSubmissionResult::accepted() :
      renderer.renderTransientOverlay(*target, *plan.value(), selectionOverlay(), eraseIdentity,
                                      drawsToCanvas && selectedTransform && selection_.selected().size() == 1);
  if (drawsToCanvas && target->presentCount() != presentsBefore)
    recordSubmittedViewport(plan.value()->referenceDrawList.worldToView);
  AXIOM_FRAME_TIMING_END(transientRenderTiming);
  AXIOM_IF_EVENT("nc_render role=transient semantic=%llu scene=%llu camera=%llu frame=%llu code=%u reason=%s",(unsigned long long)semanticGeneration().value(),(unsigned long long)sceneRevision(),(unsigned long long)cameraGeneration(),(unsigned long long)frame.frameId.value(),unsigned(rendered.code),rendered.message.c_str());
  if (rendered.code != render::BackendSubmissionCode::kAccepted) return false;
  coverBrushDisplays(*plan.value());
  if (!completePreview()) return false;
  if (!objectEraseFeedbackActive() && !partialEraseFeedbackActive())
    previewProvider_->setOverlayVisible(!platformPresentationDeferred_);
  return true;
}

bool CanvasEditingRuntime::retryTransientOverlayFrame() noexcept {
  if (!transientOverlayDirty_) return true;
  if (!creationActive() && !selectionTransformActive() && !regionSelectionActive() && !objectEraseFeedbackActive() && !partialEraseFeedbackActive() && !validCreationHover() && !connectorHover_) return clearTransientOverlay();
  return G5_CALL(g5::Tag::transient,g5::Purpose::transient,presentTransientOverlayFrame(nextCanonicalFrameId(),true));
}

bool CanvasEditingRuntime::clearTransientOverlay() noexcept {
  // An older qualified frame cannot consume a newer active feedback demand.
  if(partialEraseFeedbackActive()||objectEraseFeedbackActive()||selectionTransformActive()||creationActive()||regionSelectionActive())return true;
  std::lock_guard renderLock(previewRenderMutex_);
  std::lock_guard providerLock(previewProviderMutex_);
  // Retire the logical overlay state before touching the platform surface.
  // A D3D12/DirectComposition acquire can be temporarily unavailable; that
  // must not keep a completed creation session in the retry loop.
  transientOverlayDirty_ = false;
  transientOverlayHandoffPending_ = false;
  if (previewProvider_ == nullptr) {
    selectionView_.reset();
    return false;
  }
  if(previewActive()){ previewDisplayDirty_=true;return true; }
  selectionView_.reset();
  // With deferred Web presentation, transient edits are drawn on the
  // canonical canvas. A hidden preview needs no empty GPU submission.
  if (platformPresentationDeferred_ && !previewProvider_->overlayVisible() &&
      previewProvider_->describe().backend == render::RenderTargetBackend::kWebGL2) {
    previewRenderer_.clearCompactCache();
    return true;
  }
  // DirectComposition may present the previous swap-chain buffer while the
  // transparent clear is queued. Hide first so the stale frame cannot flash
  // during a shape move or eraser handoff.
  previewProvider_->setOverlayVisible(false);
  const auto result = previewRenderer_.clearPreview(
      *previewProvider_, render::SurfaceGeneration{previewProvider_->generation()});
  if (result.code != render::BackendSubmissionCode::kAccepted) return false;
  // TransparentOverlaySkiaSurfaceProvider marks a successful present visible;
  // a clear frame is a retirement operation, so hide again after the present
  // rather than leaving the just-cleared swap-chain buffer exposed.
  previewProvider_->setOverlayVisible(false);
  return true;
}

std::vector<ink::StrokePoint> CanvasEditingRuntime::previewPoints() const {
  return preview_->snapshot().confirmed;
}

std::vector<ink::reference::StrokeOutlinePoint> CanvasEditingRuntime::brushPreviewOutline() const {
  if (brushPreviews_.empty()) return {};
  return brushPreviews_.begin()->second;
}

std::vector<std::vector<ink::reference::StrokeOutlinePoint>>
CanvasEditingRuntime::brushPreviewOutlines() const {
  std::vector<std::vector<ink::reference::StrokeOutlinePoint>> result;
  result.reserve(brushPreviews_.size());
  for (const auto& [pointer, outline] : brushPreviews_) {
    static_cast<void>(pointer);
    result.push_back(outline);
  }
  return result;
}

std::vector<ink::StrokePoint> CanvasEditingRuntime::transientPreviewPoints() const {
  return preview_->snapshot().confirmed;
}

std::vector<std::vector<ink::StrokePoint>> CanvasEditingRuntime::previewStrokes() const {
  auto strokes = committedStrokes_;
  const auto active = preview_->snapshot().confirmed;
  if (!active.empty()) strokes.push_back(active);
  return strokes;
}

}  // namespace canvas::interaction
