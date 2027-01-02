#include "canvas/ink/brush_package_catalog.hpp"
#include "canvas/render/skia_renderer.hpp"
#include "canvas/scene/scene_types.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include <iostream>
#include <stdexcept>
#include <utility>

namespace {
using namespace canvas;
using namespace canvas::render;
using Code = BackendSubmissionCode;

void require(bool value, const char* reason) {
    if (!value) throw std::runtime_error(reason);
}

// Keep the real raster surface, generation and successful presentation count.
// Only the host's partial-update capability and a single failure are controlled.
class DamageSurface final : public SkiaSurfaceProvider {
    RasterSkiaSurfaceProvider raster_;
public:
    bool partial = true;
    bool failNext = false;
    RenderTargetInfo describe() const noexcept override {
        auto info = raster_.describe();
        info.capabilities.supportsPartialUpdate = partial;
        return info;
    }
    SkiaSurfaceAcquireResult acquire() noexcept override { return raster_.acquire(); }
    void release() noexcept override { raster_.release(); }
    BackendSubmissionResult present() noexcept override {
        if (std::exchange(failNext, false)) return BackendSubmissionResult::retry("injected present failure");
        return raster_.present();
    }
    BackendSubmissionResult resize(std::uint32_t w, std::uint32_t h) noexcept override { return raster_.resize(w, h); }
    BackendSubmissionResult advanceGeneration() noexcept override { return raster_.advanceGeneration(); }
    BackendSubmissionResult readbackRgba(std::span<std::uint8_t> data) noexcept override { return raster_.readbackRgba(data); }
    std::uint64_t generation() const noexcept override { return raster_.generation(); }
    std::uint64_t readbackCount() const noexcept override { return raster_.readbackCount(); }
    std::uint64_t cpuCopyCount() const noexcept override { return raster_.cpuCopyCount(); }
    std::uint64_t presentCount() const noexcept override { return raster_.presentCount(); }
};

ReferenceTraversalEntry line(unsigned id, double y) {
    semantic::ObjectRecord object;
    object.id = ObjectId::fromUint64(id);
    object.kind = semantic::ObjectKind::kVectorStroke;
    object.kind_version = 3;
    auto config = *ink::BrushPackageCatalog{}.loadDefault("round-handdrawn", 3).package.compactConfig;
    config.size = 12;
    config.thinning = 0;
    config.opacity = .65;
    semantic::CompactStrokeContent content{{config, id, {{12, y, 32768}, {222, y, 32768}}}};
    object.content = content;
    semantic::SweptCircleMask permanent;
    permanent.segments.push_back({{{100,15},5},{{100,100},5},{100,40},{100,80}});
    object.erase_masks.push_back({ObjectId::fromUint64(100 + id), permanent});
    auto projected = projectRuntimeScene({&object, 1}, semantic::SemanticGeneration{1});
    ReferenceTraversalEntry entry{projected.records.front(), true, CompactStrokeReferenceCommand{content}};
    entry.presentationEraseActive = true;
    return entry;
}

void exercise() {
    DamageSurface target;
    require(target.resize(256, 128).code == Code::kAccepted, "raster target");
    SkiaRenderer renderer;
    RenderCacheOptions limits;
    // Same small-entry profile as checkEraseBudget. Misses must stay inside the clip.
    limits.maxBytes = 160 * 1024;
    limits.maxEntryBytes = 4096;
    limits.maxEntries = 16;
    require(renderer.setRenderCacheOptions(limits), "configure cache");
    std::vector entries{line(1, 48), line(2, 52)};
    WorldToViewAffine camera;
    unsigned frameId = 0;
    auto submit = [&](Code expected = Code::kAccepted) {
        FrameState frame{ViewId{1},CameraState{{0,0},1,0,CameraGeneration{1}},{0,0,256,128},
            {256,128,256,128,1,1},semantic::SemanticGeneration{1},SceneRevision{1},
            SurfaceGeneration{target.generation()},MetricsGeneration{1},FrameId{++frameId}};
        ReferenceDrawList list{frame};
        list.viewportClip = {0,0,256,128};
        list.worldToView = camera;
        list.entries = entries;
        EditingOverlay overlay(frame);
        const auto presents = target.presentCount();
        const auto result = renderer.renderTransientOverlay(target, FramePlan{frame, std::move(list)}, &overlay);
        require(result.code == expected, "unexpected erase submission result");
        require(target.presentCount() == presents + (expected == Code::kAccepted), "incorrect host presentation count");
        const auto work = renderer.renderCacheWork();
        require(work.retainedBytes <= limits.maxBytes, "cache exceeded raster budget");
        return work;
    };
    auto append = [&](unsigned step) {
        const double x = 75 + 3 * step;
        for (auto& entry : entries) {
            if (step == 0) {
                semantic::SweptCircleMask dot;
                dot.segments.push_back({{{x,50},8},{{x,50},8},{x,50},{x,50}});
                entry.presentationEraseMasks = {{ObjectId{}, dot}};
            } else {
                auto& sweep = std::get<semantic::SweptCircleMask>(entry.presentationEraseMasks[0].geometry);
                if (step == 1) sweep.segments.clear();
                sweep.segments.push_back({{{x-3,50},8},{{x,50},8},{x-2,50},{x-1,50}});
            }
        }
    };
    auto replacement = [&] {
        const auto before = renderer.renderCacheWork();
        const auto after = submit();
        require(after.eraseFullFrames == before.eraseFullFrames + 1 &&
                after.eraseDamageFrames == before.eraseDamageFrames, "invalid surface or history reused");
    };
    auto move = [&](unsigned step) {
        append(step);
        const auto before = renderer.renderCacheWork();
        const auto after = submit();
        const auto area = after.eraseDamagePixels - before.eraseDamagePixels;
        require(after.eraseFullFrames == before.eraseFullFrames &&
                after.eraseDamageFrames == before.eraseDamageFrames + 1, "move redrew the full frame");
        require(area > 0 && area <= 1024, "move escaped the local damage bound");
        require(after.eraseScratchClears > before.eraseScratchClears &&
                after.eraseScratchClearPixels - before.eraseScratchClearPixels <= entries.size() * area,
                "per-source clear escaped the damage clip");
        std::cout << "move=" << step << " area=" << area << '\n';
    };

    append(0);
    replacement();
    for (unsigned step = 1; step <= 12; ++step) move(step);
    const auto beforeIdle = renderer.renderCacheWork();
    const auto idle = submit();
    require(idle.eraseDamageFrames == beforeIdle.eraseDamageFrames + 1 &&
            idle.eraseDamagePixels == beforeIdle.eraseDamagePixels && idle.eraseFullFrames == beforeIdle.eraseFullFrames &&
            idle.directGroups == beforeIdle.directGroups && idle.rasterizedGroups == beforeIdle.rasterizedGroups &&
            idle.eraseScratchClears == beforeIdle.eraseScratchClears, "unchanged feedback redrew sources");

    for (auto& entry : entries) {
        entry.presentationEraseMasks.clear();
        entry.presentationEraseActive = false;
    }
    submit();
    for (auto& entry : entries) entry.presentationEraseActive = true;
    append(0);
    replacement();
    move(1);

    const auto frame = target.acquire();
    require(frame.code == SkiaSurfaceAcquireCode::kAcquired, "external acquire");
    frame.frame.surface->getCanvas()->clear(SK_ColorRED);
    target.release();
    require(target.present().code == Code::kAccepted, "external present");
    append(2);
    replacement();
    target.partial = false;
    append(3);
    replacement();
    target.partial = true;
    append(4);
    replacement();

    for (auto& entry : entries)
        std::get<semantic::SweptCircleMask>(entry.presentationEraseMasks[0].geometry).segments.pop_back();
    replacement();
    std::swap(entries[0], entries[1]);
    replacement();
    auto changed = std::get<CompactStrokeReferenceCommand>(entries[0].command).content.get();
    changed.stroke.config.color = {.6, .1, .2, 1};
    entries[0].command = CompactStrokeReferenceCommand{changed};
    entries[0].record.content = changed;
    replacement();
    renderer.setImageResolver(nullptr);
    replacement();
    move(4);

    append(5);
    target.failNext = true;
    submit(Code::kRetry);
    require(!target.failNext, "retry never reached present");
    replacement(); // Retry the same demand. A rejected frame cannot seed a partial update.
    move(6);
    camera.tx = 9;
    replacement();
    require(target.advanceGeneration().code == Code::kAccepted, "advance generation");
    replacement();
    move(7);

    semantic::FilledPathMask filled;
    filled.path.commands = {semantic::MoveTo{{65,30}}, semantic::LineTo{{120,30}},
                            semantic::LineTo{{120,70}}, semantic::LineTo{{65,70}}, semantic::ClosePath{}};
    for (auto& entry : entries) entry.presentationEraseMasks[0].geometry = filled;
    replacement();
    const auto beforeFilled = renderer.renderCacheWork();
    filled.path.commands = {semantic::MoveTo{{114,35}}, semantic::CubicTo{{160,15},{168,85},{110,70}},
                            semantic::ClosePath{}};
    for (auto& entry : entries) entry.presentationEraseMasks[0].geometry = filled;
    const auto afterFilled = submit();
    const auto area = afterFilled.eraseDamagePixels - beforeFilled.eraseDamagePixels;
    require(afterFilled.eraseDamageFrames == beforeFilled.eraseDamageFrames + 1 &&
            afterFilled.eraseFullFrames == beforeFilled.eraseFullFrames && area > 0 && area < 256 * 128,
            "filled erase failed to limit damage to both path bounds");
    std::cout << "filled_area=" << area << " full_frames=" << afterFilled.eraseFullFrames
              << " incremental_frames=" << afterFilled.eraseDamageFrames << '\n';
    require(target.readbackCount() == 0, "damage work contract read pixels");
}
}

int main() try {
    exercise();
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
