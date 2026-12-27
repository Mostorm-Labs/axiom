#pragma once
// Read-only test data; it is not proof of a committed design transaction.
#include "canvas/semantic/design_state.hpp"
#include "canvas/semantic/internal/managed_fonts.hpp"
#include <algorithm>
#include <utility>

namespace canvas::interaction::document_variables::test {
inline semantic::ObjectId id(unsigned n) { return semantic::ObjectId::fromUint64(n); }
inline semantic::internal::IdentityRecord identity(semantic::internal::IdentityKey key,
                                                    semantic::internal::IdentityRole role) {
    semantic::internal::IdentityRecord result; result.key = std::move(key); result.role = role;
    result.origin.initial_role = role; result.origin.creation_operation = semantic::OperationId{id(90)}; return result;
}
inline semantic::DesignTarget target(unsigned object, semantic::DesignTargetKind kind) {
    semantic::DesignTarget result; result.object_id = id(object); result.kind = kind; return result;
}
inline semantic::ObjectRecord frame(unsigned number, std::optional<semantic::ObjectId> parent, double width) {
    using namespace semantic;
    ObjectRecord record; record.id = id(number); record.kind = ObjectKind::kFrame; record.kind_version = 1;
    record.placement = {parent, OrderKey({static_cast<std::uint8_t>(number)})};
    FrameContentV1 value; value.axis = DesignAxis::kVertical;
    value.width = {DesignSizing::kFixed, width}; value.height = {DesignSizing::kHug, {}};
    value.main_align = DesignAlign::kStart; value.cross_align = DesignAlign::kStart;
    value.gap = 5; value.padding_left = 1; value.padding_top = 2; value.padding_right = 3; value.padding_bottom = 4;
    record.content = value; return record;
}
struct Fixture final { semantic::DesignStateV1 state; std::vector<semantic::ObjectRecord> records; };
inline Fixture fixture(semantic::ResourceId font) {
    using namespace semantic;
    using semantic::internal::IdentityRole;
    Fixture f;
    auto root = frame(1, {}, 120), nested = frame(2, root.id, 80), other = frame(5, {}, 44);
    ObjectRecord rich; rich.id = id(3); rich.kind = ObjectKind::kRichText; rich.kind_version = 2;
    rich.placement = {nested.id, OrderKey({1})};
    RichTextContent content; content.layout = RichTextLayout{48};
    content.document.paragraphs = {{id(6), {ParagraphAlignment::kLeft, 1, 0, 0},
        {{"same text for both themes", {font, 16, 400, false, false, {0,0,0,1}}}}}};
    rich.content = content;
    ObjectRecord shape; shape.id = id(4); shape.kind = ObjectKind::kShape; shape.kind_version = 1;
    shape.placement = {nested.id, OrderKey({2})}; shape.content = ShapeContent{1, 15, 10, {}};
    f.records = {root, nested, rich, shape, other};
    f.state.variables = {{id(20), VariableType::kSpacing, 8.0}};
    f.state.modes = {{id(21), {{id(20), 12.0}}}, {id(22), {{id(20), 24.0}}}}; f.state.active_mode_id = id(21);
    f.state.bindings = {{id(23), target(1, DesignTargetKind::kFrameGap), id(20)},
        {id(24), target(1, DesignTargetKind::kFramePaddingLeft), id(20)},
        {id(25), target(1, DesignTargetKind::kFramePaddingTop), id(20)},
        {id(26), target(1, DesignTargetKind::kFramePaddingRight), id(20)},
        {id(27), target(1, DesignTargetKind::kFramePaddingBottom), id(20)}};
    f.state.local_overrides = {{id(28), target(1, DesignTargetKind::kFrameGap), 12.0},
                               {id(29), target(1, DesignTargetKind::kFramePaddingLeft), 0.0}};
    for (const auto& record : f.records)
        f.state.document_identities.push_back(identity({semantic::internal::IdentityScope::kDocument, record.id, {}, {}}, IdentityRole::kObject));
    f.state.document_identities.push_back(identity({semantic::internal::IdentityScope::kDocument, id(20), {}, {}}, IdentityRole::kVariable));
    for (auto n : {21U, 22U}) f.state.document_identities.push_back(identity({semantic::internal::IdentityScope::kDocument, id(n), {}, {}}, IdentityRole::kMode));
    for (auto n : {23U, 24U, 25U, 26U, 27U}) f.state.document_identities.push_back(identity({semantic::internal::IdentityScope::kDocument, id(n), {}, {}}, IdentityRole::kBinding));
    for (auto n : {28U, 29U}) f.state.document_identities.push_back(identity({semantic::internal::IdentityScope::kDocument, id(n), {}, {}}, IdentityRole::kLocalOverride));
    f.state.scoped_identities.push_back(identity({semantic::internal::IdentityScope::kParagraph, id(6), id(3),
        TextContainer{TextContainerKind::kTextObject, {}, {}}}, IdentityRole::kParagraph));
    std::sort(f.state.document_identities.begin(), f.state.document_identities.end(),
        [](const auto& a, const auto& b) { return semantic::internal::identityKeyOrder(a.key) < semantic::internal::identityKeyOrder(b.key); });
    return f;
}
} // namespace canvas::interaction::document_variables::test
