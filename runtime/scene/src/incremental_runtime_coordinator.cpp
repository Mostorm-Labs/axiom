#include "../../semantic/src/component_profile.hpp"
#include "canvas/semantic/reference_object_store.hpp"
#include "canvas/foundation/internal/g5_observation.hpp"
namespace g5 = canvas::foundation::internal::g5;
#include "canvas/scene/incremental_runtime_coordinator.hpp"

#include "incremental_runtime_full_materialization_bridge.hpp"
#include "design_projection_fence.hpp"
#include "canvas/scene/bounds_system.hpp"
#include "canvas/scene/hierarchy_geometry.hpp"
#include "canvas/text/text_layout.hpp"
#include "canvas/scene/geometry_chunk.hpp"
#include "first_frame_read.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace canvas {

namespace {
using scene::internal::unverifiedDesignProjection;

// The accepted compiler still owns Scene records. This adapter contributes
// derived text bounds and maps Scene revisions after resource/route updates.
class TextBoundsCompiler final : public ISemanticSceneCompiler {
  public:
    TextBoundsCompiler(const ISemanticSceneCompiler& delegate,const RuntimeSceneProjection& projection,
                       const Scene& scene, const SceneRecordStore& records, bool localized = false,
                       std::span<const RuntimeSceneRecord> affected = {}, bool maskOnlyVerified = false,
                       std::size_t shiftedInkCount = 0,
                       std::span<const std::size_t> derivedUpdates = {})
        : delegate_(delegate), projection_(projection), scene_(scene), before_(scene.revision()),
          localized_(localized), affected_(affected), maskOnlyVerified_(maskOnlyVerified),
          shiftedInkCount_(shiftedInkCount), derivedUpdates_(derivedUpdates), records_(records) {}
    foundation::Result<CompiledSceneSnapshot> compileFull(const semantic::SemanticReadView& view) const override {
        auto result=delegate_.compileFull(view);
        if(result) {
            result.value().sourceRevision=SceneRevision(std::max(before_.value()+1,view.generation().value()));
            for(auto& record:result.value().records) contribute(record);
        }
        return result;
    }
    foundation::Result<CompiledSceneDelta> compileDelta(const semantic::SemanticReadView& view,
                                                       const semantic::ChangeSet& changes) const override {
        auto result = localized_
            ? delegate_.compilePreparedDelta(view, changes, affected_, scene_.read())
            : delegate_.compileDelta(view, changes);
        if(result) {
            result.value().beforeRevision=before_;
            result.value().afterRevision=SceneRevision(std::max(before_.value()+1,view.generation().value()));
            // Resource generations can advance derived bounds without changing
            // canonical state. Only the published Scene owns that before image.
            const auto published=scene_.read();
            for(auto& mutation:result.value().mutations) {
                if(mutation.before && mutation.before->kind==SceneObjectKind::kRichText)
                    if(const auto* before=published.find(mutation.objectId))
                        mutation.before->worldBounds=before->worldBounds;
                if (mutation.after) {
                    // A local mask patch has no siblings to establish traversal order.
                    // Its verified unchanged placement keeps the published order.
                    if (maskOnlyVerified_ && mutation.before) {
                        mutation.after->orderKey = mutation.before->orderKey;
                        mutation.after->hierarchyOrder = mutation.before->hierarchyOrder;
                    }
                    // An isolated patch cannot infer its ordinals in the full
                    // forest. RuntimeScene already verified the insertion.
                    if (localized_ && !maskOnlyVerified_) {
                        if (const auto* source = projection_.find(mutation.objectId);
                            source && source->hierarchyOrder) {
                            mutation.after->hierarchyOrder = source->hierarchyOrder;
                            mutation.after->orderKey = SceneOrderKey(source->hierarchyOrder);
                        }
                    }
                    contribute(*mutation.after);
                }
            }
            // Derived changes belong to the same atomic scene publication,
            // never to the canonical Operation or its undo history.
            for (const auto index : derivedUpdates_) {
                const auto& next = projection_.records[index];
                const auto* old = records_.find(next.objectId);
                if (!old && next.kind == semantic::ObjectKind::kGroup) continue;
                if (!old) return foundation::Result<CompiledSceneDelta>::failure(
                    {foundation::ErrorCode::kRequiresFullRebuild, "Missing dependent scene record"});
                const bool geometry = old->worldBounds != next.worldBounds ||
                                      old->derivedGeometry != next.derivedGeometry;
                if (!geometry && old->hierarchyOrder == next.hierarchyOrder) continue;
                auto updated = *old;
                if (geometry) {
                    updated.worldBounds = next.worldBounds;
                    updated.derivedGeometry = next.derivedGeometry;
                    updated.contentRevision = ContentRevision(old->contentRevision.value()+1);
                }
                if (next.hierarchyOrder) {
                    updated.hierarchyOrder = next.hierarchyOrder;
                    updated.orderKey = SceneOrderKey(next.hierarchyOrder);
                }
                result.value().mutations.push_back({SceneMutationKind::kUpdate, old->objectId, *old,
                                                    std::move(updated)});
            }
            if (shiftedInkCount_) {
                // Match by the previous ordinal and verify the full ID. Use the
                // published before image so content generations, geometry and
                // payload handles stay untouched in this same transaction.
                const auto first = projection_.records.size() - shiftedInkCount_;
                const auto oldFirst = affected_.empty() ? first + changes.objects().size()
                                                        : first - affected_.size();
                std::size_t matched = 0;
                auto& mutations = result.value().mutations;
                mutations.reserve(mutations.size() + shiftedInkCount_);
                for (const auto& old : published.records()) {
                    if (old.hierarchyOrder <= oldFirst) continue;
                    const auto index = first + (old.hierarchyOrder - oldFirst - 1);
                    if (index >= projection_.records.size() ||
                        projection_.records[index].objectId != old.objectId) break;
                    auto updated = old;
                    updated.hierarchyOrder = projection_.records[index].hierarchyOrder;
                    updated.orderKey = SceneOrderKey(updated.hierarchyOrder);
                    mutations.push_back({SceneMutationKind::kUpdate, old.objectId, old, std::move(updated)});
                    ++matched;
                }
                if (matched != shiftedInkCount_)
                    return foundation::Result<CompiledSceneDelta>::failure(
                        {foundation::ErrorCode::kRequiresFullRebuild, "Ink order no longer matches the published scene"});
            }
            if(result.value().hints) {
                result.value().hints->beforeRevision=before_;
                result.value().hints->afterRevision=result.value().afterRevision;
            }
        }
        return result;
    }
  private:
    void contribute(SceneRecord& record) const {
        if(const auto* source=projection_.find(record.objectId);source && source->textLayout)
            record.worldBounds=source->worldBounds;
    }
    const ISemanticSceneCompiler& delegate_; const RuntimeSceneProjection& projection_;
    const Scene& scene_; SceneRevision before_;
    bool localized_;
    std::span<const RuntimeSceneRecord> affected_;
    bool maskOnlyVerified_;
    std::size_t shiftedInkCount_;
    std::span<const std::size_t> derivedUpdates_;
    const SceneRecordStore& records_;
};
struct EmptyFrameGeometry { double width; double height; WorldRect bounds; };
std::optional<EmptyFrameGeometry> emptyFrameGeometry(const semantic::ObjectRecord& object) {
    using namespace semantic;
    const auto* frame = std::get_if<FrameContentV1>(&object.content);
    if (!frame || frame->version != 1 || !frame->children.empty()) return std::nullopt;
    const auto validNumber = [](double v) { return std::isfinite(v) && v >= 0 && v <= 1000000; };
    if (!validNumber(frame->padding_left) || !validNumber(frame->padding_right) ||
        !validNumber(frame->padding_top) || !validNumber(frame->padding_bottom) || !validNumber(frame->gap) ||
        (frame->axis != DesignAxis::kHorizontal && frame->axis != DesignAxis::kVertical) ||
        (frame->main_align != DesignAlign::kStart && frame->main_align != DesignAlign::kCenter && frame->main_align != DesignAlign::kEnd) ||
        (frame->cross_align != DesignAlign::kStart && frame->cross_align != DesignAlign::kCenter && frame->cross_align != DesignAlign::kEnd)) return std::nullopt;
    const auto dimension = [&](const DesignDimension& d, double padding) -> std::optional<double> {
        // The solver bounds the sum even when fixed sizing ignores the inset.
        if (!validNumber(padding)) return std::nullopt;
        if (d.sizing == DesignSizing::kFixed && d.fixed_value && validNumber(*d.fixed_value)) return *d.fixed_value;
        if (d.sizing == DesignSizing::kHug && !d.fixed_value) return padding;
        return std::nullopt;
    };
    const auto width = dimension(frame->width, frame->padding_left + frame->padding_right);
    const auto height = dimension(frame->height, frame->padding_top + frame->padding_bottom);
    if (!width || !height) return std::nullopt;
    const auto& t = object.transform;
    const std::array<std::pair<double,double>,4> points{{{t.tx,t.ty},
        {t.tx+t.a* *width,t.ty+t.b* *width}, {t.tx+t.c* *height,t.ty+t.d* *height},
        {t.tx+t.a* *width+t.c* *height,t.ty+t.b* *width+t.d* *height}}};
    double left=points[0].first, right=left, top=points[0].second, bottom=top;
    for (const auto& [x,y] : points) {
        if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x)>std::numeric_limits<float>::max() ||
            std::abs(y)>std::numeric_limits<float>::max()) return std::nullopt;
        left=std::min(left,x); right=std::max(right,x); top=std::min(top,y); bottom=std::max(bottom,y);
    }
    const auto low = [](double value) { return std::nextafter(static_cast<float>(value), -std::numeric_limits<float>::infinity()); };
    const auto high = [](double value) { return std::nextafter(static_cast<float>(value), std::numeric_limits<float>::infinity()); };
    const WorldRect bounds{low(left),low(top),high(right),high(bottom)};
    if (!bounds.isFiniteAndOrdered()) return std::nullopt;
    return EmptyFrameGeometry{*width, *height, bounds};
}
RuntimeSceneProjection projectionFromMaterialized(internal::FullMaterializedScene materialized) {
    RuntimeSceneProjection projection;
    projection.generation = materialized.generation;
    projection.records.reserve(materialized.records.size());
    for (auto& record : materialized.records) {
        projection.records.push_back(RuntimeSceneRecord{
            .objectId = record.objectId,
            .kind = record.kind,
            .kindVersion = record.kindVersion,
            .placement = std::move(record.placement),
            .transform = std::move(record.transform),
            .properties = std::move(record.properties),
            .content = std::move(record.content),
            .eraseMasks = std::move(record.eraseMasks),
            .derivedGeometry = record.derivedGeometry,
            .geometryBounds = record.geometryBounds,
            .visualBounds = record.visualBounds,
            .worldBounds = record.worldBounds,
            .referenceGeometryDigest = std::move(record.referenceGeometryDigest),
            .directDependencies = std::move(record.directDependencies),
            .geometryChunks = std::move(record.geometryChunks),
            .textLayout = std::move(record.textLayout),
            .hierarchyOrder = record.hierarchyOrder,
        });
    }
    return projection;
}
} // namespace

bool IncrementalRuntimeCoordinator::transactionCheckpoint(
    void* context, std::uint8_t checkpoint) noexcept {
    auto* self = static_cast<IncrementalRuntimeCoordinator*>(context);
    if (self == nullptr) return false;
    return self->checkpointFails(static_cast<RuntimeCheckpoint>(checkpoint));
}

void IncrementalRuntimeCoordinator::observePublication(void* context) noexcept {
    auto* self = static_cast<IncrementalRuntimeCoordinator*>(context);
    if (self != nullptr) {
        ++self->publicationObservations_;
        const auto observed = self->binding_._scene.read();
        const auto sceneRevision = self->binding_._scene.revision();
        const auto sceneGeneration = self->binding_._scene.semanticGeneration();
        const auto runtimeGeneration = self->runtimeScene_.generation();
        if (sceneRevision != self->publicationGate_.previousRevision ||
            sceneGeneration != self->publicationGate_.previousGeneration ||
            runtimeGeneration != self->publicationGate_.previousGeneration ||
            observed.revision() != self->publicationGate_.previousRevision) {
            self->publicationObservationCoherent_ = false;
        }
        const auto hit = self->binding_._scene.hitTest(
            HitTestRequest{WorldPoint{0.0F, 0.0F}, 0.0F, HitTestFilter{}, 1U});
        if (hit || hit.error().code != foundation::ErrorCode::kParticipantRejected) {
            self->publicationObservationCoherent_ = false;
        }
        const auto query = self->binding_._scene.query(SceneQuery{WorldRect{-1.0F, -1.0F, 1.0F, 1.0F}});
        if (!query) {
            self->publicationObservationCoherent_ = false;
        } else {
            const auto draw = self->binding_._scene.buildDrawList(query.value());
            if (draw || draw.error().code != foundation::ErrorCode::kParticipantRejected) {
                self->publicationObservationCoherent_ = false;
            }
        }
        if (self->testPublicationObserver_ != nullptr) {
            self->testPublicationObserver_(self->testPublicationObserverContext_);
        }
    }
}

void IncrementalRuntimeCoordinator::publishPending(void* context) noexcept {
    auto* self = static_cast<IncrementalRuntimeCoordinator*>(context);
    if (self != nullptr && self->pendingPublication_.has_value()) {
        self->runtimeScene_.publish(std::move(*self->pendingPublication_));
        self->pendingPublication_.reset();
        self->binding_._scene.stageSemanticGeneration(self->pendingGeneration_);
        self->binding_._scene.publishStagedSnapshot();
        if (self->publicationGate_.observation != nullptr) {
            self->publicationGate_.observation(self->publicationGate_.observationContext);
        }
        if (self->testPublicationObserver_ != nullptr) {
            self->testPublicationObserver_(self->testPublicationObserverContext_);
        }
        self->publicationGate_.transactionActive = false;
        self->publicationGate_.observation = nullptr;
        self->publicationGate_.observationContext = nullptr;
        G5_OBSERVE(g5::Kind::Scene,g5::Tag::scene_apply,true,self->pendingGeneration_.value(),self->runtimeScene_.generation().value(),self->binding_._scene.revision().value());
    }
}

void IncrementalRuntimeCoordinator::abortPublication() noexcept {
    pendingPublication_.reset();
    binding_._scene.clearPendingPublication();
    publicationGate_.transactionActive = false;
    publicationGate_.observation = nullptr;
    publicationGate_.observationContext = nullptr;
}

bool IncrementalRuntimeCoordinator::prepareComponentProjection(const ISemanticSceneCompiler& compiler,
    const semantic::ObjectStore& post, const semantic::ResourceManifest& manifest,
    semantic::SemanticGeneration generation) noexcept try {
    if (intentScene_ || intentRuntime_ || publicationGate_.transactionActive || !post.designState() ||
        post.size() > 2 || runtimeScene_.generation() != binding_._scene.semanticGeneration() ||
        generation < runtimeScene_.generation() ||
        binding_._scene.revision().value() == std::numeric_limits<std::uint64_t>::max()) return false;
    auto live = post.allObjects();
    if (live.empty()) {
        if (!semantic::internal::retiredComponent(*post.designState(), manifest)) return false;
    } else if (live.size() == 1) {
        auto child = semantic::internal::componentOccurrence(*post.designState(), live.front(), manifest);
        if (!child) return false;
        // Only the projection uses ordinary Group and Shape records.
        live.front().kind = semantic::ObjectKind::kGroup;
        live.front().content = semantic::GroupContent{};
        live.push_back(std::move(*child));
    } else if (!semantic::internal::detachedComponent(*post.designState(), live, manifest)) return false;
    semantic::ReferenceObjectStore empty;
    semantic::StagedObjectView projection(empty);
    for (auto& object : live) if (!projection.stageCreate(std::move(object))) return false;
    const semantic::SemanticReadView view(projection, generation, &manifest);
    if (checkpointFails(RuntimeCheckpoint::kBeforeRuntimePrepare)) return false;
    auto runtime = runtimeScene_.prepare(view);
    if (!runtime || checkpointFails(RuntimeCheckpoint::kAfterRuntimePrepare) ||
        checkpointFails(RuntimeCheckpoint::kBeforeBoundsPrepare)) return false;
    auto snapshot = compiler.compileFull(view);
    if (!snapshot || checkpointFails(RuntimeCheckpoint::kAfterBoundsPrepare)) return false;
    snapshot.value().sourceRevision = SceneRevision(std::max(binding_._scene.revision().value()+1U, generation.value()));
    auto scene = binding_._scene.prepareIntent(std::move(snapshot.value()), generation,
        &IncrementalRuntimeCoordinator::transactionCheckpoint, this, true);
    if (!scene) return false;
    runtimeScene_._stableProjection = runtimeScene_._projection;
    runtimeScene_._stableLookup = runtimeScene_._lookup;
    binding_._scene._stablePublishedRecords = binding_._scene._publishedRecords;
    binding_._scene._stablePublishedBounds = binding_._scene._publishedBounds;
    binding_._scene._stableInvalidationGeneration = binding_._scene._invalidationGeneration;
    binding_._scene._stablePublishedInvalidation = binding_._scene._publishedInvalidation;
    intentRuntime_ = std::move(runtime.value());
    intentScene_ = std::move(scene.value());
    return true;
} catch (...) { abortIntent(); return false; }

bool IncrementalRuntimeCoordinator::prepareFirstFrameIntent(const scene::internal::FirstFrameRead& read) {
    if (intentScene_ || intentRuntime_ || publicationGate_.transactionActive) return false;
    try {
        const auto* manifest = read.owner_.manifest();
        if (!manifest || !manifest->entries.empty() || !manifest->retired_entries.empty()) return false;
        const bool accepted = read.inspect([&](const semantic::DesignStateV1& state,
            const semantic::ObjectRecord& object, const semantic::ChangeSet& changes,
            semantic::SemanticGeneration before, semantic::SemanticGeneration after) {
            using namespace semantic;
            const auto* frame = std::get_if<FrameContentV1>(&object.content);
            if (!frame || object.id.isZero() || object.kind != ObjectKind::kFrame || object.kind_version != 1 ||
                object.placement.parent_id || object.placement.order_key.bytes().size() != 1 ||
                object.placement.order_key.bytes().front() != 1 || !object.properties.entries.empty() ||
                !object.erase_masks.empty() || !frame->children.empty() || frame->version != 1 ||
                state.version != 1 || !state.definitions.empty() || !state.variables.empty() ||
                !state.modes.empty() || state.active_mode_id || !state.bindings.empty() ||
                !state.local_overrides.empty() || !state.ranges.empty() || !state.scoped_identities.empty() ||
                state.document_identities.size() != 1 || state.document_identities.front().key.id != object.id ||
                state.document_identities.front().key.scope != semantic::internal::IdentityScope::kDocument ||
                state.document_identities.front().role != semantic::internal::IdentityRole::kObject ||
                state.document_identities.front().key.owner || state.document_identities.front().key.text_container ||
                state.document_identities.front().origin.kind != semantic::internal::IdentityOriginKind::kCreated ||
                state.document_identities.front().origin.creation_operation != read.intent_.plans().front().operation.id ||
                state.document_identities.front().origin.initial_role != semantic::internal::IdentityRole::kObject ||
                state.document_identities.front().origin.initial_owner || state.document_identities.front().origin.initial_path ||
                state.document_identities.front().origin.adoption_basis || state.document_identities.front().origin.copy_source ||
                state.document_identities.front().current_owner || state.document_identities.front().current_path ||
                state.document_identities.front().retired_by ||
                !changes.designStateChanged() || changes.documentBackgroundChanged() || !changes.resourceChanges().empty() ||
                changes.objects().size() != 1 || changes.objects().front().object_id != object.id ||
                changes.objects().front().flags != SemanticChangeFlags::kCreated ||
                before != runtimeScene_.generation() || after <= before ||
                changes.beforeGeneration() != before || changes.afterGeneration() != after ||
                !runtimeScene_.records().empty() || !binding_._scene.read().records().empty() ||
                binding_._scene.revision().value() == std::numeric_limits<std::uint64_t>::max()) return false;
            const auto geometry = emptyFrameGeometry(object);
            if (!geometry) return false;
            const auto width = std::optional<double>{geometry->width};
            const auto height = std::optional<double>{geometry->height};
            const auto bounds = geometry->bounds;
            const auto& t = object.transform;
            if (checkpointFails(RuntimeCheckpoint::kBeforeRuntimePrepare)) return false;
            RuntimeSceneProjection projection; projection.generation=after;
            RuntimeSceneRecord runtimeRecord; runtimeRecord.objectId=object.id; runtimeRecord.kind=object.kind;
            runtimeRecord.kindVersion=object.kind_version; runtimeRecord.placement=object.placement;
            runtimeRecord.transform=t; runtimeRecord.properties=object.properties; runtimeRecord.content=object.content;
            runtimeRecord.derivedGeometry=scene::FrameBoundaryGeometry{*width,*height};
            runtimeRecord.geometryBounds=bounds; runtimeRecord.visualBounds=bounds; runtimeRecord.worldBounds=bounds;
            runtimeRecord.hierarchyOrder=1; projection.records.push_back(std::move(runtimeRecord));
            RuntimeScene::PreparedPublication runtime(std::move(projection));
            runtime.fullProjectionAuthority=true;
            if (checkpointFails(RuntimeCheckpoint::kAfterRuntimePrepare) || checkpointFails(RuntimeCheckpoint::kBeforeBoundsPrepare)) return false;
            SceneRecord sceneRecord{object.id, SceneOrderKey(1), SceneObjectKind::kFrame,
                static_cast<SceneRecordFlags>(5), bounds, ContentRevision(after.value()), {1,1}, {1,1},
                t, scene::FrameBoundaryGeometry{*width,*height}, {}, 1};
            CompiledSceneSnapshot snapshot{SceneRevision(std::max(binding_._scene.revision().value()+1U,after.value())), {std::move(sceneRecord)}};
            if (checkpointFails(RuntimeCheckpoint::kAfterBoundsPrepare)) return false;
            auto scene = binding_._scene.prepareIntent(std::move(snapshot), after, &IncrementalRuntimeCoordinator::transactionCheckpoint, this);
            if (!scene) return false;
            runtimeScene_._stableProjection=runtimeScene_._projection; runtimeScene_._stableLookup=runtimeScene_._lookup;
            binding_._scene._stablePublishedRecords=binding_._scene._publishedRecords;
            binding_._scene._stablePublishedBounds=binding_._scene._publishedBounds;
            binding_._scene._stableInvalidationGeneration=binding_._scene._invalidationGeneration;
            binding_._scene._stablePublishedInvalidation=binding_._scene._publishedInvalidation;
            intentRuntime_=std::move(runtime); intentScene_=std::move(scene.value());
            return true;
        });
        if (!accepted) abortIntent();
        return accepted;
    } catch (...) {
        abortIntent();
        return false;
    }
}

bool IncrementalRuntimeCoordinator::prepareFirstFrameCompensation(const scene::internal::FirstFrameRead& read) noexcept {
    if (intentScene_ || intentRuntime_ || publicationGate_.transactionActive) return false;
    try {
        return read.inspectCompensation([&](const semantic::ObjectRecord* old, const semantic::ObjectRecord* next,
            const semantic::DesignStateV1& state, semantic::SemanticGeneration before, semantic::SemanticGeneration after,
            const semantic::ResourceManifest& manifest, semantic::DocumentId document, std::uint64_t epoch, std::uint64_t revision) {
            if (before != runtimeScene_.generation() || before != binding_._scene.semanticGeneration()) return false;
            const auto& records = runtimeScene_.records();
            const auto published = binding_._scene.read();
            if (records.size() != (old ? 1U : 0U) || published.records().size() != records.size()) return false;
            if (old) {
                const auto& record = records.front();
                const auto* visible = published.find(old->id);
                if (!visible || visible->kind != SceneObjectKind::kFrame || record.objectId != old->id ||
                    record.kind != semantic::ObjectKind::kFrame || record.kind != old->kind ||
                    record.kindVersion != old->kind_version || record.content.get() != old->content ||
                    record.placement != old->placement || record.transform != old->transform ||
                    record.properties != old->properties || !record.eraseMasks.empty() || !old->erase_masks.empty() ||
                    visible->derivedGeometry != record.derivedGeometry || visible->worldBounds != record.worldBounds)
                    return false;
            }
            return prepareFirstFrameRecovery(next, state, manifest, document, after, epoch, revision);
        });
    } catch (...) { return false; }
}

bool IncrementalRuntimeCoordinator::prepareFirstFrameRecovery(const semantic::ObjectRecord* object,
    const semantic::DesignStateV1& state, const semantic::ResourceManifest& manifest,
    semantic::DocumentId document, semantic::SemanticGeneration generation,
    std::uint64_t resourceEpoch, std::uint64_t manifestRevision) noexcept {
    // Runtime supplies an owner-verified History image, a staged compensation,
    // or a checkpoint-bound graph in a fresh owner. This only prepares Scene.
    (void)resourceEpoch;
    if (intentScene_ || intentRuntime_ || publicationGate_.transactionActive) return false;
    try {
        if (document.isZero() || manifest.schema_version != 1 || manifest.manifest_revision != manifestRevision ||
            !manifest.entries.empty() || !manifest.retired_entries.empty() || state.version != 1 ||
            !state.definitions.empty() || !state.variables.empty() || !state.modes.empty() || state.active_mode_id ||
            !state.bindings.empty() || !state.local_overrides.empty() || !state.ranges.empty() ||
            !state.scoped_identities.empty() || state.document_identities.size() != 1 ||
            runtimeScene_.generation() != binding_._scene.semanticGeneration() ||
            generation < runtimeScene_.generation() ||
            binding_._scene.revision().value() == std::numeric_limits<std::uint64_t>::max()) return false;
        const auto& identity = state.document_identities.front();
        if (identity.key.scope != semantic::internal::IdentityScope::kDocument || identity.key.id.isZero() ||
            identity.key.owner || identity.key.text_container || identity.role != semantic::internal::IdentityRole::kObject ||
            identity.origin.kind != semantic::internal::IdentityOriginKind::kCreated || !identity.origin.creation_operation ||
            identity.origin.initial_role != semantic::internal::IdentityRole::kObject || identity.origin.initial_owner ||
            identity.origin.initial_path || identity.origin.adoption_basis || identity.origin.copy_source ||
            identity.current_owner || identity.current_path || (object ? identity.retired_by.has_value() : !identity.retired_by.has_value())) return false;
        RuntimeSceneProjection projection; projection.generation = generation;
        CompiledSceneSnapshot snapshot{SceneRevision(std::max(binding_._scene.revision().value()+1U, generation.value())), {}};
        if (checkpointFails(RuntimeCheckpoint::kBeforeRuntimePrepare)) return false;
        if (object) {
            if (object->id != identity.key.id || object->kind != semantic::ObjectKind::kFrame || object->kind_version != 1 ||
                object->placement.parent_id || object->placement.order_key.bytes().size() != 1 ||
                object->placement.order_key.bytes().front() != 1 || !object->properties.entries.empty() ||
                !object->erase_masks.empty()) return false;
            const auto geometry = emptyFrameGeometry(*object);
            if (!geometry) return false;
            const auto& t = object->transform;
            const auto bounds = geometry->bounds;
            RuntimeSceneRecord r; r.objectId=object->id; r.kind=object->kind; r.kindVersion=object->kind_version;
            r.placement=object->placement; r.transform=t; r.properties=object->properties; r.content=object->content;
            r.derivedGeometry=scene::FrameBoundaryGeometry{geometry->width,geometry->height};
            r.geometryBounds=bounds; r.visualBounds=bounds; r.worldBounds=bounds; r.hierarchyOrder=1;
            projection.records.push_back(std::move(r));
            snapshot.records.push_back(SceneRecord{object->id, SceneOrderKey(1), SceneObjectKind::kFrame,
                static_cast<SceneRecordFlags>(5), bounds, ContentRevision(generation.value()), {1,1}, {1,1},
                t, scene::FrameBoundaryGeometry{geometry->width,geometry->height}, {}, 1});
        }
        RuntimeScene::PreparedPublication runtime(std::move(projection));
        runtime.fullProjectionAuthority = true;
        if (checkpointFails(RuntimeCheckpoint::kAfterRuntimePrepare) || checkpointFails(RuntimeCheckpoint::kBeforeBoundsPrepare) ||
            checkpointFails(RuntimeCheckpoint::kAfterBoundsPrepare)) return false;
        auto scene = binding_._scene.prepareIntent(std::move(snapshot), generation,
            &IncrementalRuntimeCoordinator::transactionCheckpoint, this, true);
        if (!scene) return false;
        runtimeScene_._stableProjection=runtimeScene_._projection; runtimeScene_._stableLookup=runtimeScene_._lookup;
        binding_._scene._stablePublishedRecords=binding_._scene._publishedRecords;
        binding_._scene._stablePublishedBounds=binding_._scene._publishedBounds;
        binding_._scene._stableInvalidationGeneration=binding_._scene._invalidationGeneration;
        binding_._scene._stablePublishedInvalidation=binding_._scene._publishedInvalidation;
        intentRuntime_=std::move(runtime); intentScene_=std::move(scene.value());
        return true;
    } catch (...) {
        abortIntent();
        return false;
    }
}

bool IncrementalRuntimeCoordinator::prepareIntent(const ISemanticSceneCompiler& compiler,
                                                   const SceneCommitInput& input) {
    if (intentScene_ || intentRuntime_ || publicationGate_.transactionActive ||
        input.changes == nullptr || input.before_generation != runtimeScene_.generation() ||
        input.changes->designStateChanged() || unverifiedDesignProjection(input.post_state) ||
        input.after_generation != input.post_state.generation() ||
        input.changes->beforeGeneration() != input.before_generation ||
        input.changes->afterGeneration() != input.after_generation ||
        input.after_generation <= input.before_generation) return false;
    return prepareProjectedIntent(compiler, input, false);
}

// Runtime alone has verified the palette, original shape, manifest and binding
// and resolved the fill into a transient staged view. Keep the design change
// on the real receipt. Recovery reserves the same projection before restore.
bool IncrementalRuntimeCoordinator::prepareThemeProjection(const ISemanticSceneCompiler& compiler,
                                                            const SceneCommitInput& input,
    const semantic::ObjectRecord* frame, double width, double height,
    const semantic::ObjectRecord* nested, double innerWidth, double innerHeight) {
    const bool recovery = !input.changes;
    if (intentScene_ || intentRuntime_ || publicationGate_.transactionActive ||
        input.before_generation != runtimeScene_.generation() || input.after_generation != input.post_state.generation() ||
        (input.post_state.size() != 2 && input.post_state.size() != (frame && !nested ? 4 : 1)) || !input.post_state.manifest()) return false;
    if (recovery) {
        if (input.after_generation != input.before_generation || !runtimeScene_.records().empty() ||
            !binding_._scene.read().records().empty()) return false;
    } else if (!input.changes->designStateChanged() || input.changes->documentBackgroundChanged() ||
               !input.changes->resourceChanges().empty() || input.changes->objects().size() > (frame ? 3 : 1) ||
               input.changes->beforeGeneration() != input.before_generation ||
               input.changes->afterGeneration() != input.after_generation ||
               input.after_generation <= input.before_generation) return false;
    const auto objects = input.post_state.allObjects();
    if (frame) {
        if (frame->kind != semantic::ObjectKind::kFrame || frame->placement.parent_id ||
            !std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0 ||
            width > 1000000 || height > 1000000) return false;
        if (nested) {
            if (objects.size() != 1 || objects.front().kind != semantic::ObjectKind::kShape ||
                objects.front().placement.parent_id || nested->kind != semantic::ObjectKind::kFrame ||
                nested->placement.parent_id != frame->id || !std::isfinite(innerWidth) ||
                innerWidth <= 0 || innerWidth > 1000000 || innerHeight != height) return false;
            if (!recovery) {
                const auto& changes = input.changes->objects();
                if (changes.size() == 3) {
                    for (const auto& change : changes)
                        if (change.flags != semantic::SemanticChangeFlags::kCreated ||
                            (change.object_id != frame->id && change.object_id != nested->id &&
                             change.object_id != objects.front().id)) return false;
                } else if (changes.size() != 1 || changes.front().object_id != frame->id) return false;
            }
            return prepareProjectedIntent(compiler, input, recovery, frame, width, height,
                                          nested, innerWidth, innerHeight);
        }
        if (objects.size() != 2 && objects.size() != 4) return false;
        if (objects.size() == 4) {
            const auto group = std::ranges::find(objects, semantic::ObjectKind::kGroup, &semantic::ObjectRecord::kind);
            if (group == objects.end() || group->placement.parent_id ||
                std::ranges::none_of(objects, [&](const auto& o) {
                    return o.placement.parent_id == group->id && semantic::internal::componentShape(o);
                })) return false;
        }
        for (auto kind : {semantic::ObjectKind::kRichText, semantic::ObjectKind::kShape})
            if (std::ranges::none_of(objects, [&](const auto& o) { return o.kind == kind && !o.placement.parent_id; })) return false;
        if (!recovery && !input.changes->objects().empty()) {
            if (input.changes->objects().size() != 3) return false;
            for (const auto& change : input.changes->objects())
                if (change.flags != semantic::SemanticChangeFlags::kCreated ||
                    (change.object_id != frame->id && !input.post_state.find(change.object_id))) return false;
        }
        return prepareProjectedIntent(compiler, input, recovery, frame, width, height);
    }
    if (objects.size() == 2) {
        if (!recovery && !input.changes->objects().empty()) return false;
        const auto group = std::ranges::find(objects, semantic::ObjectKind::kGroup, &semantic::ObjectRecord::kind);
        const auto child = std::ranges::find(objects, semantic::ObjectKind::kShape, &semantic::ObjectRecord::kind);
        if (group == objects.end() || child == objects.end() || group->placement.parent_id ||
            child->placement.parent_id != group->id || !semantic::internal::componentShape(*child)) return false;
        return prepareProjectedIntent(compiler, input, recovery);
    }
    if (objects.size() != 1 || objects.front().kind != semantic::ObjectKind::kShape ||
        objects.front().kind_version != 1 || !std::holds_alternative<semantic::ShapeContent>(objects.front().content))
        return false;
    if (!recovery && !input.changes->objects().empty() &&
        (input.changes->objects().front().object_id != objects.front().id ||
         input.changes->objects().front().flags != semantic::SemanticChangeFlags::kCreated)) return false;
    return prepareProjectedIntent(compiler, input, recovery);
}

bool IncrementalRuntimeCoordinator::prepareProjectedIntent(const ISemanticSceneCompiler& compiler,
                                                           const SceneCommitInput& input, bool recovery,
    const semantic::ObjectRecord* frame, double width, double height,
    const semantic::ObjectRecord* nested, double innerWidth, double innerHeight) {
    try {
        if (binding_._scene.revision().value() == std::numeric_limits<std::uint64_t>::max()) return false;
        if (checkpointFails(RuntimeCheckpoint::kBeforeRuntimePrepare)) return false;
        auto runtime = runtimeScene_.prepare(input.post_state);
        if (!runtime) return false;
        if (checkpointFails(RuntimeCheckpoint::kAfterRuntimePrepare)) return false;
        const TextBoundsCompiler textCompiler(compiler, runtime.value().projection, binding_._scene, binding_._scene._records);
        const auto& effective = (textLayoutService_ || deferConnectorRoutes_)
            ? static_cast<const ISemanticSceneCompiler&>(textCompiler) : compiler;
        if (checkpointFails(RuntimeCheckpoint::kBeforeBoundsPrepare)) return false;
        auto snapshot = effective.compileFull(input.post_state);
        if (!snapshot) return false;
        if (nested) {
            auto& records = snapshot.value().records;
            auto& projected = runtime.value().projection.records;
            if (records.size() != 1 || projected.size() != 1 || projected.front().kind != semantic::ObjectKind::kShape ||
                records.front().objectId != projected.front().objectId) return false;
            projected.front().placement.parent_id = nested->id;
            projected.front().hierarchyOrder = records.front().hierarchyOrder = 3;
            records.front().orderKey = SceneOrderKey(3);
            // Both Frame origins coincide for the unpadded start-aligned root.
            const auto prepend = [&](const semantic::ObjectRecord& o, double w, double h, std::uint64_t order) {
                const WorldRect bounds{0, 0, static_cast<float>(w), static_cast<float>(h)};
                RuntimeSceneRecord r;
                r.objectId = o.id; r.kind = o.kind; r.kindVersion = o.kind_version; r.placement = o.placement;
                // The renderer consumes resolved boundaries, never constraints.
                auto boundary = o.content;
                std::get<semantic::FrameContentV1>(boundary).children.clear();
                r.transform = o.transform; r.content = std::move(boundary); r.hierarchyOrder = order;
                r.derivedGeometry = scene::FrameBoundaryGeometry{w, h};
                r.geometryBounds = r.visualBounds = r.worldBounds = bounds;
                projected.insert(projected.begin(), &r, &r + 1);
                records.insert(records.begin(), SceneRecord{o.id, SceneOrderKey(order), SceneObjectKind::kFrame,
                    static_cast<SceneRecordFlags>(5), bounds, ContentRevision(input.after_generation.value()),
                    {1, 1}, {1, 1}, o.transform, scene::FrameBoundaryGeometry{w, h}, {}, order});
            };
            prepend(*nested, innerWidth, innerHeight, 2);
            prepend(*frame, width, height, 1);
            auto complete = std::move(runtime.value().projection);
            runtime.value() = RuntimeScene::PreparedPublication(std::move(complete));
            runtime.value().fullProjectionAuthority = true;
        } else if (frame) {
            auto projection = std::move(runtime.value().projection);
            const auto count = input.post_state.size();
            // The group is retained in RuntimeScene but has no drawable Scene record.
            if (projection.records.size() != count || snapshot.value().records.size() != (count == 4 ? 3 : 2)) return false;
            // In canonical order the instance precedes the Frame. Keep the
            // materialized child with its group, outside Frame geometry.
            const std::uint64_t frameOrder = count == 4 ? 3 : 1;
            const auto order = [&](semantic::ObjectId id) -> std::uint64_t {
                const auto* o = input.post_state.find(id);
                if (!o) return 0;
                if (o->kind == semantic::ObjectKind::kGroup) return 1;
                if (o->placement.parent_id) return 2;
                return frameOrder + (o->kind == semantic::ObjectKind::kShape ? 1 : 2);
            };
            const WorldRect bounds{0, 0, static_cast<float>(width), static_cast<float>(height)};
            RuntimeSceneRecord root;
            root.objectId = frame->id;
            root.kind = frame->kind;
            root.kindVersion = frame->kind_version;
            root.placement = frame->placement;
            root.transform = frame->transform;
            root.content = frame->content;
            root.derivedGeometry = scene::FrameBoundaryGeometry{width, height};
            root.geometryBounds = root.visualBounds = root.worldBounds = bounds;
            root.hierarchyOrder = frameOrder;
            RuntimeSceneProjection complete;
            complete.generation = input.after_generation;
            if (frameOrder == 1) complete.records.push_back(std::move(root));
            for (auto child : projection.records) {
                child.hierarchyOrder = order(child.objectId);
                if (!child.hierarchyOrder) return false;
                if (child.hierarchyOrder > frameOrder) {
                    child.placement.parent_id = frame->id;
                    child.placement.order_key = semantic::OrderKey({static_cast<std::uint8_t>(child.hierarchyOrder - frameOrder)});
                }
                if (child.kind == semantic::ObjectKind::kRichText && (!child.textLayout ||
                    child.textLayout->usesSubstitutedFont || child.textLayout->runs.empty() ||
                    !child.textLayout->diagnostics.empty())) return false;
                complete.records.push_back(std::move(child));
                if (frameOrder == 3 && complete.records.size() == 2) complete.records.push_back(std::move(root));
            }
            runtime.value() = RuntimeScene::PreparedPublication(std::move(complete));
            runtime.value().fullProjectionAuthority = true;
            auto& records = snapshot.value().records;
            for (auto& child : records) {
                child.hierarchyOrder = order(child.objectId);
                if (!child.hierarchyOrder) return false;
                child.orderKey = SceneOrderKey(child.hierarchyOrder);
            }
            records.insert(records.begin() + (count == 4 ? 1 : 0), SceneRecord{frame->id, SceneOrderKey(frameOrder), SceneObjectKind::kFrame,
                static_cast<SceneRecordFlags>(5), bounds, ContentRevision(input.after_generation.value()), {1,1}, {1,1},
                frame->transform, scene::FrameBoundaryGeometry{width,height}, {}, frameOrder});
        }
        // Scene revisions also advance for derived resource publications, so
        // they must not be forced to equal the semantic generation.
        snapshot.value().sourceRevision = SceneRevision(std::max(
            binding_._scene.revision().value() + 1U, input.after_generation.value()));
        if (checkpointFails(RuntimeCheckpoint::kAfterBoundsPrepare)) return false;
        auto scene = binding_._scene.prepareIntent(std::move(snapshot.value()), input.after_generation,
                                                    &IncrementalRuntimeCoordinator::transactionCheckpoint, this, recovery);
        if (!scene) return false;
        // All copies required by the publication gate must finish before the
        // owner starts its non-allocating canonical commit.
        runtimeScene_._stableProjection = runtimeScene_._projection;
        runtimeScene_._stableLookup = runtimeScene_._lookup;
        binding_._scene._stablePublishedRecords = binding_._scene._publishedRecords;
        binding_._scene._stablePublishedBounds = binding_._scene._publishedBounds;
        binding_._scene._stableInvalidationGeneration = binding_._scene._invalidationGeneration;
        binding_._scene._stablePublishedInvalidation = binding_._scene._publishedInvalidation;
        intentRuntime_ = std::move(runtime.value());
        intentScene_ = std::move(scene.value());
        return true;
    } catch (const std::bad_alloc&) {
        abortIntent();
        return false;
    }
}

bool IncrementalRuntimeCoordinator::intentBasisMatches() const noexcept {
    return intentScene_ && intentRuntime_ &&
           runtimeScene_.generation() == intentScene_->basisGeneration &&
           binding_._scene.intentBasisMatches(*intentScene_);
}

void IncrementalRuntimeCoordinator::commitIntent() noexcept {
    // The owner must check intentBasisMatches() before starting canonical writes.
    if (!intentScene_ || !intentRuntime_) return;
    publicationGate_.previousGeneration = runtimeScene_.generation();
    publicationGate_.previousRevision = binding_._scene.revision();
    publicationGate_.generation = intentRuntime_->projection.generation;
    publicationGate_.revision = intentScene_->revision;
    publicationGate_.transactionActive = true;
    // No diagnostic query here: the owner is in its non-allocating commit.
    publicationGate_.observation = nullptr;
    publicationGate_.observationContext = nullptr;
    binding_._scene.commitIntent(std::move(intentScene_));
#if defined(AXIOM_G5_UR0_DIAGNOSTICS)
    const auto observedIntentGeneration=intentRuntime_->projection.generation.value();
#endif
    runtimeScene_.publish(std::move(*intentRuntime_));
    intentRuntime_.reset();
    if (testPublicationObserver_ != nullptr)
        testPublicationObserver_(testPublicationObserverContext_);
    publicationGate_.transactionActive = false;
    publicationGate_.observation = nullptr;
    publicationGate_.observationContext = nullptr;
    G5_OBSERVE(g5::Kind::Scene,g5::Tag::scene_apply,true,observedIntentGeneration,runtimeScene_.generation().value(),binding_._scene.revision().value());
    if (testPublicationObserver_ != nullptr)
        testPublicationObserver_(testPublicationObserverContext_);
}

void IncrementalRuntimeCoordinator::abortIntent() noexcept {
    intentScene_.reset();
    intentRuntime_.reset();
}


foundation::Result<RuntimeUpdatePlan> IncrementalRuntimeCoordinator::plan(
    const semantic::SemanticReadView& postState,
    const semantic::ChangeSet& changes) const {
    if (changes.designStateChanged() || unverifiedDesignProjection(postState)) {
        return foundation::Result<RuntimeUpdatePlan>::failure(
            {foundation::ErrorCode::kParticipantRejected, "Design state projection is not verified"});
    }
    if (changes.beforeGeneration() >= changes.afterGeneration() ||
        postState.generation() != changes.afterGeneration()) {
        return foundation::Result<RuntimeUpdatePlan>::failure(
            {foundation::ErrorCode::kInvalidRevision,
             "Runtime update generations do not form a valid successor"});
    }
    RuntimeUpdatePlan result{
        .beforeGeneration = changes.beforeGeneration(),
        .afterGeneration = changes.afterGeneration(),
        .disposition = RuntimeUpdateDisposition::kIncremental,
        .requiresFullRebuild = false,
        .affectedObjects = {},
    };
    result.affectedObjects.reserve(changes.objects().size());
    for (const auto& change : changes.objects()) {
        result.affectedObjects.push_back(change.object_id);
    }
    std::sort(result.affectedObjects.begin(), result.affectedObjects.end());
    result.affectedObjects.erase(
        std::unique(result.affectedObjects.begin(), result.affectedObjects.end()),
        result.affectedObjects.end());
    return foundation::Result<RuntimeUpdatePlan>::success(std::move(result));
}

foundation::Result<SceneSyncReceipt> IncrementalRuntimeCoordinator::apply(
    const ISemanticSceneCompiler& compiler,
    const SceneCommitInput& input) {
    G5_SCOPE(g5Scene,g5::Tag::scene_apply,g5::Purpose::none);

    // Check before generation-gap recovery: the full compiler also lacks
    // same-owner resolved design values and must not publish stale geometry.
    if ((input.changes && input.changes->designStateChanged()) || unverifiedDesignProjection(input.post_state)) {
        return foundation::Result<SceneSyncReceipt>::failure(
            {foundation::ErrorCode::kParticipantRejected, "Design state projection is not verified"});
    }

    if (input.changes == nullptr) {
        // A dropped ChangeSet is a recovery condition, not an incremental
        // terminal error. Rebuild from the authoritative post-state.
        return recover(compiler, input);
    }
    if (input.changes->beforeGeneration() != runtimeScene_.generation()) {
        SceneCommitInput recoveryInput(input.after_generation, input.post_state);
        return recover(compiler, recoveryInput);
    }
    const auto updatePlan = plan(input.post_state, *input.changes);
    if (!updatePlan) {
        if (updatePlan.error().code == foundation::ErrorCode::kInvalidRevision &&
            input.post_state.generation() > runtimeScene_.generation()) {
            SceneCommitInput recoveryInput(input.after_generation, input.post_state);
            return recover(compiler, recoveryInput);
        }
        return foundation::Result<SceneSyncReceipt>::failure(updatePlan.error());
    }
    publicationGate_.previousGeneration = runtimeScene_.generation();
    publicationGate_.previousRevision = binding_._scene.revision();
    publicationGate_.generation = input.after_generation;
    publicationGate_.revision = SceneRevision(input.after_generation.value());
    publicationGate_.transactionActive = true;
    publicationGate_.observation = &IncrementalRuntimeCoordinator::observePublication;
    publicationGate_.observationContext = this;
    runtimeScene_._stableProjection = runtimeScene_._projection;
    runtimeScene_._stableLookup = runtimeScene_._lookup;
    binding_._scene._stablePublishedRecords = binding_._scene._publishedRecords;
    binding_._scene._stablePublishedBounds = binding_._scene._publishedBounds;
    binding_._scene._stableInvalidationGeneration = binding_._scene._invalidationGeneration;
    binding_._scene._stablePublishedInvalidation = binding_._scene._publishedInvalidation;
    if (checkpointFails(RuntimeCheckpoint::kBeforeRuntimePrepare)) {
        abortPublication();
        return foundation::Result<SceneSyncReceipt>::failure(
            {foundation::ErrorCode::kParticipantRejected, "RuntimeScene checkpoint failure"});
    }
    auto runtimePrepared = runtimeScene_.prepareIncremental(input.post_state, *input.changes);
    if (!runtimePrepared) {
        abortPublication();
        if (runtimePrepared.error().code == foundation::ErrorCode::kRequiresFullRebuild) {
            // The dependency closure is outside the first flat-leaf domain.
            // Recover directly from the authoritative post-state; do not
            // materialize a discarded full projection during preparation.
            const SceneCommitInput recoveryInput(input.after_generation, input.post_state);
            auto recovered = recover(compiler, recoveryInput);
            if (!recovered) return recovered;
            auto receipt = std::move(recovered.value());
            receipt.incrementalFailure = runtimePrepared.error();
            return foundation::Result<SceneSyncReceipt>::success(std::move(receipt));
        }
        return foundation::Result<SceneSyncReceipt>::failure(runtimePrepared.error());
    }
    if (checkpointFails(RuntimeCheckpoint::kAfterRuntimePrepare)) {
        abortPublication();
        return foundation::Result<SceneSyncReceipt>::failure(
            {foundation::ErrorCode::kParticipantRejected, "RuntimeScene checkpoint failure"});
    }
    // Bounds staging is a real participant operation: derive bounds for each
    // semantically affected object before the Scene transaction prepares
    // record/spatial/invalidation state.  The resulting values are consumed by
    // the compiled SceneDelta; no published participant is touched here.
    for (const auto& change : input.changes->objects()) {
        if (checkpointFails(RuntimeCheckpoint::kBeforeBoundsPrepare)) {
            abortPublication();
            return foundation::Result<SceneSyncReceipt>::failure(
                {foundation::ErrorCode::kParticipantRejected, "Bounds checkpoint failure"});
        }
        if (const auto* object = input.post_state.find(change.object_id)) {
            const auto* derived=runtimePrepared.value().projection.find(object->id);
            const bool finite = runtimePrepared.value().maskOnlyVerified
                ? derived && derived->geometryBounds.isFiniteAndOrdered() &&
                    derived->visualBounds.isFiniteAndOrdered() && derived->worldBounds.isFiniteAndOrdered()
                : computeBounds(*object,derived ? derived->textLayout.get() : nullptr,
                    derived ? std::get_if<scene::ConnectorGeometry>(&derived->derivedGeometry) : nullptr).finite;
            if (!finite) {
                abortPublication();
                return foundation::Result<SceneSyncReceipt>::failure(
                    {foundation::ErrorCode::kInvalidRecord, "Bounds participant rejected non-finite state"});
            }
            // Scene::applyPreparedDelta computes the complete post-delta union.
            // A single changed object's bounds cannot replace the aggregate.
        }
        if (checkpointFails(RuntimeCheckpoint::kAfterBoundsPrepare)) {
            abortPublication();
            return foundation::Result<SceneSyncReceipt>::failure(
                {foundation::ErrorCode::kParticipantRejected, "Bounds checkpoint failure"});
        }
    }
    // The coordinator boundary is the last point at which all participants
    // are still unpublished.  A deterministic failure here must therefore
    // precede SceneBinding's participant prepare/commit transaction.
    const bool maskOnlyVerified = runtimePrepared.value().maskOnlyVerified;
    const auto independentInkInsert = runtimePrepared.value().independentInkInsert;
    pendingPublication_ = std::move(runtimePrepared.value());
    pendingGeneration_ = input.after_generation;
    pendingRevision_ = SceneRevision(input.after_generation.value());
    const TextBoundsCompiler textCompiler(compiler,pendingPublication_->projection,binding_._scene,
        binding_._scene._records, pendingPublication_->localized, pendingPublication_->changedRecords, maskOnlyVerified,
        pendingPublication_->shiftedInkCount, pendingPublication_->derivedUpdates);
    auto incremental = binding_.synchronize(
        textCompiler, input, &IncrementalRuntimeCoordinator::transactionCheckpoint, this,
        &IncrementalRuntimeCoordinator::publishPending, this);
    if (incremental) {
        if (incremental.value().disposition == SceneSyncDisposition::kAppliedIncremental) {
            incremental.value().maskOnlyVerified = maskOnlyVerified;
            if (incremental.value().apply.recordsTouched == 1)
                incremental.value().independentInkInsert = independentInkInsert;
        }
        return incremental;
    }
    abortPublication();
    if (incremental.error().code != foundation::ErrorCode::kRequiresFullRebuild) {
        return incremental;
    }

    // An unsafe/unsupported incremental continuation is explicitly recovered
    // through the independent full compiler path. The recovery receipt is
    // distinguishable and never reported as incremental success.
    const SceneCommitInput recoveryInput(input.after_generation, input.post_state);
    auto recovered = recover(compiler, recoveryInput);
    if (!recovered) return recovered;
    auto receipt = std::move(recovered.value());
    receipt.incrementalFailure = incremental.error();
    return foundation::Result<SceneSyncReceipt>::success(std::move(receipt));
}

foundation::Result<SceneSyncReceipt> IncrementalRuntimeCoordinator::recover(
    const ISemanticSceneCompiler& compiler,
    const SceneCommitInput& input) {
    G5_SCOPE(g5Recovery,g5::Tag::scene_apply,g5::Purpose::none);

    if (unverifiedDesignProjection(input.post_state)) {
        return foundation::Result<SceneSyncReceipt>::failure(
            {foundation::ErrorCode::kParticipantRejected, "Design state projection is not verified"});
    }

    if (input.changes != nullptr) {
        return foundation::Result<SceneSyncReceipt>::failure(
            {foundation::ErrorCode::kInvalidRevision,
             "Full runtime recovery must not carry a ChangeSet"});
    }
    ++runtimeScene_._work.materializationCalls;runtimeScene_._work.materializationRecords+=input.post_state.size();
    auto materialized = internal::materializeFullScene(input.post_state,textLayoutService_,deferConnectorRoutes_);
    if (!materialized) {
        return foundation::Result<SceneSyncReceipt>::failure(materialized.error());
    }
    auto runtimePrepared = runtimeScene_.prepare(
        projectionFromMaterialized(std::move(materialized.value())));
    if (runtimePrepared) runtimePrepared.value().fullProjectionAuthority = true;
    if (!runtimePrepared) {
        return foundation::Result<SceneSyncReceipt>::failure(runtimePrepared.error());
    }
    publicationGate_.previousGeneration = runtimeScene_.generation();
    publicationGate_.previousRevision = binding_._scene.revision();
    publicationGate_.generation = input.after_generation;
    publicationGate_.revision = SceneRevision(input.after_generation.value());
    publicationGate_.transactionActive = true;
    publicationGate_.observation = &IncrementalRuntimeCoordinator::observePublication;
    publicationGate_.observationContext = this;
    runtimeScene_._stableProjection = runtimeScene_._projection;
    runtimeScene_._stableLookup = runtimeScene_._lookup;
    binding_._scene._stablePublishedRecords = binding_._scene._publishedRecords;
    binding_._scene._stablePublishedBounds = binding_._scene._publishedBounds;
    binding_._scene._stableInvalidationGeneration = binding_._scene._invalidationGeneration;
    binding_._scene._stablePublishedInvalidation = binding_._scene._publishedInvalidation;
    if (checkpointFails(RuntimeCheckpoint::kBeforePublication)) {
        abortPublication();
        return foundation::Result<SceneSyncReceipt>::failure(
            {foundation::ErrorCode::kParticipantRejected, "Recovery publication checkpoint failure"});
    }
    const TextBoundsCompiler textCompiler(compiler,runtimePrepared.value().projection,binding_._scene,binding_._scene._records);
    auto result = binding_.rebuild((textLayoutService_||deferConnectorRoutes_) ? static_cast<const ISemanticSceneCompiler&>(textCompiler) : compiler, input);
    if (!result) {
        abortPublication();
        return result;
    }
    binding_._scene.stageSemanticGeneration(input.after_generation);
    binding_._scene.publishStagedSnapshot();
    runtimeScene_.publish(std::move(runtimePrepared.value()));
    if (publicationGate_.observation != nullptr) {
        publicationGate_.observation(publicationGate_.observationContext);
    }
    if (testPublicationObserver_ != nullptr) {
        testPublicationObserver_(testPublicationObserverContext_);
    }
    publicationGate_.transactionActive = false;
    publicationGate_.observation = nullptr;
    publicationGate_.observationContext = nullptr;
    G5_OBSERVE(g5::Kind::Scene,g5::Tag::scene_apply,true,input.after_generation.value(),runtimeScene_.generation().value(),binding_._scene.revision().value());
    return result;
}

foundation::Result<SceneSyncReceipt> IncrementalRuntimeCoordinator::refreshTextResources() {
    if(!textLayoutService_) return foundation::Result<SceneSyncReceipt>::failure(
        {foundation::ErrorCode::kInvalidArgument,"No application text layout service is bound"});
    auto next=runtimeScene_._projection;
    CompiledSceneDelta delta{binding_._scene.revision(),SceneRevision(binding_._scene.revision().value()+1),{},std::nullopt};
    const auto published=binding_._scene.read();
    for(auto& record:next.records) {
        const semantic::RichTextContent* textContent = nullptr;
        const auto* section=std::get_if<semantic::SectionContent>(&record.content.get());
        if (record.kind == semantic::ObjectKind::kRichText)
            textContent = std::get_if<semantic::RichTextContent>(&record.content.get());
        else if (const auto* shape = std::get_if<semantic::ShapeContent>(&record.content.get());
                 shape != nullptr && shape->label.has_value())
            textContent = &*shape->label;
        const auto* shape = std::get_if<semantic::ShapeContent>(&record.content.get());
        if (textContent == nullptr && shape == nullptr && section == nullptr && record.kind!=semantic::ObjectKind::kTable) continue;
        auto layout=std::holds_alternative<semantic::TableContent>(record.content.get()) ? textLayoutService_->resolveTable(record.objectId,std::get<semantic::TableContent>(record.content.get())) : section ? textLayoutService_->resolveSectionTitle(record.objectId,*section)
                          : shape ? textLayoutService_->resolveShape(record.objectId, *shape, record.transform)
                          : textLayoutService_->resolve(record.objectId,*textContent);
        if(record.textLayout && record.textLayout->digest==layout->digest) continue;
        semantic::ObjectRecord source{}; source.id=record.objectId; source.kind=record.kind;
        source.transform=record.transform; source.properties=record.properties; source.content=record.content;
        const auto bounds=record.kind == semantic::ObjectKind::kRichText
            ? computeBounds(source,layout.get()) : computeBounds(source,nullptr);
        if(!bounds.finite) return foundation::Result<SceneSyncReceipt>::failure(
            {foundation::ErrorCode::kInvalidRecord,"Resource-derived text bounds are non-finite"});
        record.textLayout=std::move(layout); record.geometryBounds=bounds.geometry;
        record.visualBounds=bounds.visual; record.worldBounds=bounds.world;
        record.referenceGeometryDigest=record.textLayout->digest;
        const auto* before=published.find(record.objectId);
        if(!before) return foundation::Result<SceneSyncReceipt>::failure(
            {foundation::ErrorCode::kMissingObject,"Text contribution missing from published Scene"});
        auto after=*before; after.worldBounds=bounds.world;
        delta.mutations.push_back({SceneMutationKind::kUpdate,record.objectId,*before,after});
    }
    if(delta.mutations.empty()) return foundation::Result<SceneSyncReceipt>::success(
        {published.revision(),runtimeScene_.generation(),SceneSyncDisposition::kAppliedIncremental,
         SceneApplyReceipt{published.revision(),published.revision(),0,0,0,{}},std::nullopt});
    auto preparedRuntime = runtimeScene_.prepare(std::move(next));
    if (!preparedRuntime) return foundation::Result<SceneSyncReceipt>::failure(preparedRuntime.error());
    preparedRuntime.value().fullProjectionAuthority = runtimeScene_._fullProjectionAuthority;
    publicationGate_.previousGeneration=runtimeScene_.generation();
    publicationGate_.previousRevision=published.revision();
    publicationGate_.generation=preparedRuntime.value().projection.generation; publicationGate_.revision=delta.afterRevision;
    publicationGate_.transactionActive=true;
    publicationGate_.observation=&IncrementalRuntimeCoordinator::observePublication;
    publicationGate_.observationContext=this;
    runtimeScene_._stableProjection=runtimeScene_._projection;
    runtimeScene_._stableLookup=runtimeScene_._lookup;
    binding_._scene._stablePublishedRecords=binding_._scene._publishedRecords;
    binding_._scene._stablePublishedBounds=binding_._scene._publishedBounds;
    binding_._scene._stableInvalidationGeneration=binding_._scene._invalidationGeneration;
    binding_._scene._stablePublishedInvalidation=binding_._scene._publishedInvalidation;
    pendingGeneration_=preparedRuntime.value().projection.generation; pendingRevision_=delta.afterRevision;
    pendingPublication_=std::move(preparedRuntime.value());
    auto applied=binding_._scene.applyPreparedDelta(std::move(delta),
        &IncrementalRuntimeCoordinator::transactionCheckpoint,this,
        &IncrementalRuntimeCoordinator::publishPending,this);
    if(!applied) { abortPublication(); return foundation::Result<SceneSyncReceipt>::failure(applied.error()); }
    return foundation::Result<SceneSyncReceipt>::success({applied.value().afterRevision,pendingGeneration_,
        SceneSyncDisposition::kAppliedIncremental,std::move(applied.value()),std::nullopt});
}


foundation::Result<SceneSyncReceipt> IncrementalRuntimeCoordinator::publishConnectorRoutes(
    std::span<const std::pair<semantic::ObjectId, scene::ConnectorGeometry>> routes,
    semantic::SemanticGeneration generation) {
    if (generation != runtimeScene_.generation()) return foundation::Result<SceneSyncReceipt>::failure(
        {foundation::ErrorCode::kInvalidRevision,"Stale connector solve"});
    RuntimeScene::PreparedPublication next{runtimeScene_};
    bool updateGroups = false;
    CompiledSceneDelta delta{binding_._scene.revision(),SceneRevision(binding_._scene.revision().value()+1),{},std::nullopt};
    const auto published=binding_._scene.read();
    for (const auto& [id,geometry]:routes) {
        const auto* it=runtimeScene_.find(id);
        const auto* before=binding_._scene._records.find(id);
        if(!it||!before||it->kind!=semantic::ObjectKind::kConnector) continue;
        semantic::ObjectRecord object{};object.id=id;object.kind=it->kind;object.kind_version=it->kindVersion;
        object.transform=it->transform;object.content=it->content;object.properties=it->properties;
        const auto bounds=computeBounds(object,nullptr,&geometry);
        if(!bounds.finite) return foundation::Result<SceneSyncReceipt>::failure(
            {foundation::ErrorCode::kInvalidRecord,"Non-finite routed bounds"});
        std::string digest = "route:" + std::to_string(static_cast<unsigned>(geometry.status));
        for (const auto p : geometry.route) digest += ":" + std::to_string(p.x) + "," + std::to_string(p.y);
        const auto* installed = std::get_if<scene::ConnectorGeometry>(&it->derivedGeometry);
        const auto* visible = std::get_if<scene::ConnectorGeometry>(&before->derivedGeometry);
        if (installed && *installed == geometry && visible && *visible == geometry &&
            it->geometryBounds == bounds.geometry && it->visualBounds == bounds.visual &&
            it->worldBounds == bounds.world && before->worldBounds == bounds.world &&
            it->referenceGeometryDigest == digest) continue;
        updateGroups |= it->placement.parent_id.has_value() && it->worldBounds!=bounds.world;
        const auto index=static_cast<std::size_t>(it-runtimeScene_.records().data());
        auto& record=next.projection.records[index];
        record.derivedGeometry=geometry;record.geometryBounds=bounds.geometry;
        record.visualBounds=bounds.visual;record.worldBounds=bounds.world;
        record.referenceGeometryDigest=std::move(digest);
        auto after=*before;after.worldBounds=bounds.world;after.derivedGeometry=geometry;
        after.contentRevision=ContentRevision(before->contentRevision.value()+1);
        delta.mutations.push_back({SceneMutationKind::kUpdate,id,*before,after});
    }
    if(delta.mutations.empty()) return foundation::Result<SceneSyncReceipt>::success(
        {published.revision(),runtimeScene_.generation(),SceneSyncDisposition::kAppliedIncremental,
         SceneApplyReceipt{published.revision(),published.revision(),0,0,0,{}},std::nullopt});
    if (updateGroups) {
        scene::projectGroupBounds(next.projection.records);
        for (const auto& record : next.projection.records) {
            if (record.kind != semantic::ObjectKind::kGroup) continue;
            const auto* before = binding_._scene._records.find(record.objectId);
            if (!before || before->worldBounds == record.worldBounds) continue;
            auto after = *before;
            after.worldBounds = record.worldBounds;
            after.contentRevision = ContentRevision(before->contentRevision.value()+1);
            delta.mutations.push_back({SceneMutationKind::kUpdate, record.objectId, *before, std::move(after)});
        }
    }
    publicationGate_.previousGeneration=runtimeScene_.generation();
    publicationGate_.previousRevision=published.revision();
    publicationGate_.generation=generation; publicationGate_.revision=delta.afterRevision;
    publicationGate_.transactionActive=true;
    publicationGate_.observation=&IncrementalRuntimeCoordinator::observePublication;
    publicationGate_.observationContext=this;
    runtimeScene_._stableProjection=runtimeScene_._projection;
    runtimeScene_._stableLookup=runtimeScene_._lookup;
    binding_._scene._stablePublishedRecords=binding_._scene._publishedRecords;
    binding_._scene._stablePublishedBounds=binding_._scene._publishedBounds;
    binding_._scene._stableInvalidationGeneration=binding_._scene._invalidationGeneration;
    binding_._scene._stablePublishedInvalidation=binding_._scene._publishedInvalidation;
    pendingGeneration_=generation; pendingRevision_=delta.afterRevision;
    pendingPublication_=std::move(next);
    auto applied=binding_._scene.applyPreparedDelta(std::move(delta),
        &IncrementalRuntimeCoordinator::transactionCheckpoint,this,
        &IncrementalRuntimeCoordinator::publishPending,this);
    if(!applied) { abortPublication(); return foundation::Result<SceneSyncReceipt>::failure(applied.error()); }
    return foundation::Result<SceneSyncReceipt>::success({applied.value().afterRevision,pendingGeneration_,
        SceneSyncDisposition::kAppliedIncremental,std::move(applied.value()),std::nullopt});
}

} // namespace canvas
