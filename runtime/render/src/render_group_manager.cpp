#include "canvas/render/render_group_manager.hpp"
#include "render_source_identity.hpp"
#include "navigation_pixel_validity.hpp"
#include "canvas/scene/bounds_system.hpp"
#include "canvas/text/text_layout.hpp"
#include <unordered_set>
#include <cmath>
#include <tuple>
#include <type_traits>

namespace canvas::render {
namespace internal {
bool samePaintGeometry(const scene::DerivedGeometry& before, const scene::DerivedGeometry& after) {
    if (const auto* connector = std::get_if<scene::ConnectorGeometry>(&before)) {
        const auto* other = std::get_if<scene::ConnectorGeometry>(&after);
        // An unrelated new stroke increments the router's examined count.
        // Preserve every route, marker, search-domain and status comparison.
        return other && connector->sameRouteGeometry(*other);
    }
    return before == after;
}

bool samePaintGeometry(const ReferenceTraversalEntry& before, const ReferenceTraversalEntry& after) {
    const auto& a = before.record;
    const auto& b = after.record;
    if (!samePaintGeometry(a.derivedGeometry, b.derivedGeometry)) return false;
    if (a.referenceGeometryDigest == b.referenceGeometryDigest) return true;
    // Full compilation describes authored endpoints in its digest. A routing
    // publication describes route vertices instead. The connector painter
    // consumes the typed command and route, never either description.
    if (a.kind != semantic::ObjectKind::kConnector || b.kind != a.kind ||
        !std::holds_alternative<scene::ConnectorGeometry>(a.derivedGeometry)) return false;
    const auto* x = std::get_if<ConnectorReferenceCommand>(&before.command);
    const auto* y = std::get_if<ConnectorReferenceCommand>(&after.command);
    const auto* ac = std::get_if<semantic::ConnectorContent>(&a.content.get());
    const auto* bc = std::get_if<semantic::ConnectorContent>(&b.content.get());
    return x && y && ac && bc && x->content.get() == *ac && y->content.get() == *bc && *ac == *bc;
}

bool samePaintLayout(const std::shared_ptr<const text::TextLayoutSnapshot>& before,
    const std::shared_ptr<const text::TextLayoutSnapshot>& after) {
    if(before==after)return true;
    if(!before||!after||before->digest.empty()||after->digest.empty())return false;
    const auto& a=*before;const auto& b=*after;
    // Layout wrappers are derived per frame. Their addresses are not painted
    // content identity. Keep the external paint basis explicit: table digests,
    // in particular, contain child digests but not the table's own bounds.
    if(std::tie(a.digest,a.contentDigest,a.profile,a.context,a.localBounds,
        a.shapeLabel,a.placeholder,a.overflow,a.labelScaleX,a.labelScaleY,
        a.labelViewport,a.expandButton,a.labelOffsetX,a.labelOffsetY,a.diagnostics)!=
       std::tie(b.digest,b.contentDigest,b.profile,b.context,b.localBounds,
        b.shapeLabel,b.placeholder,b.overflow,b.labelScaleX,b.labelScaleY,
        b.labelViewport,b.expandButton,b.labelOffsetX,b.labelOffsetY,b.diagnostics))return false;
    if(a.fonts.size()!=b.fonts.size()||a.tableCells.size()!=b.tableCells.size())return false;
    for(std::size_t i=0;i<a.fonts.size();++i){
        const auto& x=a.fonts[i];const auto& y=b.fonts[i];
        if(std::tie(x.resourceId,x.generation,x.sha256,x.collectionIndex,x.weight,x.italic,x.syntheticStyle)!=
           std::tie(y.resourceId,y.generation,y.sha256,y.collectionIndex,y.weight,y.italic,y.syntheticStyle))return false;
    }
    for(std::size_t i=0;i<a.tableCells.size();++i)
        if(!samePaintLayout(a.tableCells[i],b.tableCells[i]))return false;
    return true;
}
bool samePaintCommand(const ReferenceCommand& before,const ReferenceCommand& after) {
    if(before.index()!=after.index())return false;
    return std::visit([&](const auto& a){
        using Command=std::remove_cvref_t<decltype(a)>;
        const auto& b=std::get<Command>(after);
        if constexpr(std::is_same_v<Command,ShapeReferenceCommand>||
                     std::is_same_v<Command,StickyReferenceCommand>)
            return a.content==b.content&&a.showExpandButton==b.showExpandButton&&samePaintLayout(a.labelLayout,b.labelLayout);
        else if constexpr(std::is_same_v<Command,RichTextReferenceCommand>)
            return a.content==b.content&&a.showExpandButton==b.showExpandButton&&
                a.applyLabelScale==b.applyLabelScale&&samePaintLayout(a.layout,b.layout);
        else if constexpr(std::is_same_v<Command,TableReferenceCommand>)
            return a.content==b.content&&a.activeCell==b.activeCell&&samePaintLayout(a.layout,b.layout);
        else if constexpr(std::is_same_v<Command,SectionReferenceCommand>)
            return a.content==b.content&&samePaintLayout(a.titleLayout,b.titleLayout);
        else return a==b;
    },before);
}
} // namespace internal
namespace {
bool addEraseDamage(RenderGroupManager::EraseDamage& damage,
    const semantic::EraseCubicSegment& segment,const semantic::Transform2D& transform) {
    const auto& a=segment.p0.position;const auto& b=segment.p1.position;
    const double radius=std::max(segment.p0.radius,segment.p1.radius);
    const double left=std::min({a.x,b.x,segment.control1.x,segment.control2.x})-radius;
    const double right=std::max({a.x,b.x,segment.control1.x,segment.control2.x})+radius;
    const double top=std::min({a.y,b.y,segment.control1.y,segment.control2.y})-radius;
    const double bottom=std::max({a.y,b.y,segment.control1.y,segment.control2.y})+radius;
    for(const auto& p:std::array<semantic::Vec2,4>{{{left,top},{right,top},{left,bottom},{right,bottom}}}) {
        const float x=static_cast<float>(transform.a*p.x+transform.c*p.y+transform.tx);
        const float y=static_cast<float>(transform.b*p.x+transform.d*p.y+transform.ty);
        if(!std::isfinite(x)||!std::isfinite(y))return false;
        if(!damage.bounds)damage.bounds=foundation::WorldRect{x,y,x,y};
        else {auto& bounds=*damage.bounds;bounds.left=std::min(bounds.left,x);bounds.top=std::min(bounds.top,y);bounds.right=std::max(bounds.right,x);bounds.bottom=std::max(bounds.bottom,y);}
    }
    return true;
}
bool appendEraseDamage(RenderGroupManager::EraseDamage& damage,
    const ReferenceTraversalEntry& previous,const ReferenceTraversalEntry& current) {
    if(previous.presentationEraseActive!=current.presentationEraseActive ||
       previous.presentationOpacity!=current.presentationOpacity)return false;
    const auto& before=previous.presentationEraseMasks;const auto& after=current.presentationEraseMasks;
    if(after.size()<before.size()||(!current.presentationEraseActive&&(!before.empty()||!after.empty())))return false;
    if (before.identity() == after.identity()) return true;
    for(std::size_t i=0;i<after.size();++i) {
        const auto* sweep=std::get_if<semantic::SweptCircleMask>(&after[i].geometry);
        if (!sweep) {
            // Affine erasers insert caps before the connecting rectangles.
            // There need not be a common command prefix. Repaint the union
            // of both control hulls, retaining the full-frame fallback on an
            // unprovable bound, ID change or a change in representation.
            if (i < before.size()) {
                if (before[i] == after[i]) continue;
                if (before[i].id != after[i].id ||
                    !std::holds_alternative<semantic::FilledPathMask>(before[i].geometry)) return false;
            }
            for (const auto* entry : {&previous, &current}) {
                if (entry->presentationEraseMasks.empty()) continue;
                const auto area = internal::presentationMaskBounds({entry, 1});
                if (!area) return false;
                damage.bounds = damage.bounds ? foundation::unionRects(*damage.bounds, *area) : *area;
            }
            return true;
        }
        std::size_t first=0;
        if (before.empty() && after.size()==1 &&
            current.presentationEraseFirstSegment < sweep->segments.size())
            first = current.presentationEraseFirstSegment;
        if(i<before.size()) {
            if(before[i].id!=after[i].id)return false;
            const auto* old=std::get_if<semantic::SweptCircleMask>(&before[i].geometry);if(!old)return false;
            first=old->segments.size();
            if(first>sweep->segments.size()||!std::equal(old->segments.begin(),old->segments.end(),sweep->segments.begin())) {
                // The first move replaces the Down tap with its first segment.
                if(first!=1||sweep->segments.empty())return false;
                const auto& tap=old->segments.front();
                if(tap.p0!=tap.p1||tap.control1!=tap.p0.position||tap.control2!=tap.p0.position||tap.p0!=sweep->segments.front().p0)return false;
                first=0;
            }
        }
        for(std::size_t j=first;j<sweep->segments.size();++j)
            if(!addEraseDamage(damage,sweep->segments[j],current.record.transform))return false;
    }
    return true;
}
}
RenderGroupManager::Update RenderGroupManager::update(std::span<const ReferenceTraversalEntry> sources,
    const foundation::WorldRect& clip,std::uint64_t resourceEpoch,bool trackLocalDamage){
    Update result;result.erase.continuous=true;std::unordered_set<foundation::ObjectId,foundation::ObjectIdHash> live;
    live.reserve(sources.size());std::size_t ordinal=0;
    const auto previousCount=entries_.size();
    result.unchangedPrefix=previousCount && clip_==clip &&
        sources.size()>=previousCount;
    // Absolute ordinals can shift on insertion. Retain the plane only if
    // surviving sources still have their previous relative paint order.
    result.local.bounded = trackLocalDamage && !entries_.empty() && clip_ == clip;
    std::size_t previousEnd = 0, footprints = 0;
    const auto include = [&](const ReferenceTraversalEntry& entry) {
        if (!result.local.bounded) return;
        const auto& r = entry.record;
        const auto* shape = std::get_if<ShapeReferenceCommand>(&entry.command);
        const auto* image = std::get_if<ImageReferenceCommand>(&entry.command);
        result.local.imageOnly = image && (!footprints || result.local.imageOnly);
        const auto* route = std::get_if<scene::ConnectorGeometry>(&r.derivedGeometry);
        // Label text is clipped to the shape. An expand affordance can
        // extend outside it. Other source kinds keep their existing paths.
        if (++footprints > result.local.imageBounds.size() || !r.eraseMasks.empty() || (route && route->curved) ||
            (shape && shape->showExpandButton && shape->labelLayout && shape->labelLayout->overflow) ||
            (image && image->showCropSource) ||
            (!shape && !image && !(route && std::holds_alternative<ConnectorReferenceCommand>(entry.command)))) {
            result.local.bounded = false;
            return;
        }
        // A transient pose may differ from the published world bounds.
        // Recompute only the changed footprints using the scene evaluator.
        const semantic::ObjectRecord object{r.objectId,r.kind,r.kindVersion,r.placement,
                                            r.transform,r.properties,r.content.get(),{}};
        const auto extent = scene::computeBounds(object, r.textLayout.get(), route);
        if (!extent.finite || extent.world != r.worldBounds ||
            (image && extent.visual != r.visualBounds)) {
            result.local.bounded = false;
            return;
        }
        if (image) result.local.imageBounds[result.local.imageCount++] = extent.world;
        auto& bounds = result.local.bounds;
        bounds = bounds ? foundation::unionRects(*bounds,extent.world) : extent.world;
    };
    const auto transient = [](const ReferenceTraversalEntry& e) {
        return e.presentationOpacity != 1 || e.presentationEraseActive || !e.presentationEraseMasks.empty();
    };
    // A fully opaque draw repeated at the same location is idempotent.
    // The resource owner checks opacity. Here prove adjacency, matching
    // sampling/clip and an otherwise unchanged ordered paint sequence.
    const auto compareImage = [&](const ReferenceTraversalEntry& entry, std::size_t index) {
        if (!result.local.bounded || footprints != 1 || !index || index > sources.size()) return;
        const auto& lower = sources[index - 1];
        const auto* image = std::get_if<ImageReferenceCommand>(&entry.command);
        if (!image || image->showCropSource || !internal::samePaintCommand(entry.command, lower.command) ||
            !entry.contributesPixels || !lower.contributesPixels || transient(entry) || transient(lower) ||
            entry.geometryChunked || lower.geometryChunked || entry.record.placement.parent_id ||
            lower.record.placement.parent_id || !entry.record.properties.entries.empty() ||
            !lower.record.properties.entries.empty() || !lower.record.eraseMasks.empty() ||
            entry.record.transform != lower.record.transform || entry.colorMode != lower.colorMode ||
            entry.record.visualBounds != lower.record.visualBounds) return;
        result.local.repeatedImage = image->content.get().resource_id;
    };
    // Shared masks from the same pose certify the same damage. Keep both
    // witnesses alive to prevent reuse of a previous allocation address.
    std::optional<semantic::Transform2D> sharedPose;
    std::size_t sharedFirst = 0;
    decltype(ReferenceTraversalEntry::presentationEraseMasks) previousMasks, currentMasks;
    for(const auto& source:sources){const auto id=source.record.objectId;live.insert(id);
        if (result.local.bounded && transient(source)) result.local.bounded = false;
        result.erase.active|=source.presentationEraseActive;
        auto found=entries_.find(id);
        if(found==entries_.end()){
            if(ordinal<previousCount)result.unchangedPrefix=false;
            include(source);
            compareImage(source, ordinal);
            result.erase.continuous=false;
            entries_.emplace(id,Entry{RenderGroup{{id,1},{}},source,ordinal,resourceEpoch});
            result.contributions.push_back({id,std::nullopt,VisualContribution{source.record.worldBounds,source.contributesPixels,false}});
        }else{
            auto& old=found->second;const auto& a=old.source.record;const auto& b=source.record;
            if (result.local.bounded &&
                (old.ordinal < previousEnd || transient(old.source) || old.source.colorMode != source.colorMode ||
                 ((a.visualBounds != b.visualBounds || a.geometryBounds != b.geometryBounds) &&
                  (!std::holds_alternative<ImageReferenceCommand>(source.command) ||
                   !std::holds_alternative<ImageReferenceCommand>(old.source.command)))))
                result.local.bounded = false;
            previousEnd = old.ordinal + 1;
            const RenderGroupChange change{
                a.kind!=b.kind||a.kindVersion!=b.kindVersion||a.content!=b.content||
                    !internal::samePaintCommand(old.source.command,source.command)||!internal::samePaintLayout(a.textLayout,b.textLayout),
                a.transform!=b.transform,clip_!=clip,a.properties!=b.properties||a.eraseMasks!=b.eraseMasks||!internal::samePaintGeometry(a.derivedGeometry,b.derivedGeometry),
                old.ordinal!=ordinal||a.placement!=b.placement||old.source.contributesPixels!=source.contributesPixels,
                old.resourceInvalid||old.resourceEpoch!=resourceEpoch||a.directDependencies!=b.directDependencies,
                old.source.geometryChunked!=source.geometryChunked ||
                    old.source.geometryChunkIndices!=source.geometryChunkIndices};
            if (result.unchangedPrefix && (transient(old.source) || transient(source) ||
                old.source.colorMode!=source.colorMode || a.visualBounds!=b.visualBounds ||
                a.geometryBounds!=b.geometryBounds || a.referenceGeometryDigest!=b.referenceGeometryDigest ||
                a.hierarchyOrder!=b.hierarchyOrder)) result.unchangedPrefix=false;
            if(change.content||change.transform||change.clip||change.effect||change.order||change.resource||change.geometry||a.worldBounds!=b.worldBounds){
                result.unchangedPrefix=false;
                if (change.content || change.transform || change.effect || change.geometry ||
                    change.resource || a.worldBounds != b.worldBounds ||
                    old.source.contributesPixels != source.contributesPixels || a.placement != b.placement) {
                    include(old.source);
                    include(source);
                }
                result.erase.continuous=false;
                result.contributions.push_back({id,VisualContribution{a.worldBounds,old.source.contributesPixels,false},VisualContribution{b.worldBounds,source.contributesPixels,false}});
                if (trackLocalDamage && result.maskEdits.size() < Update::maxMaskEdits &&
                    change.effect && !change.content && !change.transform && !change.clip &&
                    !change.order && !change.resource && !change.geometry &&
                    a.worldBounds == b.worldBounds && a.visualBounds == b.visualBounds &&
                    a.geometryBounds == b.geometryBounds && a.properties == b.properties &&
                    internal::samePaintGeometry(a.derivedGeometry,b.derivedGeometry) &&
                    std::holds_alternative<CompactStrokeReferenceCommand>(source.command))
                    result.maskEdits.push_back(ordinal);
                old.group.apply(change);
            }
            if (result.erase.continuous) {
                const bool shareable = old.source.presentationEraseActive && source.presentationEraseActive &&
                    old.source.presentationOpacity == source.presentationOpacity && !source.presentationEraseMasks.empty();
                if (!(shareable && sharedPose == b.transform &&
                      sharedFirst == source.presentationEraseFirstSegment &&
                      previousMasks.identity() == old.source.presentationEraseMasks.identity() &&
                      currentMasks.identity() == source.presentationEraseMasks.identity())) {
                    result.erase.continuous = appendEraseDamage(result.erase, old.source, source);
                    if (shareable && result.erase.continuous) {
                        sharedPose = b.transform;
                        sharedFirst = source.presentationEraseFirstSegment;
                        previousMasks = old.source.presentationEraseMasks;
                        currentMasks = source.presentationEraseMasks;
                    }
                }
            }
            // Rebind equal values too: the retained source must be the one
            // whose immutable allocation is covered by this frame's leases.
            old.source=source;
            old.ordinal=ordinal;old.resourceEpoch=resourceEpoch;old.resourceInvalid=false;
        }
        ++ordinal;
    }
    for(auto it=entries_.begin();it!=entries_.end();)if(!live.contains(it->first)){
        if (result.local.bounded && transient(it->second.source)) result.local.bounded = false;
        include(it->second.source);
        compareImage(it->second.source, it->second.ordinal);
        result.unchangedPrefix=false;
        result.erase.continuous=false;
        result.contributions.push_back({it->first,VisualContribution{it->second.source.record.worldBounds,it->second.source.contributesPixels,false},std::nullopt});
        it=entries_.erase(it);
    }else ++it;
    if (!result.local.bounded || footprints != 1) result.local.repeatedImage.reset();
    if (result.local.bounded && result.local.imageOnly && footprints == 1) {
        // One created or removed image can shift every higher ordinal. All
        // surviving inputs and their relative order have been checked above.
        std::erase_if(result.contributions, [](const auto& delta) { return delta.before && delta.after; });
    }
    result.appendedOnly=result.unchangedPrefix && sources.size()>previousCount;
    result.unchangedPrefix &= sources.size()<=previousCount+1;
    clip_=clip;return result;
}
bool RenderGroupManager::invalidateImages(std::span<const foundation::ObjectId> ids) noexcept {
    bool changed = false;
    for (auto& [_, entry] : entries_) {
        const auto* image = std::get_if<ImageReferenceCommand>(&entry.source.command);
        if (!image || std::find(ids.begin(), ids.end(), image->content.get().resource_id.value) == ids.end())
            continue;
        // Force this group's resource comparison on the next admitted plan.
        entry.resourceInvalid = true;
        changed = true;
    }
    return changed;
}

const RenderGroup* RenderGroupManager::find(foundation::ObjectId id)const noexcept {
    const auto found=entries_.find(id);return found==entries_.end()?nullptr:&found->second.group;
}
}
