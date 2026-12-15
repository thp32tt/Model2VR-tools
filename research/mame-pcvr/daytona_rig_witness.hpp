// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_native_path.hpp"
#include <array>
#include <chrono>
#include <cstdint>
namespace model2vr_mame {
inline constexpr auto DaytonaRigStillEnv="MODEL2VR_DAYTONA_RIG_STILL";
using DaytonaRigClock=std::chrono::steady_clock;
struct DaytonaRigKey {
    std::int64_t epoch=0,sec=-1,atto=0;
    std::uint64_t parse=0,frame=0;
    unsigned groups=0;
    int lamps=-1;
};
// Exact local copy of the final native screen with visible-area coordinates.
// This is deliberately not a render hook on the headset, an image asset
// export, a guessed camera profile, or a measurement of physical scale.
// FNV binds bytes against accidental mix-ups, not against false provenance.
template<class Pixel>
bool WriteDaytonaRigStill(std::FILE* report,const DaytonaPathChar* path,const DaytonaRigKey& key,
    int x,int y,unsigned width,unsigned height,const Pixel& pixel) noexcept {
    if(!report||!key.parse||key.epoch<=0||key.sec<0||key.atto<0||key.atto>=1000000000000000000LL||
       !key.groups||key.groups>64||key.lamps< -1||key.lamps>15||
       !width||width>1024||!height||height>768||x<0||x>4096||y<0||y>4096)
        return false;
    // The file must not exist. This is separate from the normal F12 image.
    auto* f=DaytonaOpenNewPath(path,true);
    if(!f)return false;
    const unsigned stride=(width*3u+3u)&~3u,size=stride*height;
    std::array<unsigned char,54> h{};
    h[0]='B';h[1]='M';
    const auto put=[&](unsigned at,std::uint32_t v){
        for(unsigned i=0;i<4;++i)h[at+i]=static_cast<unsigned char>(v>>(i*8));
    };
    put(2,54+size);put(10,54);put(14,40);put(18,width);put(22,height);
    put(26,1u|(24u<<16));put(34,size);
    std::uint64_t fingerprint=14695981039346656037ULL;
    bool ok=std::fwrite(h.data(),1,h.size(),f)==h.size();
    std::array<unsigned char,1024*3> row{};
    for(unsigned dy=height;ok&&dy>0;--dy){
        for(unsigned dx=0;dx<width;++dx){
            const auto bgr=static_cast<std::uint32_t>(pixel(y+static_cast<int>(dy-1),x+static_cast<int>(dx)));
            for(unsigned i=0;i<3;++i)row[3*dx+i]=static_cast<unsigned char>(bgr>>(i*8));
        }
        for(unsigned i=0;i<stride;++i)fingerprint=(fingerprint^row[i])*1099511628211ULL;
        ok=std::fwrite(row.data(),1,stride,f)==stride;
    }
    if(std::fclose(f)!=0)ok=false;
    if(!ok)return false;
    return std::fprintf(report,"DaytonaVR rig still: epoch=%lld parse=%llu frame=%llu sec=%lld atto=%lld groups=%u lamps=%d rect=%d,%d,%u,%u bgr_fnv=%016llx cockpit=UNVERIFIED metre=UNVERIFIED\n",
        static_cast<long long>(key.epoch),static_cast<unsigned long long>(key.parse),static_cast<unsigned long long>(key.frame),
        static_cast<long long>(key.sec),static_cast<long long>(key.atto),key.groups,key.lamps,x,y,width,height,
        static_cast<unsigned long long>(fingerprint))>=0&&std::fflush(report)==0;
}
}
