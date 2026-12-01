// Standalone Metal experiment. Reuse the repository's offscreen GPU test device.
#define main preparedBodyTestMain
#include "../../../../runtime/render/tests/canonical_prepared_body_test.cpp"
#undef main
#include "canvas/ink/brush_package_catalog.hpp"
#include "canvas/ink/brush_session.hpp"
#include "include/core/SkImage.h"
#include <nlohmann/json.hpp>
#include <iostream>

namespace {
using Clock = std::chrono::steady_clock;
using Json = nlohmann::json;
constexpr unsigned width = 4000, height = 2600, dpr = 4;
constexpr unsigned cropX = 1024, cropY = 768, cropWidth = 1792, cropHeight = 1024;
constexpr unsigned count = 160;

// Include clearing and compositing onto the full output in every candidate frame.
// Both routes synchronize exactly once per present through NativeMetalTarget.
class LocalTarget final : public NativeMetalTarget {
public:
    LocalTarget(std::shared_ptr<NativeMetalCompletion> completion, NativeMetalTarget& output)
        : NativeMetalTarget(std::move(completion)), output_(output) {}
    BackendSubmissionResult present() noexcept override {
        auto* local = acquire().frame.surface;
        auto* dest = output_.acquire().frame.surface->getCanvas();
        dest->clear(SK_ColorTRANSPARENT);
        dest->drawImage(local->makeTemporaryImage(), cropX, cropY);
        release();
        output_.release();
        return output_.present();
    }
private:
    NativeMetalTarget& output_;
};

struct Run {
    Json metrics;
    std::vector<std::vector<std::uint8_t>> captures;
};

// The full-view Direct route concatenates overlapping chunks verbatim. Recreate
// its zero-length join segment in the local coverage input, including the live
// tail. Keep the mirror's stable prefix identity across frames. This adapter
// exists only in the experiment and never touches the BrushSession's knots.
class DirectJoins {
    using Chunk = ink::BrushPreviewDelta::Chunk;
    using Ptr = std::shared_ptr<const Chunk>;
    Ptr original_, mirror_;

    static Ptr copyWithJoin(const Ptr& source, const Ptr& previous) {
        auto chunk = std::make_shared<Chunk>(*source);
        chunk->previous = previous;
        if (previous && !previous->knots.empty() && !chunk->knots.empty()) {
            require(previous->knots.back() == chunk->knots.front(), "expected overlapping boundary");
            auto first = chunk->knots.front();
            chunk->knots.insert(chunk->knots.begin(), first);
        }
        return chunk;
    }

public:
    void apply(ink::BrushPreviewDelta& delta) {
        const auto& tail = delta.compactChunks;
        std::vector<Ptr> additions;
        for (auto chunk = tail->previous; chunk != original_; chunk = chunk->previous) {
            require(bool(chunk), "expected append-only trajectory");
            additions.push_back(chunk);
        }
        for (auto it = additions.rbegin(); it != additions.rend(); ++it)
            mirror_ = copyWithJoin(*it, mirror_);
        original_ = tail->previous;
        delta.compactChunks = copyWithJoin(tail, mirror_);
    }
};

enum class Budget { configured, localRetained, localTiled };

Run measure(std::shared_ptr<NativeMetalCompletion> completion, const char* profile, bool crop,
            bool directJoins, Budget budget = Budget::configured) {
    Run result;
    NativeMetalTarget output(completion);
    LocalTarget local(completion, output);
    require(output.resize(width, height).code == BackendSubmissionCode::kAccepted, "output allocation");
    if (crop) require(local.resize(cropWidth, cropHeight).code == BackendSubmissionCode::kAccepted, "local allocation");
    NativeMetalTarget& target = crop ? static_cast<NativeMetalTarget&>(local) : output;
    const auto w = crop ? cropWidth : width, h = crop ? cropHeight : height;
    auto brush = ink::BrushPackageCatalog{}.loadDefault(profile, 3).package;
    brush.compactConfig->size = 32;
    ink::BrushSession session(1, ink::resolveBrushState(brush, 42));
    require(bool(session.begin()), "stroke begin");
    SkiaRenderer renderer;
    if (budget != Budget::configured) {
        RenderCacheOptions options;
        options.maxBytes = 256U * 1024 * 1024;
        options.sharedMaxBytes = 512U * 1024 * 1024;
        options.maxEntryBytes = budget == Budget::localTiled ? 256U * 256 * 4 : 64U * 1024 * 1024;
        require(renderer.setRenderCacheOptions(options), "set local comparison budget");
    }
    PreviewSurfaceController controller(renderer, target);
    PreviewStyleOverride style;
    style.preferCapturedPaint = true;
    require(controller.begin(1, 1, 1, target.generation()), "preview begin");
    controller.setSurfaceMetrics({float(w)/dpr, float(h)/dpr, w, h, float(dpr), 1});
    DirectJoins joins;
    std::vector<double> durations;
    for (unsigned i = 0; i < count; ++i) {
        ink::BrushSample sample{350. + i * 1.75, 310. + 35. * std::sin(i * .069), .5,
                                false, i+1, i*8'000'000ULL, false};
        ink::BrushPreviewDelta delta;
        require(session.append({&sample, 1}, {}, delta) == ink::BrushSessionError::kNone, "append");
        auto start = Clock::now();
        if (crop && directJoins) joins.apply(delta);
        require(controller.update(delta, 1, crop ? -float(cropX)/dpr : 0, crop ? -float(cropY)/dpr : 0), "update");
        require(controller.renderIfDirty(style), "draw");
        durations.push_back(std::chrono::duration<double, std::milli>(Clock::now()-start).count());
        if (i == 39 || i == 95 || i + 1 == count) {
            auto& bytes = result.captures.emplace_back(std::size_t(width)*height*4);
            require(output.readbackRgba(bytes).code == BackendSubmissionCode::kAccepted, "readback");
        }
    }
    require(output.presentCount() == count, "expected one GPU present per update");
    const auto work = renderer.compactWork();
    if (budget != Budget::configured)
        require((work.retainedBytes != 0) == (budget == Budget::localRetained), "unexpected local cache route");
    const char* route = crop ? (directJoins ? "local-with-joins" : "local") : "full";
    if (budget == Budget::localTiled) route = "local-tiled-with-joins";
    result.metrics = {{"route",route},{"framesMs",durations},{"drawKnots",work.generatedKnots},
                      {"retainedBytes",work.retainedBytes},{"temporaryBytes",work.temporaryBytes}};
    return result;
}

Json compare(const Run& base, const Run& candidate) {
    Json rows = Json::array();
    for (std::size_t frame = 0; frame < base.captures.size(); ++frame) {
        const auto& b = base.captures[frame];
        const auto& c = candidate.captures[frame];
        unsigned maxError = 0, aboveTwo = 0, visible = 0;
        for (std::size_t i = 0; i < b.size(); i += 4) {
            unsigned err = 0;
            for (unsigned k = 0; k < 4; ++k)
                err = std::max(err, unsigned(std::abs(int(b[i+k])-int(c[i+k]))));
            maxError = std::max(maxError, err);
            aboveTwo += err > 2;
            visible += b[i+3] != 0;
        }
        require(visible > 0, "empty baseline");
        rows.push_back({{"maximumChannelDelta",maxError},{"pixelsOverTwo",aboveTwo},{"visibleBaselinePixels",visible}});
    }
    return rows;
}
}

int main(int argc, char** argv) try {
    const std::string_view mode = argc == 3 ? argv[2] : "";
    const bool localRoutes = mode == "--local-routes";
    require(argc == 2 || (argc == 3 && (mode == "--direct-joins" || localRoutes)),
            "provide output JSON and optionally --direct-joins or --local-routes");
    const bool directJoins = argc == 3;
    auto pool = message(message(reinterpret_cast<id>(objc_getClass("NSAutoreleasePool")), "alloc"), "init");
    {
        auto completion = std::make_shared<NativeMetalCompletion>();
        auto device = MTLCreateSystemDefaultDevice();
        require(device != nullptr, "Metal device");
        GrMtlBackendContext context{sk_cfp<GrMTLHandle>(device), sk_cfp<GrMTLHandle>(message(device,"newCommandQueue"))};
        completion->context = GrDirectContexts::MakeMetal(context);
        require(bool(completion->context), "Metal context");
        Json rows = Json::array();
        for (const char* profile : {"crayon-wax-v1","chalk-compact-v1"}) {
            for (bool localFirst : {false, true}) {
                const auto run = [&](bool retained) {
                    if (localRoutes)
                        return measure(completion, profile, true, true,
                                       retained ? Budget::localRetained : Budget::localTiled);
                    return measure(completion, profile, retained, directJoins);
                };
                auto first = run(localFirst);
                auto second = run(!localFirst);
                auto pixels = localFirst ? compare(second, first) : compare(first, second);
                rows.push_back({{"profile",profile},{"first",first.metrics},{"second",second.metrics},{"pixels",pixels}});
                std::ofstream stream(argv[1]);
                stream.exceptions(std::ios::failbit | std::ios::badbit);
                stream << rows.dump(2) << '\n';
            }
        }
    }
    message(pool,"drain");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
