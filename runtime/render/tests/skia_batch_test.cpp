#include "canvas/ink/brush_package_catalog.hpp"
#include "canvas/render/skia_renderer.hpp"
#include "canvas/render/skia_scene_renderer.hpp"
#include "canvas/render/skia_text_resources.hpp"
#include "../src/skia_erase_mask.hpp"
#include "../src/skia_lru.hpp"
#include "include/core/SkBitmap.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkTextBlob.h"
#include "include/core/SkVertices.h"
#include "include/utils/SkNoDrawCanvas.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <cstdio>
#include <cstdlib>
#include <span>

namespace {
using namespace canvas;
using namespace canvas::render;

void require(bool ok, const char* why) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", why);
        std::exit(1);
    }
}

struct Count final : SkNoDrawCanvas {
    Count() : SkNoDrawCanvas(256, 128) {}
    std::vector<unsigned> paths, blobs;
    int meshes = 0, shaders = 0;
    void onDrawPath(const SkPath& path, const SkPaint&) override { paths.push_back(path.getGenerationID()); }
    void onDrawTextBlob(const SkTextBlob* blob, SkScalar, SkScalar, const SkPaint&) override {
        blobs.push_back(blob->uniqueID());
    }
    void onDrawVerticesObject(const SkVertices*, SkBlendMode, const SkPaint&) override { ++meshes; }
    void onDrawRect(const SkRect&, const SkPaint& paint) override { shaders += paint.getShader() != nullptr; }
};

template<class Draw>
SkBitmap pixels(Draw draw, bool record = false) {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(256, 128);
    SkCanvas canvas(bitmap);
    canvas.clear(SK_ColorBLACK);
    if (record) {
        // Exercise the same shader/vertex submission as Ganesh and replay
        // it into the portable raster oracle.
        SkPictureRecorder recorder;
        draw(*recorder.beginRecording(256, 128));
        canvas.drawPicture(recorder.finishRecordingAsPicture());
    } else draw(canvas);
    return bitmap;
}

void compare(const SkBitmap& a, const SkBitmap& b, int limit, double mean) {
    const auto* x = static_cast<const unsigned char*>(a.getPixels());
    const auto* y = static_cast<const unsigned char*>(b.getPixels());
    int maximum = 0;
    double sum = 0;
    for (std::size_t i = 0; i < a.computeByteSize(); ++i) {
        const int error = std::abs(x[i] - y[i]);
        maximum = std::max(maximum, error);
        sum += error;
    }
    if (maximum > limit || sum > mean * a.computeByteSize()) {
        std::fprintf(stderr, "max %d, mean %.6f, expected at most %d and %.6f\n",
                     maximum, sum / a.computeByteSize(), limit, mean);
        require(false, "batch changed coverage");
    }
}

void masks() {
    semantic::SweptCircleMask sweep;
    for (int i = 0; i < 64; ++i) {
        const double x = 8 + 3 * i + (i >= 48 ? 16 : 0);
        const double radius = i < 32 ? 3 : 5;
        sweep.segments.push_back({{{x, 40}, radius}, {{x + 3, 40}, radius}, {x + 1, 40}, {x + 2, 40}});
    }
    ReferenceTraversalEntry entry;
    entry.record.eraseMasks.push_back({ObjectId::fromUint64(5), sweep});
    const auto draw = [&](SkCanvas& canvas) { internal::drawEraseMasksToSkCanvas(canvas, entry); };
    Count count;
    draw(count);
    require(count.paths.size() < 20, "per-segment erase submission");
    const auto actual = pixels(draw);
    require(actual.getColor(50, 36) == SK_ColorBLACK && actual.getColor(120, 36) == SK_ColorTRANSPARENT &&
            actual.getColor(160, 40) == SK_ColorBLACK, "erase radius or discontinuity");
    compare(actual, pixels([&](SkCanvas& canvas) {
        for (const auto& s : sweep.segments) internal::drawErasePrimitive(canvas, s);
    }), 24, .004);
}

void materials() {
    std::vector<foundation::InkKnot> knots;
    for (int i = 0; i <= 64; ++i)
        knots.push_back({20.0 + 3 * i, 54 + 16 * std::sin(i * .2), std::uint16_t(18000 + i * 650)});
    for (auto [profile, revision] : {std::pair{"round-handdrawn", 3}, {"round-handdrawn", 4},
                                    {"crayon-wax-v1", 3}, {"crayon-wax-v1", 4},
                                    {"crayon-wax-v1", 5}, {"crayon-wax-v1", 7}, {"chalk-compact-v1", 4},
                                    {"pencil-compact-v1", 2}, {"watercolor-lite-v1", 4}}) {
        auto config = *ink::BrushPackageCatalog{}.loadDefault(profile, revision).package.compactConfig;
        config.size = 18;
        const auto draw = [&](SkCanvas& c) { internal::drawCompactCoverageToSkCanvas(c, config, knots, 0, -1, 4321); };
        Count count;
        draw(count);
        if (config.algorithmVersion == 4) {
            Count clipped;
            clipped.clipRect(SkRect::MakeWH(52, 128));
            draw(clipped);
            require(!clipped.paths.empty() && clipped.paths.size() < count.paths.size(), "contour cull");
        } else {
            require(count.shaders > 0 && count.shaders <= 20, "per-knot shader submission");
            compare(pixels(draw), pixels(draw, true), 2, .01);
            // Disable the extra V3 taper subdivisions and initial cap to
            // exercise each possible partial batch after two full batches.
            config.startTaper = config.endTaper = 0;
            config.startCap = false;
            for (std::size_t tail = 1; tail <= 3; ++tail) {
                const auto partial = [&](SkCanvas& c) {
                    internal::drawCompactCoverageToSkCanvas(
                        c, config, std::span(knots).first(9 + tail), 0, -1, 4321);
                };
                Count submissions;
                partial(submissions);
                require(submissions.shaders == 3, "partial coverage batch was not packed");
                compare(pixels(partial), pixels(partial, true), 2, .01);
            }
        }
    }
}

void stamps() {
    std::vector<semantic::DabInstance> dabs;
    for (int i = 0; i < 80; ++i)
        dabs.push_back({{20. + 2 * i, 40. + 16 * std::sin(i * .2)}, 15., float(.1 * i), .45F});
    const semantic::ColorValue color{.3F, .5F, .7F, .8F};
    for (int kind : {0, 1, 2}) {
        const auto draw = [&](SkCanvas& c, std::span<const semantic::DabInstance> input) {
            if (!kind) internal::drawDabInstancesToSkCanvas(c, input, color);
            else if (kind == 1) internal::drawChalkDabsToSkCanvas(c, input, color, 3);
            else internal::drawMembraneDabsToSkCanvas(c, input, color);
        };
        Count count;
        draw(count, dabs);
        require(count.meshes == 1, "per-dab mesh submission");
        const auto reference = pixels([&](SkCanvas& c) {
            for (const auto& dab : dabs) draw(c, {&dab, 1});
        });
        compare(reference, pixels([&](SkCanvas& c) { draw(c, dabs); }, kind == 0), kind ? 1 : 48, kind ? .01 : .2);
    }
}

void textBlobs() {
    std::ifstream file(G47_LATIN_FONT, std::ios::binary);
    text::FontObservation font;
    font.bytes = std::make_shared<std::vector<std::uint8_t>>(std::istreambuf_iterator<char>(file),
                                                            std::istreambuf_iterator<char>());
    font.weight = 400;
    font.sha256 = text::kRobotoSha256;
    text::TextLayoutSnapshot layout;
    layout.fonts.push_back(font);
    auto& run = layout.runs.emplace_back();
    run.fontSize = 14;
    run.glyphs = {37, 38};
    run.positions = {{10, 24}, {24, 24}};
    run.color = {.2F, .3F, .4F, 1};
    SkiaTextResources resources;
    const auto id = [&] {
        Count count;
        resources.draw(count, layout);
        require(count.blobs.size() == 1, "text submission");
        return count.blobs.front();
    };
    auto last = id();
    run.color.r = .7F;
    require(id() == last, "paint should reuse the same blob");
    run.glyphs[1]++;
    require(id() != last, "stale glyphs");
    last = id();
    run.positions.front().x++;
    require(id() != last, "stale positions");
    last = id();
    run.fontSize++;
    require(id() != last, "stale font size");
    last = id();
    layout.fonts.front().generation++;
    require(id() != last, "stale font generation");
    last = id();
    for (int i = 0; i < 512; ++i) {
        run.positions.front().x = 12 + i / 8.F;
        id();
    }
    run.positions.front().x = 11;
    require(id() != last, "blob cache unbounded");
}

void paths() {
    semantic::ObjectRecord object;
    object.id = ObjectId::fromUint64(100);
    object.placement.order_key = semantic::OrderKey({1});
    object.kind = semantic::ObjectKind::kShape;
    object.kind_version = 1;
    object.content = semantic::ShapeContent{1, 82, 53};
    object.properties.entries.push_back({0x101U, semantic::StrokeStyleValue{
        semantic::SolidStroke{{.2F, .4F, .7F, 1}, 3}}});
    object.properties.entries.push_back({0x102U, semantic::SketchStyleV1{1, 234, 1.5, true}});
    ReferenceTraversalEntry entry;
    entry.record = projectRuntimeScene({&object, 1}, semantic::SemanticGeneration{1}).records.front();
    entry.command = ShapeReferenceCommand{std::get<semantic::ShapeContent>(object.content)};
    const auto ids = [&] {
        FrameState f{.metrics = {256, 128, 256, 128, 1, 1}};
        ReferenceDrawList list{f};
        list.viewportClip = {0, 0, 256, 128};
        list.entries.push_back(entry);
        Count counter;
        internal::drawValidatedReferenceRangeToSkCanvas(counter, FramePlan{f, std::move(list)}, 0, 1, nullptr, nullptr);
        require(!counter.paths.empty(), "shape not drawn");
        return counter.paths;
    };
    const auto original = ids();
    require(ids() == original, "path generation changed");
    entry.record.properties.entries.back().value = semantic::SketchStyleV1{1, 235, 1.5, true};
    const auto modified = ids();
    require(original != modified && ids() == modified, "stale sketch seed");
    for (int i = 0; i < 512; ++i) {
        entry.record.objectId = ObjectId::fromUint64(200 + i);
        ids();
    }
    entry.record.objectId = object.id;
    require(ids() != modified, "path cache unbounded");
    const auto beforeResize = ids();
    object.content = semantic::ShapeContent{1, 118, 62};
    entry.record = projectRuntimeScene({&object, 1}, semantic::SemanticGeneration{2}).records.front();
    entry.command = ShapeReferenceCommand{std::get<semantic::ShapeContent>(object.content)};
    require(ids() != beforeResize, "stale resized geometry");

    internal::SkiaLru<int, int, 4, 16> lru;
    lru.insert(1, 1, 8);
    lru.insert(2, 2, 8);
    require(lru.find(1), "cache miss");
    lru.insert(3, 3, 8);
    lru.insert(4, 4, 17);
    require(lru.find(1) && !lru.find(2) && lru.find(3) && !lru.find(4), "LRU byte budget");
}
} // namespace

int main() {
    masks();
    materials();
    stamps();
    textBlobs();
    paths();
}
