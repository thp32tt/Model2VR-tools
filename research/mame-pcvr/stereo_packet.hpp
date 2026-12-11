// SPDX-License-Identifier: GPL-2.0-or-later
// Native validated consumer of the offline diagnostic stereo geometry packet.
#pragma once
#include "model2vr_material.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>
#include <cstddef>
namespace model2vr_mame {
struct EyeVertex {
    std::array<float,4> clip[2]{};
    std::array<float,2> uv{};
    float source_z=0;
};
struct Triangle {
    std::uint32_t polygon=0;
    std::uint16_t bucket=0,window=0;
    std::array<std::uint16_t,4> texture{};
    std::uint32_t luma=0;
    std::int32_t lod=0;
    std::array<EyeVertex,3> vertices{};
};
struct DaytonaStereoGeometry {
    std::uint64_t frame=0;
    std::uint32_t total=0,selected=0;
    std::vector<Triangle> triangles;
    bool source_depth=false;
    std::uint32_t layer_left=0,layer_top=0,layer_width=0,layer_height=0;
};
// Offline packets own their payload. The native HMD renderer also accepts
// a leased packet with the same read-only accessors but no payload copies.
struct StereoPacket : DaytonaStereoGeometry {
    std::vector<std::uint8_t> material,background,foreground;
    const auto& Material() const noexcept {return material;}
    const auto& Background() const noexcept {return background;}
    const auto& Foreground() const noexcept {return foreground;}
};
// Full flat-plane payload is validated before GPU allocations. The bounds
// and binary alpha contract are the original captured 512x512 tile space.
template<class Packet,class Admit>
bool ValidateDaytonaPlanePayload(const Packet& p,Admit&& admit){
    const auto& bg=p.Background();const auto& fg=p.Foreground();
    const auto w=p.layer_width,h=p.layer_height;
    if(p.layer_left>511||p.layer_top>511||!w||!h||w>512-p.layer_left||h>512-p.layer_top||
       bg.size()!=std::size_t(w)*h*4||fg.size()!=bg.size())return false;
    for(std::size_t i=3;i<bg.size();i+=4){
        if((i%65536)==3&&!admit())return false;
        if(bg[i]!=255||(fg[i]!=0&&fg[i]!=255))return false;
    }
    return admit();
}
// Preserve original polygon/triangle order and keep each draw on a complete
// triangle boundary. This is CPU submission admission, not a GPU fence.
inline constexpr unsigned DaytonaDrawBatchVertices=1024u*3u;
template<class Admit,class Draw>
bool SubmitDaytonaTriangleBatches(std::size_t vertex_count,Admit&& admit,Draw&& draw){
    if(!vertex_count||vertex_count%3||vertex_count>32768u*6u*3u)return false;
    for(unsigned first=0;first<vertex_count;){
        if(!admit())return false;
        const auto count=static_cast<unsigned>(std::min<std::size_t>(
            DaytonaDrawBatchVertices,vertex_count-first));
        draw(first,count);
        first+=count;
    }
    return admit();
}
inline bool ReadStereoPacket(const std::uint8_t* bytes,std::size_t size,StereoPacket& out){
    static_assert(sizeof(float)==4&&std::numeric_limits<float>::is_iec559);
    constexpr std::size_t header=28;
    if(!bytes||size<header)return false;
    const bool layers=std::memcmp(bytes,"M2EYE004",8)==0;
    const bool source_depth=layers||std::memcmp(bytes,"M2EYE003",8)==0;
    const bool material=source_depth||std::memcmp(bytes,"M2EYE002",8)==0;
    const std::size_t record=source_depth?156:144;
    if(!material&&std::memcmp(bytes,"M2EYE001",8)!=0)return false;
    const auto u16=[](const std::uint8_t* p){return std::uint16_t(p[0]|(std::uint16_t(p[1])<<8));};
    const auto u32=[](const std::uint8_t* p){
        return std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|
            (std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);
    };
    const auto total=u32(bytes+16),selected=u32(bytes+20),count=u32(bytes+24);
    if(!total||total>32768||!selected||selected>total||count<selected||count>selected*6u||
       (!layers&&size!=header+record*count+(material?MaterialBytes:0)))return false;
    const std::size_t material_end=header+record*count+(material?MaterialBytes:0);
    if(size<material_end)return false;
    std::uint32_t left=0,top=0,w=0,h=0;
    std::size_t plane_bytes=0;
    if(layers){
        if(size-material_end<16)return false;
        const auto* b=bytes+material_end;
        left=u32(b);top=u32(b+4);w=u32(b+8);h=u32(b+12);
        if(left>511||top>511||!w||!h||w>512-left||h>512-top)return false;
        plane_bytes=std::size_t(w)*h*4;
        if(size-material_end!=16+2*plane_bytes)return false;
    }
    StereoPacket packet;
    packet.frame=std::uint64_t(u32(bytes+8))|(std::uint64_t(u32(bytes+12))<<32);
    packet.total=total;packet.selected=selected;packet.source_depth=source_depth;
    try{packet.triangles.resize(count);}catch(...){return false;}
    std::uint32_t distinct=0,fan=0,last_id=0;
    for(std::uint32_t i=0;i<count;++i){
        const auto* p=bytes+header+record*i;
        auto& t=packet.triangles[i];
        t.polygon=u32(p);t.bucket=u16(p+4);t.window=u16(p+6);
        for(unsigned j=0;j<4;++j)t.texture[j]=u16(p+8+j*2);
        t.luma=u32(p+16);
        const auto lod=u32(p+20);std::memcpy(&t.lod,&lod,4);
        if(t.polygon>=total||t.window>255||t.luma>255||
           (i&&t.polygon<last_id))return false;
        if(!i||t.polygon!=last_id){
            if(i){
                const auto& prev=packet.triangles[i-1];
                if(t.window>prev.window||(t.window==prev.window&&t.bucket<prev.bucket))return false;
            }
            ++distinct;fan=1;last_id=t.polygon;
        }else{
            const auto& prev=packet.triangles[i-1];
            if(++fan>6||t.bucket!=prev.bucket||t.window!=prev.window||
               t.texture!=prev.texture||t.luma!=prev.luma||t.lod!=prev.lod)return false;
        }
        unsigned offset=24;
        auto read=[&](float& x){
            const auto bits=u32(p+offset);offset+=4;std::memcpy(&x,&bits,4);
            return std::isfinite(x)&&std::abs(x)<=1e12f;
        };
        for(auto& v:t.vertices){
            for(auto& eye:v.clip)for(float& x:eye)if(!read(x))return false;
            for(float& x:v.uv)if(!read(x))return false;
            if(source_depth&&!read(v.source_z))return false;
        }
        if(fan>1){
            const auto& prev=packet.triangles[i-1];
            const auto equal=[](const EyeVertex& a,const EyeVertex& b){
                return a.clip[0]==b.clip[0]&&a.clip[1]==b.clip[1]&&a.uv==b.uv&&a.source_z==b.source_z;
            };
            if(!equal(prev.vertices[0],t.vertices[0])||!equal(prev.vertices[2],t.vertices[1]))return false;
        }
    }
    if(distinct!=selected)return false;
    if(material){
        try{packet.material.assign(bytes+header+record*count,bytes+material_end);}catch(...){return false;}
    }
    if(layers){
        const auto* bg=bytes+material_end+16;
        const auto* fg=bg+plane_bytes;
        for(std::size_t i=3;i<plane_bytes;i+=4)
            if(bg[i]!=255||(fg[i]!=0&&fg[i]!=255))return false;
        try{
            packet.background.assign(bg,fg);packet.foreground.assign(fg,fg+plane_bytes);
        }catch(...){return false;}
        packet.layer_left=left;packet.layer_top=top;packet.layer_width=w;packet.layer_height=h;
    }
    out=std::move(packet);return true;
}
}
