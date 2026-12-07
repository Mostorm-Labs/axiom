#pragma once
#include "canvas/runtime/ink_brush.hpp"
#include <optional>
#include <limits>
#include <span>
#include <vector>
namespace canvas::ink {
struct ContourPoint {double x=0,y=0;bool operator==(const ContourPoint&)const=default;};
struct ContourPatch {ContourPoint leftStart,leftControl,leftEnd,rightStart,rightControl,rightEnd;bool operator==(const ContourPatch&)const=default;};
struct ContourCap {double x=0,y=0,radius=0;};
struct CompactContour {std::vector<ContourPatch> patches;std::vector<ContourCap> caps;};
// Incremental paired boundary anchors. One input neighbor, one quadratic
// anchor and at most one fountain crest remain pending.
class CompactContourCompiler final {
 public:
    explicit CompactContourCompiler(foundation::InkBrushConfig config={}):config_(std::move(config)){}
    void append(std::span<const foundation::InkKnot>,double totalDistance,CompactContour&);
    void finish(double totalDistance,CompactContour&);
    std::uint64_t visits()const noexcept{return visits_;}
    // At most two patches per ordinary knot or three with a continuous join.
    // Include sixteen taper cuts, the carried patch, a pending crest and finish.
    static constexpr std::size_t maxPatches(std::size_t knots,bool continuous=false) noexcept {
        constexpr auto max=std::numeric_limits<std::size_t>::max();
        const std::size_t perKnot=continuous?3:2, extra=16*perKnot+(continuous?5:3);
        return knots>(max-extra)/perKnot?max:knots*perKnot+extra;
    }
    static constexpr std::size_t maxCaps(std::size_t knots) noexcept {
        constexpr auto max=std::numeric_limits<std::size_t>::max();
        return knots>max-18?max:knots+18;
    }
 private:
    struct Anchor {ContourPoint left,right;};
    struct FountainCrest {
        ContourPoint from,center;
        double radius, handle;
        bool outsideLeft;
    };
    foundation::InkBrushConfig config_;
    std::optional<foundation::InkKnot> previous_,current_;
    std::optional<Anchor> anchor_,midpoint_;
    double distance_=0,currentDistance_=0;
    unsigned anchors_=0;
    std::uint64_t visits_=0;
    std::optional<ContourPatch> lastPatch_;
    std::optional<FountainCrest> pendingCrest_;
    Anchor makeAnchor(const foundation::InkKnot&,double,double,double,double)const;
    void emitCrest(Anchor incoming,Anchor outgoing,ContourPoint center,
                   bool outsideLeft,ContourPoint a,ContourPoint b,CompactContour&);
    void emitPendingCrest(Anchor next,CompactContour&);
    void accept(Anchor,bool,CompactContour&);
    void appendKnot(const foundation::InkKnot&,double,CompactContour&);
    double radius(const foundation::InkKnot&,double,double)const;
};
CompactContour compileCompactContour(const foundation::InkBrushConfig&,std::span<const foundation::InkKnot>);
}
