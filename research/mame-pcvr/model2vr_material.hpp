// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
#include <array>
#include <algorithm>
#include <utility>
namespace model2vr_mame {
// Canonical little-endian words, not host memory layout. First 1 MiB
// per sheet is the addressable 2048x1024 4-bit texture space.
inline constexpr std::size_t PaletteBytes=0x4000, ColorBytes=0xc000,
    LumaBytes=0x8000, GammaBytes=256, SheetBytes=0x100000;
inline constexpr std::size_t ColorOffset=PaletteBytes,LumaOffset=ColorOffset+ColorBytes,
    GammaOffset=LumaOffset+LumaBytes,SheetOffset=GammaOffset+GammaBytes,
    MaterialBytes=SheetOffset+2*SheetBytes;
// Immutable scene bytes are copied into a private, initially empty candidate.
// Both ABI import and live stereo packet construction use this same bounded
// cancellation granularity. The caller owns the candidate and discards it
// on failure; this is not a published or reusable output buffer.
template<class Admit> inline bool CopyDaytonaSceneBytes(std::vector<std::uint8_t>& out,
    const std::uint8_t* data,std::size_t size,Admit&& admit){
    constexpr std::size_t block=64u*1024u;
    if(!out.empty()||!admit()||(size&&!data))return false;
    out.reserve(size);
    for(std::size_t offset=0;offset<size;){
        if(!admit())return false;
        const auto n=std::min(block,size-offset);
        out.insert(out.end(),data+offset,data+offset+n);
        offset+=n;
    }
    return admit();
}
// GPU upload keys compare all immutable bytes, never a frame number,
// pointer identity, hash collision, or only the first/last block.
enum class DaytonaUploadResult { Rejected, Reused, Created };
template<class Resource> struct DaytonaImmutableUpload {
    unsigned width=0,height=0;
    std::vector<std::uint8_t> bytes;
    Resource resource{};
};
template<class Resource,class Admit,class Create>
DaytonaUploadResult PrepareDaytonaImmutableUpload(
    const DaytonaImmutableUpload<Resource>& current,DaytonaImmutableUpload<Resource>& pending,
    const std::vector<std::uint8_t>& bytes,unsigned width,unsigned height,
    Resource& bound,Admit&& admit,Create&& create){
    constexpr std::size_t block=64u*1024u;
    if(bytes.empty()||!width||!height||pending.resource||!admit())return DaytonaUploadResult::Rejected;
    try{
        bool match=current.resource&&current.width==width&&current.height==height&&current.bytes.size()==bytes.size();
        if(match){
            for(std::size_t off=0;off<bytes.size();){
                if(!admit())return DaytonaUploadResult::Rejected;
                const auto n=std::min(block,bytes.size()-off);
                if(!std::equal(bytes.data()+off,bytes.data()+off+n,current.bytes.data()+off)){
                    match=false;break;
                }
                off+=n;
            }
        }
        if(match){
            if(!admit())return DaytonaUploadResult::Rejected;
            bound=current.resource;return DaytonaUploadResult::Reused;
        }
        DaytonaImmutableUpload<Resource> candidate;
        candidate.width=width;candidate.height=height;
        if(!CopyDaytonaSceneBytes(candidate.bytes,bytes.data(),bytes.size(),admit)||
           !admit()||!create(candidate.resource)||!candidate.resource||!admit())
            return DaytonaUploadResult::Rejected;
        bound=candidate.resource;
        pending=std::move(candidate);
        return DaytonaUploadResult::Created;
    }catch(...){return DaytonaUploadResult::Rejected;}
}
// Only a successfully submitted pair may promote pending resources.
// Hidden layers and cache hits leave existing entries unchanged.
template<class Resource> void CommitDaytonaImmutableUpload(DaytonaImmutableUpload<Resource>& current,
    DaytonaImmutableUpload<Resource>& pending){
    if(pending.resource)current=std::move(pending);
}
template<class Admit> inline bool CaptureMaterialWith(std::vector<std::uint8_t>& out,
    const std::uint16_t* palette,const std::uint16_t* colors,const std::uint8_t* luma,
    const std::uint8_t* gamma,const std::uint32_t* sheet0,std::size_t bytes0,
    const std::uint32_t* sheet1,std::size_t bytes1,Admit&& admit){
    if(!admit()||!palette||!colors||!luma||!gamma||!sheet0||!sheet1||
       bytes0<SheetBytes||bytes1<SheetBytes)return false;
    try{
        std::vector<std::uint8_t> b;
        b.reserve(MaterialBytes);
        auto words=[&](auto p,std::size_t n){
            for(std::size_t i=0;i<n;++i){
                if(i%16384==0&&!admit())return false;
                for(unsigned j=0;j<sizeof(*p);++j)
                    b.push_back(static_cast<std::uint8_t>(p[i]>>(8*j)));
            }
            return admit();
        };
        if(!words(palette,PaletteBytes/2)||!words(colors,ColorBytes/2))return false;
        b.insert(b.end(),luma,luma+LumaBytes);b.insert(b.end(),gamma,gamma+GammaBytes);
        if(!words(sheet0,SheetBytes/4)||!words(sheet1,SheetBytes/4))return false;
        if(b.size()!=MaterialBytes||!admit())return false;
        out.swap(b);return true;
    }catch(...){return false;}
}
inline bool CaptureMaterial(std::vector<std::uint8_t>& out,
    const std::uint16_t* palette,const std::uint16_t* colors,const std::uint8_t* luma,
    const std::uint8_t* gamma,const std::uint32_t* sheet0,std::size_t bytes0,
    const std::uint32_t* sheet1,std::size_t bytes1){
    return CaptureMaterialWith(out,palette,colors,luma,gamma,sheet0,bytes0,sheet1,bytes1,[](){return true;});
}
inline bool SolidColor(const std::vector<std::uint8_t>& b,
    unsigned header3,unsigned luma,std::array<std::uint8_t,4>& rgba){
    if(b.size()!=MaterialBytes||header3>65535||luma>255)return false;
    const std::size_t p=2*(0x1000+(header3>>6));
    const unsigned color=b[p]|(unsigned(b[p+1])<<8);
    for(unsigned c=0;c<3;++c){
        const unsigned channel=(color>>(5*c))&31;
        const std::size_t index=ColorOffset+2*(c*8192+channel*256+(luma>>2));
        rgba[c]=b[GammaOffset+b[index]];
    }
    rgba[3]=255;return true;
}
}
