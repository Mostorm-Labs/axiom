#include "../src/cpu_local_exact.hpp"
#include "../../interaction/src/partial_erase_geometry.hpp"
#include "canvas/render/skia_scene_renderer.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace canvas;
using namespace canvas::render;
using namespace canvas::render::internal;
using Family = foundation::InkFamily;
using Body = std::shared_ptr<const PreparedNavigationGeometry>;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

ReferenceTraversalEntry stroke(double x, double y, Family family, unsigned seed, bool shortLine = false) {
    semantic::CompactStrokeContent content;
    auto& s = content.stroke;
    s.config.version = 2;
    s.config.algorithmVersion = 4;
    s.config.signalVersion = 3;
    s.config.size = 8;
    s.config.smoothing = .5;
    s.config.family = family;
    s.seed = seed;
    for (unsigned i = 0; i < 24; ++i) s.knots.push_back({x + i * (shortLine ? .125 : 2.), y, 32768});
    ReferenceTraversalEntry entry;
    entry.record.objectId = ObjectId::fromUint64(seed);
    entry.record.kind = semantic::ObjectKind::kVectorStroke;
    entry.record.kindVersion = 3;
    entry.record.content = std::move(content);
    entry.command = CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(entry.record.content)};
    return entry;
}

void compareCold(const Body& body, const ReferenceTraversalEntry& entry, const RenderCacheOptions& limits) {
    PreparedGeometryCache cold;
    auto budget = std::make_shared<resources::ResourceBudgetManager>();
    auto other = cold.request(entry, limits, budget);
    require(body && other, "missing contour reference");
    for (unsigned i = 0; !other->ready(); ++i) {
        PreparationAllowance allowance;
        require(i < 1000 && !other->failed(), "cold contour did not complete");
        cold.advance(other, allowance);
    }
    require(body->exactValidated() && other->exactValidated() && body->support() == other->support() &&
            body->primitiveCount() == other->primitiveCount() && body->totalDistance() == other->totalDistance(),
            "contour changed from cold geometry");
    const auto components = [](const Body& prepared) {
        std::vector<SkPath> paths;
        ExactComponentWork work;
        prepared->visitExact(SkRect::MakeEmpty(), [&](const SkPath& path) {
            paths.push_back(path);
            return true;
        }, work);
        require(!paths.empty(), "missing exact components");
        return paths;
    };
    require(components(body) == components(other), "exact path changed from cold geometry");
    const auto info = SkImageInfo::Make(256, 128, kRGBA_8888_SkColorType, kPremul_SkAlphaType);
    auto pixels = [&](const Body& prepared) {
        auto surface = SkSurfaces::Raster(info);
        require(bool(surface), "raster allocation");
        auto& canvas = *surface->getCanvas();
        canvas.clear(SK_ColorBLACK);
        if (prepared) prepared->drawContour(canvas);
        else {
            const auto& s = std::get<semantic::CompactStrokeContent>(entry.record.content.get()).stroke;
            drawCompactCoverageToSkCanvas(canvas, s.config, s.knots);
        }
        std::vector<std::uint8_t> rgba(info.computeMinByteSize());
        require(surface->readPixels(info, rgba.data(), info.minRowBytes(), 0, 0), "raster readback");
        return rgba;
    };
    const auto actual = pixels(body);
    std::size_t covered = 0;
    for (std::size_t i = 0; i < actual.size(); i += 4) covered += actual[i] != 0;
    require(covered > 0 && covered < actual.size() / 4, "empty or fully covered raster");
    require(actual == pixels(other) && actual == pixels({}), "contour changed from cold or direct pixels");
}

void interleave(double x, double y) {
    constexpr std::size_t cap = 16U * 1024U * 1024U;
    auto budget = std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{cap, cap});
    std::size_t peak = 0;
    {
        RenderCacheOptions limits;
        limits.maxBytes = limits.sharedMaxBytes = limits.maxEntryBytes = cap;
        LocalExactCache cache;
        PreparedGeometryCache bodies;
        const auto cutX = static_cast<float>(x + 32);
        const std::array<foundation::WorldPoint, 2> trace{{{cutX, 8}, {cutX, 120}}};
        const auto mask = interaction::partialEraseGeometry(trace, {}, 3);
        require(bool(mask), "vertical cut");
        auto input = cache.request(*mask, budget, cap);
        require(bool(input), "cut index");
        auto run = [&](const ReferenceTraversalEntry& e, LocalExactStatus expected, const Body& reuse = {}) {
            const auto before = bodies.statistics();
            LocalExactJob job(e.record, input, cache, bodies, limits, budget);
            for (unsigned i = 0; ; ++i) {
                require(i < 10000, "intersection did not finish");
                PreparationAllowance allowance;
                const auto status = job.advance(allowance);
                if (status == LocalExactStatus::kNeedPiece) (void)job.advanceLocalPiece(allowance);
                peak = std::max(peak, budget->used());
                if (status == LocalExactStatus::kPending || status == LocalExactStatus::kNeedPiece) continue;
                require(status == expected, "wrong hit or miss after collision");
                break;
            }
            const auto after = bodies.statistics();
            const auto& s = std::get<semantic::CompactStrokeContent>(e.record.content.get()).stroke;
            std::cout << "origin=" << x << ',' << y << " family=" << unsigned(s.config.family) << " seed=" << s.seed
                      << " builds=" << after.builds << " lookups=" << after.lookups
                      << " used=" << budget->used() << '\n';
            require(after.builds == before.builds + (reuse ? 0 : 1), "unexpected contour rebuild or false reuse");
            const auto body = reuse ? reuse : bodies.lookup(e, PreparedConsumer::kDirect);
            compareCold(body, e, limits);
            return body;
        };
        // A raw intersection creates the memo table. Retain every immutable
        // source so the weak entries remain valid across different owners.
        const auto round = stroke(x, y, Family::kRound, 41);
        const auto marker = stroke(x, y, Family::kMarker, 42);
        const auto changedRound = stroke(x, y, Family::kRound, 43);
        const auto changedMarker = stroke(x, y, Family::kMarker, 44);
        const auto a = run(round, LocalExactStatus::kHit);
        run(round, LocalExactStatus::kHit, a);
        const auto b = run(marker, LocalExactStatus::kHit);
        const auto lookups = bodies.statistics().lookups;
        run(changedRound, LocalExactStatus::kHit, a);
        run(changedMarker, LocalExactStatus::kHit, b);
        require(bodies.statistics().lookups == lookups, "contour reuse went through a full source lookup");

        // Same origin, family and signal guarantee a real slot collision.
        // Different remaining knots must miss the cut. Reseed the evicted
        // long line so the full prepared-source cache cannot hide a rebuild.
        const auto shortLine = stroke(x, y, Family::kRound, 45, true);
        const auto restored = stroke(x, y, Family::kRound, 46);
        const auto c = run(shortLine, LocalExactStatus::kMiss);
        run(shortLine, LocalExactStatus::kMiss, c);
        const auto rebuilt = run(restored, LocalExactStatus::kHit);
        run(restored, LocalExactStatus::kHit, rebuilt);
        require(peak > 0 && peak <= cap && bodies.statistics().denied == 0, "contour budget");
    }
    require(budget->used() == 0, "contour lease after teardown");
    std::cout << "sampled peak=" << peak << " cap=" << cap << " released=" << budget->used() << '\n';
}
}

int main() try {
    interleave(16, 24);
    interleave(86, 64);
    interleave(131.5, 88.25);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
