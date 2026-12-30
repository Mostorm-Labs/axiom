#include "canvas/ink/laser_trail.hpp"
#include <stdexcept>

namespace {
void checkShortLaserContacts() {
    canvas::ink::LaserTrail trails;
    canvas::foundation::InkBrushConfig config;
    config.family = canvas::foundation::InkFamily::kLaser;
    config.laserFadeMs = 4000;
    for (unsigned id = 1; id <= 16; ++id)
        if (!trails.begin(id, config)) throw std::runtime_error("held laser contact rejected");
    if (trails.begin(17, config)) throw std::runtime_error("too many concurrent contacts");
    trails.clear();

    // Five short gestures per second overlap in the four-second fade.
    for (unsigned id = 1; id <= 20; ++id) {
        const auto t = 200'000'000ULL * id;
        if (!trails.begin(id, config) || !trails.append(id, id, 10, t) ||
            !trails.append(id, id, 20, t + 10'000'000) || !trails.end(id))
            throw std::runtime_error("a fading trail blocked the next short contact");
    }
    if (trails.sample(1, 4'100'000'000ULL).points.size() != 2 ||
        trails.sample(20, 4'100'000'000ULL).points.size() != 2)
        throw std::runtime_error("reused a visible trail");
    trails.tick(4'210'000'000ULL);
    if (trails.trails().contains(1) || !trails.trails().contains(2))
        throw std::runtime_error("short trail lost its individual fade time");
    trails.tick(8'010'000'000ULL);
    if (!trails.trails().empty()) throw std::runtime_error("expired short trails retained");

    // Fading contacts are still charged. They cannot grow without bound
    // even when no animation tick arrives between gestures.
    unsigned n = 0;
    while (n < 1024 && trails.begin(n + 1, config)) {
        ++n;
        for (unsigned p = 0; p < 32; ++p)
            if (!trails.append(n, p, n, p)) throw std::runtime_error("accepted contact lost points");
        trails.end(n);
    }
    if (n <= 16 || n > 512 || trails.retainedCount() > 16 * 1024)
        throw std::runtime_error("short trails exceeded the retained point budget");
}
}

int main(){
    checkShortLaserContacts();
    canvas::ink::LaserTrail trail;
    canvas::foundation::InkBrushConfig config;config.family=canvas::foundation::InkFamily::kLaser;
    if(!trail.begin(1,config)||!trail.append(1,10,20,1'000'000)||trail.activeCount()!=1)throw std::runtime_error("laser begin");
    for(unsigned i=0;i<8192;++i)if(!trail.append(1,i*2.,20,1'000'000+i*1'000'000ULL))throw std::runtime_error("laser append");
    if(trail.retainedCount()>1024)throw std::runtime_error("unbounded laser");
    if(!trail.tick(10'000'000'000ULL)||trail.activeCount()!=0)throw std::runtime_error("laser must fade without input");
    if(!trail.append(1,90,20,11'000'000'000ULL))throw std::runtime_error("idle held contact lost");
    if(!trail.end(1)||!trail.tick(12'000'000'000ULL)||trail.trails().contains(1))throw std::runtime_error("ended contact retained");
    config.laserFadeMs=600;config.laserTailLength=1000;
    if(!trail.begin(2,config)||!trail.append(2,0,0,1'000'000'000)||!trail.append(2,80,0,1'200'000'000))throw std::runtime_error("gradient fixture");
    auto sampled=trail.sample(2,1'300'000'000);
    if(sampled.points.size()!=2||sampled.points.front().opacity>=sampled.points.back().opacity||sampled.points.front().width>=sampled.points.back().width)throw std::runtime_error("point ages not preserved");
    (void)trail.tick(1'650'000'000);sampled=trail.sample(2,1'650'000'000);
    if(sampled.points.empty()||sampled.points.front().x<=0||sampled.points.front().opacity!=0)throw std::runtime_error("tail cutoff did not retreat continuously");
    if(!trail.begin(4, config)||!trail.append(4, 0, 0, 2'000'000'000)||
        !trail.append(4, 40, 0, 2'001'000'000)||!trail.append(4, 80, 0, 2'002'000'000))
        throw std::runtime_error("short fast trail fixture");
    const auto quick=trail.sample(4,2'002'000'000);
    if(quick.points.size()!=3||quick.points.front().width>config.size*.3||
        quick.points[1].width<=quick.points[0].width||quick.points[1].width>=quick.points[2].width||
        quick.points.back().width!=config.size)
        throw std::runtime_error("fast short trail needs a fine tail and full-width tip");

    config.size = 9;
    if (!trail.begin(3, config) || !trail.append(3, 0, 0, 2'000'000'000) ||
        !trail.append(3, 120, 0, 2'100'000'000) || !trail.append(3, 120, 100, 2'200'000'000))
        throw std::runtime_error("sparse corner fixture");
    const auto corner = canvas::ink::tessellateFadingTrail(trail.sample(3, 2'250'000'000), 2);
    if (corner.size() <= 3 || corner.back().x != 120 || corner.back().y != 100)
        throw std::runtime_error("corner must be rounded up to the confirmed tip");
    for (std::size_t i = 1; i < corner.size(); ++i) {
        if (corner[i].x < corner[i - 1].x || corner[i].y < corner[i - 1].y ||
            corner[i].opacity < corner[i - 1].opacity || corner[i].width < corner[i - 1].width)
            throw std::runtime_error("rounded corner distorted path bounds or fade");
    }

    canvas::ink::FadingTrailPreview dense;
    dense.cornerReach = 54;
    for (unsigned i = 0; i < 1024; ++i)
        dense.points.push_back({i * 10., i % 2 ? 12. : 0., 9, 1});
    const auto tessellated = canvas::ink::tessellateFadingTrail(dense, 8);
    if (tessellated.size() <= dense.points.size() || tessellated.size() > 3072 ||
        tessellated.back().x != dense.points.back().x || tessellated.back().y != dense.points.back().y)
        throw std::runtime_error("dense turn tessellation must remain bounded and retain the tip");
}
