#include "canvas/scene/derived_geometry.hpp"
#include "canvas/scene/bounds_system.hpp"
#include "canvas/scene/connector_router.hpp"
#include "canvas/scene/hierarchy_geometry.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
namespace canvas::scene {
DerivedGeometry deriveGeometry(const semantic::ObjectRecord&r) noexcept { if(const auto* section=std::get_if<semantic::SectionContent>(&r.content)) { const auto& b=section->boundary; return SectionBoundaryGeometry{{static_cast<float>(b.x),static_cast<float>(b.y),static_cast<float>(b.x+b.width),static_cast<float>(b.y+b.height)},static_cast<float>(sectionTitleHeight(*section))}; } if(const auto*s=std::get_if<semantic::ShapeContent>(&r.content)) if(r.kind==semantic::ObjectKind::kShape&&(r.kind_version==2U || r.kind_version==3U)) if(auto g=triangleGeometry(*s)) return *g; if(r.kind==semantic::ObjectKind::kConnector&&(r.kind_version==1U || r.kind_version==2U)) if(auto g=connectorGeometry(r)) return *g; return {}; }
std::optional<TriangleGeometry> triangleGeometry(const semantic::ShapeContent& s) noexcept {
 if(!std::isfinite(s.width)||!std::isfinite(s.height)||s.width<=0||s.height<=0||s.shape_kind!=3U)return std::nullopt;
 return TriangleGeometry{{static_cast<float>(s.width/2),0},{static_cast<float>(s.width),static_cast<float>(s.height)},{0,static_cast<float>(s.height)},{0,0,static_cast<float>(s.width),static_cast<float>(s.height)}};
}
std::optional<ConnectorGeometry> connectorGeometry(const semantic::ObjectRecord& record,
    const std::vector<semantic::ObjectRecord>& obstacles, bool defer) noexcept {
 if (!std::holds_alternative<semantic::ConnectorContent>(record.content)) return std::nullopt;
 ConnectorRouteJob job(record, obstacles);
 if (defer && std::get<semantic::ConnectorContent>(record.content).routing == semantic::ConnectorRouting::kOrthogonal) {
     (void)job.advance();
     auto partial=job.result();
     if(partial.status==runtime::ConnectorRouteStatus::kPending&&partial.route.empty())
         partial.route={partial.start,partial.end};
     return partial;
 }
 while (job.advance() == runtime::ConnectorRouteStatus::kPending) {}
 return job.result();
}
std::optional<ConnectorGeometry> connectorGeometry(const semantic::ConnectorContent& content,
                                                   const semantic::PropertyBag& properties) noexcept {
 semantic::ObjectRecord record{}; record.kind=semantic::ObjectKind::kConnector;
 record.kind_version=semantic::connectorKindVersion(content.routing); record.properties=properties; record.content=content;
 return connectorGeometry(record);
}
float distanceToSegment(foundation::WorldPoint p,foundation::WorldPoint a,foundation::WorldPoint b) noexcept {const float dx=b.x-a.x,dy=b.y-a.y;const float d=dx*dx+dy*dy;if(d<=0)return std::hypot(p.x-a.x,p.y-a.y);const float t=std::clamp(((p.x-a.x)*dx+(p.y-a.y)*dy)/d,0.0F,1.0F);return std::hypot(p.x-(a.x+t*dx),p.y-(a.y+t*dy));}
bool pointInTriangle(foundation::WorldPoint p,const TriangleGeometry&g,float tol) noexcept {auto cross=[](auto a,auto b,auto p){return (b.x-a.x)*(p.y-a.y)-(b.y-a.y)*(p.x-a.x);};const float c1=cross(g.top,g.right,p),c2=cross(g.right,g.left,p),c3=cross(g.left,g.top,p);const bool pos=c1>=-tol&&c2>=-tol&&c3>=-tol,neg=c1<=tol&&c2<=tol&&c3<=tol;return pos||neg;}
bool pointOnConnector(foundation::WorldPoint p,const ConnectorGeometry&g,float tolerance) noexcept { if (g.route.empty()) return distanceToSegment(p,g.start,g.end)<=tolerance; for (std::size_t i=1;i<g.route.size();++i) if (distanceToSegment(p,g.route[i-1],g.route[i])<=tolerance) return true; return false; }
foundation::WorldPoint connectorMiddlePoint(const ConnectorGeometry& g) noexcept {
    if (g.curved && g.route.size() > 2) return g.route[g.route.size() / 2];
    return {static_cast<float>((static_cast<double>(g.start.x) + g.end.x) / 2),
            static_cast<float>((static_cast<double>(g.start.y) + g.end.y) / 2)};
}
std::optional<ConnectorGeometry> stagedConnectorRoute(const semantic::ObjectRecord& connector,
                                                      std::vector<semantic::ObjectRecord> graph,
                                                      bool defer) {
    const auto match = [&](const auto& object) { return object.id == connector.id; };
    const auto before = std::find_if(graph.begin(), graph.end(), match);
    if (before == graph.end())
        graph.push_back(connector);
    else
        *before = connector;
    auto world = projectWorldObjects(graph);
    const auto found = std::find_if(world.begin(), world.end(), match);
    return found == world.end() ? std::nullopt : connectorGeometry(*found, world, defer);
}
double connectorAnchorInsetFraction(double boardLength, double localLength, bool bentArrow) noexcept {
    if (boardLength<=0 || localLength<=0) return 0;
    const double gap=std::min(connectorTipGap/boardLength,0.25);
    if (!bentArrow) return gap;
    // The inset is in board units. Arrow and fillet are connector-local.
    const double spare=(localLength-connectorNominalArrowLength-connectorBendClearance)/localLength;
    return std::clamp(spare,std::min(1./boardLength,gap),gap);
}
ConnectorGeometry connectorDisplayRoute(const semantic::ObjectRecord& object, ConnectorGeometry g) {
    const auto* content = std::get_if<semantic::ConnectorContent>(&object.content);
    if (!content || g.route.size() < 2)
        return g;
    const auto trim = [&](foundation::WorldPoint anchor,
                          foundation::WorldPoint next,
                          const semantic::ConnectorEndpoint& e, bool arrow) {
        if (!std::holds_alternative<semantic::AttachedEndpoint>(e.value))
            return anchor;
        const double dx = next.x - anchor.x, dy = next.y - anchor.y;
        const auto& t = object.transform;
        const double length = std::hypot(t.a * dx + t.c * dy, t.b * dx + t.d * dy);
        const double fraction=connectorAnchorInsetFraction(length,std::hypot(dx,dy),arrow && g.route.size()>2);
        return foundation::WorldPoint{float(anchor.x + dx * fraction),
                                      float(anchor.y + dy * fraction)};
    };
    using Marker = semantic::ConnectorDecorationValue;
    const auto first = trim(g.start, g.route[1], content->start, !g.curved && g.marker(true) != Marker::kNone);
    const auto last = trim(g.end, g.route[g.route.size() - 2], content->end, !g.curved && g.marker(false) != Marker::kNone);
    g.route.front() = first;
    g.route.back() = last;
    return g;
}
double connectorArrowLength(double segmentLength, std::size_t vertices, bool twoArrows) noexcept {
    if (vertices<=2) return std::min(connectorNominalArrowLength,segmentLength/(twoArrows?3.:2.));
    // A long shaft on the other side of the bend needn't share half its
    // landing with the head. In a very short landing keep half for the bend.
    return std::min(connectorNominalArrowLength,std::max(segmentLength/2,segmentLength-connectorBendClearance));
}
foundation::WorldPoint connectorShaftVertex(std::span<const foundation::WorldPoint> route,
    std::size_t index, bool startArrow, bool endArrow) noexcept {
    const auto vertex=route[index];
    if (route.size()<2 || !((index==0 && startArrow) || (index+1==route.size() && endArrow)))
        return vertex;
    const auto next=route[index==0 ? 1 : index-1];
    const double dx=double(next.x)-vertex.x, dy=double(next.y)-vertex.y;
    const double length=std::hypot(dx,dy);
    if (length==0) return vertex;
    const double inset=connectorArrowLength(length,route.size(),startArrow && endArrow)/length;
    return {static_cast<float>(vertex.x+dx*inset),static_cast<float>(vertex.y+dy*inset)};
}
ConnectorMarkerGeometry connectorMarkerGeometry(const ConnectorGeometry& g, bool atStart) noexcept {
    using Marker = semantic::ConnectorDecorationValue;
    ConnectorMarkerGeometry result;
    const auto type = g.marker(atStart);
    if (g.status != runtime::ConnectorRouteStatus::kReady ||
        type == Marker::kNone || g.route.size() < 2 || g.markerWidth <= 0) return result;
    const auto tip = atStart ? g.route.front() : g.route.back();
    const auto adjacent = atStart ? g.route[1] : g.route[g.route.size() - 2];
    double dx = static_cast<double>(tip.x) - adjacent.x;
    double dy = static_cast<double>(tip.y) - adjacent.y;
    const double segment = std::hypot(dx, dy);
    if (g.curved) {
        const double chordX = static_cast<double>(g.end.x) - g.start.x;
        const double chordY = static_cast<double>(g.end.y) - g.start.y;
        dx = (atStart ? -chordX : chordX) + 4 * g.bend * chordY;
        dy = (atStart ? -chordY : chordY) - 4 * g.bend * chordX;
    }
    const double tangentLength = std::hypot(dx, dy);
    if (tangentLength <= 0) return result;
    const auto both = g.marker(!atStart) != Marker::kNone;
    const double available = g.curved
        ? std::hypot(static_cast<double>(g.end.x) - g.start.x, static_cast<double>(g.end.y) - g.start.y) / (both ? 3. : 2.)
        : g.route.size() <= 2 ? segment / (both ? 3. : 2.)
                             : std::max(segment / 2, segment - connectorBendClearance);
    double desired = type == Marker::kArrow && !g.curved
        ? std::max(connectorNominalArrowLength, 3 * g.markerWidth) : 3 * g.markerWidth;
    if (type == Marker::kOpenArrow)
        desired = std::max(16.0, 5 * g.markerWidth);
    const double length = std::min(desired, available);
    if (length <= 0) return result;
    const double ux = dx / tangentLength, uy = dy / tangentLength;
    const auto point = [&](double back, double across) {
        return foundation::WorldPoint{static_cast<float>(tip.x - back * ux - across * uy),
                                      static_cast<float>(tip.y - back * uy + across * ux)};
    };
    result.filled = type != Marker::kOpenArrow;
    result.inset = result.filled ? length : 0;
    if (type == Marker::kCircle) {
        result.count = result.points.size();
        for (std::size_t i = 0; i < result.count; ++i) {
            const auto angle = 2 * std::numbers::pi * static_cast<double>(i) / result.count;
            result.points[i] = point(length * (1 - std::cos(angle)) / 2,
                                     length * std::sin(angle) / 2);
        }
    } else if (type == Marker::kDiamond) {
        result.count = 4;
        result.points[0] = tip;
        result.points[1] = point(length / 2, length * .40);
        result.points[2] = point(length, 0);
        result.points[3] = point(length / 2, -length * .40);
    } else {
        result.count = 3;
        result.points[0] = tip;
        result.points[1] = point(length, length / 2);
        result.points[2] = point(length, -length / 2);
        if (!result.filled) std::swap(result.points[0], result.points[1]);
    }
    return result;
}
std::vector<foundation::WorldPoint> connectorShaft(const ConnectorGeometry& g) {
    auto result = g.route;
    const auto trim = [&](double inset) {
        std::size_t i = 1;
        for (; inset > 0 && i < result.size(); ++i) {
            const auto a = result[i - 1], b = result[i];
            const double dx = static_cast<double>(b.x) - a.x, dy = static_cast<double>(b.y) - a.y;
            const double length = std::hypot(dx, dy);
            if (inset < length || i + 1 == result.size()) {
                const double t = length > 0 ? std::min(inset / length, 1.) : 0.;
                result[i - 1] = {static_cast<float>(a.x + t * dx), static_cast<float>(a.y + t * dy)};
                result.erase(result.begin(), result.begin() + static_cast<std::ptrdiff_t>(i - 1));
                return;
            }
            inset -= length;
        }
    };
    trim(connectorMarkerGeometry(g, true).inset);
    std::reverse(result.begin(), result.end());
    trim(connectorMarkerGeometry(g, false).inset);
    std::reverse(result.begin(), result.end());
    return result;
}
ArrowHeadGeometry arrowHead(const ConnectorGeometry& g, bool atStart) noexcept {
    const auto tip = g.route.size() > 1 ? (atStart ? g.route.front() : g.route.back())
                                        : (atStart ? g.start : g.end);
    if (g.marker(atStart) != semantic::ConnectorDecorationValue::kArrow) return {tip, tip, tip};
    const auto geometry = connectorMarkerGeometry(g, atStart);
    return geometry.count == 3
        ? ArrowHeadGeometry{geometry.points[0], geometry.points[1], geometry.points[2]}
        : ArrowHeadGeometry{tip, tip, tip};
}
bool pointOnArrowHead(foundation::WorldPoint p,const ConnectorGeometry& g,float tolerance) noexcept {
    if(g.status!=runtime::ConnectorRouteStatus::kReady)return false;
    for(const bool atStart:{false,true}){
        if(!(atStart?g.arrow_start:g.arrow_end))continue;
        const auto h=arrowHead(g,atStart);
        if(pointInTriangle(p,{h.tip,h.left,h.right,{}},tolerance))return true;
    }
    return false;
}
}
