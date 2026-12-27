#include "document_variable_theme_intent.hpp"
#include "document_variable_object_values.hpp"
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/semantic/normalizer.hpp"
#include "canvas/semantic/staged_object_view.hpp"
#include "accepted_operation_access.hpp"
#include "nested_frame_profile.hpp"
#include "theme_profile.hpp"
#include "document_variable_frame_values.hpp"
#include "frame_layout_candidate.hpp"
#include "first_component_intent.hpp"
#include "component_expansion_after_audit.hpp"
#include "document_variable_instance_colors.hpp"
#include "canvas/interaction/internal/frame_layout_text.hpp"
#include <algorithm>
#include <array>
#include <limits>

namespace canvas::interaction {
using namespace semantic;
namespace {
using Role = semantic::internal::IdentityRole;
using Ids = std::vector<ObjectId>;

EditDesignStateOpV1 createPalette(const internal::ThemeRequest& request, const Ids& ids, OperationId operation) {
    const auto object = ids[0], color = ids[1], spacing = ids[2], style = ids[3],
               initial = ids[4], alternate = ids[5], binding = ids[6];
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
                               Role::kMode, Role::kMode, Role::kBinding, Role::kObject, Role::kObject,
                               Role::kBinding, Role::kBinding, Role::kRange, Role::kEndpoint, Role::kEndpoint};
    for (std::size_t i = 0; i < std::min(ids.size(), roles.size()); ++i) {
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
    if (!request.label.empty()) {
        const auto root = ids[7], text = ids[8], paragraph = ids[14];
        ObjectRecord frame;
        frame.id = root;
        frame.kind = ObjectKind::kFrame;
        frame.kind_version = 1;
        frame.placement.order_key = OrderKey({1});
        FrameContentV1 layout;
        layout.axis = DesignAxis::kVertical;
        layout.width = {DesignSizing::kFixed, 240};
        layout.height = {DesignSizing::kHug, {}};
        layout.main_align = layout.cross_align = DesignAlign::kStart;
        layout.gap = a.spacing;
        frame.content = layout;
        shape.placement.parent_id = root;
        ObjectRecord rich;
        rich.id = text;
        rich.kind = ObjectKind::kRichText;
        rich.kind_version = 2;
        rich.placement = {root, OrderKey({2})};
        RichTextContent content;
        content.layout = RichTextLayout{240};
        content.document.paragraphs = {{paragraph, {ParagraphAlignment::kLeft, 1, 0, 0}, {{request.label, a.style}}}};
        rich.content = std::move(content);
        DesignTarget gap, label;
        gap.kind = DesignTargetKind::kFrameGap;
        gap.object_id = root;
        label.kind = DesignTargetKind::kTextStyle;
        label.object_id = text;
        label.text_container = TextContainer{TextContainerKind::kTextObject, {}, {}};
        label.text_range_id = ids[11];
        state.bindings.push_back({ids[9], gap, spacing});
        state.bindings.push_back({ids[10], label, style});
        const auto length = static_cast<std::uint32_t>(std::count_if(request.label.begin(), request.label.end(),
            [](unsigned char c) { return (c & 0xc0) != 0x80; }));
        state.ranges.push_back({ids[11], {ids[12], paragraph, 0, EndpointAffinity::kBefore},
                                         {ids[13], paragraph, length, EndpointAffinity::kAfter}});
        auto& scoped = state.scoped_identities.emplace_back();
        scoped.key = {semantic::internal::IdentityScope::kParagraph, paragraph, text, label.text_container};
        scoped.role = scoped.origin.initial_role = Role::kParagraph;
        scoped.origin.creation_operation = operation;
        edit.objects.push_back({root, {}, std::move(frame)});
        edit.objects.push_back({text, {}, std::move(rich)});
    }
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

std::optional<internal::ThemeReceipt> internal::ThemeSubmitter::bindLayout(CanvasEditingRuntime& owner,
    const SemanticReadView& view, const FirstComponentReceipt& receipt, const ThemeRequest& layout) {
    if (layout.label.empty() || layout.shape.label) return {};
    return submit(owner, view, &layout, {}, &receipt);
}

std::optional<internal::ThemeReceipt> internal::ThemeSubmitter::bindInstance(CanvasEditingRuntime& owner,
    const SemanticReadView& view, const FirstComponentReceipt& receipt, ColorValue initial, ColorValue alternate) {
    ThemeRequest colors{};
    colors.initial.fill = initial;
    colors.alternate.fill = alternate;
    return submit(owner, view, &colors, {}, &receipt);
}

std::optional<internal::ThemeReceipt> internal::ThemeSubmitter::nestedFrames(CanvasEditingRuntime& owner,
    const SemanticReadView& view, const DesignDimension& width, const NestedFrameSeed* create) {
    return submit(owner, view, nullptr, {}, nullptr, &width, create);
}

std::optional<internal::ThemeReceipt> internal::ThemeSubmitter::submit(CanvasEditingRuntime& owner,
    const SemanticReadView& view, const ThemeRequest* request, ObjectId mode, const FirstComponentReceipt* receipt,
    const DesignDimension* width, const NestedFrameSeed* create) try {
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
             std::ranges::none_of(view.designState()->document_identities,
                 [&](const auto& entry) { return entry.origin.creation_operation == candidate; }))) {
            operation = candidate;
            break;
        }
    }
    if (operation.isZero()) return {};
    EditDesignStateOpV1 edit;
    ObjectId initial{}, alternate{};
    const auto reserve = [&](auto& reserved) {
        // Reserve from the same origin and ordinal domain as allocateObjectIdentity.
        // Only the successful commit consumes the owner's ordinals.
        for (auto& id : reserved) {
            do {
                if (!nextObject || nextObject == UINT64_MAX) return false;
                id = ObjectId::fromUint64(nextObject++);
                id.bytes[15] = 0x4FU;
                for (std::size_t i = 0; i < id.bytes.size(); ++i) id.bytes[i] ^= owner.operationNamespace_.bytes[i];
            } while (id.isZero());
        }
        return true;
    };
    if (width) {
        if (!owner.sessionFramePublication_ || !sink) return {};
        if (!view.designState()) {
            if (!owner.textReady() || view.size() || generation.value() || ordinal || owner.submittedOperationCount_ ||
                owner.history_.canUndo() || owner.history_.canRedo() || owner.acceptedAdoptionEvidence_) return {};
            edit.after.emplace();
            std::array<ObjectId, 3> ids;
            if (!create || !reserve(ids)) return {};
            for (const auto& id : ids) {
                auto& identity = edit.after->document_identities.emplace_back();
                identity.key.id = id;
                identity.origin.creation_operation = operation;
            }
            for (std::size_t i = 0; i < ids.size(); ++i) {
                ObjectRecord o;
                o.id = ids[i];
                o.kind_version = 1;
                o.placement.order_key = OrderKey({1});
                if (i) o.placement.parent_id = ids[i-1];
                if (i == 2) {
                    o.kind = ObjectKind::kShape;
                    o.content = ShapeContent{1, create->leafWidth, create->height, {}};
                    o.properties.entries = {{0x100U, FillStyleValue{SolidFill{create->fill}}}};
                } else {
                    o.kind = ObjectKind::kFrame;
                    FrameContentV1 frame;
                    frame.axis = DesignAxis::kHorizontal;
                    frame.width = {DesignSizing::kFixed, i ? create->innerWidth : create->outerWidth};
                    frame.height = {DesignSizing::kFixed, create->height};
                    frame.main_align = i ? DesignAlign::kEnd : DesignAlign::kStart;
                    frame.cross_align = DesignAlign::kStart;
                    if (!i) frame.children = {{ids[1], *width, {}}};
                    o.content = frame;
                }
                edit.objects.push_back({o.id, {}, o});
            }
            initial = ids[0];
            alternate = ids[1];
        } else {
            if (create || !owner.themeSceneReady() || view.size() != 3 || !view.manifest()) return {};
            const auto live = view.allObjects();
            if (!semantic::internal::validNestedFrames(*view.designState(), live, *view.manifest())) return {};
            const auto root = std::ranges::find_if(live, [](const auto& o){return !o.placement.parent_id;});
            auto changed = *root;
            auto& constraint = std::get<FrameContentV1>(changed.content).children.front();
            if (constraint.width == *width) return {};
            constraint.width = *width;
            initial = root->id;
            alternate = constraint.object_id;
            edit.before = edit.after = *view.designState();
            edit.objects.push_back({root->id, *root, changed});
        }
    } else if (request) {
        if (!owner.textReady() || request->label.size() > 1024) return {};
        if (receipt) {
            const auto& ids = receipt->ids;
            if (ordinal != 1 || generation.value() != 1 || receipt->generation != generation ||
                receipt->stamp.runtime_epoch != epoch || receipt->stamp.ordinal.value() != ordinal ||
                !owner.acceptedAdoptionEvidence_ || owner.acceptedAdoptionEvidence_->operation != ids.operation ||
                !view.designState() || view.size() != 1 || !view.manifest() ||
                view.designState()->document_identities.size() != 4) return {};
            const auto* root = view.find(ids.instance);
            if (!root) return {};
            const auto child = semantic::internal::componentOccurrence(*view.designState(), *root, *view.manifest());
            if (!child || child->id != ids.materialized || child->properties.entries.size() != 1 ||
                child->properties.entries.front().field_id != 0x100U ||
                std::get<ComponentInstanceContentV1>(root->content).mappings.front().source !=
                    SourcePath{{ids.definition, ids.source}}) return {};
            const auto& fill = std::get<FillStyleValue>(child->properties.entries.front().value);
            if (!std::holds_alternative<SolidFill>(fill)) return {};
            edit.before = *view.designState();
            edit.after = edit.before;
            edit.after->variables.push_back({{}, VariableType::kColor, std::get<SolidFill>(fill).color});
        } else if (request->shape.label || view.designState() || view.size() || generation.value() || ordinal ||
            owner.submittedOperationCount_ || owner.history_.canUndo() || owner.history_.canRedo() ||
            owner.acceptedAdoptionEvidence_) return {};
        const bool combined = receipt && !request->label.empty();
        Ids ids(combined ? 16 : receipt ? 4 : request->label.empty() ? 7 : 15);
        if (!reserve(ids)) return {};
        if (combined) {
            edit = createPalette(*request, ids, operation);
            edit.before = *view.designState();
            auto& state = *edit.after;
            state.definitions = edit.before->definitions;
            state.document_identities.insert(state.document_identities.end(),
                edit.before->document_identities.begin(), edit.before->document_identities.end());
            auto& binding = state.document_identities.emplace_back();
            binding.key.id = ids[15];
            binding.role = binding.origin.initial_role = Role::kBinding;
            binding.origin.creation_operation = operation;
            DesignTarget target;
            target.kind = DesignTargetKind::kFillColor;
            target.object_id = receipt->ids.instance;
            target.instance_source = SourcePath{{receipt->ids.definition, receipt->ids.source}};
            state.bindings.push_back({ids[15], target, ids[1]});
            for (auto& item : edit.objects)
                if (item.after->kind == ObjectKind::kFrame) item.after->placement.order_key = OrderKey({2});
            initial = ids[4];
            alternate = ids[5];
        } else if (receipt) {
            auto& state = *edit.after;
            state.variables.front().variable_id = ids[0];
            initial = ids[1];
            alternate = ids[2];
            state.modes = {{initial, {{ids[0], request->initial.fill}}}, {alternate, {{ids[0], request->alternate.fill}}}};
            state.active_mode_id = initial;
            DesignTarget target;
            target.kind = DesignTargetKind::kFillColor;
            target.object_id = receipt->ids.instance;
            target.instance_source = SourcePath{{receipt->ids.definition, receipt->ids.source}};
            state.bindings = {{ids[3], target, ids[0]}};
            constexpr std::array roles{Role::kVariable, Role::kMode, Role::kMode, Role::kBinding};
            for (std::size_t i = 0; i < roles.size(); ++i) {
                auto& entry = state.document_identities.emplace_back();
                entry.key.id = ids[i];
                entry.role = entry.origin.initial_role = roles[i];
                entry.origin.creation_operation = operation;
            }
        } else {
            initial = ids[4];
            alternate = ids[5];
            edit = createPalette(*request, ids, operation);
        }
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
    const bool editBefore = edit.before.has_value();
    auto normalized = normalizeOperation(Operation{operation, owner.documentId_, 1, 1, std::move(edit)});
    if (!normalized.ok() || !owner.ownsSemanticReadView(view)) return {};
    if (!owner.beginExplicitIntentInternal(width ? editBefore : !request)) return {};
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
    return std::this_thread::get_id() == ownerThread_ && !closed_ && surface_.available &&
        !frameRecoveryActive_ && !frameCompensationActive_ && !publicationCallbackActive_ && !explicitIntentActive_ && !historyPublicationPending_ &&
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
    if ((post.size() != 1 && post.size() != 3 && post.size() != 4) || !post.designState()) return false;
    auto live = post.allObjects();
    if (post.designState()->document_identities.size() == 3) {
        if (!semantic::internal::validNestedFrames(*post.designState(), live, manifest)) return false;
        const auto root = std::ranges::find_if(live, [](const auto& o){return !o.placement.parent_id;});
        auto leaf = std::ranges::find(live, ObjectKind::kShape, &ObjectRecord::kind);
        const auto* child = post.find(*leaf->placement.parent_id);
        auto painted = *leaf;
        leaf->properties.entries.clear(); // validated solid fill is paint only
        const auto candidate = internal::stageFrameReadRecords(live, root->id);
        if (!candidate.root) return false;
        const auto solved = internal::solveFrameLayout(*candidate.root, {});
        if (!solved.root || solved.root->children.size() != 1 || solved.root->children.front().children.size() != 1) return false;
        const auto& inner = solved.root->children.front();
        const auto& box = inner.children.front();
        painted.placement.parent_id.reset();
        painted.transform.tx = inner.x + box.x;
        painted.transform.ty = inner.y + box.y;
        StagedObjectView projection(post);
        if (!projection.stageDelete(root->id) || !projection.stageDelete(child->id) ||
            !projection.stageReplace(std::move(painted))) return false;
        const auto before = semanticGeneration_.current();
        const auto after = changes ? changes->afterGeneration() : before;
        const SceneCommitInput input(before, after, SemanticReadView(projection, after, &manifest), changes);
        return sceneCoordinator_->prepareThemeProjection(*sceneCompiler_, input, &*root,
            solved.root->width, solved.root->height, child, inner.width, inner.height);
    }
    if (!semantic::internal::validThemeGraph(*post.designState(), live, manifest)) return false;
    const auto& state = *post.designState();
    StagedObjectView projection(post);
    const bool combined = live.size() == 4;
    if (!state.definitions.empty()) {
        const auto instance = std::ranges::find(live, ObjectKind::kComponentInstance, &ObjectRecord::kind);
        if (instance == live.end()) return false;
        auto root = *instance;
        const auto base = combined ? semantic::internal::layoutComponentBase(state) : semantic::internal::componentThemeBase(state);
        if (!base) return false;
        auto child = semantic::internal::componentOccurrence(*base, root, manifest);
        if (!child) return false;
        const auto& mapping = std::get<ComponentInstanceContentV1>(root.content).mappings.front();
        const auto expanded = semantic::internal::expandComponentAfterAudit(state, live, root.id);
        const auto resolved = document_variables::calculateInstanceFillColor(state, live, expanded,
            root.id, mapping.source, mapping.materialized_id);
        if (!resolved.value || resolved.value->source != document_variables::Source::mode) return false;
        child->properties.entries.front().value = resolved.value->fill;
        root.kind = ObjectKind::kGroup;
        root.content = GroupContent{};
        if (!projection.stageReplace(root) || !projection.stageCreate(std::move(*child))) return false;
        if (!combined) {
            const auto before = semanticGeneration_.current();
            const auto after = changes ? changes->afterGeneration() : before;
            const SceneCommitInput input(before, after, SemanticReadView(projection, after, &manifest), changes);
            return sceneCoordinator_->prepareThemeProjection(*sceneCompiler_, input, nullptr, 0, 0);
        }
        // Only the Frame subtree enters the layout solver. The instance was
        // resolved above from the same audited post-state and mode.
        live.erase(instance);
    }
    auto& shape = *std::ranges::find(live, ObjectKind::kShape, &ObjectRecord::kind);
    auto painted = document_variables::calculateObjectColors(state, shape);
    if (!painted.object) return false;
    std::optional<ObjectRecord> boundary;
    double width = 0, height = 0;
    if (live.size() == 3) {
        if (!textLayoutService_) return false;
        auto& frame = *std::ranges::find(live, ObjectKind::kFrame, &ObjectRecord::kind);
        auto& label = *std::ranges::find(live, ObjectKind::kRichText, &ObjectRecord::kind);
        auto spacing = document_variables::calculateFrameValues(state, frame);
        document_variables::TextStyleProjectionBudget budget;
        auto style = document_variables::resolveTextStyleProjection(state, label, budget);
        if (!spacing.values || !style.content) return false;
        label.content = *style.content;
        std::get<FrameContentV1>(frame.content).gap = spacing.values->gap;
        // Only the audited solid fill is paint-only. Keep it on the Scene
        // record and omit it from the geometry-only input to the solver.
        shape.properties.entries.clear();
        auto candidate = internal::stageFrameReadRecords(live, frame.id);
        if (!candidate.root || candidate.preorder != std::vector<ObjectId>{frame.id, shape.id, label.id}) return false;
        const auto& entry = *semantic::internal::layoutFont(state, manifest);
        const auto layout = textLayoutService_->resolveFrameMeasurement(label.id, *style.content,
            static_cast<float>(style.content->layout->wrap_width));
        if (!layout || layout->fonts.empty() || layout->runs.empty() || layout->usesSubstitutedFont ||
            !layout->diagnostics.empty()) return false;
        for (const auto& font : layout->fonts)
            if (font.resourceId != entry.resource_id || !font.bytes || font.bytes->size() != entry.byte_length ||
                entry.content_hash != "sha256:" + font.sha256) return false;
        const auto solved = internal::solveFrameLayout(*candidate.root,
            internal::makeFrameTextMeasurer(*textLayoutService_, {&label}, {}));
        if (!solved.root || solved.root->children.size() != 2) return false;
        width = solved.root->width;
        height = solved.root->height;
        boundary = frame;
        // Compile the verified children in world space. Scene restores their
        // parent and adds the solved Frame boundary before reserving publication.
        painted.object->placement.parent_id.reset();
        label.placement.parent_id.reset();
        if (combined) {
            painted.object->placement.order_key = OrderKey({2});
            label.placement.order_key = OrderKey({3});
        }
        painted.object->transform.tx = solved.root->children[0].x;
        painted.object->transform.ty = solved.root->children[0].y;
        label.transform.tx = solved.root->children[1].x;
        label.transform.ty = solved.root->children[1].y;
        if (!projection.stageDelete(frame.id) || !projection.stageReplace(label)) return false;
    }
    if (!projection.stageReplace(std::move(*painted.object))) return false;
    const auto before = semanticGeneration_.current();
    const auto after = changes ? changes->afterGeneration() : before;
    const SceneCommitInput input(before, after, SemanticReadView(projection, after, &manifest), changes);
    return sceneCoordinator_->prepareThemeProjection(*sceneCompiler_, input, boundary ? &*boundary : nullptr, width, height);
}

SnapshotRestoreOutcome CanvasEditingRuntime::restoreTheme(const SemanticSnapshot& snapshot,
    const SnapshotBootstrapper::CheckpointBinding& binding, ResourceManifest& manifest) {
    using Outcome = SnapshotRestoreOutcome;
    constexpr auto capability = SnapshotCapability::kCurrent;
    if (&manifest != resourceManifestPort_ || semanticObjects_.designState() || themeSceneBasis_ ||
        canonicalCommitOrdinal() || semanticGeneration_.current().value() || history_.canUndo() || history_.canRedo() ||
        binding.document != snapshot.document_id || binding.source_revision != snapshot.document_revision ||
        binding.frontier != snapshot.recovery_frontier || binding.checkpoint_digest != snapshot.checkpoint_digest ||
        !SnapshotCodec::encode(snapshot, capability).ok()) return Outcome::kInvalid;
    StagedObjectView staged(semanticObjects_);
    staged.stageDesignState(snapshot.design_state);
    staged.stageDocumentBackground(snapshot.background);
    for (const auto& o : snapshot.objects) if (!staged.stageCreate(o)) return Outcome::kInvalid;
    if (!prepareThemeScene(staged, snapshot.manifest, nullptr))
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
    // This complete projection measured the prebound font at the current epoch.
    resourceSceneInvalid_ = false;
    retainThemeSceneBasis();
    return Outcome::kRestored;
}
} // namespace canvas::interaction
