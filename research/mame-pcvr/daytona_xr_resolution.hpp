// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <openxr/openxr.h>
#include <algorithm>
#include <array>
#include <cstdint>

namespace model2vr_mame {
// The active OpenXR runtime supplies *render* recommendations, not a
// desktop, encoded stream, lens panel or hard-coded headset resolution.
struct DaytonaXrEyePlan {
    std::uint32_t requestedWidth=0,requestedHeight=0,width=0,height=0;
    bool limited() const {return width!=requestedWidth||height!=requestedHeight;}
};
using DaytonaXrEyePlans=std::array<DaytonaXrEyePlan,2>;

inline bool DaytonaXrEyeExtent(const XrViewConfigurationView& v,const XrSystemGraphicsProperties& limits,
                               unsigned cap,unsigned& w,unsigned& h) noexcept {
    w=h=0;
    const auto rw=v.recommendedImageRectWidth,rh=v.recommendedImageRectHeight;
    if(v.type!=XR_TYPE_VIEW_CONFIGURATION_VIEW||!rw||!rh||rw>v.maxImageRectWidth||rh>v.maxImageRectHeight||
       !v.recommendedSwapchainSampleCount||v.recommendedSwapchainSampleCount>v.maxSwapchainSampleCount)return false;
    const auto mw=std::min({rw,limits.maxSwapchainImageWidth,cap});
    const auto mh=std::min({rh,limits.maxSwapchainImageHeight,cap});
    if(!mw||!mh)return false;
    // Bound one uniform scale by both axes; round its other dimension to
    // nearest pixel. Unsigned 32x32 products and half-divisor fit uint64_t.
    using Wide=std::uint64_t;
    auto width=mw,height=mh;
    if(Wide(mw)*rh<=Wide(mh)*rw)height=static_cast<unsigned>((Wide(mw)*rh+rw/2)/rw);
    else width=static_cast<unsigned>((Wide(mh)*rw+rh/2)/rh);
    if(!width||!height||width>mw||height>mh)return false;
    w=width;h=height;return true;
}

// A fresh count + data query on each session/target creation. No static
// preset cache and no replacement of an in-flight swapchain on focus loss.
template<class Enumerate,class Proceed>
bool DaytonaXrQueryEyePlans(Enumerate enumerate,Proceed proceed,const XrSystemGraphicsProperties& limits,
                            unsigned cap,DaytonaXrEyePlans& out) {
    out={};std::uint32_t count=0;
    if(!proceed()||enumerate(0,&count,nullptr)!=XR_SUCCESS||count!=2)return false;
    std::array<XrViewConfigurationView,2> views{};
    for(auto& view:views)view.type=XR_TYPE_VIEW_CONFIGURATION_VIEW;
    count=0;
    if(!proceed()||enumerate(2,&count,views.data())!=XR_SUCCESS||count!=2||!proceed())return false;
    DaytonaXrEyePlans plans{};
    for(unsigned e=0;e<2;++e){
        const auto& view=views[e];
        auto& p=plans[e];
        p.requestedWidth=view.recommendedImageRectWidth;p.requestedHeight=view.recommendedImageRectHeight;
        if(!DaytonaXrEyeExtent(view,limits,cap,p.width,p.height))return false;
    }
    out=plans;return true;
}
} // namespace model2vr_mame
