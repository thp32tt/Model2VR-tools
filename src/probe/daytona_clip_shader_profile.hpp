#pragma once
// Prove that changing POSITION0 does not alter any other shader output,
// and that clip position is passed through exactly. Independent arithmetic
// on color, UV, constants and temporaries may execute on the real GPU.
// Unknown addressing, control flow, texture reads and opcodes fail closed.
#include <array>
#include <cstdint>
#include <cstddef>
namespace m2vr::daytona {
inline bool ClipPositionPassthrough(const std::uint32_t* code,std::size_t n) noexcept {
    if(!code||n<6||n>16384)return false;
    const bool vs3=code[0]==0xfffe0300u;
    if(!vs3&&code[0]!=0xfffe0200u)return false;
    const auto type=[](std::uint32_t t){return ((t>>28)&7u)|((t>>8)&24u);};
    const auto reg=[](std::uint32_t t){return t&2047u;};
    constexpr std::uint32_t regmask=0x70001800u|0x7ffu;
    // Component provenance: 0 unknown/uninitialized, 1 independent of
    // POSITION, 2..5 exact original position component, 6 dependent.
    using Components=std::array<unsigned,4>;
    std::array<Components,32> temp{};
    std::array<unsigned,16> input_decl{};
    std::array<unsigned,12> output_decl{};
    Components position{};
    unsigned output_position=vs3?2048u:0u;
    bool executable=false;
    const auto dst_ok=[&](std::uint32_t t){
        return (t&0x80000000u)&&(t&0x000f0000u)&&
            !(t&~(0x80000000u|regmask|0x000f0000u));};
    const auto source=[&](std::uint32_t t,Components& result){
        if(!(t&0x80000000u)||
           (t&~(0x80000000u|regmask|0x00ff0000u|0x0f000000u)))return false;
        const auto ty=type(t),id=reg(t),modifier=(t>>24)&15u;
        // Only none, negate, abs, abs-negate. The original GPU executes
        // arithmetic; we only track dependency, not floating-point values.
        if(modifier!=0u&&modifier!=1u&&modifier!=11u&&modifier!=12u)return false;
        Components raw{};
        if(ty==0u&&id<temp.size())raw=temp[id];
        else if(ty==1u&&id<input_decl.size()&&input_decl[id])
            raw=id==0u?Components{2,3,4,5}:Components{1,1,1,1};
        else if(ty==2u&&id<256u)raw={1,1,1,1};
        else return false;
        for(unsigned j=0;j<4;++j){
            auto v=raw[(t>>(16+2*j))&3u];
            if(v>=2u&&modifier)v=6u;
            result[j]=v;
        }
        return true;
    };
    for(std::size_t i=1;i<n;){
        const auto op=code[i++];
        if(op==0x0000ffffu)return i==n&&input_decl[0]&&
            output_position!=2048u&&position==Components{2,3,4,5};
        if((op&0xffffu)==0xfffeu){
            const auto len=(op>>16)&0x7fffu;
            if((op&0x80000000u)||len>n-i)return false;
            i+=len;continue;
        }
        const auto opcode=op&0xffffu,len=(op>>24)&15u;
        if((op&0xf0ff0000u)||len>n-i)return false;
        if(opcode==31u){ // DCL
            if(executable||len!=2u)return false;
            const auto a=code[i++],b=code[i++];
            if(!dst_ok(b)||!(a&0x80000000u)||(a&~0x800f001fu))return false;
            const bool pos=(a&0x000f001fu)==0u;
            const auto id=reg(b);
            if(type(b)==1u&&id<input_decl.size()){
                if(input_decl[id]||pos!=(id==0u))return false;
                input_decl[id]=1u;
            }else if(vs3&&type(b)==6u&&id<output_decl.size()){
                if(output_decl[id])return false;
                output_decl[id]=1u;
                if(pos){if(output_position!=2048u)return false;output_position=id;}
            }else return false;
            continue;
        }
        if(opcode==81u){ // DEF: immediate float constant, no position dependency.
            if(len!=5u||!dst_ok(code[i])||type(code[i])!=2u||reg(code[i])>=256u)return false;
            i+=len;continue;
        }
        // The driver already validates shader bytecode. Only allow known
        // straight-line scalar/vector arithmetic with ordinary operands.
        unsigned arity=0;
        switch(opcode){
        case 1:case 6:case 7:case 14:case 15:case 16:case 19:
        case 35:case 36:case 46: arity=1;break;
        case 2:case 3:case 5:case 8:case 9:case 10:case 11:case 12:
        case 13:case 17:case 32:case 33: arity=2;break;
        case 4:case 18: arity=3;break;
        default:return false;
        }
        if(len!=arity+1||!input_decl[0])return false;
        executable=true;
        const auto dst=code[i++];
        if(!dst_ok(dst))return false;
        std::array<Components,3> src{};
        for(unsigned a=0;a<arity;++a)if(!source(code[i++],src[a]))return false;
        Components value{};
        if(opcode==1u)value=src[0];
        else{
            // Conservatively assume every component contributes (covers
            // dot products and swizzles). Unknown values never certify.
            unsigned dependency=1;
            for(unsigned a=0;a<arity;++a)for(auto v:src[a]){
                if(!v)dependency=0;
                else if(v>=2u&&dependency)dependency=6u;
            }
            value.fill(dependency);
        }
        const auto ty=type(dst),id=reg(dst),mask=(dst>>16)&15u;
        const bool pos=vs3?(ty==6u&&id==output_position):(ty==4u&&id==0u);
        if(ty==0u&&id<temp.size()){
            for(unsigned j=0;j<4;++j)if(mask&(1u<<j))temp[id][j]=value[j];
        }else if(pos){
            for(unsigned j=0;j<4;++j)if(mask&(1u<<j))position[j]=value[j];
        }else{
            if(vs3?(ty!=6u||id>=output_decl.size()||!output_decl[id]):
                    (ty!=5u&&ty!=6u))return false;
            for(unsigned j=0;j<4;++j)if((mask&(1u<<j))&&value[j]!=1u)return false;
        }
    }
    return false;
}
}
