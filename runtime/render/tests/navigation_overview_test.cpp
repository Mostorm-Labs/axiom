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

ReferenceTraversalEntry stroke(unsigned id, double translation, unsigned seed = 13, bool longSweep = false,
                               std::string_view profile = "round-handdrawn", unsigned revision = 4) {
    semantic::ObjectRecord object;
    object.id = foundation::ObjectId::fromUint64(id);
    object.kind = semantic::ObjectKind::kVectorStroke;
    object.kind_version = 3;
    object.transform.tx = translation / zoom;
    object.placement.order_key = semantic::OrderKey({static_cast<std::uint8_t>(id)});
    semantic::CompactStrokeContent content;
    const auto brush = ink::BrushPackageCatalog{}.loadDefault(profile, revision);
    check(bool(brush), "brush unavailable");
    auto& ink = content.stroke;
    ink.config = *brush.package.compactConfig;
    ink.config.size = 16 / zoom;
    ink.config.opacity = 1;
    ink.config.color = {0, 0, 1, 1};
    ink.config.startTaper = ink.config.endTaper = 0;
    ink.seed = seed;
    for (int x = 20; x <= 196; x += 2) ink.knots.push_back({x / zoom, 64 / zoom, 32768});
    object.content = std::move(content);
    // Both objects have the same local eraser sweep. The translated cut must
    // expose the independently masked stroke under it.
    semantic::SweptCircleMask sweep;
    sweep.segments.push_back({{{100 / zoom, 50 / zoom}, 22 / zoom}, {{100 / zoom, 78 / zoom}, 22 / zoom},
        {100 / zoom, 60 / zoom}, {100 / zoom, 68 / zoom}});
    if (longSweep) {
        const auto start = sweep.segments.front();
        sweep.segments.resize(256, start);
        auto last = start;
        last.p0.position.x = last.p1.position.x = last.control1.x = last.control2.x = 44 / zoom;
        sweep.segments.push_back(last);
    }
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

void testInkAppend(const FramePlan& plan, const RenderCacheOptions& options, bool split) {
    auto budget = std::make_shared<Budget>();
    auto list = plan.referenceDrawList;
    if (split) list.entries.pop_back(); // All ink above the backdrop.
    const FramePlan base{plan.frame, list};
    const auto complete = [&](Overview& job, const FramePlan& source, const Overview::Previous* previous = nullptr) {
        int steps = 0;
        for (;;) {
            const auto status = job.advance(source, options, budget, nullptr, nullptr, nullptr, true, previous);
            if (status == Overview::Status::kReady) return steps;
            check(status == Overview::Status::kPending && ++steps < 32, "could not complete ink projection");
            unpublished(job, *budget);
        }
    };
    Overview original;
    complete(original, base);
    auto image = original.takeImage();
    auto lease = original.takeLease();
    auto layers = original.takeInkLayers();
    check(image && bool(layers) == split, "unexpected original ink layers");
    const Overview::Previous previous{base, *image, layers};
    Overview unchanged;
    check(complete(unchanged, base, &previous) == 0, "unchanged painter list was replayed");
    list.entries.push_back(stroke(5, 48));
    const auto paint = [&](const FramePlan& next, bool append, bool reuse) {
        Overview updated;
        const auto steps = complete(updated, next, &previous);
        // One step per call. The new stroke needs only its mask and blend.
        check(append ? steps == 2 : steps > 2, "incorrect reuse of the previous ink projection");
        auto result = updated.takeImage();
        auto reservation = updated.takeLease();
        check(result && bool(updated.takeInkLayers()) == split, "ink layering changed");
        Overview full;
        const int fullSteps = complete(full, next);
        check(reuse ? steps < fullSteps : steps == fullSteps, "incorrect reuse of prior ink masks");
        SkPixmap actual, expected;
        auto reference = full.takeImage();
        check(result->peekPixels(&actual) && reference->peekPixels(&expected), "ink readback failed");
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                check(actual.getColor(x, y) == expected.getColor(x, y), "ink update changed pixels");
    };
    paint({plan.frame, list}, true, true);
    // Imported strokes can have higher order keys than the next local stroke.
    std::rotate(list.entries.begin() + 1, list.entries.end() - 1, list.entries.end());
    paint({plan.frame, list}, false, true);
    list.entries[2].record.eraseMasks = {};
    paint({plan.frame, list}, false, false);
}

void testInterruptedInkInsert(const FramePlan& plan, const RenderCacheOptions& options) {
    auto budget = std::make_shared<Budget>();
    for (bool split : {false, true}) {
        auto list = plan.referenceDrawList;
        if (split) list.entries.pop_back();
        list.entries[1] = stroke(2, .25, 13, true);
        list.entries[2] = stroke(3, 32.75, 13, true);
        const FramePlan before{plan.frame, list};
        const auto step = [&](Overview& painter, const FramePlan& frame, bool adaptive) {
            return painter.advance(frame, options, budget, nullptr, nullptr, nullptr, true, nullptr, adaptive);
        };
        const auto interrupt = [&](Overview& painter) {
            // One complete cut stroke and the first 256 segments of the next.
            for (unsigned i = 0; i < 5; ++i) {
                check(step(painter, before, true) == Overview::Status::kPending, "expected an interrupted sweep");
                unpublished(painter, *budget);
            }
        };
        const auto finish = [&](Overview& painter, const FramePlan& frame, bool adaptive) {
            unsigned turns = 0;
            while (step(painter, frame, adaptive) == Overview::Status::kPending) {
                check(++turns < 32, "interrupted insert stalled");
                unpublished(painter, *budget);
            }
            return turns;
        };
        // Insert below a completed stroke, just before the partly cut
        // stroke, or beyond the current cursor.
        for (const auto index : {std::size_t{1}, std::size_t{2}, list.entries.size()}) {
            auto next = list;
            next.entries.insert(next.entries.begin() + index, stroke(5, 17.5, 29, false, "chalk-compact-v1", 3));
            const FramePlan after{plan.frame, next};
            Overview interrupted, resumed, reference;
            interrupt(interrupted);
            check(resumed.resumeInkInsert(interrupted, before, after), "lost the in-progress ink raster");
            unpublished(interrupted, *budget);
            unpublished(resumed, *budget);
            const auto turns = finish(resumed, after, true);
            check(turns < finish(reference, after, false), "continued insert did as much work as a full paint");
            auto image = resumed.takeImage(), expected = reference.takeImage();
            SkPixmap a, b;
            check(image && expected && image->peekPixels(&a) && expected->peekPixels(&b), "insert readback failed");
            for (int y = 0; y < height; ++y)
                for (int x = 0; x < width; ++x)
                    check(*a.addr32(x, y) == *b.addr32(x, y), "resumed ink insert differs from full Skia redraw");
            check(bool(resumed.takeInkLayers()) == split, "insert changed layer separation");
        }
        Overview stale, replacement;
        interrupt(stale);
        list.entries.push_back(stroke(6, 18));
        auto shifted = list;
        shifted.worldToView.tx += 1;
        check(!replacement.resumeInkInsert(stale, before, {plan.frame, shifted}), "reused a shifted raster");
        if (split) {
            auto behind = list;
            std::rotate(behind.entries.begin(), behind.entries.end() - 1, behind.entries.end());
            check(!replacement.resumeInkInsert(stale, before, {plan.frame, behind}), "ink crossed the backdrop");
        }
        list.entries[1].record.eraseMasks = {};
        check(!replacement.resumeInkInsert(stale, before, {plan.frame, list}), "reused a changed erase history");
        unpublished(replacement, *budget);
    }
    check(budget->used() == 0, "interrupted insert leaked reservations");
}

void testLongSweepAndDistinctBodies(const FramePlan& plan, const RenderCacheOptions& options) {
    auto list = plan.referenceDrawList;
    list.entries.resize(1);
    for (unsigned id = 2; id < 36; ++id) list.entries.push_back(stroke(id, 0, id, true));
    FramePlan many{plan.frame, std::move(list)};
    auto budget = std::make_shared<Budget>();
    Overview overview;
    unsigned steps = 0;
    for (;;) {
        const auto status = overview.advance(many, options, budget, nullptr, nullptr, nullptr, true);
        if (status == Overview::Status::kReady) break;
        check(status == Overview::Status::kPending && ++steps < 160, "long erase or unique body rejected");
        unpublished(overview, *budget);
    }
    check(steps >= 3 * 34, "long erase did not yield between segments");
    SkPixmap pixels;
    auto image = overview.takeImage();
    check(image && image->peekPixels(&pixels), "long erase readback");
    check(pixels.getColor(100, 64) == SK_ColorRED && pixels.getColor(44, 64) == SK_ColorRED &&
          pixels.getColor(160, 64) == SK_ColorBLUE, "long erase lost a cut or untouched ink");
}

void testMaterialInk(const FramePlan& plan, const RenderCacheOptions& options) {
    for (const auto profile : {"chalk-compact-v1", "crayon-wax-v1"}) {
        auto list = plan.referenceDrawList;
        list.entries = {stroke(2, 0, 13, false, profile, 3)};
        FramePlan material{plan.frame, std::move(list)};
        auto budget = std::make_shared<Budget>();
        Overview job;
        for (unsigned i = 0; ; ++i) {
            const auto status = job.advance(material, options, budget, nullptr, nullptr, nullptr, true);
            if (status == Overview::Status::kReady) break;
            check(status == Overview::Status::kPending && i < 8, "material overview unavailable");
        }
        auto image = job.takeImage();
        SkPixmap pixels;
        check(image && image->peekPixels(&pixels), "missing material pixels");
        check(pixels.getColor(100, 64) == SK_ColorWHITE, "material ignored a cut");
        int ink = 0;
        for (int x = 32; x < 76; ++x)
            if (pixels.getColor(x, 64) != SK_ColorWHITE) ++ink;
        check(ink > 0, "missing uncut material");
    }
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

void testDenseInkOverview(const FramePlan& plan) {
    // Same world, higher screen density. A small board still gets the detail
    // tier. Stacking many copies over it must bound the CPU raster workload.
    const auto& base = plan.frame;
    FrameState frame{base.viewId, base.camera, base.worldViewport,
        {width, height, width * 8, height * 8, 8, 1}, base.sceneGeneration, base.sceneReadToken,
        base.surfaceGeneration, base.metricsGeneration, base.frameId, base.viewportClip};
    RenderCacheOptions options;
    options.maxBytes = 512U << 20;
    options.sharedMaxBytes = 1024U << 20;
    options.maxEntryBytes = 128U << 20;
    auto budget = std::make_shared<Budget>(resources::BudgetLimits{options.maxBytes, options.sharedMaxBytes});
    for (const unsigned copies : {0U, 128U, 253U}) {
        const auto& original = plan.referenceDrawList;
        ReferenceDrawList list{.frame=frame, .queryWorldRect=original.queryWorldRect,
            .worldToView=original.worldToView, .viewportClip=base.viewportClip, .entries=original.entries};
        for (unsigned i=0; i<copies; ++i) list.entries.push_back(stroke(100+i, 0));
        const FramePlan source{frame, std::move(list)};
        Overview overview;
        auto status = Overview::Status::kPending;
        for (unsigned i=0; i<1024 && status==Overview::Status::kPending; ++i)
            status = overview.advance(source, options, budget, nullptr, nullptr, nullptr, true, nullptr, true);
        if (copies == 253) {
            check(status == Overview::Status::kUnavailable, "oversize overview was admitted");
            unpublished(overview, *budget);
            continue;
        }
        auto image = overview.takeImage();
        check(status==Overview::Status::kReady && image, "compact overview did not complete");
        const int area = image->width() * image->height();
        check(copies ? area <= 128 * 1024 : area == 512 * 1024, "compact overview ignored ink overdraw");
        SkBitmap bitmap;
        bitmap.allocPixels(SkImageInfo::MakeN32Premul(image->width(), image->height()));
        check(image->readPixels(nullptr, bitmap.pixmap(), 0, 0), "compact overview readback");
        const auto at = [&](int x) { return bitmap.getColor(x * image->width()/width, image->height()/2); };
        check(at(38) == SK_ColorBLUE && at(116) == SK_ColorRED, "compact overview changed ink or its erasure");
    }
    check(budget->used() == 0, "compact overview leaked reservations");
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
        testInkAppend(plan, options, false);
        testInkAppend(plan, options, true);
        testInterruptedInkInsert(plan, options);
        testLongSweepAndDistinctBodies(plan, options);
        testMaterialInk(plan, options);
        testFallback(plan, options);
        testDenseInkOverview(plan);
        testRetinaOverviewWithPendingErase(plan, false);
        testRetinaOverviewWithPendingErase(plan, true);
        testRetinaOverviewWithPendingErase(plan, true, true);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
