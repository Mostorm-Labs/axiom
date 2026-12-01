// Use the same offscreen target and synchronous present as the brush experiment.
#define main preparedBodyFixtureMain
#include "runtime/render/tests/canonical_prepared_body_test.cpp"
#undef main
#include <array>
#include <iomanip>
#include <iostream>

namespace {
using Mode = canvas::foundation::BackgroundMode;
constexpr int width = 1920;
constexpr int height = 1080;
constexpr int dpr = 2;
constexpr float scale = 0.5F;
constexpr unsigned warmFrames = 8;
constexpr unsigned measuredFrames = 24;
constexpr std::array modes{std::pair{Mode::kPlain, "plain"}, std::pair{Mode::kDots, "dots"},
                           std::pair{Mode::kGrid, "grid"}, std::pair{Mode::kNotebook, "notebook"},
                           std::pair{Mode::kParchment, "parchment"}};

FramePlan backgroundPlan(Mode mode, unsigned index) {
    // Same pan and fractional device phase in both passes and for every background.
    const float x = index * 0.75F;
    const float y = index * 0.375F;
    const foundation::WorldRect world{-x/scale, -y/scale, (width-x)/scale, (height-y)/scale};
    const FrameState frame{ViewId{1}, CameraState{{(width/2-x)/scale,(height/2-y)/scale},scale,0,CameraGeneration{index+1}},
                           world, SurfaceMetrics{width,height,width*dpr,height*dpr,dpr,1},
                           semantic::SemanticGeneration{1},SceneRevision{1},SurfaceGeneration{1},
                           MetricsGeneration{1},FrameId{index+1}};
    ReferenceDrawList list{frame, world, 0U, 0U, WorldToViewAffine{scale,0,0,scale,x,y},
                           {0,0,width,height}, {}, ReferenceTraversalDiagnostics{},
                           ReferenceDrawList::kCanonicalEncodingVersion,CanonicalByteOrder::kLittleEndian,{},{}};
    foundation::DocumentBackground background{};
    background.mode = mode;
    background.color = {.953F,.874F,.709F,1};
    background.patternColor = {.53F,.33F,.17F,.52F};
    return FramePlan{frame, std::move(list), background, false, true};
}
}

int main() {
    using Clock = std::chrono::steady_clock;
    auto pool = message(message(reinterpret_cast<id>(objc_getClass("NSAutoreleasePool")), "alloc"), "init");
    {
        auto device = MTLCreateSystemDefaultDevice();
        require(device != nullptr, "Metal device unavailable");
        auto completion = std::make_shared<NativeMetalCompletion>();
        GrMtlBackendContext context{sk_cfp<GrMTLHandle>(device), sk_cfp<GrMTLHandle>(message(device,"newCommandQueue"))};
        completion->context = GrDirectContexts::MakeMetal(context);
        require(bool(completion->context), "Metal context unavailable");
        NativeMetalTarget target(completion);
        require(target.resize(width*dpr,height*dpr).code==BackendSubmissionCode::kAccepted, "allocation");
        std::cout << "order,mode,frame,ms\n" << std::fixed << std::setprecision(6);
        for (unsigned order=0; order<2; ++order) {
            for (unsigned n=0; n<modes.size(); ++n) {
                const auto [mode, name] = modes[order ? modes.size()-1-n : n];
                std::array<double, measuredFrames> samples{};
                const auto prior = target.presentCount();
                for (unsigned i=0; i<warmFrames+measuredFrames; ++i) {
                    auto plan = backgroundPlan(mode,i);
                    auto* canvas = target.acquire().frame.surface->getCanvas();
                    const auto before = Clock::now();
                    internal::drawReferenceBackgroundToSkCanvas(*canvas,plan);
                    target.release();
                    require(target.present().code==BackendSubmissionCode::kAccepted,"present");
                    const auto wall = std::chrono::duration<double,std::milli>(Clock::now()-before).count();
                    if (i>=warmFrames) samples[i-warmFrames]=wall;
                }
                require(target.presentCount()-prior == warmFrames+measuredFrames,"synchronization count");
                for (unsigned i=0; i<samples.size(); ++i) {
                    std::cout << (order ? "reverse" : "forward") << ',' << name << ',' << i+1 << ',' << samples[i] << '\n';
                }
            }
        }
    }
    message(pool,"drain");
}
