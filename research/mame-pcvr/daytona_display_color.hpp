// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
namespace model2vr_mame {
// MAME's monitor palette (after its gamma table), tile pixels and F11 ink
// are display RGB. The compositor interprets a plain UNORM swapchain as
// linear; only this fallback needs explicit decoding. Alpha is not color.
inline const std::array<std::uint8_t,256>& DaytonaSrgbToLinear8() noexcept {
    static const auto table=[](){
        std::array<std::uint8_t,256> result{};
        for(unsigned i=0;i<result.size();++i){
            const double x=double(i)/255;
            const double y=x<=0.04045?x/12.92:std::pow((x+0.055)/1.055,2.4);
            result[i]=static_cast<std::uint8_t>(std::lround(y*255));
        }
        return result;
    }();
    return table;
}
inline void DaytonaDecodeMenuRgb(std::vector<std::uint8_t>& rgba) noexcept {
    const auto& table=DaytonaSrgbToLinear8();
    for(std::size_t i=0;i+3<rgba.size();i+=4){
        for(unsigned j=0;j<3;++j)rgba[i+j]=table[rgba[i+j]];
    }
}
}
