#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/semantic/codec.hpp"
#include <algorithm>
#include <stdexcept>
#include <iostream>
#include <fstream>
#include <cstdlib>
using namespace canvas;
class Inspect final:public interaction::CanvasEditingRuntime {
public: auto objects() const{return semanticObjects_.allObjects();}
  void setReadOnly(foundation::ObjectId id) { readOnlyObjects_.insert(id); }
};
class CompactPublication final : public interaction::LocalOperationSink {
public:
    unsigned verified = 0;
    unsigned committed = 0;
    bool matches = true;
    bool allow = true;

    bool prepareEncodedPublication(const semantic::Operation& operation,
                                   std::span<const std::uint8_t> bytes) noexcept override {
        const auto reference = semantic::SemanticCodec::encodeProtobufOperation(operation);
        matches = reference.ok() && std::ranges::equal(reference.bytes, bytes);
        ++verified;
        return matches && allow;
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
void programmaticStroke() {
    Inspect runtime;
    CompactPublication publication;
    runtime.setLocalOperationSink(&publication);
    if (!runtime.bindSurface(256, 256) || !runtime.selectTool(Inspect::ToolMode::kPartialEraser) ||
        !runtime.setInkOptions(9, .7F, .1F, .2F, 1, .8F))
        throw std::runtime_error("programmatic setup");
    const auto tool = runtime.toolMode();
    const auto oldSize = runtime.inkSize();
    const auto oldColor = runtime.inkColor();
    const auto profile = runtime.selectedBrushProfile();
    foundation::InkBrushConfig brush;
    brush.size = 4;
    brush.color = {.1, .2, .8, 1};
    brush.pressureSource = foundation::InkPressureSource::kDevice;
    const std::vector<ink::BrushSample> samples{
        {30, 30, .4, true, 1, 1'000'000, true, false},
        {70, 70, .6, true, 2, 17'000'000, true, false},
        {100, 40, .5, true, 3, 33'000'000, true, true}};
    const auto id = runtime.submitProgrammaticStroke(brush, samples);
    const auto objects = runtime.objects();
    if (!id || objects.size() != 1 || objects[0].id != *id ||
        !std::holds_alternative<semantic::CompactStrokeContent>(objects[0].content) ||
        std::get<semantic::CompactStrokeContent>(objects[0].content).stroke.config != brush ||
        publication.committed != 1 || publication.verified != 1 || !publication.matches ||
        runtime.previewActive() || runtime.toolMode() != tool ||
        runtime.inkSize() != oldSize || runtime.inkColor() != oldColor ||
        runtime.selectedBrushProfile() != profile)
        throw std::runtime_error("programmatic stroke must commit explicit brush without affecting input state");
    const auto& knots = std::get<semantic::CompactStrokeContent>(objects[0].content).stroke.knots;
    if (knots.empty() || knots.front().pressure != std::lround(.4 * 65535))
        throw std::runtime_error("device pressure was not captured in native stroke");
    std::vector<std::uint8_t> pixels(256 * 256 * 4);
    if (!runtime.presentCanonicalFrame(runtime.nextCanonicalFrameId(), 0) ||
        runtime.activeSurfaceProvider()->readbackRgba(pixels).code != render::BackendSubmissionCode::kAccepted ||
        pixels[4 * (256 * 50 + 50) + 2] <= pixels[4 * (256 * 50 + 50)])
        throw std::runtime_error("programmatic stroke was not presented in its authored blue");
    auto invalid = samples;
    invalid[1].x = std::numeric_limits<double>::quiet_NaN();
    if (runtime.submitProgrammaticStroke(brush, invalid) || runtime.submitProgrammaticStroke(brush, {}) ||
        runtime.objects() != objects || publication.committed != 1)
        throw std::runtime_error("invalid stroke changed document");
    invalid = samples;
    invalid[1].timestampNs = 0;
    auto invalidBrush = brush;
    invalidBrush.size = 0;
    if (runtime.submitProgrammaticStroke(brush, invalid) ||
        runtime.submitProgrammaticStroke(invalidBrush, samples) || runtime.objects() != objects ||
        publication.committed != 1)
        throw std::runtime_error("invalid timing or brush changed document");
    publication.allow = false;
    if (runtime.submitProgrammaticStroke(brush, samples) || runtime.objects() != objects ||
        publication.committed != 1)
        throw std::runtime_error("refused publication changed document");
    publication.allow = true;
    if (!runtime.setSelectionMode(true) || !runtime.selectAtViewPoint(50, 50) ||
        runtime.selectedObjectCount() != 1 || !runtime.selectedObjectRecord() ||
        runtime.selectedObjectRecord()->id != *id)
        throw std::runtime_error("programmatic selection setup");
    auto second = samples;
    for (auto& point : second) point.y += 100;
    const auto secondId = runtime.submitProgrammaticStroke(brush, second);
    if (!secondId || *secondId == *id || runtime.selectedObjectCount() != 1 ||
        !runtime.selectedObjectRecord() || runtime.selectedObjectRecord()->id != *id ||
        !runtime.selectionMode() || runtime.previewActive())
        throw std::runtime_error("programmatic stroke disturbed selection");
    if (!runtime.undo() || runtime.objects() != objects || runtime.selectedObjectCount() != 1)
        throw std::runtime_error("second stroke undo disturbed first object or selection");
    if (!runtime.undo() || !runtime.objects().empty() || !runtime.redo() || runtime.objects() != objects)
        throw std::runtime_error("programmatic stroke history failed");
}
void programmaticErase() {
    Inspect runtime;
    if (!runtime.bindSurface(256, 256)) throw std::runtime_error("erase setup");
    foundation::InkBrushConfig brush;
    brush.size = 12;
    const std::vector<ink::BrushSample> samples{
        {30, 100, 0, false, 1, 1'000'000, false, false},
        {150, 100, 0, false, 2, 17'000'000, false, true}};
    const auto id = runtime.submitProgrammaticStroke(brush, samples);
    if (!id) throw std::runtime_error("erase stroke setup");
    if (!runtime.setSelectionMode(true) || !runtime.selectAtViewPoint(60, 100) ||
        !runtime.selectedObjectRecord() || runtime.selectedObjectRecord()->id != *id)
        throw std::runtime_error("erase selection setup");
    const auto before = runtime.objects();
    const std::vector<foundation::WorldPoint> path{{90, 70}, {90, 130}};
    const auto erased = runtime.applyProgrammaticErasePath(path, 12);
    const auto after = runtime.objects();
    if (!erased || erased->size() != 1 || erased->front() != *id || after == before ||
        runtime.previewActive() || runtime.toolMode() != Inspect::ToolMode::kBrush ||
        !runtime.selectionMode() || !runtime.selectedObjectRecord() || runtime.selectedObjectRecord()->id != *id)
        throw std::runtime_error("programmatic erase did not edit native stroke");
    if (!runtime.undo() || runtime.objects() != before || !runtime.redo() || runtime.objects() != after)
        throw std::runtime_error("programmatic erase history failed");
    const auto generation = runtime.semanticGeneration();
    const std::vector<foundation::WorldPoint> miss{{5, 5}, {10, 5}};
    const auto noop = runtime.applyProgrammaticErasePath(miss, 2);
    if (!noop || !noop->empty() || runtime.semanticGeneration() != generation ||
        runtime.applyProgrammaticErasePath(path, -1) || runtime.objects() != after)
        throw std::runtime_error("erase miss or invalid input changed document");
    auto other = samples;
    for (auto& point : other) point.y += 20;
    const auto locked=runtime.submitProgrammaticStroke(brush,other);
    if (!locked) throw std::runtime_error("locked erase setup");
    runtime.setReadOnly(*locked);
    const auto prior=runtime.objects();
    const auto priorGeneration=runtime.semanticGeneration();
    const std::vector<foundation::WorldPoint> mixed{{110,70},{110,140}};
    bool lockedHit=false;
    if (runtime.applyProgrammaticErasePath(mixed,12,&lockedHit) || !lockedHit || runtime.objects()!=prior ||
        runtime.semanticGeneration()!=priorGeneration)
        throw std::runtime_error("locked erase must reject without partial mutation");
}
void programmaticRabbit() {
    Inspect runtime;
    if (!runtime.bindSurface(256, 256)) throw std::runtime_error("rabbit surface");
    foundation::InkBrushConfig brush;
    brush.size = 4;
    brush.color = {.08, .24, .74, 1};
    const std::vector<std::vector<std::pair<double, double>>> strokes{
        {{65, 120}, {67, 98}, {80, 83}, {103, 76}, {127, 78}, {148, 90}, {155, 110},
         {153, 133}, {140, 150}, {120, 158}, {96, 157}, {77, 147}, {65, 120}},
        {{84, 84}, {75, 55}, {77, 26}, {88, 20}, {98, 35}, {102, 76}},
        {{119, 77}, {126, 35}, {138, 20}, {148, 29}, {147, 57}, {138, 86}},
        {{91, 110}, {93, 115}}, {{130, 110}, {128, 115}},
        {{107, 125}, {113, 129}, {119, 125}},
        {{113, 129}, {113, 138}, {105, 142}}, {{113, 138}, {121, 142}},
        {{78, 127}, {48, 121}}, {{78, 135}, {48, 139}},
        {{147, 127}, {178, 121}}, {{147, 135}, {178, 139}}};
    for (const auto& points : strokes) {
        std::vector<ink::BrushSample> samples;
        for (std::size_t i = 0; i < points.size(); ++i)
            samples.push_back({points[i].first, points[i].second, 0, false, i + 1,
                               (i + 1) * 16'000'000, false, i + 1 == points.size()});
        if (!runtime.submitProgrammaticStroke(brush, samples)) throw std::runtime_error("rabbit stroke");
    }
    if (runtime.objects().size() != strokes.size()) throw std::runtime_error("rabbit stroke count");
    const auto before = runtime.objects();
    const std::vector<foundation::WorldPoint> path{{48, 118}, {48, 125}};
    const auto erased = runtime.applyProgrammaticErasePath(path, 6);
    if (!erased || erased->empty() || runtime.objects() == before || !runtime.undo() ||
        runtime.objects() != before || !runtime.redo()) throw std::runtime_error("rabbit erase history");
    std::vector<std::uint8_t> rgba(256 * 256 * 4);
    if (!runtime.presentCanonicalFrame(runtime.nextCanonicalFrameId(), 0) ||
        runtime.activeSurfaceProvider()->readbackRgba(rgba).code != render::BackendSubmissionCode::kAccepted)
        throw std::runtime_error("rabbit presentation");
    if (const char* path = std::getenv("AXIOM_193_RABBIT_PPM")) {
        std::ofstream out(path, std::ios::binary);
        out << "P6\n256 256\n255\n";
        for (std::size_t i = 0; i < rgba.size(); i += 4)
            out.write(reinterpret_cast<const char*>(rgba.data() + i), 3);
        if (!out) throw std::runtime_error("rabbit screenshot write");
    }
}
void boardColors() {
    using foundation::BoardColorMode;
    CompactPublication publication;
    Inspect runtime;
    runtime.setLocalOperationSink(&publication);
    if (!runtime.bindSurface(256,256) || !runtime.registerInputSource(71,"board-color") ||
        !runtime.selectBrushProfile("round-handdrawn",6)) throw std::runtime_error("board color setup");
    const auto sample = [&](float y, unsigned pointer, unsigned phase) {
        input::PlatformPointerSample s;
        s.source=71; s.pointer=pointer; s.sequence=pointer*3+phase;
        s.timestampNs=s.sequence*10'000'000; s.x=40+70*phase; s.y=y;
        s.phase=static_cast<input::PointerPhase>(phase);
        if (!runtime.acceptPlatformBatch({{s}},s.timestampNs)) throw std::runtime_error("board ink input");
    };
    const auto stroke = [&](unsigned pointer, float y, float r, float g, float b) {
        if (!runtime.setInkOptions(20,r,g,b,1,1)) throw std::runtime_error("board ink options");
        for (unsigned phase : {0U,1U,2U}) sample(y,pointer,phase);
    };
    stroke(1,40,0,0,0);
    stroke(2,80,1,1,1);
    stroke(3,120,1,0,0);
    stroke(4,160,71.F/255,71.F/255,71.F/255);
    stroke(5,200,10.F/255,62.F/255,219.F/255);
    const auto pixels=[&] {
        std::vector<std::uint8_t> rgba(256*256*4);
        if (!runtime.presentCanonicalFrame(runtime.nextCanonicalFrameId(),0) ||
            runtime.activeSurfaceProvider()->readbackRgba(rgba).code!=render::BackendSubmissionCode::kAccepted)
            throw std::runtime_error("board color readback");
        return rgba;
    };
    const auto at=[](const auto& image, unsigned y) {
        const auto offset=4*(256*y+105);
        return std::array{int(image[offset]),int(image[offset+1]),int(image[offset+2])};
    };
    const auto light=pixels();
    const auto before=runtime.objects();
    const auto commits=publication.committed;
    if (!runtime.setBoardColorMode(BoardColorMode::kDark)) throw std::runtime_error("dark presentation");
    const auto dark=pixels();
    if (at(dark,10)!=std::array{0,0,0} || at(dark,40)!=std::array{255,255,255} ||
        at(dark,80)!=std::array{0,0,0} || at(dark,120)!=std::array{255,0,0} ||
        at(light,160)!=std::array{71,71,71} || at(dark,160)!=std::array{184,184,184} ||
        at(light,200)!=std::array{10,62,219} || at(dark,200)!=std::array{36,88,245})
        throw std::runtime_error("dark presentation must invert lightness for gray and chromatic ink");
    if (!runtime.setBoardColorMode(BoardColorMode::kLight) || pixels()!=light ||
        runtime.objects()!=before || publication.committed!=commits ||
        !runtime.undo() || runtime.objects().size()!=4 || !runtime.redo() || runtime.objects()!=before)
        throw std::runtime_error("board color round trip changed paint or History");

    foundation::DocumentBackground paper;
    paper.color = {.25F, .5F, .75F, 1};
    if (!runtime.setDocumentBackground(paper)) throw std::runtime_error("colored paper setup");
    const auto colored = pixels();
    if (!runtime.setBoardColorMode(BoardColorMode::kDark)) throw std::runtime_error("dark mode on colored paper");
    const auto swapped = pixels();
    if (at(swapped,10) != at(colored,10) || at(swapped,40) != at(colored,80) ||
        at(swapped,80) != at(colored,40) || at(swapped,120) != at(colored,120))
        throw std::runtime_error("colored paper retained stale ink");
    stroke(6,230,0,0,0);
    if (at(pixels(),230) != std::array{255,255,255} ||
        !runtime.setBoardColorMode(BoardColorMode::kLight) || at(pixels(),230) != std::array{0,0,0})
        throw std::runtime_error("drawing in dark mode altered authored ink");
}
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
    if (!runtime.setBoardColorMode(foundation::BoardColorMode::kDark))
        throw std::runtime_error("color preview mode");
    const auto brighter = presentNewPaint();
    if (brighter[0] <= red || brighter[1] <= green || brighter[2] <= blue || brighter[3] != alpha ||
        !runtime.setBoardColorMode(foundation::BoardColorMode::kLight) ||
        presentNewPaint() != std::array{red, green, blue, alpha})
        throw std::runtime_error(std::string(profile) + " color preview lightness, coverage or restoration");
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
    if (!runtime.setInkPreviewColor(runtime::RgbaColor{0, 0, 0, .5F}))
        throw std::runtime_error("black preview color rejected");
    const auto black = presentNewPaint();
    if (!runtime.setBoardColorMode(foundation::BoardColorMode::kDark))
        throw std::runtime_error("dark mode during live input rejected");
    const auto white = presentNewPaint();
    if (!black[3] || black[0] || black[1] || black[2] || !white[0] || white[0] != white[1] ||
        white[1] != white[2] || white[3] != black[3] ||
        !runtime.setBoardColorMode(foundation::BoardColorMode::kLight) || presentNewPaint() != black)
        throw std::runtime_error(std::string(profile) + " live black/white switch changed coverage or opacity");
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
    programmaticStroke();
    programmaticErase();
    programmaticRabbit();
    boardColors();
    for(const char* profile:{"round-regular","round-handdrawn","marker-compact-v1","chalk-compact-v1","crayon-wax-v1","watercolor-lite-v1"}){
        previewTint(profile);
        run(profile);
    }
    previewTint("fountain-pen-v1", 9);
}
