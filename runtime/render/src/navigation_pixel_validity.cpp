#include "navigation_pixel_validity.hpp"
#include "render_source_identity.hpp"
#include "canvas/text/text_layout.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>

namespace canvas::render::internal {
namespace {
using Rect=foundation::WorldRect;
bool overlap(Rect a,Rect b){return a.left<b.right&&a.right>b.left&&a.top<b.bottom&&a.bottom>b.top;}
float down(double x){return std::nextafter(static_cast<float>(x),-std::numeric_limits<float>::infinity());}
float up(double x){return std::nextafter(static_cast<float>(x),std::numeric_limits<float>::infinity());}
bool whole(const ReferenceTraversalEntry& e){
    if(const auto* c=std::get_if<CompactStrokeReferenceCommand>(&e.command))return c->content.get().stroke.config.algorithmVersion==4;
    if(const auto* c=std::get_if<BrushStrokeReferenceCommand>(&e.command))return c->content.get().stroke.snapshot.material_mode==1;
    return false;
}
bool sameSource(const ReferenceTraversalEntry& a,const ReferenceTraversalEntry& b,bool canonicalPlane=false){
    const auto& x=a.record;const auto& y=b.record;
    if(std::tie(x.objectId,x.kind,x.kindVersion,x.placement,x.transform,x.properties,x.content,
        x.geometryBounds,x.visualBounds,x.worldBounds,x.directDependencies,x.geometryChunks,x.hierarchyOrder)!=
       std::tie(y.objectId,y.kind,y.kindVersion,y.placement,y.transform,y.properties,y.content,
        y.geometryBounds,y.visualBounds,y.worldBounds,y.directDependencies,y.geometryChunks,y.hierarchyOrder)||
       !samePaintGeometry(a,b)||a.contributesPixels!=b.contributesPixels||
       a.presentationOpacity!=b.presentationOpacity||a.presentationEraseActive||b.presentationEraseActive||
       !a.presentationEraseMasks.empty()||!b.presentationEraseMasks.empty())return false;
    // The compact span is consumed only when rasterizing a world tile.
    // Canonical drawing can still use its own geometry chunk selection.
    return (whole(a)&&whole(b))||
        (a.geometryChunked==b.geometryChunked && a.geometryChunkIndices==b.geometryChunkIndices &&
         (canonicalPlane || a.navigationChunkSpan==b.navigationChunkSpan));
}
bool bodyEqual(const ReferenceTraversalEntry& a, const ReferenceTraversalEntry& b) {
    return sameSource(a,b) && samePaintLayout(a.record.textLayout,b.record.textLayout) &&
           samePaintCommand(a.command,b.command);
}
bool clippedShapeLabelChange(const ReferenceTraversalEntry& before, const ReferenceTraversalEntry& after) {
    const auto* a = std::get_if<ShapeReferenceCommand>(&before.command);
    const auto* b = std::get_if<ShapeReferenceCommand>(&after.command);
    const auto hasExpandButton = [](const ShapeReferenceCommand& command) {
        return command.showExpandButton && command.labelLayout && command.labelLayout->overflow;
    };
    // Shape labels are clipped to the shape body. The expand affordance is
    // drawn outside that clip and cannot use this footprint.
    return a && b && a->content == b->content && !hasExpandButton(*a) && !hasExpandButton(*b);
}
struct Hull {
    double left=std::numeric_limits<double>::infinity(),top=left;
    double right=-left,bottom=-left;
    bool point(double x,double y){
        if(!std::isfinite(x)||!std::isfinite(y))return false;
        left=std::min(left,x);right=std::max(right,x);top=std::min(top,y);bottom=std::max(bottom,y);return true;
    }
};
bool addBounds(std::optional<Rect>& result,const semantic::EraseMaskRecord& mask,const semantic::Transform2D& t){
    Hull local;
    const bool valid=std::visit([&](const auto& g){
        if constexpr(requires{g.segments;}){
            if(g.segments.empty())return false;
            for(const auto& s:g.segments){
                if(!std::isfinite(s.p0.radius)||!std::isfinite(s.p1.radius)||s.p0.radius<=0||s.p1.radius<=0)return false;
                const double r=std::max(s.p0.radius,s.p1.radius);
                if(!std::isfinite(static_cast<float>(2*r)))return false;
                for(const auto p:{s.p0.position,s.p1.position,s.control1,s.control2}){
                    if(!std::isfinite(static_cast<float>(p.x))||!std::isfinite(static_cast<float>(p.y))||
                       !local.point(p.x-r,p.y-r)||!local.point(p.x+r,p.y+r))return false;
                }
            }
        }else{
            if(g.path.commands.empty()||(g.path.fill_rule!=semantic::FillRule::kNonZero&&g.path.fill_rule!=semantic::FillRule::kEvenOdd))return false;
            for(const auto& c:g.path.commands){bool ok=true;std::visit([&](const auto& v){
                if constexpr(requires{v.point;})ok=local.point(v.point.x,v.point.y);
                if constexpr(requires{v.end;})ok=ok&&local.point(v.end.x,v.end.y);
                if constexpr(requires{v.control;})ok=ok&&local.point(v.control.x,v.control.y);
                if constexpr(requires{v.control1;})ok=ok&&local.point(v.control1.x,v.control1.y)&&local.point(v.control2.x,v.control2.y);
            },c);if(!ok)return false;}
        }
        return std::isfinite(local.left)&&std::isfinite(local.top)&&std::isfinite(local.right)&&std::isfinite(local.bottom);
    },mask.geometry);
    if(!valid)return false;
    Hull world;
    for(const auto x:{local.left,local.right})for(const auto y:{local.top,local.bottom})
        if(!world.point(t.a*x+t.c*y+t.tx,t.b*x+t.d*y+t.ty))return false;
    for(const auto v:{t.a,t.b,t.c,t.d,t.tx,t.ty})if(!std::isfinite(static_cast<float>(v)))return false;
    // Bound float narrowing and multiply/add cancellation before AA padding.
    // Large cancelling coordinates deliberately lose reuse rather than
    // certifying a tiny double hull for a distant float-rendered mask.
    const double localMagnitude=std::max({std::abs(local.left),std::abs(local.right),std::abs(local.top),std::abs(local.bottom)});
    const double error=64*std::numeric_limits<float>::epsilon()*
        ((std::abs(t.a)+std::abs(t.b)+std::abs(t.c)+std::abs(t.d))*localMagnitude+std::abs(t.tx)+std::abs(t.ty));
    Rect r{down(world.left-error),down(world.top-error),up(world.right+error),up(world.bottom+error)};
    if(!r.isFiniteAndOrdered())return false;
    if(result){r={std::min(r.left,result->left),std::min(r.top,result->top),std::max(r.right,result->right),std::max(r.bottom,result->bottom)};}
    result=r;return true;
}
std::size_t commands(const semantic::EraseMaskRecord& m){return std::visit([](const auto& g){if constexpr(requires{g.segments;})return g.segments.size();else return g.path.commands.size();},m.geometry);}

bool translatedPose(const semantic::Transform2D& pose, double& maximumTranslation) noexcept {
    if (pose.a != 1 || pose.d != 1 || pose.b != 0 || pose.c != 0 ||
        !std::isfinite(float(pose.tx)) || !std::isfinite(float(pose.ty))) return false;
    maximumTranslation = std::max(maximumTranslation, std::abs(pose.tx) + std::abs(pose.ty));
    return true;
}

std::optional<Rect> padTranslatedSweep(Rect worldHull, double translation) noexcept {
    if (!worldHull.isFiniteAndOrdered()) return {};
    const double magnitude = std::max({std::abs(double(worldHull.left)), std::abs(double(worldHull.top)),
                                       std::abs(double(worldHull.right)), std::abs(double(worldHull.bottom))});
    // Bound float narrowing at the original local coordinates and at the
    // translation. Local magnitude is at most world magnitude + translation.
    const double error = 64 * std::numeric_limits<float>::epsilon() * (2 * magnitude + 3 * translation + 1);
    const Rect bounds{down(worldHull.left-error), down(worldHull.top-error),
                      up(worldHull.right+error), up(worldHull.bottom+error)};
    return bounds.isFiniteAndOrdered() ? std::optional{bounds} : std::nullopt;
}
}
std::optional<Rect> maskBounds(const semantic::EraseMaskRecord& mask) noexcept {
    std::optional<Rect> area;
    if (!addBounds(area, mask, {})) return {};
    return area;
}
std::optional<Rect> presentationMaskBounds(std::span<const ReferenceTraversalEntry> entries) noexcept {
    std::optional<Rect> area;
    std::size_t remaining = 8192;
    // One immutable sweep can be attached to many strokes in the same
    // pose. Count its control hull once, including during frozen feedback.
    const ReferenceTraversalEntry* previous = nullptr;
    for (const auto& entry : entries) {
        if (entry.presentationEraseMasks.empty()) continue;
        if (previous && previous->presentationEraseMasks.identity() == entry.presentationEraseMasks.identity() &&
            previous->record.transform == entry.record.transform) continue;
        for (const auto& mask : entry.presentationEraseMasks) {
            const auto count = commands(mask);
            if (!count || count > remaining || !addBounds(area, mask, entry.record.transform)) return {};
            remaining -= count;
        }
        previous = &entry;
    }
    return area;
}

std::optional<Rect> translatedSweepBounds(Rect worldHull, std::span<const ReferenceTraversalEntry> previous,
                                          std::span<const ReferenceTraversalEntry> current) noexcept {
    double translation = 0;
    bool sawMask = false;
    for (const auto entries : {previous, current}) for (const auto& entry : entries) {
        const auto& masks = entry.presentationEraseMasks;
        if (masks.empty()) continue;
        if (masks.size() != 1 || !std::holds_alternative<semantic::SweptCircleMask>(masks.front().geometry) ||
            !translatedPose(entry.record.transform, translation)) return {};
        sawMask = true;
    }
    return sawMask ? padTranslatedSweep(worldHull, translation) : std::nullopt;
}

std::optional<Rect> translatedSweepBounds(Rect worldHull, std::span<const RuntimeSceneRecord> targets) noexcept {
    double translation = 0;
    for (const auto& target : targets)
        if (!translatedPose(target.transform, translation)) return {};
    return targets.empty() ? std::nullopt : padTranslatedSweep(worldHull, translation);
}

bool NavigationRegions::add(Rect r){
    for(std::size_t i=0;i<count;){const auto a=areas[i];
        if(a.left<=r.left&&a.top<=r.top&&a.right>=r.right&&a.bottom>=r.bottom)return true;
        const bool contains=r.left<=a.left&&r.top<=a.top&&r.right>=a.right&&r.bottom>=a.bottom;
        const bool horizontal=a.top==r.top&&a.bottom==r.bottom&&a.left<=r.right&&r.left<=a.right;
        const bool vertical=a.left==r.left&&a.right==r.right&&a.top<=r.bottom&&r.top<=a.bottom;
        if(contains||horizontal||vertical){r={std::min(a.left,r.left),std::min(a.top,r.top),std::max(a.right,r.right),std::max(a.bottom,r.bottom)};areas[i]=areas[--count];i=0;}else ++i;
    }
    if (count == areas.size()) return false;
    areas[count++] = r;
    return true;
}
bool NavigationRegions::subtract(Rect damage){
    if(!damage.isFiniteAndOrdered()){count=0;return false;}
    NavigationRegions next;
    const auto add=[&](float l,float t,float r,float b){return r<=l||b<=t||next.add({l,t,r,b});};
    for(std::size_t i=0;i<count;++i){const auto a=areas[i];if(!overlap(a,damage)){if(!next.add(a)){count=0;return false;}continue;}
        const Rect x{std::max(a.left,damage.left),std::max(a.top,damage.top),std::min(a.right,damage.right),std::min(a.bottom,damage.bottom)};
        if(!add(a.left,a.top,x.left,a.bottom)||!add(x.right,a.top,a.right,a.bottom)||
           !add(x.left,a.top,x.right,x.top)||!add(x.left,x.bottom,x.right,a.bottom)){count=0;return false;}
    }
    *this=next;return true;
}
MaskPixelDifference maskPixelDifference(std::span<const ReferenceTraversalEntry> before,
        std::span<const ReferenceTraversalEntry> after,bool canonicalPlane,MaskReplaySource extra) noexcept {
    if(before.size()!=after.size()||before.size()>(canonicalPlane?kMaxAppendWitnessEntries:512))return {};
    MaskPixelDifference result{true,{}};std::size_t work=0;
    for(std::size_t i=0;i<before.size();++i){const auto& a=before[i];const auto& b=after[i];
        if(!bodyEqual(a,b))return {};
        const auto& x=a.record.eraseMasks;const auto& y=b.record.eraseMasks;
        const auto xs=x.storage(),ys=y.storage();
        if(xs.get()==ys.get()&&!xs.owner_before(ys)&&!ys.owner_before(xs))continue;
        if(x.size()+y.size()>32)return {};
        // A new immutable owner is never compared by an unbounded historical
        // equality loop. Larger differences conservatively invalidate pixels;
        // the mask service rebuilds them through its bounded replay cursor.
        std::size_t compared=0;
        for(const auto* masks:{&x,&y})for(const auto& m:*masks){
            const auto n=commands(m);if(n>64-compared)return {};compared+=n;
        }
        for(const auto* masks:{&x,&y})for(std::size_t j=0;j<masks->size();++j){
            const auto& mask=(*masks)[j];if(mask.id.isZero())return {};
            for(std::size_t k=0;k<j;++k)if((*masks)[k].id==mask.id)return {};
            const auto n=commands(mask);if(n>16384-work)return {};work+=n;
        }
        if(x==y)continue;
        if(!whole(a)){
            const auto* ink=std::get_if<CompactStrokeReferenceCommand>(&a.command);
            if(!ink || a.geometryChunked || b.geometryChunked)return {};
            const auto& config=ink->content.get().stroke.config;
            const bool round=extra==MaskReplaySource::IsolatedRound && !x.empty() && !y.empty() &&
                config.algorithmVersion==1 && config.family==foundation::InkFamily::kRound;
            const bool material=canonicalPlane && extra==MaskReplaySource::IsolatedMaterial &&
                (config.algorithmVersion==5 || config.algorithmVersion==6);
            if(!round && !material)return {};
        }
        std::size_t last=0;bool common=false;
        for(const auto& old:x){const auto found=std::find_if(y.begin(),y.end(),[&](const auto& m){return m.id==old.id;});
            if(found!=y.end()){
                const auto j=std::size_t(found-y.begin());if(common&&j<=last)return {};last=j;common=true;
                if(old==*found)continue;
                if(!addBounds(result.damage,*found,b.record.transform))return {};
            }
            if(!addBounds(result.damage,old,a.record.transform))return {};
        }
        for(const auto& now:y)if(std::none_of(x.begin(),x.end(),[&](const auto& m){return m.id==now.id;}))
            if(!addBounds(result.damage,now,b.record.transform))return {};
    }
    return result;
}
std::optional<NavigationRegions> navigationPixelDamage(std::span<const ReferenceTraversalEntry> before,
                                                       std::span<const ReferenceTraversalEntry> after,
                                                       bool canonicalPlane) noexcept {
    NavigationRegions damage;
    if (before.size() == after.size()) {
        const auto masks = maskPixelDifference(before, after);
        if (masks.compatible) {
            if (masks.damage) damage.reset(*masks.damage);
            return damage;
        }
    }
    if (after.size() > kMaxAppendWitnessEntries ||
        (after.size() != before.size() && after.size() != before.size() + 1)) return {};
    const bool insertion = after.size() != before.size();
    std::size_t oldIndex = 0;
    bool inserted = false;
    for (const auto& current : after) {
        const auto& record = current.record;
        if (oldIndex == before.size() || before[oldIndex].record.objectId != record.objectId) {
            // A new stroke can be inserted below older ink. Old pixels outside
            // its footprint stay valid only if every prior source still occurs
            // in exactly its original draw order.
            const auto* compact = std::get_if<CompactStrokeReferenceCommand>(&current.command);
            if (!insertion || inserted || !compact || compact->content.get().stroke.config.algorithmVersion != 4 ||
                record.placement.parent_id || !record.directDependencies.empty() || !record.eraseMasks.empty() ||
                !current.contributesPixels || current.presentationEraseActive || !current.presentationEraseMasks.empty() ||
                current.presentationOpacity != 1 || !record.worldBounds.isFiniteAndOrdered() ||
                std::any_of(before.begin(), before.end(), [&](const auto& e){ return e.record.objectId == record.objectId; }) ||
                !damage.add(record.worldBounds)) return {};
            inserted = true;
            continue;
        }
        const auto& prior = before[oldIndex++];
        if (prior.record.eraseMasks != record.eraseMasks) return {};
        if (sameSource(prior, current, canonicalPlane) &&
            samePaintLayout(prior.record.textLayout, record.textLayout)) {
            if (samePaintCommand(prior.command, current.command)) continue;
            if (clippedShapeLabelChange(prior, current) &&
                samePaintLayout(std::get<ShapeReferenceCommand>(prior.command).labelLayout,
                                std::get<ShapeReferenceCommand>(current.command).labelLayout)) continue;
        }

        // The Scene carries both a shape's clipped label and a connector's
        // routed shaft/decorations in its published visual bounds. Replay both
        // footprints from the ordered scene so ink in front and behind is kept.
        const bool routed = std::holds_alternative<ConnectorReferenceCommand>(prior.command) &&
                            std::holds_alternative<ConnectorReferenceCommand>(current.command);
        if ((!routed && !clippedShapeLabelChange(prior, current)) ||
            prior.record.kind != record.kind || prior.record.placement != record.placement ||
            prior.record.properties != record.properties || prior.record.content != record.content ||
            prior.presentationEraseActive || current.presentationEraseActive ||
            !prior.presentationEraseMasks.empty() || !current.presentationEraseMasks.empty() ||
            prior.presentationOpacity != 1 || current.presentationOpacity != 1 ||
            !prior.record.worldBounds.isFiniteAndOrdered() || !record.worldBounds.isFiniteAndOrdered() ||
            !damage.add(prior.record.worldBounds) || !damage.add(record.worldBounds)) return {};
    }
    if (oldIndex != before.size()) return {};
    return damage;
}
std::optional<Rect> maskSamplingDamage(Rect r,double density,Rect rasterWorld) noexcept {
    if(!r.isFiniteAndOrdered()||!std::isfinite(density)||density<=0)return {};
    // One source AA pixel plus the bilinear sampling footprint; outward-rounded
    // bounds also cover the original float Skia transform/coordinate narrowing.
    const double origin=std::max({std::abs(double(r.left)),std::abs(double(r.top)),std::abs(double(r.right)),std::abs(double(r.bottom)),
        std::abs(double(rasterWorld.left)),std::abs(double(rasterWorld.top)),std::abs(double(rasterWorld.right)),std::abs(double(rasterWorld.bottom))});
    const double pad=2/density+64*std::numeric_limits<float>::epsilon()*origin;
    Rect result{down(double(r.left)-pad),down(double(r.top)-pad),up(double(r.right)+pad),up(double(r.bottom)+pad)};
    return result.isFiniteAndOrdered()?std::optional{result}:std::nullopt;
}
}
