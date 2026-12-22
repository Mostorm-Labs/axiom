#include "canvas/render/skia_headless_backend.hpp"
#include "canvas/render/skia_renderer.hpp"
#include "canvas/render/skia_scene_renderer.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkSurface.h"
#include "canvas/render/selection_region_geometry.hpp"
#include "canvas/render/skia_surface_provider.hpp"
#include "canvas/render/image_resource.hpp"
#include "canvas/runtime/resource_provider.hpp"
#include "canvas/scene/derived_geometry.hpp"

#include "canvas/foundation/object_id.hpp"
#include "canvas/render/frame_plan.hpp"
#include "canvas/semantic/object_content.hpp"
#include "canvas/semantic/property_value.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using canvas::RuntimeSceneRecord;
using canvas::foundation::ObjectId;
using canvas::foundation::SceneRevision;
using canvas::foundation::WorldPoint;
using canvas::foundation::WorldRect;
using canvas::render::BackendSubmissionCode;
using canvas::render::CameraGeneration;
using canvas::render::CameraState;
using canvas::render::ConnectorReferenceCommand;
using canvas::render::DabStrokeReferenceCommand;
using canvas::render::FrameId;
using canvas::render::FramePlan;
using canvas::render::FrameState;
using canvas::render::GroupReferenceCommand;
using canvas::render::HeadlessRasterConfig;
using canvas::render::HeadlessRasterObservation;
using canvas::render::HeadlessSubmissionIssue;
using canvas::render::ImageReferenceCommand;
using canvas::render::MetricsGeneration;
using canvas::render::ReferenceCommand;
using canvas::render::ReferenceDrawList;
using canvas::render::ReferenceTraversalDiagnostics;
using canvas::render::ReferenceTraversalEntry;
using canvas::render::RichTextReferenceCommand;
using canvas::render::ShapeReferenceCommand;
using canvas::render::SkiaHeadlessBackend;
using canvas::render::StickyReferenceCommand;
using canvas::render::SurfaceGeneration;
using canvas::render::SurfaceMetrics;
using canvas::render::VectorPathReferenceCommand;
using canvas::render::VectorStrokeReferenceCommand;
using canvas::render::ViewId;
using canvas::render::WorldToViewAffine;
using canvas::render::ImageResourceResolver;
using canvas::runtime::MemoryResourceProvider;
using canvas::semantic::ColorValue;
using canvas::semantic::ObjectKind;
using canvas::semantic::SemanticGeneration;

constexpr std::uint32_t kWidth = 256U;
constexpr std::uint32_t kHeight = 256U;
using Rgba = std::array<std::uint8_t, 4>;

std::vector<std::uint8_t> checkerboardPng() {
    return {
        0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0x00,0x00,0x00,0x0d,0x49,0x48,0x44,0x52,
        0x00,0x00,0x00,0x18,0x00,0x00,0x00,0x18,0x08,0x06,0x00,0x00,0x00,0xe0,0x77,0x3d,
        0xf8,0x00,0x00,0x00,0x30,0x49,0x44,0x41,0x54,0x78,0xda,0x63,0x60,0xf8,0x8f,0x06,
        0x1b,0xd0,0x30,0xa5,0xf2,0xa3,0x16,0x10,0xb6,0x80,0xda,0x06,0xa2,0xc3,0x51,0x0b,
        0x08,0x5b,0x30,0x9a,0x4c,0x47,0xf3,0xc1,0xa8,0x05,0xa3,0xc9,0x74,0x34,0x1f,0x8c,
        0x5a,0xc0,0xf0,0x1f,0x00,0x76,0xf2,0xec,0xce,0x5a,0x24,0x42,0x67,0x00,0x00,0x00,
        0x00,0x49,0x45,0x4e,0x44,0xae,0x42,0x60,0x82,
    };
}

FrameState fixtureFrame(FrameId id = FrameId{901}) {
    return FrameState{
        .viewId = ViewId{801},
        .camera = CameraState{WorldPoint{0.0F, 0.0F}, 1.0F, 0.0F,
                              CameraGeneration{802}},
        .worldViewport = WorldRect{0.0F, 0.0F, 256.0F, 256.0F},
        .metrics = SurfaceMetrics{256.0F, 256.0F, kWidth, kHeight, 1.0F, 1.0F},
        .sceneGeneration = SemanticGeneration{803},
        .sceneReadToken = SceneRevision{804},
        .surfaceGeneration = SurfaceGeneration{805},
        .metricsGeneration = MetricsGeneration{806},
        .frameId = id,
    };
}

canvas::semantic::PropertyBag solidFill(ColorValue color) {
    return canvas::semantic::PropertyBag{{canvas::semantic::PropertyEntry{
        0x00000100U,
        canvas::semantic::FillStyleValue{canvas::semantic::SolidFill{color}}}}};
}

canvas::semantic::PropertyBag solidStroke(ColorValue color, double width) {
    return canvas::semantic::PropertyBag{{canvas::semantic::PropertyEntry{
        0x00000101U,
        canvas::semantic::StrokeStyleValue{canvas::semantic::SolidStroke{
            color,
            width,
            canvas::semantic::StrokeCap::kButt,
            canvas::semantic::MiterJoin{4.0},
            canvas::semantic::SolidDash{}}}}}};
}

canvas::semantic::VectorPathGeometry rectanglePath(double x, double y, double width,
                                                    double height) {
    return canvas::semantic::VectorPathGeometry{
        .fill_rule = canvas::semantic::FillRule::kNonZero,
        .commands = {
            canvas::semantic::MoveTo{{x, y}},
            canvas::semantic::LineTo{{x + width, y}},
            canvas::semantic::LineTo{{x + width, y + height}},
            canvas::semantic::LineTo{{x, y + height}},
            canvas::semantic::ClosePath{},
        },
    };
}

RuntimeSceneRecord baseRecord(std::uint64_t id, ObjectKind kind, WorldRect bounds) {
    RuntimeSceneRecord record;
    record.objectId = ObjectId::fromUint64(id);
    record.kind = kind;
    record.kindVersion = 1;
    record.placement.order_key = canvas::semantic::OrderKey(
        std::vector<std::uint8_t>{static_cast<std::uint8_t>(id - 500U)});
    record.visualBounds = bounds;
    record.worldBounds = bounds;
    record.geometryBounds = bounds;
    record.referenceGeometryDigest = "g3-05-fixture-" + std::to_string(id);
    return record;
}

ReferenceTraversalEntry shapeEntry() {
    RuntimeSceneRecord record = baseRecord(501U, ObjectKind::kShape,
                                           WorldRect{8.0F, 8.0F, 32.0F, 32.0F});
    record.properties = solidFill(ColorValue{1.0F, 0.0F, 0.0F, 1.0F});
    const canvas::semantic::ShapeContent content{1U, 24.0, 24.0};
    record.content = content;
    record.eraseMasks = {{
        ObjectId::fromUint64(1501U),
        canvas::semantic::FilledPathMask{rectanglePath(16.0, 16.0, 8.0, 8.0)},
    }};
    return {.record = std::move(record), .command = ShapeReferenceCommand{content}};
}

ReferenceTraversalEntry imageEntry() {
    RuntimeSceneRecord record = baseRecord(502U, ObjectKind::kImage,
                                           WorldRect{40.0F, 8.0F, 64.0F, 32.0F});
    canvas::semantic::ImageContent content;
    content.resource_id.value = ObjectId::fromUint64(130U);
    content.intrinsic_width = 24.0;
    content.intrinsic_height = 24.0;
    content.content_mode = canvas::semantic::ImageContentMode::kStretch;
    content.width = 24.0;
    content.height = 24.0;
    record.content = content;
    return {.record = std::move(record), .command = ImageReferenceCommand{content}};
}

ReferenceTraversalEntry vectorPathEntry() {
    RuntimeSceneRecord record = baseRecord(503U, ObjectKind::kVectorPath,
                                           WorldRect{72.0F, 8.0F, 96.0F, 32.0F});
    record.properties = solidFill(ColorValue{0.0F, 0.0F, 1.0F, 1.0F});
    const canvas::semantic::VectorPathContent content{rectanglePath(72.0, 8.0, 24.0, 24.0)};
    record.content = content;
    return {.record = std::move(record), .command = VectorPathReferenceCommand{content}};
}

ReferenceTraversalEntry richTextEntry() {
    RuntimeSceneRecord record = baseRecord(504U, ObjectKind::kRichText,
                                           WorldRect{104.0F, 8.0F, 128.0F, 32.0F});
    canvas::semantic::TextStyle style;
    style.font_size = 12.0;
    style.weight = 400U;
    style.color = ColorValue{1.0F, 1.0F, 0.0F, 1.0F};
    canvas::semantic::Paragraph paragraph;
    paragraph.id = ObjectId::fromUint64(2504U);
    paragraph.style.alignment = canvas::semantic::ParagraphAlignment::kLeft;
    paragraph.style.line_height = 12.0;
    paragraph.runs = {{"A9", style}};
    canvas::semantic::RichTextContent content{{{paragraph}}};
    record.content = content;
    return {.record = std::move(record),
            .command = RichTextReferenceCommand{.content = content, .layout = nullptr}};
}

canvas::semantic::BrushDescriptor brush(ColorValue color, double size) {
    canvas::semantic::BrushDescriptor result;
    result.brush_family_id = 1U;
    result.brush_version = 1U;
    result.color = color;
    result.nominal_size = size;
    result.opacity = 1.0F;
    return result;
}

ReferenceTraversalEntry vectorStrokeEntry() {
    RuntimeSceneRecord record = baseRecord(505U, ObjectKind::kVectorStroke,
                                           WorldRect{8.0F, 46.0F, 32.0F, 50.0F});
    canvas::semantic::StrokeRecord stroke;
    stroke.brush = brush(ColorValue{1.0F, 0.0F, 1.0F, 1.0F}, 4.0);
    stroke.data = canvas::semantic::VectorStrokeData{{
        canvas::semantic::StrokeSample{{8.0, 48.0}, 1.0F, {}},
        canvas::semantic::StrokeSample{{32.0, 48.0}, 1.0F, {}},
    }};
    const canvas::semantic::VectorStrokeContent content{stroke};
    record.content = content;
    return {.record = std::move(record), .command = VectorStrokeReferenceCommand{content}};
}

ReferenceTraversalEntry dabStrokeEntry() {
    RuntimeSceneRecord record = baseRecord(506U, ObjectKind::kDabStroke,
                                           WorldRect{46.0F, 42.0F, 58.0F, 54.0F});
    canvas::semantic::StrokeRecord stroke;
    stroke.brush = brush(ColorValue{0.0F, 1.0F, 1.0F, 1.0F}, 12.0);
    stroke.data = canvas::semantic::DabStrokeData{{
        canvas::semantic::DabInstance{{52.0, 48.0}, 12.0, 0.0F, 1.0F},
    }};
    const canvas::semantic::DabStrokeContent content{stroke};
    record.content = content;
    return {.record = std::move(record), .command = DabStrokeReferenceCommand{content}};
}

ReferenceTraversalEntry connectorEntry() {
    RuntimeSceneRecord record = baseRecord(507U, ObjectKind::kConnector,
                                           WorldRect{72.0F, 46.0F, 96.0F, 50.0F});
    record.properties = solidStroke(ColorValue{1.0F, 128.0F / 255.0F, 0.0F, 1.0F}, 4.0);
    canvas::semantic::ConnectorContent content;
    content.start.value = canvas::semantic::FreePointEndpoint{{72.0, 48.0}};
    content.end.value = canvas::semantic::FreePointEndpoint{{96.0, 48.0}};
    content.routing = canvas::semantic::ConnectorRouting::kStraight;
    record.content = content;
    return {.record = std::move(record), .command = ConnectorReferenceCommand{content}};
}

ReferenceTraversalEntry stickyEntry() {
    RuntimeSceneRecord record = baseRecord(508U, ObjectKind::kSticky,
                                           WorldRect{104.0F, 40.0F, 128.0F, 60.0F});
    const canvas::semantic::StickyContent content{24.0, 20.0};
    record.content = content;
    return {.record = std::move(record), .command = StickyReferenceCommand{content}};
}

ReferenceTraversalEntry groupEntry() {
    RuntimeSceneRecord record = baseRecord(509U, ObjectKind::kGroup,
                                           WorldRect{160.0F, 160.0F, 184.0F, 184.0F});
    record.content = canvas::semantic::GroupContent{};
    return {.record = std::move(record),
            .contributesPixels = false,
            .command = GroupReferenceCommand{}};
}

ReferenceDrawList fixtureDrawList(const FrameState& frame, bool includeGroup = true) {
    std::vector<ReferenceTraversalEntry> entries{
        shapeEntry(), imageEntry(), vectorPathEntry(), richTextEntry(), vectorStrokeEntry(),
        dabStrokeEntry(), connectorEntry(), stickyEntry(),
    };
    if (includeGroup) entries.push_back(groupEntry());
    return ReferenceDrawList{
        .frame = frame,
        .queryWorldRect = frame.worldViewport,
        .candidatesExamined = entries.size(),
        .visibleRecords = entries.size(),
        .worldToView = WorldToViewAffine{},
        .viewportClip = frame.worldViewport,
        .entries = std::move(entries),
        .diagnostics = ReferenceTraversalDiagnostics{
            .visibleIdsProcessed = includeGroup ? 9U : 8U,
            .runtimeSceneFindLookups = includeGroup ? 9U : 8U,
        },
        .canonicalBytes = {0x47U, 0x33U, 0x2dU, 0x30U, 0x35U},
        .digest = "fnv1a64:g3-05-fixture",
    };
}

std::size_t offset(std::uint32_t x, std::uint32_t y) {
    return (static_cast<std::size_t>(y) * kWidth + x) * 4U;
}

void fill(std::vector<std::uint8_t>& pixels, std::uint32_t x, std::uint32_t y,
          std::uint32_t width, std::uint32_t height, Rgba color) {
    for (std::uint32_t row = y; row < y + height; ++row) {
        for (std::uint32_t column = x; column < x + width; ++column) {
            std::copy(color.begin(), color.end(), pixels.begin() +
                      static_cast<std::vector<std::uint8_t>::difference_type>(offset(column, row)));
        }
    }
}

std::vector<std::uint8_t> independentExpectedPixels() {
    std::vector<std::uint8_t> pixels(kWidth * kHeight * 4U, 0U);
    fill(pixels, 8U, 8U, 24U, 24U, {255U, 0U, 0U, 255U});
    fill(pixels, 16U, 16U, 8U, 8U, {0U, 0U, 0U, 0U});
    for (std::uint32_t y = 8U; y < 32U; y += 4U) {
        for (std::uint32_t x = 40U; x < 64U; x += 4U) {
            const bool bright = (((x - 40U) / 4U) + ((y - 8U) / 4U) + 130U) % 2U == 0U;
            fill(pixels, x, y, 4U, 4U,
                 bright ? Rgba{0U, 255U, 0U, 255U} : Rgba{0U, 128U, 0U, 255U});
        }
    }
    fill(pixels, 72U, 8U, 24U, 24U, {0U, 0U, 255U, 255U});
    // This historical fixture has no font/layout binding. G4.7 explicitly
    // removes fabricated text pixels; real shaped text has its own oracle.
    fill(pixels, 8U, 46U, 24U, 4U, {255U, 0U, 255U, 255U});
    fill(pixels, 46U, 42U, 12U, 12U, {0U, 255U, 255U, 255U});
    fill(pixels, 72U, 46U, 24U, 4U, {255U, 128U, 0U, 255U});
    fill(pixels, 104U, 40U, 24U, 20U, {255U, 255U, 128U, 255U});
    return pixels;
}

std::string independentDigest(const std::vector<std::uint8_t>& bytes) {
    std::uint64_t value = 0xcbf29ce484222325ULL;
    for (std::uint8_t byte : bytes) {
        value ^= byte;
        value *= 0x100000001b3ULL;
    }
    constexpr char digits[] = "0123456789abcdef";
    std::string result = "fnv1a64:";
    for (int shift = 60; shift >= 0; shift -= 4) {
        result.push_back(digits[(value >> shift) & 0x0fU]);
    }
    return result;
}

Rgba pixel(const HeadlessRasterObservation& observation, std::uint32_t x,
           std::uint32_t y) {
    const auto start = observation.rgba.begin() +
        static_cast<std::vector<std::uint8_t>::difference_type>(offset(x, y));
    return {start[0], start[1], start[2], start[3]};
}

void exactNineKindGoldenIsIndependentAndDeterministic() {
    const FrameState frame = fixtureFrame();
    const ReferenceDrawList list = fixtureDrawList(frame);
    const FramePlan plan{frame, list};
    const auto expected = independentExpectedPixels();
    const std::string expectedDigest = independentDigest(expected);

    MemoryResourceProvider resources;
    resources.publish(ObjectId::fromUint64(130U), checkerboardPng());
    ImageResourceResolver resolver(resources);
    SkiaHeadlessBackend backend(HeadlessRasterConfig{kWidth, kHeight}, &resolver);
    assert(backend.submit(plan).code == BackendSubmissionCode::kAccepted);
    assert(backend.lastIssue() == HeadlessSubmissionIssue::kNone);
    assert(backend.observation().has_value());
    const HeadlessRasterObservation first = *backend.observation();
    assert(first.width == kWidth);
    assert(first.height == kHeight);
    assert(first.rgba == expected);
    assert(first.digest == expectedDigest);
    assert(first.sourcePlanDigest == "fnv1a64:g3-05-fixture");
    assert(first.traversedKinds == std::vector<ObjectKind>({
        ObjectKind::kShape, ObjectKind::kImage, ObjectKind::kVectorPath,
        ObjectKind::kRichText, ObjectKind::kVectorStroke, ObjectKind::kDabStroke,
        ObjectKind::kConnector, ObjectKind::kSticky, ObjectKind::kGroup,
    }));
    assert((plan == FramePlan{frame, list}));

    assert(pixel(first, 8U, 8U) == (Rgba{255U, 0U, 0U, 255U}));
    assert(pixel(first, 16U, 16U) == (Rgba{0U, 0U, 0U, 0U}));
    assert(pixel(first, 40U, 8U) == (Rgba{0U, 255U, 0U, 255U}));
    assert(pixel(first, 72U, 8U) == (Rgba{0U, 0U, 255U, 255U}));
    assert(pixel(first, 104U, 8U) == (Rgba{0U, 0U, 0U, 0U}));
    assert(pixel(first, 8U, 46U) == (Rgba{255U, 0U, 255U, 255U}));
    assert(pixel(first, 46U, 42U) == (Rgba{0U, 255U, 255U, 255U}));
    assert(pixel(first, 72U, 46U) == (Rgba{255U, 128U, 0U, 255U}));
    assert(pixel(first, 104U, 40U) == (Rgba{255U, 255U, 128U, 255U}));

    assert(backend.submit(plan).code == BackendSubmissionCode::kAccepted);
    assert(*backend.observation() == first);
    assert((plan == FramePlan{frame, list}));

    const ReferenceDrawList noGroupList = fixtureDrawList(frame, false);
    const FramePlan noGroupPlan{frame, noGroupList};
    SkiaHeadlessBackend noGroupBackend(HeadlessRasterConfig{kWidth, kHeight}, &resolver);
    assert(noGroupBackend.submit(noGroupPlan).code == BackendSubmissionCode::kAccepted);
    assert(noGroupBackend.observation()->rgba == first.rgba);
}

void transformClipAndEraseAreObservable() {
    const FrameState frame = fixtureFrame(FrameId{911});
    ReferenceDrawList list = fixtureDrawList(frame, false);
    list.entries = {shapeEntry()};
    list.visibleRecords = 1U;
    list.worldToView = WorldToViewAffine{2.0, 0.0, 0.0, 1.0, -8.0, 0.0};
    list.entries[0].record.transform.tx = 3.0;
    list.viewportClip = WorldRect{11.0F, 8.0F, 40.0F, 20.0F};
    list.entries[0].record.eraseMasks.clear();
    const FramePlan plan{frame, list};

    SkiaHeadlessBackend backend(HeadlessRasterConfig{kWidth, kHeight});
    assert(backend.submit(plan).code == BackendSubmissionCode::kAccepted);
    const auto& observation = *backend.observation();
    // ADR-0012: local x=8 -> object/world x=11 -> view x=14.
    assert(pixel(observation, 10U, 8U) == (Rgba{0U, 0U, 0U, 0U}));
    assert(pixel(observation, 11U, 8U) == (Rgba{0U, 0U, 0U, 0U}));
    assert(pixel(observation, 14U, 8U) == (Rgba{255U, 0U, 0U, 255U}));
    assert(pixel(observation, 39U, 19U) == (Rgba{255U, 0U, 0U, 255U}));
    assert(pixel(observation, 40U, 19U) == (Rgba{0U, 0U, 0U, 0U}));
    assert(pixel(observation, 14U, 20U) == (Rgba{0U, 0U, 0U, 0U}));
}

void sweptCircleEraseMaskIsRendered() {
    const FrameState frame = fixtureFrame(FrameId{913});
    ReferenceDrawList list = fixtureDrawList(frame, false);
    list.entries = {shapeEntry()};
    list.visibleRecords = 1U;
    list.candidatesExamined = 1U;
    list.diagnostics = {.visibleIdsProcessed = 1U, .runtimeSceneFindLookups = 1U};
    list.entries[0].record.eraseMasks = {{
        ObjectId::fromUint64(1502U),
        canvas::semantic::SweptCircleMask{{{
            {{10.0, 28.0}, 3.0},
            {{30.0, 28.0}, 3.0},
            {16.6666666667, 28.0},
            {23.3333333333, 28.0},
        }}}
    }};
    const FramePlan plan{frame, list};

    SkiaHeadlessBackend backend(HeadlessRasterConfig{kWidth, kHeight});
    assert(backend.submit(plan).code == BackendSubmissionCode::kAccepted);
    const auto& observation = *backend.observation();
    assert(pixel(observation, 20U, 28U)[3] == 0U);
    assert(pixel(observation, 20U, 12U) == (Rgba{255U, 0U, 0U, 255U}));
}

void fractionalLocalEraseMaskIsRendered() {
    const FrameState frame = fixtureFrame(FrameId{914});
    ReferenceDrawList list = fixtureDrawList(frame, false);
    list.entries = {shapeEntry()};
    list.visibleRecords = 1U;
    list.candidatesExamined = 1U;
    list.diagnostics = {.visibleIdsProcessed = 1U, .runtimeSceneFindLookups = 1U};
    list.entries[0].record.eraseMasks = {{ObjectId::fromUint64(1503U),
        canvas::semantic::FilledPathMask{rectanglePath(16.5, 16.5, 8.0, 8.0)}}};
    SkiaHeadlessBackend backend(HeadlessRasterConfig{kWidth, kHeight});
    assert(backend.submit(FramePlan{frame, list}).code == BackendSubmissionCode::kAccepted);
    assert(pixel(*backend.observation(), 20U, 20U)[3] == 0U);
    assert(pixel(*backend.observation(), 15U, 20U) == (Rgba{255U, 0U, 0U, 255U}));
}

void standaloneInkEraseRemainsTransparentOnOpaqueSurface() {
    const FrameState frame = fixtureFrame(FrameId{915});
    auto ink = vectorStrokeEntry();
    ink.record.eraseMasks = {{ObjectId::fromUint64(1504U),
        canvas::semantic::FilledPathMask{rectanglePath(12.0, 46.0, 12.0, 4.0)}}};
    ReferenceDrawList list = fixtureDrawList(frame, false);
    list.entries = {std::move(ink)};
    list.candidatesExamined = 1U;
    list.visibleRecords = 1U;
    list.diagnostics = {.visibleIdsProcessed = 1U, .runtimeSceneFindLookups = 1U};
    SkiaHeadlessBackend backend(HeadlessRasterConfig{256U, 256U, 0xffffffffU});
    assert(backend.submit(FramePlan{frame, list}).code == BackendSubmissionCode::kAccepted);
    const auto& observation = *backend.observation();
    assert(pixel(observation, 16U, 48U)[3] == 0U);
    assert(pixel(observation, 8U, 48U)[3] == 255U);
}

void orthogonalConnectorUsesDeterministicElbow() {
    const FrameState frame = fixtureFrame(FrameId{916});
    ReferenceTraversalEntry entry = connectorEntry();
    auto command = std::get<ConnectorReferenceCommand>(entry.command);
    command.content.update([](auto& content){content.end.value = canvas::semantic::FreePointEndpoint{{96.0, 64.0}};});
    command.content.update([](auto& content){content.routing = canvas::semantic::ConnectorRouting::kOrthogonal;});
    entry.record.content = command.content;
    entry.command = command;
    entry.record.visualBounds = WorldRect{72.0F, 46.0F, 98.0F, 66.0F};

    ReferenceDrawList list = fixtureDrawList(frame, false);
    list.entries = {std::move(entry)};
    list.candidatesExamined = 1U;
    list.visibleRecords = 1U;
    list.diagnostics = {.visibleIdsProcessed = 1U, .runtimeSceneFindLookups = 1U};
    const FramePlan plan{frame, list};

    SkiaHeadlessBackend backend(HeadlessRasterConfig{kWidth, kHeight});
    assert(backend.submit(plan).code == BackendSubmissionCode::kAccepted);
    const auto& observation = *backend.observation();
    assert(pixel(observation, 80U, 48U) == (Rgba{255U, 128U, 0U, 255U}));
    assert(pixel(observation, 94U, 56U) == (Rgba{255U, 128U, 0U, 255U}));
    assert(pixel(observation, 80U, 56U) == (Rgba{0U, 0U, 0U, 0U}));
}

void deterministicRejectionsPreservePriorObservation() {
    const FrameState frame = fixtureFrame(FrameId{921});
    const ReferenceDrawList list = fixtureDrawList(frame);
    const FramePlan plan{frame, list};
    const FramePlan planBefore = plan;
    SkiaHeadlessBackend backend(HeadlessRasterConfig{kWidth, kHeight});
    assert(backend.submit(plan).code == BackendSubmissionCode::kAccepted);
    const HeadlessRasterObservation stable = *backend.observation();

    const FrameState otherFrame = fixtureFrame(FrameId{922});
    const FramePlan mismatched{otherFrame, list};
    const auto mismatch = backend.submit(mismatched);
    assert(mismatch.code == BackendSubmissionCode::kRejected);
    assert(backend.lastIssue() == HeadlessSubmissionIssue::kPlanIdentityMismatch);
    assert(plan == planBefore);
    assert((mismatched == FramePlan{otherFrame, list}));
    assert(*backend.observation() == stable);

    ReferenceDrawList unsupportedList = list;
    unsupportedList.entries.front().record.eraseMasks = {{
        ObjectId::fromUint64(1999U), canvas::semantic::SweptCircleMask{},
    }};
    const FramePlan unsupported{frame, unsupportedList};
    const auto unsupportedResult = backend.submit(unsupported);
    assert(unsupportedResult.code == BackendSubmissionCode::kRejected);
    assert(backend.lastIssue() == HeadlessSubmissionIssue::kUnsupportedEraseMask);
    assert(plan == planBefore);
    assert((unsupported == FramePlan{frame, unsupportedList}));
    assert(*backend.observation() == stable);

    ReferenceDrawList fractionalList = list;
    fractionalList.entries[0].record.visualBounds.left = 8.5F;
    const FramePlan fractional{frame, fractionalList};
    assert(backend.submit(fractional).code == BackendSubmissionCode::kRejected);
    assert(backend.lastIssue() == HeadlessSubmissionIssue::kUnsupportedGeometry);
    assert(plan == planBefore);
    assert((fractional == FramePlan{frame, fractionalList}));
    assert(*backend.observation() == stable);

    ReferenceDrawList emptyList = list;
    emptyList.entries.clear();
    emptyList.visibleRecords = 0U;
    emptyList.candidatesExamined = 0U;
    emptyList.diagnostics = {};
    const FramePlan empty{frame, emptyList};
    const FramePlan emptyBefore = empty;
    assert(backend.submit(empty).code == BackendSubmissionCode::kRejected);
    assert(backend.lastIssue() == HeadlessSubmissionIssue::kEmptyPlan);
    assert(empty == emptyBefore);
    assert(*backend.observation() == stable);

    SkiaHeadlessBackend invalid(HeadlessRasterConfig{0U, kHeight});
    assert(invalid.submit(plan).code == BackendSubmissionCode::kRejected);
    assert(invalid.lastIssue() == HeadlessSubmissionIssue::kInvalidConfiguration);
    assert(plan == planBefore);
    assert(!invalid.observation().has_value());

    SkiaHeadlessBackend nonFixed(HeadlessRasterConfig{kWidth / 2U, kHeight});
    assert(nonFixed.submit(plan).code == BackendSubmissionCode::kRejected);
    assert(nonFixed.lastIssue() == HeadlessSubmissionIssue::kInvalidConfiguration);
    assert(plan == planBefore);
    assert(!nonFixed.observation().has_value());

    SkiaHeadlessBackend overflow(HeadlessRasterConfig{
        std::numeric_limits<std::uint32_t>::max(),
        std::numeric_limits<std::uint32_t>::max()});
    assert(overflow.submit(plan).code == BackendSubmissionCode::kRejected);
    assert(overflow.lastIssue() == HeadlessSubmissionIssue::kOverflow);
    assert(plan == planBefore);
    assert(!overflow.observation().has_value());

    ReferenceDrawList coordinateOverflowList = list;
    coordinateOverflowList.entries[0].record.transform.tx =
        std::numeric_limits<double>::max();
    const FramePlan coordinateOverflow{frame, coordinateOverflowList};
    assert(backend.submit(coordinateOverflow).code == BackendSubmissionCode::kRejected);
    assert(backend.lastIssue() == HeadlessSubmissionIssue::kOverflow);
    assert((coordinateOverflow == FramePlan{frame, coordinateOverflowList}));
    assert(*backend.observation() == stable);

    ReferenceDrawList attachedConnectorList = list;
    auto attachedConnector = std::get<ConnectorReferenceCommand>(
        attachedConnectorList.entries[6].command);
    attachedConnector.content.update([](auto& content){content.start.value = canvas::semantic::AttachedEndpoint{
        ObjectId::fromUint64(501U), canvas::semantic::AutoPerimeterAnchor{}};});
    attachedConnectorList.entries[6].command = attachedConnector;
    const FramePlan attachedConnectorPlan{frame, attachedConnectorList};
    assert(backend.submit(attachedConnectorPlan).code == BackendSubmissionCode::kRejected);
    assert(backend.lastIssue() == HeadlessSubmissionIssue::kUnsupportedGeometry);
    assert((attachedConnectorPlan == FramePlan{frame, attachedConnectorList}));
    assert(*backend.observation() == stable);

    ReferenceDrawList fractionalDabList = list;
    auto fractionalDab = std::get<DabStrokeReferenceCommand>(
        fractionalDabList.entries[5].command);
    fractionalDab.content.update([](auto& content){
    auto* dabData = std::get_if<canvas::semantic::DabStrokeData>(
        &content.stroke.data);
    assert(dabData != nullptr);
    dabData->dabs[0].center.x = 52.5;
    });
    fractionalDabList.entries[5].command = fractionalDab;
    const FramePlan fractionalDabPlan{frame, fractionalDabList};
    assert(backend.submit(fractionalDabPlan).code == BackendSubmissionCode::kRejected);
    assert(backend.lastIssue() == HeadlessSubmissionIssue::kUnsupportedGeometry);
    assert((fractionalDabPlan == FramePlan{frame, fractionalDabList}));
    assert(*backend.observation() == stable);
}

void productionRendererAcceptsFractionalSnapBounds() {
    const FrameState frame = fixtureFrame(FrameId{923});
    auto entry = shapeEntry();
    entry.record.visualBounds = WorldRect{8.0F, 8.0F, 32.00001F, 32.00001F};
    ReferenceDrawList list = fixtureDrawList(frame, false);
    list.entries = {std::move(entry)};
    list.candidatesExamined = 1U;
    list.visibleRecords = 1U;
    list.diagnostics = {.visibleIdsProcessed = 1U, .runtimeSceneFindLookups = 1U};
    canvas::render::RasterSkiaSurfaceProvider provider;
    assert(provider.resize(kWidth, kHeight).code == BackendSubmissionCode::kAccepted);
    for (std::uint64_t generation = provider.generation(); generation < frame.surfaceGeneration.value(); ++generation)
        assert(provider.advanceGeneration().code == BackendSubmissionCode::kAccepted);
    canvas::render::SkiaRenderer renderer;
    const auto result = renderer.renderFrame(provider, FramePlan{frame, list});
    if (result.code != BackendSubmissionCode::kAccepted) std::cerr << "fractional renderer: " << result.message << "\n";
    assert(result.code == BackendSubmissionCode::kAccepted &&
           "snap-generated fractional shape bounds must not poison canonical production rendering");
}

void productionRendererAcceptsFractionalConnectorEndpoints() {
    const FrameState frame = fixtureFrame(FrameId{924});
    auto entry = connectorEntry();
    auto connector = std::get<ConnectorReferenceCommand>(entry.command);
    connector.content.update([](auto& content){content.start.value = canvas::semantic::FreePointEndpoint{{72.25, 48.0}};});
    connector.content.update([](auto& content){content.end.value = canvas::semantic::FreePointEndpoint{{96.25, 48.0}};});
    entry.command = connector;
    entry.record.content = connector.content;
    entry.record.visualBounds = WorldRect{72.25F, 46.0F, 96.25F, 50.0F};
    ReferenceDrawList list = fixtureDrawList(frame, false);
    list.entries = {std::move(entry)};
    list.candidatesExamined = 1U;
    list.visibleRecords = 1U;
    list.diagnostics = {.visibleIdsProcessed = 1U, .runtimeSceneFindLookups = 1U};
    canvas::render::RasterSkiaSurfaceProvider provider;
    assert(provider.resize(kWidth, kHeight).code == BackendSubmissionCode::kAccepted);
    for (std::uint64_t generation = provider.generation(); generation < frame.surfaceGeneration.value(); ++generation)
        assert(provider.advanceGeneration().code == BackendSubmissionCode::kAccepted);
    canvas::render::SkiaRenderer renderer;
    const auto result = renderer.renderFrame(provider, FramePlan{frame, list});
    assert(result.code == BackendSubmissionCode::kAccepted);
}

void productionRendererAcceptsFractionalStickyDimensions() {
    const FrameState frame = fixtureFrame(FrameId{926});
    auto entry = stickyEntry();
    ReferenceDrawList list = fixtureDrawList(frame, false);
    list.entries = {entry};
    list.candidatesExamined = list.visibleRecords = 1U;
    list.diagnostics = {.visibleIdsProcessed = 1U, .runtimeSceneFindLookups = 1U};
    canvas::render::RasterSkiaSurfaceProvider provider;
    assert(provider.resize(kWidth, kHeight).code == BackendSubmissionCode::kAccepted);
    for (std::uint64_t generation = provider.generation(); generation < frame.surfaceGeneration.value(); ++generation)
        assert(provider.advanceGeneration().code == BackendSubmissionCode::kAccepted);
    canvas::render::SkiaRenderer renderer;
    // View-to-world mapping and snapping legitimately produce fractional sides.
    for (const double side : {0.5, 13.25, 24.5, 79.99999}) {
        const canvas::semantic::StickyContent content{side, side};
        list.entries.front().record.content = content;
        list.entries.front().command = StickyReferenceCommand{content};
        const auto result = renderer.renderFrame(provider, FramePlan{frame, list});
        if (result.code != BackendSubmissionCode::kAccepted) std::cerr << result.message << '\n';
        assert(result.code == BackendSubmissionCode::kAccepted &&
               "a fractional Sticky must not reject the entire production frame");
    }
    // The old deterministic headless fixture restriction stays independent.
    SkiaHeadlessBackend legacy(HeadlessRasterConfig{kWidth, kHeight});
    assert(legacy.submit(FramePlan{frame, list}).code == BackendSubmissionCode::kRejected);
    assert(legacy.lastIssue() == HeadlessSubmissionIssue::kUnsupportedGeometry);
    for (const double side : {0.0, -1.0, std::numeric_limits<double>::infinity(),
                              std::numeric_limits<double>::quiet_NaN()}) {
        const canvas::semantic::StickyContent content{side, side};
        list.entries.front().command = StickyReferenceCommand{content};
        assert(renderer.renderFrame(provider, FramePlan{frame, list}).code == BackendSubmissionCode::kRejected);
    }
}

std::vector<std::uint8_t> productionEntryPixels(ReferenceTraversalEntry entry) {
    const FrameState frame = fixtureFrame(FrameId{925});
    ReferenceDrawList list = fixtureDrawList(frame, false);
    list.entries = {std::move(entry)};
    list.candidatesExamined = 1U;
    list.visibleRecords = 1U;
    list.diagnostics = {.visibleIdsProcessed = 1U, .runtimeSceneFindLookups = 1U};
    canvas::render::RasterSkiaSurfaceProvider provider;
    assert(provider.resize(kWidth, kHeight).code == BackendSubmissionCode::kAccepted);
    for (std::uint64_t generation = provider.generation(); generation < frame.surfaceGeneration.value(); ++generation)
        assert(provider.advanceGeneration().code == BackendSubmissionCode::kAccepted);
    canvas::render::SkiaRenderer renderer;
    assert(renderer.renderFrame(provider, FramePlan{frame, list}).code == BackendSubmissionCode::kAccepted);
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(kWidth) * kHeight * 4U);
    assert(provider.readbackRgba(pixels).code == BackendSubmissionCode::kAccepted);
    return pixels;
}

void productionConnectorUsesAntialiasedEdges() {
    auto entry = connectorEntry();
    auto connector = std::get<ConnectorReferenceCommand>(entry.command);
    connector.content.update([](auto& content){content.start.value = canvas::semantic::FreePointEndpoint{{72.25, 48.25}};});
    connector.content.update([](auto& content){content.end.value = canvas::semantic::FreePointEndpoint{{112.25, 72.25}};});
    entry.command = connector;
    entry.record.content = connector.content;
    entry.record.visualBounds = WorldRect{70.0F, 46.0F, 115.0F, 75.0F};
    const auto pixels = productionEntryPixels(std::move(entry));
    std::size_t mixed = 0U;
    for (std::size_t i = 0; i + 3U < pixels.size(); i += 4U) {
        const auto r = pixels[i], g = pixels[i + 1U], b = pixels[i + 2U];
        const bool background = r == 255U && g == 255U && b == 255U;
        const bool solidStroke = r == 255U && g == 128U && b == 0U;
        if (!background && !solidStroke) ++mixed;
    }
    assert(mixed > 0U && "production Connector edges must use Skia anti-aliasing");
}

void rotatedShapeEdgesUseSubpixelCoverage() {
    const ColorValue black{0, 0, 0, 1}, white{1, 1, 1, 1};
    // A shallow rotation moves a horizontal edge by about one pixel over its length.
    const double sine = std::sin(0.008), cosine = std::cos(0.008);
    struct Case { std::uint32_t kind; bool fillOnly; };
    constexpr Case cases[] = {{1, false}, {2, false}, {3, false}, {3, true}};
    for (const auto [kind, fillOnly] : cases) {
        const canvas::semantic::ShapeContent content{kind, 160, 70};
        auto record = baseRecord(702, ObjectKind::kShape, {-1, -1, 161, 71});
        record.kindVersion = 2;
        record.content = content;
        record.geometryBounds = {0, 0, 160, 70};
        record.transform = {cosine, sine, -sine, cosine, 40.25, 70.25};
        record.worldBounds = {38, 69, 202, 144};
        record.properties = solidFill(fillOnly ? black : white);
        if (!fillOnly)
            record.properties.entries.push_back({0x101U, canvas::semantic::StrokeStyleValue{
                canvas::semantic::SolidStroke{black, 2}}});
        const auto pixels = productionEntryPixels({std::move(record), true, ShapeReferenceCommand{content}});
        std::size_t solid = 0, partial = 0;
        for (std::size_t i = 0; i < pixels.size(); i += 4) {
            if (pixels[i] == 0) ++solid;
            if (pixels[i] > 8 && pixels[i] < 247) ++partial;
        }
        assert(solid > 100 && partial > 40 && "rotated Shape needs both solid ink and antialiased edges");
    }
}

void fc01TriangleAndConnectorStyleProbes() {
    const FrameState frame = fixtureFrame();
    RuntimeSceneRecord triangle = baseRecord(700, ObjectKind::kShape, {0,0,100,80});
    triangle.kindVersion=2;
    triangle.transform.tx=60; triangle.transform.ty=40;
    triangle.content=canvas::semantic::ShapeContent{3,100,80};
    triangle.properties.entries={
        {3,0.5F},
        {0x100U,canvas::semantic::FillStyleValue{canvas::semantic::SolidFill{{1,0,0,1}}}},
        {0x101U,canvas::semantic::StrokeStyleValue{canvas::semantic::SolidStroke{{0,0,1,1},8}}}};
    ReferenceDrawList list{.frame=frame,.queryWorldRect=frame.worldViewport,
        .candidatesExamined=1,.visibleRecords=1,.worldToView={},.viewportClip=frame.worldViewport,
        .entries={{triangle,true,ShapeReferenceCommand{std::get<canvas::semantic::ShapeContent>(triangle.content.get())}},},
        .diagnostics={},.canonicalBytes={},.digest={}};
    SkiaHeadlessBackend backend({256,256});
    assert(backend.submit({frame,list}).code==BackendSubmissionCode::kAccepted);
    const auto& pixels=*backend.observation();
    assert(pixel(pixels,110,80)==(Rgba{128,0,0,128}));
    assert(pixel(pixels,110,121)==(Rgba{0,0,128,128}));
    assert(pixel(pixels,65,45)==(Rgba{0,0,0,0}));
    list.entries[0].record.properties.entries={{0x100U,canvas::semantic::FillStyleValue{canvas::semantic::NoFill{}}},
        {0x101U,canvas::semantic::StrokeStyleValue{canvas::semantic::SolidStroke{{0,0,1,1},8}}}};
    assert(backend.submit({frame,list}).code==BackendSubmissionCode::kAccepted);
    assert(pixel(*backend.observation(),110,80)==(Rgba{0,0,0,0}));
    assert(pixel(*backend.observation(),110,121)==(Rgba{0,0,255,255}));
    auto connector=connectorEntry();
    connector.record.properties.entries={{3,0.5F},
        {0x101U,canvas::semantic::StrokeStyleValue{canvas::semantic::SolidStroke{{0,1,0,1},12}}}};
    list.entries={connector};
    assert(backend.submit({frame,list}).code==BackendSubmissionCode::kAccepted);
    assert(pixel(*backend.observation(),84,52)==(Rgba{0,128,0,128}));
    list.entries[0].record.properties.entries={{0x101U,canvas::semantic::StrokeStyleValue{canvas::semantic::NoStroke{}}}};
    assert(backend.submit({frame,list}).code==BackendSubmissionCode::kAccepted);
    assert(pixel(*backend.observation(),84,48)==(Rgba{0,0,0,0}));
    auto arrow=connector;
    auto content=std::get<ConnectorReferenceCommand>(arrow.command).content.get();
    content.start.value=canvas::semantic::FreePointEndpoint{{40,100}};
    content.end.value=canvas::semantic::FreePointEndpoint{{140,100}};
    arrow.command=ConnectorReferenceCommand{content};arrow.record.content=content;
    arrow.record.visualBounds={40,94,140,106};
    arrow.record.properties.entries={{0x101U,canvas::semantic::StrokeStyleValue{canvas::semantic::SolidStroke{{0,1,0,1},4}}},
        {0x201U,canvas::semantic::ConnectorDecorationValue::kArrow}};
    // Arrowheads consume the published route, just as in the real Scene path.
    const auto route=canvas::scene::connectorGeometry(content,arrow.record.properties);
    assert(route.has_value());arrow.record.derivedGeometry=*route;
    list.entries={arrow};assert(backend.submit({frame,list}).code==BackendSubmissionCode::kAccepted);
    assert(pixel(*backend.observation(),129,103)==(Rgba{0,255,0,255}));
    // A wide native cap must neither flatten the decorated tip nor disappear
    // from the free end. Exercise the regular and rounded painters.
    for (const auto cap : {canvas::semantic::StrokeCap::kRound, canvas::semantic::StrokeCap::kSquare}) {
        for (const double radius : {0., 8.}) {
            auto& props=arrow.record.properties.entries;
            props={{0x101U,canvas::semantic::StrokeStyleValue{canvas::semantic::SolidStroke{{0,1,0,1},40,cap}}},
                   {0x201U,canvas::semantic::ConnectorDecorationValue::kArrow}};
            if (radius > 0) props.push_back({0x103U,canvas::semantic::CornerStyleV1{1,radius}});
            list.entries={arrow};
            assert(backend.submit({frame,list}).code==BackendSubmissionCode::kAccepted);
            assert(pixel(*backend.observation(),143,100)[3]==0);
            assert(pixel(*backend.observation(),137,100)[3]>0);
            assert(pixel(*backend.observation(),25,100)[3]>0);
        }
    }
    std::cout<<"PASS FC01 raster Triangle fill/stroke/opacity/None and Connector width/opacity\n";
}

void pendingConnectorKeepsSolidStyleAndFailureStaysDistinct() {
    const auto frame=fixtureFrame();
    auto entry=connectorEntry();
    auto content=std::get<ConnectorReferenceCommand>(entry.command).content.get();
    content.start.value=canvas::semantic::FreePointEndpoint{{40,100}};
    content.end.value=canvas::semantic::FreePointEndpoint{{220,100}};
    entry.command=ConnectorReferenceCommand{content};entry.record.content=content;
    entry.record.visualBounds={40,98,220,102};entry.record.worldBounds=entry.record.visualBounds;
    entry.record.geometryBounds=entry.record.visualBounds;
    entry.record.properties.entries={{0x101U,canvas::semantic::StrokeStyleValue{
        canvas::semantic::SolidStroke{{0,0,1,1},4}}}};
    canvas::scene::ConnectorGeometry geometry{{40,100},{220,100},{{40,100},{220,100}},false};
    entry.record.derivedGeometry=geometry;
    auto list=fixtureDrawList(frame,false);list.entries={entry};list.visibleRecords=1;list.candidatesExamined=1;
    SkiaHeadlessBackend backend({256,256});
    assert(backend.submit({frame,list}).code==BackendSubmissionCode::kAccepted);
    const auto ready=backend.observation()->rgba;
    geometry.status=canvas::runtime::ConnectorRouteStatus::kPending;
    list.entries[0].record.derivedGeometry=geometry;
    assert(backend.submit({frame,list}).code==BackendSubmissionCode::kAccepted);
    assert(backend.observation()->rgba==ready);
    for(unsigned x=50;x<210;++x)assert(pixel(*backend.observation(),x,100)==(Rgba{0,0,255,255}));
    geometry.status=canvas::runtime::ConnectorRouteStatus::kNoRouteInDomain;
    list.entries[0].record.derivedGeometry=geometry;
    assert(backend.submit({frame,list}).code==BackendSubmissionCode::kAccepted);
    assert(backend.observation()->rgba!=ready);
    auto& warning=list.entries[0].record;
    warning.properties.entries.push_back({0x103U,canvas::semantic::CornerStyleV1{1,4}});
    warning.transform={1,0,0,1,10,20};
    using canvas::render::intersectVisibleSelectionGeometry;
    using canvas::render::SelectionGeometryHit;
    using canvas::render::SelectionGeometryUse;
    const std::array<WorldPoint,4> dash{{{82,119},{84,119},{84,121},{82,121}}};
    const std::array<WorldPoint,4> gap{{{87,119},{89,119},{89,121},{87,121}}};
    assert(intersectVisibleSelectionGeometry(warning,dash,SelectionGeometryUse::kPoint)==SelectionGeometryHit::kHit);
    assert(intersectVisibleSelectionGeometry(warning,gap,SelectionGeometryUse::kPoint)==SelectionGeometryHit::kMiss);
    assert(intersectVisibleSelectionGeometry(warning,dash)==SelectionGeometryHit::kUnsupported);
}

void ellipseUsesLocalOvalGeometryAfterTransform() {
    const FrameState frame = fixtureFrame();
    RuntimeSceneRecord ellipse = baseRecord(701, ObjectKind::kShape, {0, 0, 100, 80});
    ellipse.kindVersion = 1;
    ellipse.transform.tx = 60;
    ellipse.transform.ty = 40;
    ellipse.content = canvas::semantic::ShapeContent{2, 100, 80};
    ellipse.properties.entries = {
        {0x100U, canvas::semantic::FillStyleValue{
            canvas::semantic::SolidFill{{1, 0, 0, 1}}}},
    };
    ReferenceDrawList list{.frame=frame,.queryWorldRect=frame.worldViewport,
        .candidatesExamined=1,.visibleRecords=1,.worldToView={},.viewportClip=frame.worldViewport,
        .entries={{ellipse,true,ShapeReferenceCommand{
            std::get<canvas::semantic::ShapeContent>(ellipse.content.get())}}},
        .diagnostics={},.canonicalBytes={},.digest={}};
    SkiaHeadlessBackend backend({256,256});
    assert(backend.submit({frame,list}).code == BackendSubmissionCode::kAccepted);
    const auto& pixels = *backend.observation();
    // The transformed ellipse has its bounding box at [60,160]x[40,120].
    // Its center is filled while the top-left corner remains transparent.
    assert(pixel(pixels,110,80) == (Rgba{255,0,0,255}));
    assert(pixel(pixels,61,41) == (Rgba{0,0,0,0}));
}

} // namespace

void canonicalShapeFillDefaultsAndColors() {
    const auto frame = fixtureFrame(FrameId{930});
    ReferenceDrawList list{.frame=frame,.queryWorldRect=frame.worldViewport,
        .candidatesExamined=4,.visibleRecords=4,.worldToView={},.viewportClip=frame.worldViewport,
        .entries={},.diagnostics={},.canonicalBytes={},.digest={}};
    const auto add = [&](std::uint64_t id, float x, std::uint32_t kind,
                         canvas::semantic::PropertyBag properties) {
        auto record = baseRecord(id, ObjectKind::kShape, WorldRect{x, 8, x+24, 32});
        record.transform.tx=x; record.transform.ty=8;
        record.kindVersion=kind==4U?4U:1U; record.properties=std::move(properties);
        const canvas::semantic::ShapeContent content{kind,24,24}; record.content=content;
        list.entries.push_back({record,true,ShapeReferenceCommand{content}});
    };
    add(501,8,1,{});
    add(502,40,1,solidFill({0,1,0,1}));
    add(503,72,2,solidFill({1,0,0,1}));
    add(504,104,4,solidFill({0,1,1,1}));
    FramePlan plan{.frame=frame,.referenceDrawList=list,.transparentBackground=true};
    const auto info=SkImageInfo::Make(256,256,kRGBA_8888_SkColorType,kPremul_SkAlphaType,SkColorSpace::MakeSRGB());
    auto surface=SkSurfaces::Raster(info); assert(surface);
    assert(canvas::render::internal::drawReferencePlanToSkCanvas(*surface->getCanvas(),plan).code==BackendSubmissionCode::kAccepted);
    std::vector<std::uint8_t> rgba(256*256*4); assert(surface->readPixels(info,rgba.data(),256*4,0,0));
    const auto at=[&](int x,int y) { const auto i=4*(y*256+x);return Rgba{rgba[i],rgba[i+1],rgba[i+2],rgba[i+3]}; };
    assert(at(20,20)==(Rgba{0,0,0,0}));
    assert(at(52,20)==(Rgba{0,255,0,255}));
    assert(at(84,20)==(Rgba{255,0,0,255}));
    assert(at(116,20)==(Rgba{0,255,255,255}));
    std::cout << "PASS canonical shape default fill and colors\n";
}

int main(int argc,char** argv) {
    if(argc>1){
        if (std::string_view(argv[1]) == "connector-pending") pendingConnectorKeepsSolidStyleAndFailureStaysDistinct();
        else if (std::string_view(argv[1]) == "ellipse") ellipseUsesLocalOvalGeometryAfterTransform();
        else if (std::string_view(argv[1]) == "production-fractional") productionRendererAcceptsFractionalSnapBounds();
        else if (std::string_view(argv[1]) == "production-connector-fractional") productionRendererAcceptsFractionalConnectorEndpoints();
        else if (std::string_view(argv[1]) == "production-sticky-fractional") productionRendererAcceptsFractionalStickyDimensions();
        else if (std::string_view(argv[1]) == "production-connector-aa") productionConnectorUsesAntialiasedEdges();
        else fc01TriangleAndConnectorStyleProbes();
        return 0;
    }
    canonicalShapeFillDefaultsAndColors();
    exactNineKindGoldenIsIndependentAndDeterministic();
    transformClipAndEraseAreObservable();
    sweptCircleEraseMaskIsRendered();
    fractionalLocalEraseMaskIsRendered();
    standaloneInkEraseRemainsTransparentOnOpaqueSurface();
    orthogonalConnectorUsesDeterministicElbow();
    deterministicRejectionsPreservePriorObservation();
    productionRendererAcceptsFractionalSnapBounds();
    rotatedShapeEdgesUseSubpixelCoverage();
    return 0;
}
