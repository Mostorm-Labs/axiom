#include "document_variable_theme_intent.hpp"
#include "document_variable_object_values.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/semantic/normalizer.hpp"
#include "canvas/semantic/staged_object_view.hpp"
#include "accepted_operation_access.hpp"
#include "theme_profile.hpp"
#include <algorithm>
#include <array>
#include <limits>

namespace canvas::interaction {
using namespace semantic;
namespace {
using Role = semantic::internal::IdentityRole;
using Ids = std::array<ObjectId, 7>;

EditDesignStateOpV1 createPalette(const internal::ThemeRequest& request, const Ids& ids, OperationId operation) {
    const auto& [object, color, spacing, style, initial, alternate, binding] = ids;
    EditDesignStateOpV1 edit;
    auto& state = edit.after.emplace();
    const auto& a = request.initial;
    const auto& b = request.alternate;
    state.variables = {{color, VariableType::kColor, a.fill}, {spacing, VariableType::kSpacing, a.spacing},
                       {style, VariableType::kTextStyle, a.style}};
    state.modes = {{initial, {{color, a.fill}, {spacing, a.spacing}, {style, a.style}}},
                   {alternate, {{color, b.fill}, {spacing, b.spacing}, {style, b.style}}}};
    state.active_mode_id = initial;
    DesignTarget target;
    target.object_id = object;
    target.kind = DesignTargetKind::kFillColor;
    state.bindings = {{binding, target, color}};
    constexpr std::array roles{Role::kObject, Role::kVariable, Role::kVariable, Role::kVariable,
                               Role::kMode, Role::kMode, Role::kBinding};
    for (std::size_t i = 0; i < ids.size(); ++i) {
        auto& entry = state.document_identities.emplace_back();
        entry.key.id = ids[i];
        entry.role = entry.origin.initial_role = roles[i];
        entry.origin.creation_operation = operation;
    }
    ObjectRecord shape;
    shape.id = object;
    shape.kind = ObjectKind::kShape;
    shape.kind_version = 1;
    shape.placement.order_key = OrderKey({1});
    shape.properties.entries = {{0x100U, FillStyleValue{SolidFill{a.fill}}}};
    shape.content = request.shape;
    edit.objects.push_back({object, {}, std::move(shape)});
    return edit;
}
} // namespace

std::optional<internal::ThemeReceipt> internal::ThemeSubmitter::create(CanvasEditingRuntime& owner,
    const SemanticReadView& view, const ThemeRequest& request) {
    return submit(owner, view, &request, {});
}

std::optional<internal::ThemeReceipt> internal::ThemeSubmitter::select(CanvasEditingRuntime& owner,
    const SemanticReadView& view, ObjectId mode) {
    return submit(owner, view, nullptr, mode);
}

std::optional<internal::ThemeReceipt> internal::ThemeSubmitter::submit(CanvasEditingRuntime& owner,
    const SemanticReadView& view, const ThemeRequest* request, ObjectId mode) try {
    if (std::this_thread::get_id() != owner.ownerThread_ || !owner.ownsSemanticReadView(view) ||
        !owner.operationNamespaceBound_ || !owner.multiSelectionPermissionAllowed_ ||
        !owner.readOnlyObjects_.empty() || owner.appearanceSession_ || owner.explicitIntentActive_ ||
        owner.historyPublicationPending_ || owner.emptyFrameRequestActive_ || owner.frameRecoveryActive_ ||
        owner.frameCompensationActive_ || owner.designIdReserved() || !owner.competingCanonicalAdmission() ||
        !owner.resourceManifestPort_ || !owner.sceneCoordinator_ || !owner.sceneCompiler_) return {};
    const auto permissions = owner.multiSelectionPermissionRevision_;
    const auto epoch = owner.canonicalCommitClock_.runtimeEpoch();
    const auto ordinal = owner.canonicalCommitOrdinal();
    const auto generation = view.generation();
    const auto* sink = owner.localOperationSink_;
    auto nextOperation = owner.nextHistoryOperationOrdinal_;
    auto nextObject = owner.nextObjectIdentityOrdinal_;
    OperationId operation{};
    for (unsigned i = 0; i < 4096 && nextOperation && nextOperation != UINT64_MAX; ++i) {
        const auto candidate = owner.localOperationIdentity(nextOperation++);
        if (!candidate.isZero() && !semantic::internal::AcceptedOperationAccess::find(owner.appliedOperations_, candidate) &&
            (!view.designState() || view.designState()->document_identities.empty() ||
             view.designState()->document_identities.front().origin.creation_operation != candidate)) {
            operation = candidate;
            break;
        }
    }
    if (operation.isZero()) return {};
    EditDesignStateOpV1 edit;
    ObjectId initial{}, alternate{};
    if (request) {
        if (request->shape.label || view.designState() || view.size() || generation.value() || ordinal ||
            owner.submittedOperationCount_ || owner.history_.canUndo() || owner.history_.canRedo() ||
            owner.acceptedAdoptionEvidence_ || !owner.textReady()) return {};
        Ids ids{};
        // Reserve from the same origin and ordinal domain as allocateObjectIdentity.
        // Only the successful commit consumes the owner's ordinals.
        for (auto& id : ids) {
            do {
                if (!nextObject || nextObject == UINT64_MAX) return {};
                id = ObjectId::fromUint64(nextObject++);
                id.bytes[15] = 0x4FU;
                for (std::size_t i = 0; i < id.bytes.size(); ++i) id.bytes[i] ^= owner.operationNamespace_.bytes[i];
            } while (id.isZero());
        }
        initial = ids[4];
        alternate = ids[5];
        edit = createPalette(*request, ids, operation);
    } else {
        if (!owner.themeSceneReady() || !view.designState() || mode.isZero() ||
            mode == view.designState()->active_mode_id ||
            !semantic::internal::boundedThemePalette(*view.designState())) return {};
        const auto& state = *view.designState();
        if (mode != state.modes[0].mode_id && mode != state.modes[1].mode_id) return {};
        initial = *state.active_mode_id;
        alternate = mode;
        edit.before = state;
        edit.after = state;
        edit.after->active_mode_id = mode;
    }
    auto normalized = normalizeOperation(Operation{operation, owner.documentId_, 1, 1, std::move(edit)});
    if (!normalized.ok() || !owner.ownsSemanticReadView(view)) return {};
    if (!owner.beginExplicitIntentInternal(!request)) return {};
    struct Guard {
        CanvasEditingRuntime& owner;
        ~Guard() { if (owner.explicitIntentActive_) owner.abortExplicitIntent(); }
    } guard{owner};
    if (!owner.prepareExplicitIntentInternal({&normalized.value, 1}, true, {}, true) ||
        !owner.ownsSemanticReadView(view) || owner.multiSelectionPermissionRevision_ != permissions ||
        !owner.multiSelectionPermissionAllowed_ || !owner.readOnlyObjects_.empty() || owner.localOperationSink_ != sink ||
        owner.canonicalCommitOrdinal() != ordinal || owner.canonicalCommitClock_.runtimeEpoch() != epoch ||
        !owner.commitExplicitIntent()) return {};
    owner.nextHistoryOperationOrdinal_ = nextOperation;
    owner.nextObjectIdentityOrdinal_ = nextObject;
    owner.retainThemeSceneBasis();
    const auto& record = *owner.lastAppliedCommit_;
    return ThemeReceipt{record.operation_id, record.commit_stamp, record.after_generation, initial, alternate};
} catch (const std::bad_alloc&) { return {}; }

void CanvasEditingRuntime::retainThemeSceneBasis() noexcept {
    themeSceneBasis_ = DesignIntentBasis{documentId_, semanticGeneration_.current(), canonicalCommitOrdinal(),
        presentationResourceEpoch_, resourceManifestPort_->manifest_revision, surface_.generation, resourceManifestPort_};
}

bool CanvasEditingRuntime::themeSceneReady() const noexcept {
    return !publicationCallbackActive_ && !explicitIntentActive_ && !historyPublicationPending_ &&
        themeSceneBasis_ && themeSceneBasis_->document == documentId_ &&
        themeSceneBasis_->generation == semanticGeneration_.current() && themeSceneBasis_->ordinal == canonicalCommitOrdinal() &&
        themeSceneBasis_->resourceEpoch == presentationResourceEpoch_ && themeSceneBasis_->manifest == resourceManifestPort_ &&
        resourceManifestPort_ && themeSceneBasis_->manifestRevision == resourceManifestPort_->manifest_revision &&
        !resourceSceneInvalid_ && runtimeSceneHost_ && sceneCoordinator_ &&
        runtimeSceneHost_->semanticGeneration() == semanticGeneration_.current() &&
        sceneCoordinator_->runtimeScene().generation() == semanticGeneration_.current() &&
        !sceneCoordinator_->publicationGate_.transactionActive && brushSessions_.empty() && eraserTraces_.empty() &&
        keyedStrokeIds_.empty() && creations_.empty() && !textCreation_ && panPointers_.empty() &&
        dispatchRuntime_.activeCount() == 0 && !selectionTransformActive() && !tableResize_;
}

bool CanvasEditingRuntime::prepareThemeScene(const ObjectStore& post, const ResourceManifest& manifest,
                                            const ChangeSet* changes) {
    if (post.size() != 1 || !post.designState()) return false;
    const auto live = post.allObjects();
    if (!semantic::internal::validThemeGraph(*post.designState(), live, manifest)) return false;
    auto painted = document_variables::calculateObjectColors(*post.designState(), live.front());
    if (!painted.object) return false;
    StagedObjectView projection(post);
    if (!projection.stageReplace(std::move(*painted.object))) return false;
    const auto before = semanticGeneration_.current();
    const auto after = changes ? changes->afterGeneration() : before;
    const SceneCommitInput input(before, after, SemanticReadView(projection, after, &manifest), changes);
    return sceneCoordinator_->prepareThemeProjection(*sceneCompiler_, input);
}

SnapshotRestoreOutcome CanvasEditingRuntime::restoreTheme(const SemanticSnapshot& snapshot,
    const SnapshotBootstrapper::CheckpointBinding& binding, ResourceManifest& manifest) {
    using Outcome = SnapshotRestoreOutcome;
    constexpr auto capability = SnapshotCapability::kAllWithDesignStateV1;
    if (&manifest != resourceManifestPort_ || semanticObjects_.designState() || themeSceneBasis_ ||
        canonicalCommitOrdinal() || semanticGeneration_.current().value() || history_.canUndo() || history_.canRedo() ||
        binding.document != snapshot.document_id || binding.source_revision != snapshot.document_revision ||
        binding.frontier != snapshot.recovery_frontier || binding.checkpoint_digest != snapshot.checkpoint_digest ||
        !SnapshotCodec::encode(snapshot, capability).ok()) return Outcome::kInvalid;
    StagedObjectView staged(semanticObjects_);
    staged.stageDesignState(snapshot.design_state);
    staged.stageDocumentBackground(snapshot.background);
    if (!staged.stageCreate(snapshot.objects.front()) || !prepareThemeScene(staged, snapshot.manifest, nullptr))
        return Outcome::kSceneFailed;
    struct Abort {
        IncrementalRuntimeCoordinator& coordinator;
        ~Abort() { coordinator.abortIntent(); }
    } abort{*sceneCoordinator_};
    if (!sceneCoordinator_->intentBasisMatches()) return Outcome::kSceneFailed;
    auto state = DocumentRuntimeState::kLoading;
    const auto restored = SnapshotBootstrapper::restore(snapshot, capability, state, semanticObjects_, manifest,
                                                       semanticGeneration_, binding);
    if (!restored.restored) return Outcome::kInvalid;
    sceneCoordinator_->commitIntent();
    retainThemeSceneBasis();
    return Outcome::kRestored;
}
} // namespace canvas::interaction
