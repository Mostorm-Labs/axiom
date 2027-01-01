#include "canvas/semantic/indexed_object_store.hpp"

#include "object_store_mutator.hpp"
#include "atomic_apply.hpp"
#include "canvas/semantic/apply_plan.hpp"
#include "g1_08_indexed_access_probe_internal.hpp"

#include <gtest/gtest.h>

#include <optional>
#include <vector>

namespace canvas::semantic {

namespace {

ObjectRecord makeRecord(
    std::uint64_t id,
    ObjectKind kind,
    std::optional<ObjectId> parent,
    std::vector<std::uint8_t> order_key,
    std::uint8_t content_tag = 1U) {
    ObjectRecord record{};
    record.id = ObjectId::fromUint64(id);
    record.kind = kind;
    record.kind_version = 1U;
    record.placement = Placement{parent, OrderKey(std::move(order_key))};
    if (kind == ObjectKind::kGroup) {
        record.content = GroupContent{};
    } else {
        record.content = ShapeContent{content_tag, static_cast<double>(content_tag),
                                      static_cast<double>(content_tag + 1U)};
    }
    return record;
}

} // namespace

TEST(IndexedObjectStore, OptionalTextIndexFailurePreservesDirectAndBatchWrites) {
    const auto text = [](std::uint8_t owner, std::uint64_t paragraph) {
        auto record = makeRecord(owner, ObjectKind::kRichText, std::nullopt, {owner});
        RichTextContent rich{};
        rich.document.paragraphs.push_back(Paragraph{ObjectId::fromUint64(paragraph), {}, {}});
        record.content = rich;
        return record;
    };
    for (const auto failure : {0U, 1U, 2U}) {
        IndexedObjectStore store;
        PreparedApplyPlan plan{};
        plan.creates = {text(1, 101), text(2, 102)};
        internal::failTextOwnerReservationOn(failure);
        EXPECT_NO_THROW(EXPECT_EQ(internal::applyPreparedPlan(store, plan).status,
                                  internal::AtomicApplyStatus::kApplied));
        internal::resetIndexedAccessProbe();
        EXPECT_TRUE(store.containsRichTextParagraph(ObjectId::fromUint64(101)));
        EXPECT_TRUE(store.containsRichTextParagraph(ObjectId::fromUint64(102)));
        const auto updated = text(1, 103);
        internal::failTextOwnerReservationOn(failure ? 1 : 0);
        EXPECT_NO_THROW(EXPECT_TRUE(internal::ObjectStoreMutator::replaceExisting(store, updated)));
        internal::resetIndexedAccessProbe();
        ASSERT_NE(store.find(updated.id), nullptr);
        EXPECT_EQ(*store.find(updated.id), updated);
        EXPECT_FALSE(store.containsRichTextParagraph(ObjectId::fromUint64(101)));
        EXPECT_TRUE(store.containsRichTextParagraph(ObjectId::fromUint64(102)));
        EXPECT_TRUE(store.containsRichTextParagraph(ObjectId::fromUint64(103)));
        for (auto value : {101U, 102U, 103U, 104U}) {
            const auto id = ObjectId::fromUint64(value);
            bool found = false;
            for (const auto& record : store.allObjects()) {
                const auto& rich = std::get<RichTextContent>(record.content);
                for (const auto& paragraph : rich.document.paragraphs)
                    found |= paragraph.id == id;
            }
            EXPECT_EQ(store.containsRichTextParagraph(id), found);
        }
        EXPECT_TRUE(internal::ObjectStoreMutator::indexMatchesRebuild(store));
    }
}

TEST(IndexedObjectStore, ParagraphIdentitySurvivesRecordChanges) {
    IndexedObjectStore store;
    const auto paragraph = ObjectId::fromUint64(98);
    auto text = makeRecord(1, ObjectKind::kRichText, std::nullopt, {0x10});
    RichTextContent rich{};
    rich.document.paragraphs.push_back(Paragraph{paragraph, {}, {}});
    text.content = rich;
    const auto shape = makeRecord(1, ObjectKind::kShape, std::nullopt, {0x10});
    EXPECT_FALSE(store.containsRichTextParagraph(paragraph));
    ASSERT_TRUE(internal::ObjectStoreMutator::insertFresh(store, text));
    EXPECT_TRUE(store.containsRichTextParagraph(paragraph));
    ASSERT_TRUE(internal::ObjectStoreMutator::replaceExisting(store, shape));
    EXPECT_FALSE(store.containsRichTextParagraph(paragraph));
    ASSERT_TRUE(internal::ObjectStoreMutator::replaceExisting(store, text));
    EXPECT_TRUE(store.containsRichTextParagraph(paragraph));
    ASSERT_TRUE(internal::ObjectStoreMutator::eraseExisting(store, text.id));
    EXPECT_FALSE(store.containsRichTextParagraph(paragraph));
}

TEST(IndexedObjectStore, PreparedTextOwnersAreAtomicAndUseFullParagraphIdentity) {
    IndexedObjectStore store;
    using Mutator = internal::ObjectStoreMutator;
    const auto paragraph = ObjectId::fromUint64(98);
    auto distinct = paragraph;
    distinct.bytes[15] ^= 0x80;
    auto text = makeRecord(1, ObjectKind::kRichText, std::nullopt, {0x10});
    RichTextContent rich{};
    rich.document.paragraphs.push_back(Paragraph{paragraph, {}, {}});
    text.content = rich;
    auto other = text;
    other.id = ObjectId::fromUint64(2);
    other.placement.order_key = OrderKey({0x20});
    PreparedApplyPlan insert;
    insert.operation.payload = InsertObjectsOp{};
    insert.creates = {text, other};
    auto prepared = Mutator::prepareContainerPlan(store, insert, true);
    ASSERT_TRUE(prepared);
    EXPECT_FALSE(store.containsRichTextParagraph(paragraph));
    prepared->publish();
    EXPECT_TRUE(store.containsRichTextParagraph(paragraph));
    EXPECT_FALSE(store.containsRichTextParagraph(distinct));

    rich.document.paragraphs.front().id = distinct;
    text.content = rich;
    PreparedApplyPlan edit;
    edit.operation.payload = PatchPropertiesOp{};
    edit.replacements = {text};
    auto abandoned = Mutator::prepareContainerPlan(store, edit, true);
    ASSERT_TRUE(abandoned);
    abandoned.reset();
    EXPECT_FALSE(store.containsRichTextParagraph(distinct));
    auto replacement = Mutator::prepareContainerPlan(store, edit, true);
    ASSERT_TRUE(replacement);
    replacement->publish();
    EXPECT_TRUE(store.containsRichTextParagraph(distinct));
    EXPECT_TRUE(store.containsRichTextParagraph(paragraph));

    PreparedApplyPlan remove;
    remove.operation.payload = DeleteObjectsOp{};
    remove.deletes = {other.id};
    auto deletion = Mutator::prepareContainerPlan(store, remove, true);
    ASSERT_TRUE(deletion);
    deletion->publish();
    EXPECT_FALSE(store.containsRichTextParagraph(paragraph));
    EXPECT_TRUE(store.containsRichTextParagraph(distinct));
    PreparedApplyPlan restore;
    restore.operation.payload = RestoreObjectsOp{};
    restore.creates = {other};
    auto restored = Mutator::prepareContainerPlan(store, restore, true);
    ASSERT_TRUE(restored);
    restored->publish();
    EXPECT_TRUE(store.containsRichTextParagraph(paragraph));
    EXPECT_TRUE(store.containsRichTextParagraph(distinct));
}

TEST(IndexedObjectStore, ParagraphMissVisitsOnlyTextOwners) {
    IndexedObjectStore store;
    for (std::uint64_t i = 1; i <= 200; ++i) {
        ASSERT_TRUE(internal::ObjectStoreMutator::insertFresh(
            store, makeRecord(i, ObjectKind::kShape, std::nullopt, {static_cast<std::uint8_t>(i)})));
    }
    auto text = makeRecord(201, ObjectKind::kRichText, std::nullopt, {0xF0});
    text.content = RichTextContent{};
    ASSERT_TRUE(internal::ObjectStoreMutator::insertFresh(store, text));
    internal::resetIndexedAccessProbe();
    internal::enableIndexedAccessProbe(true);
    const bool found = store.containsRichTextParagraph(ObjectId::fromUint64(301));
    internal::enableIndexedAccessProbe(false);
    EXPECT_FALSE(found);
    EXPECT_EQ(internal::snapshotIndexedAccessProbe().paragraph_owner_visits, 1U);
    internal::resetIndexedAccessProbe();
}

TEST(IndexedObjectStore, KeepsPrivateParentChildrenIndexSynchronizedWithRecords) {
    IndexedObjectStore store;
    const ObjectRecord first_parent = makeRecord(1U, ObjectKind::kGroup, std::nullopt, {0x10U});
    const ObjectRecord second_parent = makeRecord(2U, ObjectKind::kGroup, std::nullopt, {0x20U});
    const ObjectRecord child = makeRecord(3U, ObjectKind::kShape, first_parent.id, {0x30U});

    ASSERT_TRUE(internal::ObjectStoreMutator::insertFresh(store, first_parent));
    ASSERT_TRUE(internal::ObjectStoreMutator::insertFresh(store, second_parent));
    ASSERT_TRUE(internal::ObjectStoreMutator::insertFresh(store, child));
    EXPECT_TRUE(internal::ObjectStoreMutator::indexMatchesRebuild(store));

    auto children = store.children(first_parent.id);
    ASSERT_EQ(children.size(), 1U);
    EXPECT_EQ(children.front(), child);

    ObjectRecord reparented = child;
    reparented.placement = Placement{second_parent.id, OrderKey({0x05U})};
    reparented.content = ShapeContent{0x99U, 99.0, 100.0};
    ASSERT_TRUE(internal::ObjectStoreMutator::replaceExisting(store, reparented));
    EXPECT_TRUE(store.children(first_parent.id).empty());
    children = store.children(second_parent.id);
    ASSERT_EQ(children.size(), 1U);
    EXPECT_EQ(children.front(), reparented);
    EXPECT_TRUE(internal::ObjectStoreMutator::indexMatchesRebuild(store));

    ASSERT_TRUE(internal::ObjectStoreMutator::eraseExisting(store, child.id));
    EXPECT_EQ(store.find(child.id), nullptr);
    EXPECT_TRUE(store.children(second_parent.id).empty());
    EXPECT_TRUE(internal::ObjectStoreMutator::indexMatchesRebuild(store));
}

TEST(IndexedObjectStore, ReportsOnlyInternalMutationPreconditionFailures) {
    IndexedObjectStore store;
    const ObjectRecord record = makeRecord(7U, ObjectKind::kSticky, std::nullopt, {0x10U});

    EXPECT_FALSE(internal::ObjectStoreMutator::replaceExisting(store, record));
    EXPECT_FALSE(internal::ObjectStoreMutator::eraseExisting(store, record.id));
    ASSERT_TRUE(internal::ObjectStoreMutator::insertFresh(store, record));
    EXPECT_FALSE(internal::ObjectStoreMutator::insertFresh(store, record));
    EXPECT_TRUE(internal::ObjectStoreMutator::indexMatchesRebuild(store));
}

} // namespace canvas::semantic
