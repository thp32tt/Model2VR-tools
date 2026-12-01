#pragma once
// Prove a real fullscreen source texture copy rather than treating any
// bound world texture as final eye color. No replacement shader is used.
#include "daytona_shader_epilogue.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstddef>
namespace m2vr::daytona {
struct ScreenCopyVertex {float x,y,z,rhw,u,v;};
inline bool FullScreenCopyTriangles(const ScreenCopyVertex* corners,
    unsigned count,unsigned width,unsigned height)noexcept{
    if(!corners||count!=6||!width||!height)return false;
    const auto close=[](float a,float b){return std::isfinite(a)&&std::abs(a-b)<.001f;};
    // D3D9 screen-aligned quads commonly use the half-pixel correction.
    // Require one consistent convention in all six actual corners.
    for(float offset:{-.5f,0.f}){
        std::array<unsigned,6> ids{};bool ok=true;
        for(unsigned i=0;i<6;++i){
            const auto& v=corners[i];
            if(!close(v.z,corners[0].z)||v.z<0||v.z>1||
               !close(v.rhw,corners[0].rhw)||v.rhw<=0){ok=false;break;}
            unsigned x=0,y=0;
            if(close(v.x,offset)&&close(v.u,0))x=0;
            else if(close(v.x,float(width)+offset)&&close(v.u,1))x=1;
            else{ok=false;break;}
            if(close(v.y,offset)&&close(v.v,0))y=0;
            else if(close(v.y,float(height)+offset)&&close(v.v,1))y=1;
            else{ok=false;break;}
            ids[i]=x|(y<<1);
        }
        if(!ok)continue;
        unsigned a=0,b=0;
        for(unsigned i=0;i<3;++i){a|=1u<<ids[i];b|=1u<<ids[i+3];}
        // The two nondegenerate triangles must share a diagonal, not an
        // outer edge, and jointly cover all four rectangle corners.
        if(std::popcount(a)==3&&std::popcount(b)==3&&(a|b)==15u&&
           ((a&b)==9u||(a&b)==6u))return true;
    }
    return false;
}
// Strict PS2/PS3 one-sampler identity copy:
// dcl UV0, dcl_2d sN, texld rN, UV0, sN, mov oC0,rN.
// Permit comment tokens, not additional ALU, discard, depth or MRT writes.
inline bool PixelIdentityCopySampler(const std::uint32_t* code,std::size_t n,
    unsigned& sampler_out)noexcept{
    if(!code||n<10||n>256||
       (code[0]!=0xffff0200u&&code[0]!=0xffff0300u))return false;
    const bool ps3=code[0]==0xffff0300u;
    unsigned uv=2048,sampler=2048,temp=2048,phase=0;
    const auto exact_dst=[](std::uint32_t t){return ShDst(t)&&
        (t&0x001f0000u)==0x000f0000u;};
    const auto plain_src=[](std::uint32_t t){return ShSrc(t)&&
        (t&0x0fff0000u)==0x00e40000u;};
    for(std::size_t i=1;i<n;){
        const auto token=code[i++];
        if(token==0xffffu){
            if(i!=n||phase!=2)return false;sampler_out=sampler;return true;
        }
        if((token&0xffffu)==0xfffeu){
            const auto len=(token>>16)&0x7fffu;
            if((token&0x80000000u)||len>n-i)return false;
            i+=len;continue;
        }
        const unsigned opcode=token&0xffffu,len=(token>>24)&15u;
        if((token&0xf0ff0000u)||len>n-i)return false;
        if(opcode==31u){
            if(phase||len!=2)return false;
            const auto semantic=code[i++],dst=code[i++];
            if(!ShDst(dst)||(dst&0x00100000u))return false;
            const auto type=ShType(dst),reg=ShReg(dst);
            if(type==10u&&reg<16u&&semantic==0x90000000u&&
               exact_dst(dst)&&sampler==2048u)sampler=reg;
            else if(type==(ps3?1u:3u)&&reg<16u&&uv==2048u&&
                (dst&0x00030000u)==0x00030000u&&
                (ps3?semantic==0x80000005u:reg==0u&&semantic==0x80000000u))uv=reg;
            else return false;
        }else if(opcode==66u){
            if(phase||len!=3||uv==2048u||sampler==2048u)return false;
            const auto d=code[i++],a=code[i++],b=code[i++];
            if(!exact_dst(d)||ShType(d)!=0||ShReg(d)>=32u||
               !plain_src(a)||ShType(a)!=(ps3?1u:3u)||ShReg(a)!=uv||
               !plain_src(b)||ShType(b)!=10u||ShReg(b)!=sampler)return false;
            temp=ShReg(d);phase=1;
        }else if(opcode==1u){
            if(phase!=1||len!=2)return false;
            const auto d=code[i++],a=code[i++];
            if(!exact_dst(d)||ShType(d)!=8u||ShReg(d)!=0||
               !plain_src(a)||ShType(a)!=0||ShReg(a)!=temp)return false;
            phase=2;
        }else return false;
    }
    return false;
}

// Reviewed full-screen composite with one exact world sampler followed by
// an unpredicated MUL or MAD using current float constants. The real pixel
// shader remains bound, and the same UV/fullscreen raster proof is used.
struct PixelWorldAffineCopy {
    unsigned sampler=2048u,gain=2048u,bias=2048u;
};
inline bool PixelWorldAffineSampler(const std::uint32_t* code,std::size_t n,
    PixelWorldAffineCopy& out)noexcept{
    if(!code||n<14u||n>256u||
       (code[0]!=0xffff0200u&&code[0]!=0xffff0300u))return false;
    const bool ps3=code[0]==0xffff0300u;
    const auto exact_dst=[](std::uint32_t t){
        return ShDst(t)&&(t&0x001f0000u)==0x000f0000u;
    };
    const auto plain=[](std::uint32_t t){
        return ShSrc(t)&&(t&0x0fff0000u)==0x00e40000u;
    };
    const auto constant=[&](std::uint32_t t){
        return plain(t)&&ShType(t)==2u&&ShReg(t)<(ps3?224u:32u);
    };
    PixelWorldAffineCopy result{};
    unsigned uv=2048u,temp=2048u,phase=0u;
    for(std::size_t i=1;i<n;){
        const auto token=code[i++];
        if(token==0xffffu){
            if(i!=n||phase!=3u)return false;
            out=result;return true;
        }
        if((token&0xffffu)==0xfffeu){
            const auto len=(token>>16)&0x7fffu;
            if((token&0x80000000u)||len>n-i)return false;
            i+=len;continue;
        }
        const unsigned op=token&0xffffu,len=(token>>24)&15u;
        if((token&0xf0ff0000u)||len>n-i)return false;
        if(op==31u){
            if(phase||len!=2u)return false;
            const auto semantic=code[i++],dst=code[i++];
            if(!ShDst(dst)||(dst&0x00100000u))return false;
            const auto type=ShType(dst),reg=ShReg(dst);
            if(type==10u&&reg<16u&&semantic==0x90000000u&&
               exact_dst(dst)&&result.sampler==2048u)result.sampler=reg;
            else if(type==(ps3?1u:3u)&&reg<16u&&uv==2048u&&
                (dst&0x00030000u)==0x00030000u&&
                (ps3?semantic==0x80000005u:reg==0u&&semantic==0x80000000u))uv=reg;
            else return false;
        }else if(op==66u){
            if(phase||len!=3u||uv==2048u||result.sampler==2048u)return false;
            const auto d=code[i++],a=code[i++],b=code[i++];
            if(!exact_dst(d)||ShType(d)!=0u||ShReg(d)>=32u||
               !plain(a)||ShType(a)!=(ps3?1u:3u)||ShReg(a)!=uv||
               !plain(b)||ShType(b)!=10u||ShReg(b)!=result.sampler)return false;
            temp=ShReg(d);phase=1u;
        }else if(op==5u||op==4u){
            if(phase!=1u||len!=(op==5u?3u:4u))return false;
            const auto d=code[i++],a=code[i++],b=code[i++];
            const auto is_sample=[&](std::uint32_t t){
                return plain(t)&&ShType(t)==0u&&ShReg(t)==temp;
            };
            if(!exact_dst(d))return false;
            if(is_sample(a)&&constant(b))result.gain=ShReg(b);
            else if(is_sample(b)&&constant(a))result.gain=ShReg(a);
            else return false;
            if(op==4u){
                const auto c=code[i++];if(!constant(c))return false;
                result.bias=ShReg(c);
            }
            if(ShType(d)==8u&&ShReg(d)==0u)phase=3u;
            else if(ShType(d)==0u&&ShReg(d)<32u){temp=ShReg(d);phase=2u;}
            else return false;
        }else if(op==1u){
            if(phase!=2u||len!=2u)return false;
            const auto d=code[i++],a=code[i++];
            if(!exact_dst(d)||ShType(d)!=8u||ShReg(d)!=0u||
               !plain(a)||ShType(a)!=0u||ShReg(a)!=temp)return false;
            phase=3u;
        }else return false;
    }
    return false;
}
inline bool WorldAffineColorPreserved(const ShaderVec& gain,const ShaderVec& bias)noexcept{
    // Nonzero monotonic RGB, no clamp-to-constant or alpha replacement.
    // Bound to normalized colors; darker/invalid effects fail closed.
    if(gain[3]!=1.f||bias[3]!=0.f)return false;
    for(unsigned i=0;i<3;++i)
        if(!std::isfinite(gain[i])||!std::isfinite(bias[i])||
           gain[i]<.125f||bias[i]<0.f||gain[i]+bias[i]>1.f)return false;
    return true;
}
}
