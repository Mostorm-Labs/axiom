#include "canvas/scene/full_scene_compiler.hpp"
#include "canvas/semantic/reference_object_store.hpp"
#include "canvas/text/text_layout.hpp"
#include "object_store_mutator.hpp"

#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

namespace {
canvas::semantic::ObjectRecord makeShapeLabel() {
    canvas::semantic::ObjectRecord shape{};
    shape.id = canvas::semantic::ObjectId::fromUint64(10);
    shape.kind = canvas::semantic::ObjectKind::kShape;
    shape.kind_version = 3;
    shape.placement.order_key = canvas::semantic::OrderKey({1});
    canvas::semantic::TextStyle style;
    style.font_resource_id = canvas::semantic::ResourceId{canvas::semantic::ObjectId::fromUint64(77)};
    style.font_size = 16;
    style.weight = 400;
    style.color = {0, 0, 0, 1};
    canvas::semantic::Paragraph paragraph;
    paragraph.id = canvas::semantic::ObjectId::fromUint64(11);
    paragraph.style = {canvas::semantic::ParagraphAlignment::kLeft, 1, 0, 0, false};
    paragraph.runs = {{"label", style}};
    canvas::semantic::RichTextContent label;
    label.document.paragraphs = {paragraph};
    label.layout = canvas::semantic::RichTextLayout{120};
    shape.content = canvas::semantic::ShapeContent{1, 100, 40, label};
    return shape;
}

std::string fullDigest(const canvas::semantic::ObjectRecord& object) {
    canvas::semantic::ReferenceObjectStore store;
    assert(canvas::semantic::internal::ObjectStoreMutator::insertFresh(store, object));
    const auto compiled = canvas::FullSceneCompiler::compile(
        canvas::semantic::SemanticReadView(store, canvas::semantic::SemanticGeneration(1)));
    assert(compiled && compiled.value().records.size() == 1U);
    return compiled.value().records.front().referenceGeometryDigest;
}
}

int main() {
    auto shape = makeShapeLabel();
    canvas::runtime::MemoryResourceProvider resources;
    canvas::text::RichTextLayoutService textService(resources, {120.0F, 1U});
#if defined(AXIOM_LABEL_FONT)
    std::ifstream file(AXIOM_LABEL_FONT, std::ios::binary);
    assert(file);
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
    for (const auto id : {77U, 78U}) {
        const canvas::semantic::ResourceId font{canvas::semantic::ObjectId::fromUint64(id)};
        textService.registerFont({font, std::string(canvas::text::kRobotoSha256), 0});
        resources.publish(font.value, bytes);
    }
#endif
    const std::vector<canvas::semantic::ObjectRecord> firstSource{shape};
    const auto first = canvas::projectRuntimeScene(firstSource, canvas::semantic::SemanticGeneration(1), &textService);
    assert(first.records.size() == 1);
    assert(first.records[0].objectId == shape.id);
    const auto firstBounds = first.records[0].worldBounds;
    assert(firstBounds.left == 0 && firstBounds.top == 0 && firstBounds.right == 100 && firstBounds.bottom == 40);
    assert(first.records[0].directDependencies.size() == 1);
    assert(first.records[0].directDependencies[0] == canvas::semantic::ObjectId::fromUint64(77));

    auto changed = shape;
    std::get<canvas::semantic::ShapeContent>(changed.content).label->document.paragraphs[0].runs[0].text = "after";
    const auto second = canvas::projectRuntimeScene(
        std::vector<canvas::semantic::ObjectRecord>{changed}, canvas::semantic::SemanticGeneration(2), &textService);
    assert(second.records.size() == 1);
    assert(second.records[0].objectId == shape.id);
    assert(second.records[0].worldBounds == first.records[0].worldBounds);
    assert(second.records[0].referenceGeometryDigest != first.records[0].referenceGeometryDigest);

    const auto base = canvas::projectRuntimeScene(std::vector<canvas::semantic::ObjectRecord>{shape},
                                                   canvas::semantic::SemanticGeneration(1));
    assert(base.records.size() == 1);
    assert(!base.records[0].textLayout);
    const auto digest = fullDigest(shape);
    assert(!digest.empty());
    auto expectDigestChange = [&](auto mutate, bool changesLayout = true, unsigned fontId = 77) {
        auto changed = shape;
        mutate(*std::get<canvas::semantic::ShapeContent>(changed.content).label);
        const auto projected = canvas::projectRuntimeScene(
            std::vector<canvas::semantic::ObjectRecord>{changed},
            canvas::semantic::SemanticGeneration(1));
        // The lightweight projection owns the source value, while the full
        // compiler hashes all authored inputs, including the stored wrap width.
        assert(projected.records.size() == 1U);
        const auto& raw = projected.records[0];
        assert(!raw.textLayout && raw.content.get() == changed.content);
        assert(raw.content.get() != base.records[0].content.get());
        assert(fullDigest(changed) != digest);
        const auto layout = canvas::projectRuntimeScene(
            std::vector<canvas::semantic::ObjectRecord>{changed},
            canvas::semantic::SemanticGeneration(1), &textService);
        const auto& drawn = layout.records[0];
        assert(drawn.textLayout && drawn.referenceGeometryDigest == drawn.textLayout->digest);
#if defined(AXIOM_LABEL_FONT)
        assert(drawn.textLayout->diagnostics.empty());
#endif
        assert((drawn.referenceGeometryDigest != first.records[0].referenceGeometryDigest) == changesLayout);
        assert(drawn.directDependencies.size() == 1U &&
               drawn.directDependencies[0] == canvas::semantic::ObjectId::fromUint64(fontId));
    };
    // Shape labels fit the shape's inner viewport, independently of this field.
    expectDigestChange([](auto& value) { value.layout->wrap_width = 140; }, false);
    expectDigestChange([](auto& value) { value.document.paragraphs[0].style.alignment = canvas::semantic::ParagraphAlignment::kCenter; });
    expectDigestChange([](auto& value) { value.document.paragraphs[0].style.line_height = 1.5; });
    expectDigestChange([](auto& value) { value.document.paragraphs[0].style.bulleted = true; });
    expectDigestChange([](auto& value) { value.document.paragraphs[0].runs[0].style.font_size = 20; });
    expectDigestChange([](auto& value) { value.document.paragraphs[0].runs[0].style.color.r = 1; });
    expectDigestChange([](auto& value) { value.document.paragraphs[0].runs[0].style.font_resource_id = canvas::semantic::ResourceId{canvas::semantic::ObjectId::fromUint64(78)}; }, true, 78);
#if defined(AXIOM_LABEL_FONT)
    auto& box = std::get<canvas::semantic::ShapeContent>(shape.content);
    box.label->document.paragraphs[0].runs[0].text = "one two three four five six";
    box.height = 200;
    const auto fit = [&](double width) {
        box.width = width;
        const auto layout = canvas::projectRuntimeScene(
            std::vector<canvas::semantic::ObjectRecord>{shape},
            canvas::semantic::SemanticGeneration(1), &textService);
        const auto snapshot = layout.records[0].textLayout;
        assert(snapshot);
        for (const auto& issue : snapshot->diagnostics)
            std::cerr << "shape label at width " << width << "  " << issue << '\n';
        assert(snapshot->diagnostics.empty() && !snapshot->overflow);
        return snapshot;
    };
    const auto wide = fit(350);
    const auto narrow = fit(90);
    assert(wide->lines.size() == 1U && narrow->lines.size() > 1U);
    assert(narrow->digest != wide->digest && fit(350)->digest == wide->digest);
#endif
    return 0;
}
