#include "../src/cpu_snapshot_source_preflight.hpp"
#include <utility>

#if defined(CANVAS_SEMANTIC_PROTOBUF)
using namespace canvas::semantic;
using namespace canvas::semantic::internal;
int main() {
    SemanticSnapshot snapshot;
    snapshot.design_state.emplace();
    if (preflightSnapshotSource(snapshot) != SemanticError::kNone) return 1;
    auto& state = *snapshot.design_state;
    state.variables.resize(4097);
    if (preflightSnapshotSource(snapshot) != SemanticError::kLimitExceeded) return 2;
    state.variables.clear();
    ComponentDefinitionV1 definition;
    ObjectRecord source;
    source.kind = ObjectKind::kComponentInstance;
    ComponentInstanceContentV1 instance;
    instance.mappings.resize(1);
    instance.mappings[0].source.resize(34);
    source.content = instance;
    definition.source_objects.push_back(source);
    state.definitions.push_back(definition);
    if (preflightSnapshotSource(snapshot) != SemanticError::kLimitExceeded) return 3;
    auto& nested = std::get<ComponentInstanceContentV1>(state.definitions[0].source_objects[0].content);
    nested.mappings[0].source.resize(33);
    if (preflightSnapshotSource(snapshot) != SemanticError::kNone) return 4;
    SnapshotSourceScan bound;
    bound.limit = 31;
    if (bound.design(state)) return 5;
    state.definitions.clear();
    state.document_identities.resize(1);
    state.document_identities[0].origin.copy_source.emplace();
    state.document_identities[0].origin.copy_source->source_path.resize(34);
    if (preflightSnapshotSource(snapshot) != SemanticError::kLimitExceeded) return 6;
    state.document_identities[0].origin.copy_source->source_path.resize(33);
    if (preflightSnapshotSource(snapshot) != SemanticError::kNone) return 7;
    state.document_identities.clear();
    ObjectRecord frame;
    frame.kind = ObjectKind::kFrame;
    FrameContentV1 frameContent;
    frameContent.children.resize(4097);
    frame.content = std::move(frameContent);
    snapshot.objects = {frame};
    if (preflightSnapshotSource(snapshot) != SemanticError::kLimitExceeded) return 8;
    std::get<FrameContentV1>(snapshot.objects[0].content).children.resize(4096);
    if (preflightSnapshotSource(snapshot) != SemanticError::kNone) return 9;
    ObjectRecord occurrence;
    occurrence.kind = ObjectKind::kComponentInstance;
    ComponentInstanceContentV1 many;
    many.mappings.resize(32768);
    occurrence.content = std::move(many);
    SnapshotSourceScan aggregate;
    if (!aggregate.boundedObject(occurrence) || aggregate.boundedObject(occurrence)) return 10;
    // Neither this unsupported graph nor a root without lineage is a valid checkpoint.
    if (SnapshotCodec::encode(snapshot, SnapshotCapability::kCurrent).ok()) return 11;
    std::vector<std::uint8_t> v4{0x0a, 0x12, 0x0a, 0x10};
    v4.insert(v4.end(), 15, 0); v4.push_back(1);
    v4.insert(v4.end(), {0x10, 0x04, 0x62, 0x02, 0x08, 0x01});
    if (SnapshotCodec::decode(v4, SnapshotCapability::kCurrent).error != SemanticError::kUnsupportedVersion) return 12;
}
#else
int main() { return 0; }
#endif
