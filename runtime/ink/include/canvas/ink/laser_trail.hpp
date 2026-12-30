#pragma once
#include "canvas/runtime/ink_brush.hpp"
#include "canvas/ink/transient_trail_geometry.hpp"
#include <algorithm>
#include <unordered_map>
#include <vector>

namespace canvas::ink {
// One bounded temporal owner shared by laser and object-eraser presentation.
// The trail captures paint, width and lifetime for its temporary presentation.
class TransientTrails final {
    static constexpr std::size_t kContactLimit = 16;
    static constexpr std::size_t kPointLimit = 1024;
public:
    struct Point final {double x,y;std::uint64_t time;};
    struct Trail final {
        foundation::InkBrushConfig config;
        std::vector<Point> points;
        double cornerReach = 0;
        bool taperedWidth = false;
        bool contactActive = true;
    };
    bool begin(std::uint64_t id,const foundation::InkBrushConfig& config,
               bool roundCorners=true,bool taperedWidth=true) {
        if(!id||trails_.contains(id)||!foundation::validInkBrushConfig(config)||config.family!=foundation::InkFamily::kLaser)return false;
        // Keep the original 16 full contacts' point budget. Reserve a whole
        // contact until Up, then charge only its retained storage while it
        // fades. A minimum charge bounds even empty trails and their preview
        // records when a burst arrives without an intervening animation tick.
        std::size_t used = 0;
        for (const auto& item : trails_) {
            const auto& trail = item.second;
            used += trail.contactActive ? kPointLimit : std::max<std::size_t>(32, trail.points.capacity());
        }
        if (used + kPointLimit > kContactLimit * kPointLimit) return false;
        // Use the configured width so the curve stays fixed as the trail fades.
        trails_.emplace(id,Trail{config,{},roundCorners ? config.size * 6.0 : 0.0,taperedWidth});return true;
    }
    bool append(std::uint64_t id,double x,double y,std::uint64_t time) {
        const auto it=trails_.find(id);
        if(it==trails_.end()||!std::isfinite(x)||!std::isfinite(y)||!it->second.contactActive)return false;
        auto& t=it->second;
        if(!t.points.empty()&&time<t.points.back().time)return false;
        if (t.points.size() == kPointLimit) t.points.erase(t.points.begin());
        t.points.push_back({x,y,time});
        double length=0;std::size_t keep=t.points.size();
        for(std::size_t i=t.points.size()-1;i>0;--i){length+=std::hypot(t.points[i].x-t.points[i-1].x,t.points[i].y-t.points[i-1].y);if(length>t.config.laserTailLength){keep=t.points.size()-i+1;break;}}
        if (keep < t.points.size()) t.points.erase(t.points.begin(), t.points.end() - keep);
        return true;
    }
    bool end(std::uint64_t id) {
        const auto it=trails_.find(id);if(it==trails_.end())return false;
        it->second.contactActive=false;return true;
    }
    bool tick(std::uint64_t time) {
        const bool had=activeCount()!=0;
        for(auto it=trails_.begin();it!=trails_.end();){auto& t=it->second;
            const auto fade=std::uint64_t(t.config.laserFadeMs)*1'000'000;
            const auto cutoff=time>fade?time-fade:0;
            // Keep one boundary point for continuous interpolation as the old
            // end retreats. An idle held contact survives with no visible points.
            std::size_t expired = 0;
            while (expired + 1 < t.points.size() && t.points[expired + 1].time <= cutoff) ++expired;
            if (expired) t.points.erase(t.points.begin(), t.points.begin() + expired);
            if(!t.points.empty()&&time>=t.points.back().time&&time-t.points.back().time>=fade)t.points.clear();
            if(t.points.empty()&&!t.contactActive)it=trails_.erase(it);else ++it;
        }return had;
    }
    FadingTrailPreview sample(std::uint64_t id,std::uint64_t time)const {
        FadingTrailPreview out;const auto it=trails_.find(id);if(it==trails_.end())return out;
        const auto& t=it->second;const auto fade=std::uint64_t(t.config.laserFadeMs)*1'000'000;
        if(t.points.empty()||!fade)return out;
        const auto cutoff=time>fade?time-fade:0;
        out.cornerReach=t.cornerReach;
        out.points.reserve(t.points.size());double distance=0;
        std::vector<double> offsets;
        if(t.taperedWidth) offsets.reserve(t.points.size());
        for(std::size_t i=t.points.size();i>0;--i){auto p=t.points[i-1];
            const double segment=i<t.points.size()?std::hypot(p.x-t.points[i].x,p.y-t.points[i].y):0.;
            double fraction=0;
            if(p.time<cutoff){
                if(i>=t.points.size()||t.points[i].time<=cutoff)continue;
                fraction=double(cutoff-p.time)/double(t.points[i].time-p.time);
            }
            if(t.taperedWidth&&distance+segment>t.config.laserTailLength&&segment>0)
                fraction=std::max(fraction,1.-(t.config.laserTailLength-distance)/segment);
            if(fraction>0){
                const auto& next=t.points[i];
                p.x=std::lerp(p.x,next.x,fraction);p.y=std::lerp(p.y,next.y,fraction);
                p.time+=static_cast<std::uint64_t>(double(next.time-p.time)*fraction);
            }
            distance+=segment*(t.taperedWidth?1.-fraction:1.);
            const double age=time>=p.time?double(time-p.time)/double(fade):0;
            const double life=std::clamp(1.-age,0.,1.);
            const double spatial=std::clamp(1.-distance/t.config.laserTailLength,0.,1.);
            out.points.push_back({p.x,p.y,static_cast<float>(t.config.size*std::sqrt(life*spatial)),static_cast<float>(life*life*spatial)});
            if(t.taperedWidth){
                out.points.back().width=static_cast<float>(t.config.size*std::sqrt(life));
                offsets.push_back(distance);
                if(fraction>0||spatial<=0)break;
            }
        }
        if(t.taperedWidth&&distance>0){
            // Scale across the visible trail even when a fast gesture never
            // reaches the configured length. Fade short strokes in smoothly.
            const auto span=std::max(distance,t.config.size*2.);
            for(std::size_t i=1;i<out.points.size();++i)
                out.points[i].width*=static_cast<float>(1.-.84*offsets[i]/span);
        }
        std::reverse(out.points.begin(),out.points.end());return out;
    }
    bool cancel(std::uint64_t id){return trails_.erase(id)!=0;}
    void clear(){trails_.clear();}
    std::size_t activeCount()const{std::size_t n=0;for(const auto& [id,t]:trails_){(void)id;n+=!t.points.empty();}return n;}
    std::size_t retainedCount()const{std::size_t count=0;for(const auto& [id,t]:trails_){(void)id;count+=t.points.size();}return count;}
    const auto& trails()const{return trails_;}
private:std::unordered_map<std::uint64_t,Trail> trails_;
};
using LaserTrail=TransientTrails;
}
