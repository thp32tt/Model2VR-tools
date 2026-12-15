// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_xr_resolution.hpp"
#include <iostream>
#include <limits>

using namespace model2vr_mame;
namespace {
XrViewConfigurationView Eye(unsigned w,unsigned h){
    XrViewConfigurationView v{};v.type=XR_TYPE_VIEW_CONFIGURATION_VIEW;
    v.recommendedImageRectWidth=v.maxImageRectWidth=w;
    v.recommendedImageRectHeight=v.maxImageRectHeight=h;
    v.recommendedSwapchainSampleCount=v.maxSwapchainSampleCount=1;
    return v;
}
}
int main(){
    XrSystemGraphicsProperties limits{};limits.maxSwapchainImageWidth=limits.maxSwapchainImageHeight=8192;
    DaytonaXrEyePlans out{};
    std::array<XrViewConfigurationView,2> input{Eye(2496,2688),Eye(2600,2752)};
    int calls=0,bad=0,cancel=0,checks=0;
    auto enumerate=[&](std::uint32_t cap,std::uint32_t* n,XrViewConfigurationView* data){
        ++calls;
        if(cap==0){if(data||bad==1)return XR_ERROR_RUNTIME_FAILURE;*n=bad==2?1:2;return XR_SUCCESS;}
        if(cap!=2||!data||data[0].type!=XR_TYPE_VIEW_CONFIGURATION_VIEW||
           data[1].type!=XR_TYPE_VIEW_CONFIGURATION_VIEW||data[0].next||data[1].next||bad==3)return XR_ERROR_RUNTIME_FAILURE;
        *n=bad==4?1:2;data[0]=input[0];data[1]=input[1];return XR_SUCCESS;
    };
    auto query=[&]{
        calls=checks=0;
        return DaytonaXrQueryEyePlans(enumerate,[&]{return ++checks!=cancel;},limits,4096,out);
    };
    auto clear=[&]{for(const auto& p:out)if(p.width||p.height||p.requestedWidth||p.requestedHeight)return false;return true;};
    if(!query()||calls!=2||out[0].width!=2496||out[0].height!=2688||
       out[1].width!=2600||out[1].height!=2752||out[0].limited()||out[1].limited())return 1;
    input={Eye(5120,3200),Eye(3000,4800)};
    if(!query()||calls!=2||out[0].width!=4096||out[0].height!=2560||out[0].requestedWidth!=5120||
       out[1].width!=2560||out[1].height!=4096||!out[0].limited()||!out[1].limited())return 2;
    limits.maxSwapchainImageWidth=128;limits.maxSwapchainImageHeight=128;
    input={Eye(160,96),Eye(96,160)};
    if(!query()||out[0].width!=128||out[0].height!=77||out[1].width!=77||out[1].height!=128)return 3;
    for(int i=1;i<=4;i++){bad=i;if(query()||!clear()||calls!=(i<=2?1:2))return 4;}
    bad=0;
    for(int i=1;i<=3;i++){cancel=i;if(query()||!clear()||calls!=i-1)return 5;}
    cancel=0;
    const auto huge=std::numeric_limits<std::uint32_t>::max();
    for(int i=0;i<8;i++){
        input[1]=Eye(100,100);if(!query())return 6;
        auto& v=input[1];
        switch(i){
        case 0: v.type=XR_TYPE_UNKNOWN;break;
        case 1: v.maxImageRectHeight=99;break;
        case 2: v.maxImageRectWidth=99;break;
        case 3: v.recommendedImageRectHeight=0;break;
        case 4: v.recommendedSwapchainSampleCount=0;break;
        case 5: v.maxSwapchainSampleCount=0;break;
        case 6: v=Eye(huge,1);break;
        case 7: v=Eye(1,huge);break;
        }
        if(query()||!clear())return 7;
    }
    input={Eye(huge,huge-1),Eye(1,1)};
    if(!query()||out[0].width!=128||out[0].height!=128||out[1].height!=1)return 8;
    limits.maxSwapchainImageWidth=0;
    if(query()||!clear())return 9;
    std::uint32_t rng=4171;
    auto random=[&](){rng=rng*1664525u+1013904223u;return (rng%16000)+500;};
    for(int i=0;i<65536;i++){
        limits.maxSwapchainImageWidth=random();limits.maxSwapchainImageHeight=random();
        for(auto& v:input){auto w=random();auto h=random();v=Eye(w,h);}
        if(!query()||calls!=2)return 10;
        for(auto& p:out){
            auto mw=std::min({limits.maxSwapchainImageWidth,p.requestedWidth,4096u});
            auto mh=std::min({limits.maxSwapchainImageHeight,p.requestedHeight,4096u});
            if(p.width>mw||p.height>mh||(p.width!=mw&&p.height!=mh))return 11;
            auto cross=std::int64_t(p.width)*p.requestedHeight-std::int64_t(p.height)*p.requestedWidth;
            if(2*(cross<0?-cross:cross)>std::max(p.requestedWidth,p.requestedHeight))return 12;
        }
    }
    std::cout<<"PASS 65536 fresh OpenXR mock sessions; asymmetric, changing, bounded and rejected recommendations, no hardware\n";
}
