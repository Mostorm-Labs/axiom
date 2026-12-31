#pragma once
#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <vector>

namespace canvas::render::internal {
struct TemporaryLayoutRect final {
    float left, top, right, bottom;
    bool operator==(const TemporaryLayoutRect&) const = default;
};
struct TemporaryLabelRequest final {
    float x, y, width, height;
    bool cursor;
};
inline bool temporaryRectsIntersect(const TemporaryLayoutRect& a,const TemporaryLayoutRect& b) noexcept {
    return a.left<b.right && a.right>b.left && a.top<b.bottom && a.bottom>b.top;
}
// Screen-space only. Deterministic input order and candidates keep repeated
// frames stable. Marks remain visible if a crowded viewport has no label slot.
inline std::vector<std::optional<TemporaryLayoutRect>> placeTemporaryLabels(
    std::span<const TemporaryLabelRequest> requests,std::span<const TemporaryLayoutRect> tips,
    float viewportWidth,float viewportHeight) {
    std::vector<std::optional<TemporaryLayoutRect>> result;
    std::vector<TemporaryLayoutRect> placed;
    result.reserve(requests.size());placed.reserve(requests.size());
    for (const auto& request : requests) {
        if (!std::isfinite(request.x) || !std::isfinite(request.y) || !std::isfinite(request.width) ||
            !std::isfinite(request.height) || !std::isfinite(viewportWidth) || !std::isfinite(viewportHeight) ||
            viewportWidth<=0 || viewportHeight<=0) {
            result.push_back({});continue;
        }
        const float width=std::min(viewportWidth,std::max(1.0F,request.width));
        const float height=std::min(viewportHeight,std::max(1.0F,request.height));
        const auto candidate=[&](float x,float y)->std::optional<TemporaryLayoutRect> {
            x=std::clamp(x,0.0F,std::max(0.0F,viewportWidth-width));
            y=std::clamp(y,0.0F,std::max(0.0F,viewportHeight-height));
            const TemporaryLayoutRect box{x,y,x+width,y+height};
            const TemporaryLayoutRect padded{x-2,y-2,x+width+2,y+height+2};
            for (const auto& tip:tips) if (temporaryRectsIntersect(padded,tip)) return {};
            for (const auto& prior:placed) if (temporaryRectsIntersect(padded,prior)) return {};
            return box;
        };
        std::optional<TemporaryLayoutRect> chosen;
        const auto tryAt=[&](float x,float y){if(!chosen)chosen=candidate(x,y);};
        const float x=request.x,y=request.y,gap=4;
        if (request.cursor) {
            tryAt(x+20,y+8);tryAt(x-width-6,y+8);tryAt(x+20,y-height-6);tryAt(x-width-6,y-height-6);
        } else {
            tryAt(x,y-height-gap);tryAt(x,y+gap);tryAt(x-width-gap,y-height-gap);tryAt(x+gap,y+gap);
        }
        for (unsigned ring=1;!chosen && ring<=32;++ring) {
            const float offset=static_cast<float>(ring)*(height+gap);
            tryAt(x+20,y+8+offset);tryAt(x-width-6,y+8+offset);
            tryAt(x+20,y-height-6-offset);tryAt(x-width-6,y-height-6-offset);
        }
        result.push_back(chosen);
        if(chosen)placed.push_back(*chosen);
    }
    return result;
}
}
