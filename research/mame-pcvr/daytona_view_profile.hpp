// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_bridge_abi.h"
#include "daytona_native_path.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <locale>
#include <sstream>
#include <string>
namespace model2vr_mame {
// All calibration parameters are explicit. Do not promote a synthetic
// profile to a real Daytona camera or assume arcade units are metres.
struct DaytonaViewProfile {
    int window=-1;
    std::array<int,4> viewport{};
    std::array<int,2> center{};
    std::array<float,2> focus{};
    std::array<int,3> axes{};
    double units_per_m=0,near_m=0,far_m=0;
    std::array<double,3> origin_source{};
};
// MAME 0.289 model2_v.cpp Window Data (0x03) decodes both the
// viewport and all four centers from signed 12-bit command coordinates.
// Keep negative coordinates and off-center projection; do not impose the
// visible 496x384 screen bounds on the original rasterizer window.
inline bool DaytonaWindowCoordinatesRepresentable(const DaytonaViewProfile& p) noexcept {
    for(int v:p.viewport)if(v< -2048||v>2047)return false;
    for(int v:p.center)if(v< -2048||v>2047)return false;
    return true;
}
inline bool DaytonaWindowKeyValid(const DaytonaViewProfile& p) noexcept {
    return p.window>=0&&p.window<=255&&DaytonaWindowCoordinatesRepresentable(p)&&
        p.viewport[0]<p.viewport[2]&&p.viewport[1]<p.viewport[3];
}
// Shared selection contract for the actual stereo producer and capture checker.
inline bool SameDaytonaView(const DaytonaViewProfile& p,int window,
    const std::array<int,4>& viewport,const std::array<int,2>& center) noexcept {
    return p.window==window&&p.viewport==viewport&&p.center==center;
}
inline bool DaytonaObjectFocusMatches(const DaytonaViewProfile& p,bool object,float fx,float fy) noexcept {
    return object&&fx==p.focus[0]&&fy==p.focus[1];
}
// Exact source-view admission shared by native stereo and the trace checker.
// Other windows are not classified as HUD; incompatible geometry inside the
// chosen key revokes the entire selection, not just that polygon.
enum class DaytonaViewMatch { Absent, Match, Mixed };
inline DaytonaViewMatch DaytonaClassifyView(const DaytonaViewProfile& p,int window,
    const std::array<int,4>& viewport,const std::array<int,2>& center,
    bool object,float fx,float fy) noexcept {
    if(!SameDaytonaView(p,window,viewport,center))return DaytonaViewMatch::Absent;
    return DaytonaObjectFocusMatches(p,object,fx,fy)?DaytonaViewMatch::Match:DaytonaViewMatch::Mixed;
}
inline bool Bounded(double x){return std::isfinite(x)&&std::abs(x)<=1e12;}
inline bool ValidateView(const DaytonaViewProfile& p){
    if(!DaytonaWindowKeyValid(p)||!Bounded(p.focus[0])||!Bounded(p.focus[1])||
       std::abs(p.focus[0])<1e-6||std::abs(p.focus[1])<1e-6||
       !std::isfinite(p.units_per_m)||p.units_per_m<1e-6||p.units_per_m>1e9||
       !std::isfinite(p.near_m)||!std::isfinite(p.far_m)||
       p.near_m<.001||p.far_m<=p.near_m||p.far_m>1e6||p.far_m/p.near_m>1e8)return false;
    for(double v:p.origin_source)if(!Bounded(v))return false;
    unsigned mask=0;
    for(int a:p.axes){
        if(a==0||a< -3||a>3)return false;
        const unsigned bit=1u<<(std::abs(a)-1);
        if(mask&bit)return false;
        mask|=bit;
    }
    return mask==7;
}

// Caller validates the profile once. Keep the original signed source axis,
// origin and units in one mapping shared by real stereo and offline checks.
inline double DaytonaTrackingAxis(const DaytonaViewProfile& p,unsigned axis,double source_value) noexcept {
    const int a=p.axes[axis];
    return (source_value-p.origin_source[static_cast<unsigned>(std::abs(a)-1)])*
        (a>0?1:-1)/p.units_per_m;
}
inline bool DaytonaSourceToTracking(const DaytonaViewProfile& p,const std::array<double,3>& raw,
                                    std::array<double,3>& out) noexcept {
    std::array<double,3> next{};
    for(unsigned k=0;k<3;++k){
        const int a=p.axes[k];
        if(!a||a< -3||a>3||!std::isfinite(p.units_per_m)||p.units_per_m<=0)return false;
        const double source=raw[static_cast<unsigned>(std::abs(a)-1)];
        if(!std::isfinite(source))return false;
        next[k]=DaytonaTrackingAxis(p,k,source);
        if(!Bounded(next[k]))return false;
    }
    out=next;return true;
}
// Nominal (zero head pose) forward depth uses -tracking Z, just as the
// projection does. The interval is aggregate evidence, not actual eye-space
// depth, visibility, a measured physical camera, or a calibration pass.
inline bool DaytonaNominalDepthRange(const DaytonaViewProfile& p,double lo,double hi,
                                     std::array<double,2>& out) noexcept {
    if(!ValidateView(p)||!std::isfinite(lo)||!std::isfinite(hi)||lo>hi)return false;
    const double a=-DaytonaTrackingAxis(p,2,lo),b=-DaytonaTrackingAxis(p,2,hi);
    if(!Bounded(a)||!Bounded(b))return false;
    out={std::min(a,b),std::max(a,b)};return true;
}

inline DaytonaViewProfile ConvertDaytonaBridgeProfile(const DaytonaBridgeProfile& p){
    DaytonaViewProfile out;
    out.window=p.window;std::copy_n(p.viewport,4,out.viewport.begin());
    std::copy_n(p.center,2,out.center.begin());
    std::copy_n(p.focus,2,out.focus.begin());
    std::copy_n(p.axes,3,out.axes.begin());out.units_per_m=p.units_per_m;
    out.near_m=p.near_m;out.far_m=p.far_m;return out;
}
inline DaytonaViewProfile ConvertDaytonaBridgeCalibration(const DaytonaBridgeCalibration& c){
    auto out=ConvertDaytonaBridgeProfile(c.base);
    std::copy_n(c.origin_source,3,out.origin_source.begin());return out;
}
inline bool ValidateBridgeCalibration(const DaytonaBridgeCalibration& c){
    return c.size==sizeof(c)&&c.version==DAYTONA_BRIDGE_CALIBRATION_VERSION&&
        c.base.size==sizeof(c.base)&&c.base.version==DAYTONA_BRIDGE_VERSION&&
        ValidateView(ConvertDaytonaBridgeCalibration(c));
}
inline bool DaytonaHasOrigin(const DaytonaBridgeCalibration& c) noexcept {
    return c.origin_source[0]!=0||c.origin_source[1]!=0||c.origin_source[2]!=0;
}
// Formatted numeric extraction may stop mid-token at a second decimal
// point or a sign. Require actual whitespace between camera fields so
// a lost separator cannot invent a different, still finite focus or axis.
template<class T> bool DaytonaReadCameraField(std::istream& in,T& value){
    if(!(in>>value))return false;
    if(in.eof())return true;
    const auto next=in.peek();
    return next==std::char_traits<char>::eof()||
        std::isspace(std::char_traits<char>::to_char_type(next),std::locale::classic());
}
// Same parser for the packaged validator and the real MAME Windows main.
// Valid structure does NOT establish actual camera axes or metric scale.
inline bool ReadDaytonaBridgeCalibration(const std::filesystem::path& path,DaytonaBridgeCalibration& out) noexcept {
    try{
        std::array<char,4097> bytes{};std::size_t n=0;
        if(!DaytonaReadProfileBytes(path,bytes,n))return false;
        std::istringstream f(std::string(bytes.data(),n));
        f.imbue(std::locale::classic());
        DaytonaBridgeCalibration c{};c.size=sizeof(c);c.version=DAYTONA_BRIDGE_CALIBRATION_VERSION;
        auto& p=c.base;p.size=sizeof(p);p.version=DAYTONA_BRIDGE_VERSION;
        if(!DaytonaReadCameraField(f,p.window))return false;
        for(auto& v:p.viewport)if(!DaytonaReadCameraField(f,v))return false;
        for(auto& v:p.center)if(!DaytonaReadCameraField(f,v))return false;
        for(auto& v:p.focus)if(!DaytonaReadCameraField(f,v))return false;
        for(auto& v:p.axes)if(!DaytonaReadCameraField(f,v))return false;
        if(!DaytonaReadCameraField(f,p.units_per_m)||!DaytonaReadCameraField(f,p.near_m)||
           !DaytonaReadCameraField(f,p.far_m))return false;
        f>>std::ws;
        if(!f.eof()){
            std::string key;
            if(!(f>>key)||key!="origin_source")return false;
            for(auto& v:c.origin_source)if(!DaytonaReadCameraField(f,v))return false;
            f>>std::ws;
        }
        if(!f.eof()||!ValidateBridgeCalibration(c))return false;
        out=c;return true;
    }catch(...){return false;}
}
// Legacy callers must not silently discard a nonzero calibration.
inline bool ReadDaytonaBridgeProfile(const std::filesystem::path& path,DaytonaBridgeProfile& out) noexcept {
    DaytonaBridgeCalibration c{};
    if(!ReadDaytonaBridgeCalibration(path,c)||DaytonaHasOrigin(c))return false;
    out=c.base;return true;
}
}
