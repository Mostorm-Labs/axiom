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
        const double angle=(code-5)*0.7853981633974483;
        const double c=std::cos(angle), s=std::sin(angle);
        for (int y=0;y<size;++y) for (int x=0;x<size;++x) {
            const double u=(x-15.5)*c+(y-15.5)*s+16;
            const double v=std::abs((y-15.5)*c-(x-15.5)*s);
            const auto segment=[&](double dx,double dy) {
                const double projection=((u-11)*dx+(v-11)*dy)/(dx*dx+dy*dy);
                const double t=projection<0 ? 0 : projection>1 ? 1 : projection;
                return std::hypot(u-11-t*dx,v-11-t*dy);
            };
            double distance=std::abs(std::hypot(u-4,v)-13);
            if (u < 11) distance=std::hypot(u-11,v-11);
            for (double d:{segment(7,1),segment(2.5,-6.5)}) if (d<distance) distance=d;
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
