#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
namespace m2vr::daytona {
struct ShaderInventory {
    std::array<unsigned,256> counts{};
    unsigned total=0;
    bool valid=false;
};
// Shader Model 2/3 instruction length excludes the instruction token.
// COMMENT has a distinct length field. Never scan parameters as opcodes.
inline ShaderInventory InventoryShaderTokens(const std::uint32_t* code,
    std::size_t size,unsigned family)noexcept{
    ShaderInventory out{};
    if(!code||size<2||size>16384u||family<1u||family>2u)return out;
    const auto version=code[0];
    const auto expected=family==1u?0xfffe0000u:0xffff0000u;
    if((version&0xffff0000u)!=expected||((version&0xffffu)!=0x0200u&&(version&0xffffu)!=0x0300u))return out;
    for(std::size_t i=1;i<size;){
        const auto token=code[i++];const auto op=token&0xffffu;
        if(token==0xffffu){out.valid=i==size;return out;}
        if(op==0xfffeu){
            const auto n=(token>>16u)&0x7fffu;
            if(n>size-i)return {};
            i+=n;continue;
        }
        if(op>=out.counts.size()||(token&0x80000000u))return {};
        const auto n=(token>>24u)&15u;
        if(n>size-i)return {};
        ++out.counts[op];++out.total;i+=n;
    }
    return {};
}
}
