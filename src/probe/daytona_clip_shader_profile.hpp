#pragma once
// A deliberately narrow semantic verifier for unmodified VS 2.0/3.0
// pass-through programs. Unknown opcodes, flow, constants, swizzles and
// position modifiers fail closed. A digest by itself never proves semantics.
#include <cstdint>
#include <cstddef>
namespace m2vr::daytona {
inline bool ClipPositionPassthrough(const std::uint32_t* code,std::size_t n) noexcept {
    if(!code||n<6||n>16384)return false;
    const bool vs3=code[0]==0xfffe0300u;
    if(!vs3 && code[0]!=0xfffe0200u)return false;
    const auto type=[](std::uint32_t t){return ((t>>28)&7u)|((t>>8)&24u);};
    const auto reg=[](std::uint32_t t){return t&2047u;};
    constexpr std::uint32_t regmask=0x70001800u|0x7ffu;
    const auto dst_ok=[&](std::uint32_t t){
        return (t&0x80000000u) && (t&0x000f0000u) &&
            !(t&~(0x80000000u|regmask|0x000f0000u));};
    const auto src_ok=[&](std::uint32_t t){
        return (t&0x80000000u)&&type(t)==1u&&reg(t)<4u&&
            (t&0x00ff0000u)==0x00e40000u&&
            !(t&~(0x80000000u|regmask|0x00ff0000u));};
    bool input_position=false,position_written=false;
    unsigned output_position=vs3?2048u:0u;
    for(std::size_t i=1;i<n;){
        const auto op=code[i++];
        if(op==0x0000ffffu)return i==n && input_position &&
            output_position!=2048u && position_written;
        if((op&0xffffu)==0xfffeu){
            const auto len=(op>>16)&0x7fffu;
            if((op&0x80000000u)||len>n-i)return false;
            i+=len;continue;
        }
        // Only DCL and MOV, both exactly two operand tokens.
        if((op!=0x0200001fu&&op!=0x02000001u)||n-i<2)return false;
        const auto a=code[i++],b=code[i++];
        if(op==0x0200001fu){
            if(position_written||!dst_ok(b)||
               !(a&0x80000000u)||(a&~0x800f001fu)||
               (type(b)!=1u&&(!vs3||type(b)!=6u)))return false;
            const bool pos=(a&0x000f001fu)==0u;
            if(type(b)==1u && (reg(b)==0u||pos)){
                if(!pos||reg(b)!=0u||input_position)return false;
                input_position=true;
            }else if(type(b)==6u && pos){
                if(output_position!=2048u)return false;
                output_position=reg(b);
            }
        }else{
            if(!input_position||!dst_ok(a)||!src_ok(b))return false;
            const bool pos=vs3?(type(a)==6u&&reg(a)==output_position):
                               (type(a)==4u&&reg(a)==0u);
            if(pos){
                if(position_written||reg(b)!=0u||
                   (a&0x000f0000u)!=0x000f0000u)return false;
                position_written=true;
            }else{
                // A non-position output must not consume the modified
                // source position, and may only be an ordinary varying.
                if(reg(b)==0u || (vs3?type(a)!=6u:
                    (type(a)!=5u&&type(a)!=6u)))return false;
                if(vs3&&output_position==2048u)return false;
            }
        }
    }
    return false;
}
}
