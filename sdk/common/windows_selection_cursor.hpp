#pragma once
#include <array>
#include <cmath>
#include <windows.h>

namespace canvas::sdk {
// The two Windows hosts consume the same view-local hit result. Windows has
// standard resize cursors but no curved, double-ended rotation arrow.
inline void setSelectionCursor(unsigned code) noexcept {
    static constexpr unsigned ids[]{32512,32644,32642,32645,32643};
    if (code < 5 || code > 12) {
        SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(ids[code<5 ? code : 0])));
        return;
    }
    struct Cursors {
        HCURSOR items[8]{};
        ~Cursors() { for (auto item:items) if (item) DestroyCursor(item); }
    };
    static thread_local Cursors turns;
    auto& cursor=turns.items[code-5];
    if (!cursor) {
        constexpr int size=32;
        std::array<unsigned char, size*size/8> mask{}, color{};
        mask.fill(0xff);
        // Rotate the upper-right corner design into the requested octant.
        const double angle=((code-4)%8)*0.7853981633974483;
        const double c=std::cos(angle), s=std::sin(angle);
        for (int y=0;y<size;++y) for (int x=0;x<size;++x) {
            const double u=(x-15.5)*c+(y-15.5)*s+16;
            const double v=(y-15.5)*c-(x-15.5)*s+16;
            // Quarter circle centered at (10,22), with straight tangents at both ends.
            double distance=u>=10 && v<=22 ? std::abs(std::hypot(u-10,v-22)-11) : size;
            const auto segment=[&](double x0,double y0,double dx,double dy) {
                const double projection=((u-x0)*dx+(v-y0)*dy)/(dx*dx+dy*dy);
                const double t=projection<0 ? 0 : projection>1 ? 1 : projection;
                const double d=std::hypot(u-x0-t*dx,v-y0-t*dy);
                if (d<distance) distance=d;
            };
            segment(5,11,5,0);
            segment(21,27,0,-5);
            for (int sign:{-1,1}) {
                segment(5,11,4,sign*4);
                segment(21,27,sign*4,-4);
            }
            const auto n=(y*size+x)/8, bit=128>>(x%8);
            if (distance <= 2.1) {
                mask[n] &= static_cast<unsigned char>(~bit);
                if (distance > 1.05) color[n] |= static_cast<unsigned char>(bit);
            }
        }
        cursor=CreateCursor(nullptr,16,16,size,size,mask.data(),color.data());
    }
    SetCursor(cursor ? cursor : LoadCursorW(nullptr,MAKEINTRESOURCEW(32512)));
}
} // namespace canvas::sdk
