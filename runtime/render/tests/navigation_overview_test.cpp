#include "../src/navigation_overview.hpp"
#include "canvas/ink/brush_package_catalog.hpp"
#include "canvas/render/skia_scene_renderer.hpp"
#include "include/core/SkBitmap.h"
#include "include/core/SkSurface.h"

#include <iostream>
#include <stdexcept>

namespace {
using namespace canvas;
using namespace canvas::render;
using Overview = internal::NavigationOverview;
using Budget = resources::ResourceBudgetManager;

constexpr int width = 256, height = 128;
constexpr float zoom = 0.25F;

void check(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

RuntimeSceneRecord projected(const semantic::ObjectRecord& object) {
    const auto result = projectRuntimeScene({&object, 1}, semantic::SemanticGeneration{1});
    check(result.records.size() == 1, "fixture scene projection failed");
    return result.records.front();
}

ReferenceTraversalEntry rectangle(unsigned id, int x, int y, int w, int h, semantic::ColorValue color) {
    semantic::ObjectRecord object;
    object.id = foundation::ObjectId::fromUint64(id);
    object.kind = semantic::ObjectKind::kShape;
    object.kind_version = 1;
    object.content = semantic::ShapeContent{1, w / zoom, h / zoom};
    object.transform.tx = x / zoom;
    object.transform.ty = y / zoom;
    object.placement.order_key = semantic::OrderKey({static_cast<std::uint8_t>(id)});
    object.properties.entries = {{0x100U, semantic::FillStyleValue{semantic::SolidFill{color}}}};
    const auto record = projected(object);
    return {record, true, ShapeReferenceCommand{scene::ImmutableValue<semantic::ShapeContent>::alias(record.content)}};
}

ReferenceTraversalEntry stroke(unsigned id, double translation) {
    semantic::ObjectRecord object;
    object.id = foundation::ObjectId::fromUint64(id);
    object.kind = semantic::ObjectKind::kVectorStroke;
    object.kind_version = 3;
    object.transform.tx = translation / zoom;
    object.placement.order_key = semantic::OrderKey({static_cast<std::uint8_t>(id)});
    semantic::CompactStrokeContent content;
    const auto brush = ink::BrushPackageCatalog{}.loadDefault("round-handdrawn", 4);
    check(bool(brush), "round brush unavailable");
    auto& ink = content.stroke;
    ink.config = *brush.package.compactConfig;
    ink.config.size = 16 / zoom;
    ink.config.opacity = 1;
    ink.config.color = {0, 0, 1, 1};
    ink.config.startTaper = ink.config.endTaper = 0;
    ink.seed = 13;
    for (int x = 20; x <= 196; x += 2) ink.knots.push_back({x / zoom, 64 / zoom, 32768});
    object.content = std::move(content);
    // Both objects have the same local eraser sweep. The translated cut must
    // expose the independently masked stroke under it.
    semantic::SweptCircleMask sweep;
    sweep.segments.push_back({{{100 / zoom, 50 / zoom}, 22 / zoom}, {{100 / zoom, 78 / zoom}, 22 / zoom},
        {100 / zoom, 60 / zoom}, {100 / zoom, 68 / zoom}});
    object.erase_masks = {{foundation::ObjectId::fromUint64(30), std::move(sweep)}};
    const auto record = projected(object);
    return {record, true, CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(record.content)}};
}

FramePlan fixture() {
    const foundation::WorldRect world{0, 0, width / zoom, height / zoom};
    const foundation::WorldRect clip{0, 0, width, height};
    FrameState frame{ViewId{1}, CameraState{{width/(2*zoom), height/(2*zoom)}, zoom, 0, CameraGeneration{1}},
        world, {width, height, width, height, 1, 1}, semantic::SemanticGeneration{1}, foundation::SceneRevision{1},
        SurfaceGeneration{1}, MetricsGeneration{1}, FrameId{1}, clip};
    ReferenceDrawList list{.frame=frame, .queryWorldRect=world, .worldToView={zoom, 0, 0, zoom, 0, 0},
        .viewportClip=clip, .entries={rectangle(1, 6, 8, 243, 112, {1, 0, 0, 1}),
            stroke(2, 0), stroke(3, 32), rectangle(4, 168, 44, 12, 40, {0, 1, 0, 1})}};
    return {frame, std::move(list)};
}

void unpublished(Overview& overview, const Budget& budget) {
    check(!overview.takeImage(), "incomplete overview exposed pixels");
    const auto charged = budget.used();
    overview.takeLease().reset();
    check(budget.used() == charged, "incomplete overview transferred its reservation");
}

void checkPixels(const FramePlan& plan, const SkImage& image) {
    const auto info = SkImageInfo::MakeN32Premul(width, height);
    auto expected = SkSurfaces::Raster(info);
    check(bool(expected), "reference allocation");
    const auto result = internal::drawReferencePlanToSkCanvas(*expected->getCanvas(), plan);
    check(result.code == BackendSubmissionCode::kAccepted, "canonical reference rejected fixture");
    SkPixmap reference;
    SkBitmap actual;
    actual.allocPixels(info);
    check(image.width() == width && image.height() == height && expected->peekPixels(&reference) &&
        image.readPixels(nullptr, actual.pixmap(), 0, 0), "raster pixels unavailable");
    struct Sample { int x, y; SkColor color; const char* reason; };
    for (const auto sample : {
        Sample{2, 2, SK_ColorWHITE, "document background"},
        Sample{75, 32, SK_ColorRED, "rectangle behind ink"},
        Sample{38, 64, SK_ColorBLUE, "original stroke"},
        Sample{90, 64, SK_ColorBLUE, "copy fills original cut"},
        Sample{116, 64, SK_ColorRED, "both cuts reveal rectangle"},
        Sample{144, 64, SK_ColorBLUE, "copy cut exposes original"},
        Sample{174, 64, SK_ColorGREEN, "foreground rectangle covers both strokes"},
        Sample{212, 64, SK_ColorBLUE, "translated stroke beyond original"}}) {
        check(reference.getColor(sample.x, sample.y) == sample.color, sample.reason);
        check(actual.getColor(sample.x, sample.y) == reference.getColor(sample.x, sample.y), sample.reason);
    }
}

void testPublication(const FramePlan& plan, const RenderCacheOptions& options, const std::shared_ptr<Budget>& budget) {
    const auto initialBytes = budget->used();
    Overview overview;
    unsigned pending = 0;
    for (;;) {
        const auto result = overview.advance(plan, options, budget, nullptr, nullptr, nullptr);
        if (result == Overview::Status::kReady) break;
        check(result == Overview::Status::kPending && ++pending < 32, "supported overview never completed");
        unpublished(overview, *budget);
    }
    check(pending > 0, "fixture must exercise partial raster construction");
    auto image = overview.takeImage();
    auto lease = overview.takeLease();
    check(image && !overview.takeImage() && budget->used() > 0, "completed image and budget transfer");
    checkPixels(plan, *image);
    image.reset();
    lease.reset();
    check(budget->used() == initialBytes, "overview leaked a raster reservation");
}

void testFallback(const FramePlan& plan, const RenderCacheOptions& options) {
    auto tiny = std::make_shared<Budget>(resources::BudgetLimits{1024, 1024});
    Overview denied;
    check(denied.advance(plan, options, tiny, nullptr, nullptr, nullptr) == Overview::Status::kUnavailable,
        "insufficient raster budget was accepted");
    unpublished(denied, *tiny);
    check(tiny->used() == 0, "denied allocation is still charged");

    auto list = plan.referenceDrawList;
    list.entries.back().presentationEraseActive = true;
    FramePlan unsupported{plan.frame, std::move(list)};
    auto budget = std::make_shared<Budget>();
    Overview late;
    unsigned pending = 0;
    for (;;) {
        const auto result = late.advance(unsupported, options, budget, nullptr, nullptr, nullptr);
        unpublished(late, *budget);
        if (result == Overview::Status::kUnavailable) break;
        check(result == Overview::Status::kPending && ++pending < 32, "unsupported entry was published");
    }
    check(pending > 0 && budget->used() == 0, "failed job retained its partially drawn prefix");
}

void testRetinaOverviewWithPendingErase(const FramePlan& plan, bool largerCache, bool sharedPressure = false) {
    const auto& base = plan.frame;
    constexpr int viewWidth=1180, viewHeight=820;
    const foundation::WorldRect clip{0, 0, viewWidth, viewHeight};
    const FrameState frame{base.viewId, base.camera, base.worldViewport,
        {viewWidth, viewHeight, 2360, 1640, 2, 1}, base.sceneGeneration, base.sceneReadToken,
        base.surfaceGeneration, base.metricsGeneration, base.frameId, clip};
    const auto& source = plan.referenceDrawList;
    ReferenceDrawList list{.frame=frame, .queryWorldRect=source.queryWorldRect,
        .worldToView=source.worldToView, .viewportClip=clip, .entries=source.entries};
    if (sharedPressure) {
        // The ink suffix can use a separate backdrop and ink layer. Retain
        // committed cuts so a failed detail attempt must still preserve it.
        list.entries.pop_back();
    } else {
        for (auto& entry : list.entries) {
            if (entry.record.eraseMasks.empty()) continue;
            entry.presentationEraseMasks.assign(entry.record.eraseMasks.begin(), entry.record.eraseMasks.end());
            entry.record.eraseMasks = {};
            entry.presentationEraseActive = true;
            if (largerCache) {
                // A long diagonal covers more than 512 Ki device pixels at
                // the high resolution, but fits the one-channel byte budget.
                auto& sweep=std::get<semantic::SweptCircleMask>(entry.presentationEraseMasks.front().geometry);
                auto& cut=sweep.segments.front();
                cut.control1={440/zoom, 293/zoom};
                cut.control2={780/zoom, 537/zoom};
                cut.p1.position={1120/zoom, 780/zoom};
            }
        }
    }
    FramePlan pending{frame, std::move(list)};
    RenderCacheOptions options;
    if (largerCache) {
        options.maxBytes=1024U<<20;
        options.sharedMaxBytes=2048U<<20;
        options.maxEntryBytes=256U<<20;
    }
    auto budget = std::make_shared<Budget>(resources::BudgetLimits{options.maxBytes, options.sharedMaxBytes});
    resources::ResourceLease pressure;
    if (sharedPressure) {
        const auto token=budget->reserve(resources::ResourceClass::kRecorded, options.sharedMaxBytes-(24U<<20), true);
        check(token.has_value(), "reserve most of the shared budget");
        pressure=resources::ResourceLease(budget,*token);
    }
    const auto initialBytes=budget->used();
    options.navigationMicroseconds = 0;
    Overview overview;
    for (unsigned i = 0;; ++i) {
        const auto result = overview.advance(pending, options, budget, nullptr, nullptr, nullptr, true);
        if (result == Overview::Status::kReady) break;
        check(result == Overview::Status::kPending && i < 32, "Retina overview could not prepare pending cuts within budget");
        unpublished(overview, *budget);
    }
    auto image = overview.takeImage();
    auto lease = overview.takeLease();
    check(bool(image) && image->width() < 2360 && image->height() < 1640, "Retina overview needs fewer pixels");
    const auto pixels=image->width()*image->height();
    if (largerCache && !sharedPressure) check(pixels>2'000'000, "larger cache must provide a sharper pending erase overview");
    else check(pixels<=512*1024, "ordinary cache or limited shared space uses the baseline mobile resolution");
    SkBitmap actual;
    actual.allocPixels(SkImageInfo::MakeN32Premul(image->width(), image->height()));
    check(image->readPixels(nullptr, actual.pixmap(), 0, 0), "Retina overview readback");
    const auto sample = [&](int x, int y) {
        return actual.getColor(x * image->width() / viewWidth, y * image->height() / viewHeight);
    };
    check(sample(38, 64) == SK_ColorBLUE, "pending erase removed untouched ink");
    check(sample(116, 64) == SK_ColorRED, "pending erase failed to expose the background object");
    if (sharedPressure) check(bool(overview.takeInkLayers()), "fallback keeps the layers needed for live erase");
    else check(sample(174, 64) == SK_ColorGREEN, "pending erase altered the foreground object");
    image.reset();
    lease.reset();
    check(budget->used() == initialBytes, "Retina overview leaked its reservations");
}
}

int main() {
    try {
        RenderCacheOptions options;
        options.navigationMicroseconds = 0; // Exercise one admission step at a time.
        const auto plan = fixture();
        testPublication(plan, options, std::make_shared<Budget>());
        // Required document data on a restored board can already exceed
        // the optional cache allowance while the shared pool has room.
        auto occupied = std::make_shared<Budget>(resources::BudgetLimits{1024, options.sharedMaxBytes});
        const auto token = occupied->reserve(resources::ResourceClass::kRecorded, 2048, true);
        check(token.has_value(), "reserve document data");
        resources::ResourceLease document(occupied, *token);
        testPublication(plan, options, occupied);
        testFallback(plan, options);
        testRetinaOverviewWithPendingErase(plan, false);
        testRetinaOverviewWithPendingErase(plan, true);
        testRetinaOverviewWithPendingErase(plan, true, true);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
