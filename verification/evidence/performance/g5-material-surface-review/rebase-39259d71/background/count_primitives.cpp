#include "canvas/render/skia_scene_renderer.hpp"
#include "include/utils/SkNoDrawCanvas.h"
#include <iostream>
#include <array>

class Counts : public SkNoDrawCanvas {
public:
    using SkNoDrawCanvas::SkNoDrawCanvas;
    unsigned rectangles = 0, circles = 0, lines = 0, paints = 0;
    void onDrawRect(const SkRect&, const SkPaint&) override { ++rectangles; }
    void onDrawOval(const SkRect&, const SkPaint&) override { ++circles; }
    void onDrawPoints(PointMode, size_t, const SkPoint[], const SkPaint&) override { ++lines; }
    void onDrawPaint(const SkPaint&) override { ++paints; }
};

int main() {
    using namespace canvas::render;
    using canvas::foundation::WorldRect;
    using Mode=canvas::foundation::BackgroundMode;
    std::cout << "cssWidth,cssHeight,dpr,zoom,mode,paint,rect,oval,lines\n";
    for (auto [width,height] : {std::pair{1000,650},std::pair{1920,1080}}) {
        for (auto dpr : {2U,4U}) for(auto zoom : {0.2F,0.5F,1.0F}) {
            const float w=width,h=height;
            const WorldRect world{0,0,w/zoom,h/zoom}, view{0,0,w,h};
            const FrameState frame{ViewId{1}, CameraState{{w/(2*zoom),h/(2*zoom)},zoom,0,CameraGeneration{1}},world,
                SurfaceMetrics{w,h,width*dpr,height*dpr,float(dpr),1},canvas::semantic::SemanticGeneration{1},
                canvas::foundation::SceneRevision{1},SurfaceGeneration{1},MetricsGeneration{1},FrameId{1}};
            const ReferenceDrawList list{frame,world,0U,0U,WorldToViewAffine{zoom,0,0,zoom,0,0},view,{},ReferenceTraversalDiagnostics{},
                ReferenceDrawList::kCanonicalEncodingVersion,CanonicalByteOrder::kLittleEndian,{},{}};
            for(auto [mode,name] : {std::pair{Mode::kPlain,"plain"},std::pair{Mode::kDots,"dots"},std::pair{Mode::kGrid,"grid"},
                                    std::pair{Mode::kParchment,"parchment"},std::pair{Mode::kNotebook,"notebook"}}) {
                Counts canvas(width*dpr,height*dpr);
                canvas::foundation::DocumentBackground background{};
                background.mode=mode;
                background.patternColor={.53f,.33f,.17f,.52f};
                auto plan=FramePlanBuilder::build(frame,list,background);
                if(!plan) return 2;
                internal::drawReferenceBackgroundToSkCanvas(canvas,plan.value());
                std::cout<<width<<','<<height<<','<<dpr<<','<<zoom<<','<<name<<','<<canvas.paints<<','<<canvas.rectangles<<','<<canvas.circles<<','<<canvas.lines<<'\n';
            }
        }
    }
}
