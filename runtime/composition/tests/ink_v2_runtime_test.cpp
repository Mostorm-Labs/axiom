#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/semantic/codec.hpp"
#include <algorithm>
#include <stdexcept>
#include <iostream>
using namespace canvas;
class Inspect final:public interaction::CanvasEditingRuntime {
public: auto objects() const{return semanticObjects_.allObjects();}
};
class CompactPublication final : public interaction::LocalOperationSink {
public:
    unsigned verified = 0;
    unsigned committed = 0;
    bool matches = true;

    bool prepareEncodedPublication(const semantic::Operation& operation,
                                   std::span<const std::uint8_t> bytes) noexcept override {
        const auto reference = semantic::SemanticCodec::encodeProtobufOperation(operation);
        matches = reference.ok() && std::ranges::equal(reference.bytes, bytes);
        ++verified;
        return matches;
    }
    void applied(const semantic::Operation& operation, const semantic::CanonicalCommitRecord& record) noexcept override {
        matches = matches && operation.id == record.operation_id;
        ++committed;
    }
    interaction::AxisOperationStatus status(const semantic::OperationId&,
                                            const semantic::CanonicalCommitStamp&) const noexcept override {
        return {};
    }
};
void previewTint(const char* profile, std::uint32_t revision = 1){
    CompactPublication publication;
    Inspect runtime;
    runtime.setLocalOperationSink(&publication);
    if(!runtime.bindSurface(256,256)||!runtime.registerInputSource(71,"ink-v2-preview")||
       !runtime.selectBrushProfile(profile,revision)||!runtime.setInkOptions(24,.1F,.3F,.8F,.75F,.65F))
        throw std::runtime_error("preview prepare");
    runtime.setPlatformPresentationDeferred(true);
    input::PlatformPointerBatch batch;
    for(std::uint64_t i=0;i<3;++i){
        input::PlatformPointerSample s;s.source=71;s.pointer=1;s.sequence=i+1;
        s.timestampNs=(i+1)*10'000'000;s.x=40+float(i)*40;s.y=100;
        s.phase=i==0?input::PointerPhase::kDown:input::PointerPhase::kMove;
        batch.samples.push_back(s);
    }
    if(!runtime.acceptPlatformBatch(batch,batch.samples.back().timestampNs))
        throw std::runtime_error("preview input");
    interaction::PreviewPresentationCapture capture;
    if(!runtime.capturePreviewPresentation(capture)||!runtime.renderPreviewPresentation(capture)||
       runtime.semanticObjectCount()!=0)throw std::runtime_error("live preview missing or canonical mutated");
    const auto readPaint = [&] {
        std::vector<std::uint8_t> pixels(256 * 256 * 4);
        if (runtime.previewSurfaceProvider()->readbackRgba(pixels).code != render::BackendSubmissionCode::kAccepted)
            throw std::runtime_error("preview readback");
        std::array<std::uint64_t,4> totals{};
        for (std::size_t i = 0; i < pixels.size(); ++i) totals[i % 4] += pixels[i];
        return totals;
    };
    const auto [red, green, blue, alpha] = readPaint();
    if (!alpha || blue <= green || green <= red)
        throw std::runtime_error(std::string(profile) + " default preview must follow captured brush paint");
    if (!runtime.acknowledgePreviewPresentation(capture, runtime.previewPresentCount()))
        throw std::runtime_error("default ink preview acknowledgement");

    const auto presentNewPaint = [&] {
        interaction::PreviewPresentationCapture next;
        if (!runtime.capturePreviewPresentation(next) || next.contentRevision != capture.contentRevision ||
            next.displayRevision == capture.displayRevision || runtime.renderPreviewPresentation(capture) ||
            runtime.acknowledgePreviewPresentation(capture, runtime.previewPresentCount()) ||
            !runtime.renderPreviewPresentation(next) || runtime.semanticObjectCount() != 0)
            throw std::runtime_error("paint switch must redraw the same live input and invalidate stale work");
        capture = std::move(next);
        return readPaint();
    };
    if (!runtime.setInkPreviewColor(runtime::RgbaColor{.125F, .875F, .25F, .8F}))
        throw std::runtime_error("fixed ink preview paint rejected");
    const auto [fixedR, fixedG, fixedB, fixedA] = presentNewPaint();
    if (fixedG <= fixedB || fixedB <= fixedR || fixedA <= alpha)
        throw std::runtime_error(std::string(profile) + " live preview must use fixed color and opacity");
    if (!runtime.setInkPreviewColor(runtime::RgbaColor{.125F, .875F, .25F, .3F}))
        throw std::runtime_error("fixed ink preview opacity rejected");
    const auto [fadedR, fadedG, fadedB, fadedA] = presentNewPaint();
    if (fadedG <= fadedB || fadedB <= fadedR || !fadedA || fadedA >= alpha)
        throw std::runtime_error(std::string(profile) + " fixed opacity must change coverage alpha");
    if (!runtime.setInkPreviewColor(std::nullopt))
        throw std::runtime_error("captured ink preview paint rejected");
    if (presentNewPaint() != std::array{red, green, blue, alpha})
        throw std::runtime_error(std::string(profile) + " clearing preview tint must restore captured paint");
    auto up=batch.samples.back();up.phase=input::PointerPhase::kUp;++up.sequence;up.timestampNs+=10'000'000;
    if(!runtime.acceptPlatformBatch({{up}},up.timestampNs)||runtime.objects().size()!=1)
        throw std::runtime_error("preview commit");
    if (publication.verified != 1 || publication.committed != 1 || !publication.matches)
        throw std::runtime_error("compact publication must reuse the exact verified operation envelope");
    const auto objects=runtime.objects();
    const auto& config=std::get<semantic::CompactStrokeContent>(objects.front().content).stroke.config;
    if(config.color!=std::array<double,4>{double(.1F),double(.3F),double(.8F),.75}||config.opacity!=double(.65F))
        throw std::runtime_error("preview tint leaked into canonical brush config");
    if (!runtime.undo() || !runtime.objects().empty() || !runtime.redo() || runtime.objects() != objects)
        throw std::runtime_error("preview tint changed stroke undo or redo");
    std::cout << profile << " ink preview paint preserves canonical paint and history\n";
}
void run(const char* profile){
    Inspect runtime;
    if(!runtime.bindSurface(256,256)||!runtime.registerInputSource(71,"ink-v2")||!runtime.selectBrushProfile(profile,1))throw std::runtime_error("compact runtime prepare");
    runtime.setPlatformPresentationDeferred(true);
    input::PlatformPointerBatch batch;
    for(std::uint64_t i=0;i<3;++i){input::PlatformPointerSample s;s.source=71;s.pointer=1;s.sequence=i+1;s.timestampNs=(i+1)*10'000'000;s.x=40+float(i)*40;s.y=100;s.phase=i==0?input::PointerPhase::kDown:i==2?input::PointerPhase::kUp:input::PointerPhase::kMove;batch.samples.push_back(s);}
    if(!runtime.acceptPlatformBatch(batch,batch.samples.back().timestampNs))throw std::runtime_error("compact runtime input rejected");
    const auto objects=runtime.objects();
    if(objects.size()!=1||!std::holds_alternative<semantic::CompactStrokeContent>(objects[0].content))throw std::runtime_error("compact input did not commit unique carrier");
    if(!runtime.presentCanonicalFrame(runtime.nextCanonicalFrameId(),0))throw std::runtime_error("compact canonical present rejected");
    if(!runtime.undo()||!runtime.objects().empty()||!runtime.redo()||runtime.objects()!=objects)throw std::runtime_error("compact history identity changed");
    const auto firstReplay=runtime.brushReplayDigest();
    for(auto& s:batch.samples){s.pointer=2;s.sequence+=3;s.timestampNs+=40'000'000;s.y+=.0001F;}
    if(!runtime.acceptPlatformBatch(batch,batch.samples.back().timestampNs)||runtime.brushReplayDigest()==firstReplay)
        throw std::runtime_error("compact replay evidence ignores canonical centreline/pressure");
    if(!runtime.undo()||runtime.objects()!=objects)throw std::runtime_error("second compact stroke undo");
    foundation::InkBrushConfig laser;laser.family=foundation::InkFamily::kLaser;
    if(!runtime.configureInkBrush(laser))throw std::runtime_error("laser config rejected");
    for(auto& s:batch.samples){s.pointer=3;s.sequence+=3;s.timestampNs+=50'000'000;}
    if(!runtime.acceptPlatformBatch(batch,batch.samples.back().timestampNs)||!runtime.laserActive()||runtime.objects()!=objects)throw std::runtime_error("laser polluted canonical");
    runtime.advanceLaserPresentation(std::numeric_limits<std::uint64_t>::max());
    if(runtime.laserActive()||runtime.objects()!=objects)throw std::runtime_error("laser fade polluted canonical");
    for(auto& s:batch.samples){s.pointer=4;s.sequence+=3;s.timestampNs+=50'000'000;}
    if(!runtime.acceptPlatformBatch(batch,batch.samples.back().timestampNs)||!runtime.laserActive())throw std::runtime_error("laser restart");
    runtime.cancelAllPointers();
    if(runtime.laserActive())throw std::runtime_error("focus/source cancellation retains laser state");
    std::cout<<"compact runtime AddStroke/canonical/undo/redo closed\n";
}

int main(){
    for(const char* profile:{"round-regular","round-handdrawn","marker-compact-v1","chalk-compact-v1","crayon-wax-v1","watercolor-lite-v1"}){
        previewTint(profile);
        run(profile);
    }
    previewTint("fountain-pen-v1", 9);
}
