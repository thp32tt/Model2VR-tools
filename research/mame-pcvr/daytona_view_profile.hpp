// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_bridge_abi.h"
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
inline bool Bounded(double x){return std::isfinite(x)&&std::abs(x)<=1e12;}
inline bool ValidateView(const DaytonaViewProfile& p){
    if(!DaytonaWindowKeyValid(p)||!Bounded(p.focus[0])||!Bounded(p.focus[1])||
       std::abs(p.focus[0])<1e-6||std::abs(p.focus[1])<1e-6||
       !std::isfinite(p.units_per_m)||p.units_per_m<1e-6||p.units_per_m>1e9||
       !std::isfinite(p.near_m)||!std::isfinite(p.far_m)||
       p.near_m<.001||p.far_m<=p.near_m||p.far_m>1e6||p.far_m/p.near_m>1e8)return false;
    unsigned mask=0;
    for(int a:p.axes){
        if(a==0||a< -3||a>3)return false;
        const unsigned bit=1u<<(std::abs(a)-1);
        if(mask&bit)return false;
        mask|=bit;
    }
    return mask==7;
}

inline DaytonaViewProfile ConvertDaytonaBridgeProfile(const DaytonaBridgeProfile& p){
    DaytonaViewProfile out;
    out.window=p.window;std::copy_n(p.viewport,4,out.viewport.begin());
    std::copy_n(p.center,2,out.center.begin());
    std::copy_n(p.focus,2,out.focus.begin());
    std::copy_n(p.axes,3,out.axes.begin());out.units_per_m=p.units_per_m;
    out.near_m=p.near_m;out.far_m=p.far_m;return out;
}
// Same parser for the packaged validator and the real MAME Windows main.
// Valid structure does NOT establish actual camera axes or metric scale.
inline bool ReadDaytonaBridgeProfile(const std::filesystem::path& path,DaytonaBridgeProfile& out) noexcept {
    try{
        if(!std::filesystem::is_regular_file(path))return false;
        std::ifstream in(path,std::ios::binary);
        std::array<char,4097> bytes{};
        in.read(bytes.data(),static_cast<std::streamsize>(bytes.size()));
        const auto n=in.gcount();
        if(in.bad()||!in.eof()||n<=0||n>4096)return false;
        std::istringstream f(std::string(bytes.data(),static_cast<std::size_t>(n)));
        f.imbue(std::locale::classic());
        DaytonaBridgeProfile p{};p.size=sizeof(p);p.version=DAYTONA_BRIDGE_VERSION;
        if(!(f>>p.window))return false;
        for(auto& v:p.viewport)if(!(f>>v))return false;
        for(auto& v:p.center)if(!(f>>v))return false;
        for(auto& v:p.focus)if(!(f>>v))return false;
        for(auto& v:p.axes)if(!(f>>v))return false;
        if(!(f>>p.units_per_m>>p.near_m>>p.far_m))return false;
        f>>std::ws;
        if(!f.eof()||!ValidateView(ConvertDaytonaBridgeProfile(p)))return false;
        out=p;return true;
    }catch(...){return false;}
}
}
