#include "canvas/semantic/codec.hpp"
#include "canvas/semantic/normalizer.hpp"
#include "canvas/semantic/operation_state_validator.hpp"
#include "canvas/semantic/snapshot.hpp"
#include "canvas/semantic/validator.hpp"

#include <gtest/gtest.h>
#include <limits>

namespace canvas::semantic {
namespace {
const auto objectId = ObjectId::fromUint64(194);
const auto documentId = DocumentId{ObjectId::fromUint64(42)};
const PropertyValue disabledFill = FillStyleValue{NoFill{ColorValue{0, 1, 0, 1}}};
const PropertyValue disabledStroke = StrokeStyleValue{NoStroke{NoStroke::Paint{{1, 0, 0, 1}, 8}}};

ObjectRecord shape() {
    ObjectRecord record;
    record.id = objectId;
    record.kind = ObjectKind::kShape;
    record.kind_version = 1;
    record.content = ShapeContent{1, 60, 60};
    record.placement.order_key = OrderKey({128});
    record.properties.entries = {{0x100, disabledFill}, {0x101, disabledStroke}};
    return record;
}

TEST(RetainedShapePaint, RoundTripsThroughInsertAndPropertyPatch) {
    const auto check = [](OperationPayload payload) {
        const Operation op{OperationId{ObjectId::fromUint64(1)}, documentId, 1, 1, std::move(payload)};
        const auto encoded = SemanticCodec::encodeProtobufOperation(op);
        ASSERT_TRUE(encoded.ok());
        const auto decoded = SemanticCodec::decodeProtobufOperation(encoded.bytes);
        ASSERT_TRUE(decoded.ok());
        EXPECT_EQ(decoded.operation.payload, op.payload);
    };
    check(InsertObjectsOp{{shape()}});
    check(PatchPropertiesOp{{{objectId, 0x100, PropertyPatchAction::kSet, disabledFill},
                             {objectId, 0x101, PropertyPatchAction::kSet, disabledStroke}}});
}

TEST(RetainedShapePaint, SnapshotRequiresSupportOnlyWhenValuesArePresent) {
    SemanticSnapshot snapshot;
    snapshot.document_id = documentId;
    snapshot.schema_version = 3;
    snapshot.document_revision = 1;
    snapshot.digest_algorithm = 1;
    snapshot.recovery_frontier = {8, 1, 16, 1, 24, 1};
    snapshot.manifest_present = true;
    snapshot.manifest.schema_version = 1;
    snapshot.manifest.manifest_revision = 1;
    constexpr auto previous = SnapshotCapability::kAllWithDormantShapeCornerV1;
    const auto retained = shape();
    for (const auto& property : retained.properties.entries) {
        auto object = shape();
        object.properties.entries = {property};
        snapshot.objects = {object};
        ASSERT_TRUE(SnapshotCodec::populateRequirements(snapshot));
        ASSERT_TRUE(SnapshotCodec::bindDigests(snapshot, SnapshotCapability::kCurrent));
        const auto bytes = SnapshotCodec::encode(snapshot, SnapshotCapability::kCurrent);
        ASSERT_TRUE(bytes.ok());
        EXPECT_FALSE(SnapshotCodec::encode(snapshot, previous).ok());
        EXPECT_FALSE(SnapshotCodec::decode(bytes.bytes, previous).ok());
        const auto restored = SnapshotCodec::decode(bytes.bytes, SnapshotCapability::kCurrent);
        ASSERT_TRUE(restored.ok());
        EXPECT_EQ(restored.snapshot->objects, snapshot.objects);
    }
    auto legacy = shape();
    legacy.properties.entries = {{0x100, FillStyleValue{NoFill{}}}, {0x101, StrokeStyleValue{NoStroke{}}}};
    const auto normalized = normalizeOperation(
        {OperationId{ObjectId::fromUint64(2)}, documentId, 1, 1, InsertObjectsOp{{legacy}}});
    ASSERT_TRUE(normalized.ok());
    snapshot.objects = std::get<InsertObjectsOp>(normalized.value.payload).objects;
    EXPECT_TRUE(snapshot.objects.front().properties.entries.empty());
    ASSERT_TRUE(SnapshotCodec::populateRequirements(snapshot));
    ASSERT_TRUE(SnapshotCodec::bindDigests(snapshot, previous));
    const auto bytes = SnapshotCodec::encode(snapshot, previous);
    ASSERT_TRUE(bytes.ok());
    EXPECT_TRUE(SnapshotCodec::decode(bytes.bytes, SnapshotCapability::kCurrent).ok());
}

TEST(RetainedShapePaint, RejectsInvalidValuesAndNonShapeTargets) {
    const auto accepts = [](const ObjectRecord& record) {
        return validatePayloadStructure({OperationId{ObjectId::fromUint64(3)}, documentId, 1, 1,
                                         InsertObjectsOp{{record}}}).ok();
    };
    auto record = shape();
    ASSERT_TRUE(accepts(record));
    auto& stroke = std::get<NoStroke>(std::get<StrokeStyleValue>(record.properties.entries[1].value));
    for (const auto width : {0.0, -1.0, std::numeric_limits<double>::infinity()}) {
        stroke.retained->width = width;
        EXPECT_FALSE(accepts(record));
    }
    stroke.retained->width = 8;
    stroke.retained->color.r = 2;
    EXPECT_FALSE(accepts(record));
    record = shape();
    record.properties.entries[0].value = FillStyleValue{NoFill{ColorValue{0, 1, 0, -1}}};
    EXPECT_FALSE(accepts(record));
    record = shape();
    record.kind = ObjectKind::kSticky;
    record.content = StickyContent{60, 60};
    EXPECT_FALSE(accepts(record));
    record.properties.entries.clear();
    ASSERT_TRUE(accepts(record));
    EXPECT_FALSE(requirePropertyApplicability(record, 0x100, &disabledFill).ok());
    EXPECT_FALSE(requirePropertyApplicability(record, 0x101, &disabledStroke).ok());
}
} // namespace
} // namespace canvas::semantic
