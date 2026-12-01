#pragma once
// Numerical evaluation of the original VS2/VS3 position output on the
// exact Daytona FLOAT4/D3DCOLOR/D3DCOLOR/FLOAT2 declaration. No approximation
// is used to grant world ownership: every output must still join CPU source.
#include "daytona_shader_epilogue.hpp"
#include <cstring>
#include <limits>
namespace m2vr::daytona {
inline float ShaderUnknown() noexcept {return std::numeric_limits<float>::quiet_NaN();}
inline ShaderVec UnknownShaderVec()noexcept{
    ShaderVec v{};v.fill(ShaderUnknown());return v;
}
inline ShaderVec DaytonaShaderColor(const std::uint8_t* bytes)noexcept{
    std::uint32_t argb=0;std::memcpy(&argb,bytes,4);
    return {float((argb>>16)&255u)/255.f,float((argb>>8)&255u)/255.f,
            float(argb&255u)/255.f,float(argb>>24)/255.f};
}
// Immutable, per-Draw CPU snapshots of the exact bound vertex texture.
// Empty/missing data stays unknown: it cannot establish camera position.
struct ShaderTexture {
    unsigned width=0,height=0;
    bool unbound=false;
    std::vector<ShaderVec> texels;
    bool Sample(const ShaderVec& uv,ShaderVec& out)const noexcept{
        if(!std::isfinite(uv[0])||!std::isfinite(uv[1])||
           !std::isfinite(uv[3]))return false;
        if(unbound){out={0,0,0,1};return true;}
        if(!width||!height||texels.size()!=std::size_t(width)*height||uv[3]!=0.f)return false;
        const auto index=[](float u,unsigned size,unsigned& i){
            if(u<=0.f){i=0;return true;}
            if(u>=1.f){i=size-1u;return true;}
            const double scaled=double(u)*size;
            // Exact point filtering, excluding interior texel boundaries
            // where hardware coordinate rounding could select either texel.
            if(std::abs(scaled-std::round(scaled))<1.e-5)return false;
            i=static_cast<unsigned>(scaled);return i<size;
        };
        unsigned x=0,y=0;
        if(!index(uv[0],width,x)||!index(uv[1],height,y))return false;
        const auto value=texels[std::size_t(y)*width+x];
        for(float x:value)if(!std::isfinite(x))return false;
        out=value;return true;
    }
};
using ShaderTextures=std::array<ShaderTexture,4>;
inline bool EvaluateShaderVertex(const ShaderEpilogue& p,const ShaderConstants& constants,
    const std::uint8_t* bytes,ShaderVec& out,const ShaderBoolConstants* bools=nullptr,
    const ShaderIntConstants* integers=nullptr,const ShaderTextures* textures=nullptr)noexcept{
    if(!bytes)return false;
    std::array<ShaderVec,32> temp{};
    std::array<ShaderVec,16> inputs{},outputs{};
    for(auto& v:temp)v=UnknownShaderVec();
    for(auto& v:inputs)v=UnknownShaderVec();
    for(auto& v:outputs)v=UnknownShaderVec();
    for(unsigned i=0;i<p.input_kind.size();++i){
        switch(p.input_kind[i]){
        case 1:std::memcpy(inputs[i].data(),bytes,16);break;
        case 2:inputs[i]=DaytonaShaderColor(bytes+16);break;
        case 3:inputs[i]=DaytonaShaderColor(bytes+20);break;
        case 4:inputs[i]={0,0,0,1};std::memcpy(inputs[i].data(),bytes+24,8);break;
        default:break;
        }
    }
    const auto slot=[&](unsigned type,unsigned reg){
        if(p.vs3)return type==6&&reg<12?reg:16u;
        if(type==4&&reg<3)return reg;
        if(type==5&&reg<2)return reg+3;
        if(type==6&&reg<8)return reg+5;
        return 16u;
    };
    std::array<bool,4> predicate{},predicate_valid{};
    std::array<std::int32_t,4> address{};
    std::array<bool,4> address_valid{};
    std::int64_t loop_index=0;bool loop_index_valid=false,relative_error=false;
    const auto read=[&](std::uint32_t t,std::uint32_t relative=0u){
        auto raw=UnknownShaderVec();ShaderVec v{};
        const auto type=ShType(t),mod=(t>>24)&15u;
        auto reg=ShReg(t);
        if(relative){
            const unsigned lane=(relative>>16)&3u;
            const bool loop=ShType(relative)==15u;
            if(loop?!loop_index_valid:!address_valid[lane]){relative_error=true;return raw;}
            const auto index=std::int64_t(reg)+(loop?loop_index:address[lane]);
            if(index<0||index>=p.constant_count||
               (index>=p.spare_constant&&index<p.spare_constant+4u)){
                relative_error=true;return raw;
            }
            reg=static_cast<unsigned>(index);
        }
        if(type==0&&reg<temp.size())raw=temp[reg];
        else if(type==1&&reg<inputs.size())raw=inputs[reg];
        else if(type==2&&reg<p.constant_count)raw=p.defined[reg]?p.immediate[reg]:constants[reg];
        else if(auto index=slot(type,reg);index<outputs.size())raw=outputs[index];
        for(unsigned i=0;i<4;++i){
            v[i]=raw[(t>>(16+2*i))&3u];
            if(mod==11||mod==12)v[i]=std::abs(v[i]);
            if(mod==1||mod==12)v[i]=-v[i];
        }
        return v;
    };
    const auto dot=[](const ShaderVec& a,const ShaderVec& b,unsigned n){
        float sum=0;for(unsigned i=0;i<n;++i)sum+=a[i]*b[i];return sum;
    };
    const auto valid=[](float v){return std::isfinite(v);};
    struct LoopFrame{std::size_t start,end;std::uint32_t remaining;bool indexed;
        std::int64_t previous,step;bool previous_valid;};
    struct CallFrame{std::size_t next;unsigned loop_depth;};
    std::array<LoopFrame,16> loops{};unsigned loop_depth=0;
    std::array<CallFrame,16> calls{};unsigned call_depth=0;
    unsigned budget=16384u;
    const auto boolean=[&](std::uint32_t token,bool& value){
        if(ShType(token)==19u){
            if(!ShPredicateScalar(token))return false;
            const auto lane=(token>>16)&3u;
            if(!predicate_valid[lane])return false;
            value=predicate[lane];
            if(((token>>24)&15u)==13u)value=!value;
            return true;
        }
        const auto reg=ShReg(token);
        if(reg>=16u||(!p.bool_defined[reg]&&!bools))return false;
        value=p.bool_defined[reg]?p.bool_immediate[reg]:(*bools)[reg];
        if(((token>>24)&15u)==13u)value=!value;
        return true;
    };
    const auto compare_values=[&](float a,float b,unsigned control,bool& value){
        if(!valid(a)||!valid(b))return false;
        switch(control){
        case 1:value=a>b;break;case 2:value=a==b;break;
        case 3:value=a>=b;break;case 4:value=a<b;break;
        case 5:value=a!=b;break;case 6:value=a<=b;break;
        default:return false;
        }
        return true;
    };
    const auto comparison=[&](const ShaderEpilogue::Op& op,bool& value){
        const auto a=read(op.src[0])[0],b=read(op.src[1])[0];
        return compare_values(a,b,op.control,value);
    };
    for(std::size_t pc=0;pc<p.ops.size();){
        if(!budget--)return false;
        const auto& op=p.ops[pc];
        if(op.opcode==25u||op.opcode==26u){
            bool take=true;
            if(op.opcode==26u&&!boolean(op.src[1],take))return false;
            if(!take){++pc;continue;}
            if(call_depth>=calls.size()||op.target<=pc||op.target>=p.ops.size())return false;
            calls[call_depth++]={pc+1u,loop_depth};pc=op.target;continue;
        }
        if(op.opcode==28u){
            if(!call_depth){if(loop_depth)return false;break;}
            const auto frame=calls[--call_depth];
            if(frame.loop_depth!=loop_depth)return false;
            pc=frame.next;continue;
        }
        if(op.opcode==30u)return false; // never fall through into a label
        if(op.opcode==27u||op.opcode==38u){
            const auto reg=ShReg(op.src[0]);
            if(reg>=16u||(!p.int_defined[reg]&&!integers)||op.target<=pc||
               op.target>p.ops.size())return false;
            const auto& iv=p.int_defined[reg]?p.int_immediate[reg]:(*integers)[reg];
            const auto count=iv[0];
            if(count<0||count>255)return false;
            if(!count){pc=op.target;continue;}
            if(loop_depth>=loops.size())return false;
            const bool indexed=op.opcode==27u;
            loops[loop_depth++]={pc,op.target,static_cast<std::uint32_t>(count),indexed,
                loop_index,iv[2],loop_index_valid};
            if(indexed){loop_index=iv[1];loop_index_valid=true;}
            ++pc;continue;
        }
        if(op.opcode==29u||op.opcode==39u){
            if(!loop_depth||loops[loop_depth-1].start!=op.target)return false;
            auto& loop=loops[loop_depth-1];
            if(--loop.remaining){if(loop.indexed)loop_index+=loop.step;pc=loop.start+1u;}
            else{if(loop.indexed){loop_index=loop.previous;loop_index_valid=loop.previous_valid;}
                --loop_depth;++pc;}
            continue;
        }
        if(op.opcode==44u||op.opcode==45u||op.opcode==96u){
            bool take=true;
            if(op.opcode==45u&&!comparison(op,take))return false;
            if(op.opcode==96u&&!boolean(op.src[0],take))return false;
            if(!take){++pc;continue;}
            if(!loop_depth||loops[loop_depth-1].end!=op.target)return false;
            const auto& loop=loops[loop_depth-1];
            if(loop.indexed){loop_index=loop.previous;loop_index_valid=loop.previous_valid;}
            --loop_depth;pc=op.target;continue;
        }
        if(op.opcode>=40u&&op.opcode<=43u){
            if(op.opcode==43u){++pc;continue;}
            if(op.target<=pc||op.target>p.ops.size())return false;
            if(op.opcode==42u){pc=op.target;continue;}
            bool condition=false;
            if(op.opcode==40u){
                if(!boolean(op.src[0],condition))return false;
            }else{
                if(!comparison(op,condition))return false;
            }
            pc=condition?pc+1u:op.target;continue;
        }
        ++pc;
        unsigned mask=(op.dst>>16)&15u;
        if(op.predicate){
            for(unsigned j=0;j<4;++j)if(mask&(1u<<j)){
                const auto lane=(op.predicate>>(16+2*j))&3u;
                if(!predicate_valid[lane])return false;
                const bool take=predicate[lane]!=(((op.predicate>>24)&15u)==13u);
                if(!take)mask&=~(1u<<j);
            }
            if(!mask)continue; // no writes, no indirect or texture reads
        }
        std::array<ShaderVec,3> s{};
        for(unsigned j=0;j<op.arity;++j)
            if(op.opcode!=95u||j!=1u)s[j]=read(op.src[j],op.relative[j]);
        if(relative_error)return false;
        const auto& a=s[0];const auto& b=s[1];const auto& c=s[2];
        if(op.opcode==94u){
            for(unsigned j=0;j<4;++j)if(op.dst&(1u<<(16+j))){
                // Do not invent a branch condition from an undefined lane.
                predicate_valid[j]=compare_values(a[j],b[j],op.control,predicate[j]);
            }
            continue;
        }
        if(op.opcode==46u){
            for(unsigned j=0;j<4;++j)if(op.dst&(1u<<(16+j))){
                // Only stable integer addresses are accepted; fractional
                // or near-tie results could differ on actual GPU hardware.
                if(!valid(a[j])||std::abs(a[j])>32767.f||a[j]!=std::trunc(a[j]))return false;
                address[j]=static_cast<std::int32_t>(a[j]);address_valid[j]=true;
            }
            continue;
        }
        auto v=UnknownShaderVec();
        if(auto rows=ShRows(op.opcode)){
            for(unsigned j=0;j<rows;++j)v[j]=dot(a,read(op.src[1]+j,op.relative[1]),op.opcode<=21?4u:3u);
        }else switch(op.opcode){
        case 95:{
            ShaderVec sample{};
            if(textures&&(*textures)[ShReg(op.src[1])].Sample(a,sample))
                for(unsigned j=0;j<4;++j)v[j]=sample[(op.src[1]>>(16+2*j))&3u];
            break;
        }
        case 37:
            if(valid(a[0])&&std::abs(a[0])<=3.141592654f){
                v[0]=std::cos(a[0]);v[1]=std::sin(a[0]);
            }
            break;
        case 6:if(valid(a[0])&&a[0]!=0)v.fill(1.f/a[0]);break;
        case 7:if(valid(a[0])&&a[0]!=0)v.fill(1.f/std::sqrt(std::abs(a[0])));break;
        case 8:case 9:v.fill(dot(a,b,op.opcode==8?3u:4u));break;
        case 14:if(valid(a[0]))v.fill(std::exp2(a[0]));break;
        case 15:if(valid(a[0])&&a[0]!=0)v.fill(std::log2(std::abs(a[0])));break;
        case 16:
            v[0]=v[3]=1;
            if(valid(a[0])){
                v[1]=(std::max)(a[0],0.f);
                if(a[0]<=0)v[2]=0;
                else if(valid(a[1])&&valid(a[3]))
                    v[2]=std::pow((std::max)(a[1],0.f),std::clamp(a[3],-128.f,128.f));
            }
            break;
        case 17:v={1,a[1]*b[1],a[2],b[3]};break;
        case 32:if(valid(a[0])&&valid(b[0]))v.fill(std::pow(std::abs(a[0]),b[0]));break;
        case 33:v={a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],
                    a[0]*b[1]-a[1]*b[0],ShaderUnknown()};break;
        case 36:{
            const float norm=dot(a,a,3);
            if(valid(norm)&&norm>0)for(unsigned i=0;i<3;++i)v[i]=a[i]/std::sqrt(norm);
            break;
        }
        default:
            for(unsigned j=0;j<4;++j){
                // Undefined inputs cannot be hidden by comparisons, MIN/MAX,
                // or SAT. Leave unmodelled outputs unknown; GPU still runs
                // all original operations for those independent varyings.
                if(!valid(a[j])||(op.arity>=2&&!valid(b[j]))||(op.arity>=3&&!valid(c[j])))continue;
                switch(op.opcode){
                case 1:v[j]=a[j];break;
                case 2:v[j]=a[j]+b[j];break;
                case 3:v[j]=a[j]-b[j];break;
                case 4:v[j]=a[j]*b[j]+c[j];break;
                case 5:v[j]=a[j]*b[j];break;
                case 10:v[j]=(std::min)(a[j],b[j]);break;
                case 11:v[j]=(std::max)(a[j],b[j]);break;
                case 12:v[j]=a[j]<b[j]?1.f:0.f;break;
                case 13:v[j]=a[j]>=b[j]?1.f:0.f;break;
                case 18:v[j]=a[j]*b[j]+(1.f-a[j])*c[j];break;
                case 19:v[j]=a[j]-std::floor(a[j]);break;
                case 35:v[j]=std::abs(a[j]);break;
                default:break;
                }
            }
        }
        if(relative_error)return false;
        ShaderVec* dest=nullptr;
        if(ShType(op.dst)==0&&ShReg(op.dst)<temp.size())dest=&temp[ShReg(op.dst)];
        else if(auto index=slot(ShType(op.dst),ShReg(op.dst));index<outputs.size())dest=&outputs[index];
        if(!dest)return false;
        for(unsigned j=0;j<4;++j)if(mask&(1u<<j)){
            if(!valid(v[j]))v[j]=ShaderUnknown();
            else if(op.dst&0x00100000u)v[j]=std::clamp(v[j],0.f,1.f);
            (*dest)[j]=v[j];
        }
    }
    if(call_depth||loop_depth)return false;
    const auto v=outputs[p.vs3?p.position:0u];
    for(auto x:v)if(!valid(x))return false;
    out=v;return true;
}
}
