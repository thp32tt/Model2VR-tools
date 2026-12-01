#pragma once
// Original GPU instructions are preserved, with an appended clip transform.
// CPU affine provenance is evaluated from actual float constants; unknown
// POSITION dependencies reject the draw rather than guessing shader output.
#include <array>
#include <vector>
#include <cstdint>
#include <cstddef>
#include <cmath>
#include <bit>
#include <algorithm>
#include <utility>
namespace m2vr::daytona {
using ShaderVec=std::array<float,4>;
using ShaderConstants=std::array<ShaderVec,256>;
using ShaderBoolConstants=std::array<bool,16>;
using ShaderIntConstants=std::array<std::array<std::int32_t,4>,16>;
inline unsigned ShType(std::uint32_t t)noexcept{return ((t>>28)&7u)|((t>>8)&24u);}
inline unsigned ShReg(std::uint32_t t)noexcept{return t&2047u;}
inline constexpr std::uint32_t ShRegMask=0x70001fffu;
inline bool ShDst(std::uint32_t t)noexcept{
    return (t&0x80000000u)&&(t&0x000f0000u)&&
        !(t&~(0x80000000u|ShRegMask|0x001f0000u));
}
inline bool ShSrc(std::uint32_t t)noexcept{
    const auto m=(t>>24)&15u;
    return (t&0x80000000u)&&!(t&~(0x80000000u|ShRegMask|0x0fff0000u))&&
        (m==0u||m==1u||m==11u||m==12u);
}
// D3D9 p0 is a four-component predicate register (type 19).
// Branch instructions require a replicated scalar swizzle; NOT is legal.
inline bool ShPredicate(std::uint32_t t)noexcept{
    const auto mod=(t>>24)&15u;
    return (t&0x80000000u)&&ShType(t)==19u&&ShReg(t)==0u&&
        !(t&~(0x80000000u|ShRegMask|0x0fff0000u))&&(mod==0u||mod==13u);
}
inline bool ShReplicate(std::uint32_t t)noexcept{
    const auto sw=(t>>16)&255u;
    return sw==0u||sw==0x55u||sw==0xaau||sw==0xffu;
}
inline bool ShPredicateScalar(std::uint32_t t)noexcept{
    return ShPredicate(t)&&ShReplicate(t);
}
inline bool ShBoolCondition(std::uint32_t t)noexcept{
    const auto mod=(t>>24)&15u;
    return (t&0x80000000u)&&ShType(t)==14u&&ShReg(t)<16u&&
        !(t&~(0x80000000u|ShRegMask|0x0fff0000u))&&(mod==0u||mod==13u);
}
inline unsigned ShArity(unsigned o)noexcept{
    switch(o){
    case 1:case 6:case 7:case 14:case 15:case 16:case 19:case 35:case 36:case 46:return 1;
    case 2:case 3:case 5:case 8:case 9:case 10:case 11:case 12:case 13:
    case 17:case 20:case 21:case 22:case 23:case 24:case 32:case 33:case 94:case 95:return 2;
    case 4:case 18:return 3;
    default:return 0;
    }
}
inline unsigned ShRows(unsigned o)noexcept{
    switch(o){case 20:case 22:return 4;case 21:case 23:return 3;case 24:return 2;default:return 0;}
}
struct ShaderAffine {
    std::array<float,5> coeff{};bool valid=false;
    static ShaderAffine Constant(float x)noexcept{
        ShaderAffine a{};a.valid=std::isfinite(x);a.coeff[4]=x;return a;
    }
    static ShaderAffine Input(unsigned i)noexcept{
        ShaderAffine a{};a.valid=true;a.coeff[i]=1.f;return a;
    }
    bool Uniform()const noexcept{
        return valid&&coeff[0]==0&&coeff[1]==0&&coeff[2]==0&&coeff[3]==0;
    }
};
inline ShaderAffine ShScale(ShaderAffine a,float b)noexcept{
    if(!a.valid||!std::isfinite(b))return {};
    for(auto& x:a.coeff){x*=b;if(!std::isfinite(x))return {};}
    return a;
}
inline ShaderAffine ShAdd(ShaderAffine a,const ShaderAffine& b)noexcept{
    if(!a.valid||!b.valid)return {};
    for(unsigned i=0;i<5;++i){a.coeff[i]+=b.coeff[i];if(!std::isfinite(a.coeff[i]))return {};}
    return a;
}
inline ShaderAffine ShMul(const ShaderAffine& a,const ShaderAffine& b)noexcept{
    if(a.Uniform())return ShScale(b,a.coeff[4]);
    if(b.Uniform())return ShScale(a,b.coeff[4]);
    return {};
}
using ShaderAffineVec=std::array<ShaderAffine,4>;
struct ShaderEpilogue {
    struct Op{unsigned opcode=0;std::uint32_t dst=0,predicate=0;std::array<std::uint32_t,3> src{},relative{};unsigned arity=0,control=0;std::size_t target=0;};
    bool vs3=false;unsigned position=0,position_input=16,spare_temp=0,spare_constant=0,constant_count=0;
    std::array<bool,256> defined{},used{};
    ShaderBoolConstants bool_used{},bool_defined{},bool_immediate{};
    ShaderBoolConstants int_used{},int_defined{};
    ShaderIntConstants int_immediate{};
    bool has_flow=false,has_relative=false,has_texture=false;
    std::array<bool,4> sampler_declared{},sampler_used{};
    std::array<bool,16> inputs{};
    // Exact original declaration semantics: 1=position, 2/3=color0/1, 4=UV0.
    std::array<unsigned,16> input_kind{};
    ShaderConstants immediate{};
    std::vector<Op> ops;
    std::vector<std::uint32_t> patched;
    bool Pos(std::uint32_t t)const noexcept{
        return vs3?(ShType(t)==6u&&ShReg(t)==position):(ShType(t)==4u&&ShReg(t)==0);
    }
};
inline bool BuildShaderEpilogue(const std::uint32_t* code,std::size_t n,
    unsigned max_constants,ShaderEpilogue& out){
    if(!code||n<6||n>16384||(code[0]!=0xfffe0200u&&code[0]!=0xfffe0300u))return false;
    ShaderEpilogue p{};p.vs3=code[0]==0xfffe0300u;p.position=p.vs3?2048u:0u;
    p.constant_count=(std::min)(max_constants,256u);
    if(p.constant_count<4)return false;
    const unsigned temp_count=p.vs3?32u:12u;
    std::array<bool,32> temps{};std::array<bool,12> outputs{};
    std::vector<std::size_t> rewrite;
    bool executed=false,ended=false;unsigned position_mask=0;
    std::array<std::size_t,16> branches{};unsigned nesting=0;
    std::array<std::size_t,2048> labels{};labels.fill(std::size_t(-1));
    std::size_t main_ret=n-1;bool main_ended=false,after_ret=false;
    const auto valid_reg=[&](std::uint32_t t,bool dst){
        const auto type=ShType(t),reg=ShReg(t);
        if(type==0&&reg<temp_count){temps[reg]=true;return true;}
        if(type==1&&!dst&&reg<p.inputs.size()&&p.inputs[reg])return true;
        if(type==2&&!dst&&reg<p.constant_count){p.used[reg]=true;return true;}
        if(p.vs3&&type==6&&reg<outputs.size()&&outputs[reg])return true;
        return !p.vs3&&((type==4&&reg<3)||(type==5&&reg<2)||(type==6&&reg<8));
    };
    for(std::size_t i=1;i<n;){
        const auto instr=code[i++];
        if(instr==0xffffu){ended=i==n&&!nesting&&(!main_ended||after_ret);break;}
        if((instr&0xffffu)==0xfffeu){
            const auto size=(instr>>16)&0x7fffu;
            if((instr&0x80000000u)||size>n-i)return false;
            i+=size;continue;
        }
        const auto op=instr&0xffffu,len=(instr>>24)&15u;
        const auto controls=(op==41u||op==45u||op==94u)?0x00070000u:0u;
        const bool predicated=(instr&0x10000000u)!=0;
        // Predicated arithmetic has its p0 source immediately after dst.
        // Do not silently admit predicated declarations or flow tokens.
        if((instr&(0xe0ff0000u&~controls))||len>n-i||
           (predicated&&(!p.vs3||(!ShArity(op)&&op!=37u)||op==46u||op==94u)))return false;
        if(after_ret&&op!=30u)return false;
        if(!op&&!len)continue;
        if(op==31){
            if(executed||len!=2)return false;
            const auto semantic=code[i++],dst=code[i++];
            if(!ShDst(dst))return false;
            const auto reg=ShReg(dst);
            if(ShType(dst)==10u){
                // Only exact DCL_2D s0..s3; other dimensions need their own
                // sampling semantics and must not be guessed as 2D.
                if(!p.vs3||reg>=4u||p.sampler_declared[reg]||
                   semantic!=0x90000000u||(dst&0x000f0000u)!=0x000f0000u||
                   (dst&0x00100000u))return false;
                p.sampler_declared[reg]=true;continue;
            }
            if(!(semantic&0x80000000u)||(semantic&~0x800f001fu))return false;
            const bool pos=(semantic&0x000f001fu)==0;
            if(ShType(dst)==1&&reg<p.inputs.size()){
                if(p.inputs[reg])return false;p.inputs[reg]=true;
                const auto usage=semantic&31u,index=(semantic>>16)&15u;
                if(pos){if(p.position_input!=16)return false;p.position_input=reg;p.input_kind[reg]=1;}
                else if(usage==10u&&index<2u)p.input_kind[reg]=2u+index;
                else if(usage==5u&&!index)p.input_kind[reg]=4u;
            }else if(p.vs3&&ShType(dst)==6&&reg<outputs.size()){
                if(outputs[reg])return false;outputs[reg]=true;
                if(pos){if(p.position!=2048)return false;p.position=reg;}
            }else return false;
            continue;
        }
        if(op==81){
            if(executed||len!=5)return false;
            const auto dst=code[i++],reg=ShReg(dst);
            if(!ShDst(dst)||ShType(dst)!=2||reg>=p.constant_count||p.defined[reg])return false;
            p.defined[reg]=p.used[reg]=true;
            for(auto& v:p.immediate[reg])v=std::bit_cast<float>(code[i++]);
            continue;
        }
        if(op==47u){ // DEFB, actual shader-local boolean constant.
            if(executed||len!=2u)return false;
            const auto dst=code[i++],value=code[i++],reg=ShReg(dst);
            if(!ShDst(dst)||ShType(dst)!=14u||reg>=16u||p.bool_defined[reg]||value>1u)return false;
            p.bool_defined[reg]=true;p.bool_immediate[reg]=value!=0u;continue;
        }
        if(op==48u){ // DEFI
            if(executed||len!=5u)return false;
            const auto dst=code[i++],reg=ShReg(dst);
            if(!ShDst(dst)||ShType(dst)!=7u||reg>=16u||p.int_defined[reg])return false;
            p.int_defined[reg]=true;
            for(auto& value:p.int_immediate[reg])value=std::bit_cast<std::int32_t>(code[i++]);
            continue;
        }
        if(op==25u||op==26u||op==28u||op==30u){
            if(p.position_input==16||p.position==2048)return false;
            executed=true;p.has_flow=true;
            ShaderEpilogue::Op item{};item.opcode=op;
            if(op==28u){
                if(len||nesting||after_ret)return false;
                if(!main_ended){main_ret=i-1;main_ended=true;}
                after_ret=true;
            }else{
                if(len!=(op==26u?2u:1u))return false;
                const auto label=code[i++],reg=ShReg(label);
                if(!ShSrc(label)||ShType(label)!=18u||((label>>24)&15u))return false;
                item.src[0]=label;
                if(op==30u){
                    if(!after_ret||nesting||labels[reg]!=std::size_t(-1))return false;
                    labels[reg]=p.ops.size();after_ret=false;
                }else if(op==26u){
                    const auto src=code[i++];
                    if(ShBoolCondition(src))p.bool_used[ShReg(src)]=true;
                    else if(!p.vs3||!ShPredicateScalar(src))return false;
                    item.src[1]=src;
                }
            }
            p.ops.push_back(item);continue;
        }
        if(op==27u||op==29u||op==38u||op==39u||op==44u||op==45u||op==96u){
            if(p.position_input==16||p.position==2048)return false;
            executed=true;p.has_flow=true;
            ShaderEpilogue::Op item{};item.opcode=op;
            if(op==27u||op==38u){
                if(nesting>=branches.size()||len!=(op==27u?2u:1u))return false;
                if(op==27u){
                    const auto loop=code[i++];
                    if(!ShSrc(loop)||ShType(loop)!=15u||ShReg(loop)!=0u||
                       ((loop>>24)&15u))return false;
                }
                const auto src=code[i++],reg=ShReg(src);
                if(!ShSrc(src)||ShType(src)!=7u||reg>=16u||((src>>24)&15u))return false;
                item.src[0]=src;p.int_used[reg]=true;
                branches[nesting++]=p.ops.size();
            }else if(op==29u||op==39u){
                if(len||!nesting)return false;
                const auto begin=branches[nesting-1];
                if(p.ops[begin].opcode!=(op==29u?27u:38u))return false;
                p.ops[begin].target=p.ops.size()+1u;item.target=begin;
                --nesting;
                for(std::size_t k=begin+1;k<p.ops.size();++k)
                    if((p.ops[k].opcode==44u||p.ops[k].opcode==45u||p.ops[k].opcode==96u)&&
                       p.ops[k].target==begin)p.ops[k].target=p.ops.size()+1u;
            }else{
                if(len!=(op==45u?2u:op==96u?1u:0u))return false;
                bool found_loop=false;
                for(unsigned j=nesting;j>0;--j){
                    const auto begin=branches[j-1];
                    if(p.ops[begin].opcode==27u||p.ops[begin].opcode==38u){
                        item.target=begin;found_loop=true;break;
                    }
                }
                if(!found_loop)return false;
                if(op==96u){ // BREAKP: scalar predicate, same loop target as BREAKC
                    const auto src=code[i++];
                    if(!p.vs3||!ShPredicateScalar(src))return false;
                    item.src[0]=src;
                }
                if(op==45u){
                    item.control=(instr>>16)&7u;
                    if(!item.control||item.control>6)return false;
                    for(unsigned j=0;j<2;++j){
                        const auto at=i;const auto src=code[i++],sw=(src>>16)&255u;
                        if(!ShSrc(src)||!valid_reg(src,false)||
                           (sw!=0u&&sw!=0x55u&&sw!=0xaau&&sw!=0xffu))return false;
                        if(p.Pos(src))rewrite.push_back(at);
                        item.src[j]=src;
                    }
                }
            }
            p.ops.push_back(item);continue;
        }
        if(op>=40u&&op<=43u){
            if(p.position_input==16||p.position==2048)return false;
            executed=true;p.has_flow=true;
            ShaderEpilogue::Op item{};item.opcode=op;
            if(op==40u||op==41u){ // IF bool or IFC scalar comparison
                if(nesting>=branches.size()||len!=(op==40u?1u:2u))return false;
                item.arity=len;
                if(op==40u){
                    const auto src=code[i++];
                    if(ShBoolCondition(src))p.bool_used[ShReg(src)]=true;
                    else if(!p.vs3||!ShPredicateScalar(src))return false;
                    item.src[0]=src;
                }else{
                    item.control=(instr>>16)&7u;
                    if(!item.control||item.control>6)return false;
                    for(unsigned j=0;j<2;++j){
                        const auto at=i;const auto src=code[i++];
                        const auto sw=(src>>16)&255u;
                        if(!ShSrc(src)||!valid_reg(src,false)||
                           (sw!=0u&&sw!=0x55u&&sw!=0xaau&&sw!=0xffu))return false;
                        if(p.Pos(src))rewrite.push_back(at);
                        item.src[j]=src;
                    }
                }
                branches[nesting++]=p.ops.size();
            }else{
                if(len||!nesting)return false;
                const auto previous=branches[nesting-1];
                if(op==42u){
                    if(p.ops[previous].opcode!=40u&&p.ops[previous].opcode!=41u)return false;
                    p.ops[previous].target=p.ops.size()+1u;
                    branches[nesting-1]=p.ops.size();
                }else{
                    if(p.ops[previous].opcode!=40u&&p.ops[previous].opcode!=41u&&p.ops[previous].opcode!=42u)return false;
                    p.ops[previous].target=p.ops.size()+1u;--nesting;
                }
            }
            p.ops.push_back(item);continue;
        }
        const auto arity=op==37u&&p.vs3?1u:ShArity(op);
        const unsigned extra=predicated?1u:0u;
        if(!arity||len<arity+1u+extra||len>2u*arity+1u+extra||
           p.position_input==16||p.position==2048)return false;
        const auto instruction_end=i+len;
        executed=true;ShaderEpilogue::Op item{};item.opcode=op;item.arity=arity;
        const auto offset=i;item.dst=code[i++];
        if(!ShDst(item.dst))return false;
        if(op==46u){
            if(ShType(item.dst)!=3u||ShReg(item.dst)!=0u||(item.dst&0x00100000u))return false;
            p.has_relative=true;
        }else if(op==94u){ // SETP comparison writes selected p0 lanes
            item.control=(instr>>16)&7u;
            if(!p.vs3||ShType(item.dst)!=19u||ShReg(item.dst)!=0u||
               (item.dst&0x00100000u)||!item.control||item.control>6u)return false;
            p.has_flow=true; // numeric evaluator only
        }else if(!valid_reg(item.dst,true))return false;
        if(op==37u&&(!p.vs3||ShType(item.dst)!=0u||
           ((item.dst>>16)&15u)>3u))return false;
        if(op==95u&&(!p.vs3||ShType(item.dst)!=0u))return false;
        if(p.Pos(item.dst)){position_mask|=(item.dst>>16)&15u;rewrite.push_back(offset);}
        if(predicated){
            if(i>=instruction_end||!ShPredicate(code[i]))return false;
            item.predicate=code[i++];p.has_flow=true;
        }
        for(unsigned j=0;j<arity;++j){
            if(i>=instruction_end)return false;
            const auto at=i;const auto raw=code[i++],t=raw&~0x2000u;
            if(op==95u&&j==1u){
                const auto sampler=ShReg(t);
                if(raw!=t||!ShSrc(t)||ShType(t)!=10u||sampler>=4u||
                   !p.sampler_declared[sampler]||((t>>24)&15u))return false;
                p.sampler_used[sampler]=true;p.has_texture=true;
                item.src[j]=t;continue;
            }
            if(!ShSrc(t)||!valid_reg(t,false))return false;
            if(op==37u&&!ShReplicate(t))return false;
            if(p.Pos(t))rewrite.push_back(at);
            if(raw&0x2000u){
                if(ShType(t)!=2u||i>=instruction_end)return false;
                const auto rel=code[i++],type=ShType(rel),sw=(rel>>16)&255u;
                if(!ShSrc(rel)||ShReg(rel)!=0u||((rel>>24)&15u)||
                   (type!=3u&&type!=15u)||
                   (sw!=0u&&sw!=0x55u&&sw!=0xaau&&sw!=0xffu&&!(type==15u&&sw==0xe4u)))return false;
                item.relative[j]=rel;p.has_relative=true;
            }
            item.src[j]=t;
        }
        if(i!=instruction_end)return false;
        if(const auto rows=ShRows(op)){
            const auto t=item.src[1],reg=ShReg(t);
            if(ShType(t)!=2||reg+rows>p.constant_count||(t&0x0fff0000u)!=0x00e40000u)return false;
            for(unsigned j=0;j<rows;++j)p.used[reg+j]=true;
        }
        p.ops.push_back(item);
    }
    if(!ended||position_mask!=15||p.ops.empty())return false;
    for(std::size_t k=0;k<p.ops.size();++k){
        auto& op=p.ops[k];
        if(op.opcode==25u||op.opcode==26u){
            const auto label=labels[ShReg(op.src[0])];
            if(label==std::size_t(-1)||label<=k||!main_ended)return false;
            op.target=label+1u;
        }
    }
    bool found=false;
    for(unsigned i=temp_count;i>0;--i)if(!temps[i-1]){p.spare_temp=i-1;found=true;break;}
    if(!found)return false;
    found=false;
    for(unsigned i=p.constant_count;i>=4;--i){
        const auto j=i-4;
        if(!p.used[j]&&!p.used[j+1]&&!p.used[j+2]&&!p.used[j+3]){
            p.spare_constant=j;found=true;break;
        }
    }
    if(!found)return false;
    p.patched.assign(code,code+n-1);
    for(auto i:rewrite)p.patched[i]=(p.patched[i]&~ShRegMask)|p.spare_temp;
    std::array<std::uint32_t,16> epilogue{};
    for(unsigned j=0;j<4;++j){
        epilogue[4*j]=0x03000009u; // DP4
        epilogue[4*j+1]=(p.vs3?0xe0000000u:0xc0000000u)|p.position|(1u<<(16+j));
        epilogue[4*j+2]=0x80e40000u|p.spare_temp;
        epilogue[4*j+3]=0xa0e40000u|(p.spare_constant+j);
    }
    // The actual main RET, not the last subroutine RET, owns eye output.
    p.patched.insert(p.patched.begin()+main_ret,epilogue.begin(),epilogue.end());
    p.patched.push_back(0xffffu);out=std::move(p);return true;
}
// Execute symbolic affine POSITION flow using current original shader
// constants. Other outputs may depend on arbitrary original arithmetic;
// the GPU variant preserves them, even if the CPU cannot model them.
inline bool ShaderOutputAffine(const ShaderEpilogue& p,const ShaderConstants& constants,
    ShaderAffineVec& out)noexcept{
    if(p.has_flow||p.has_relative||p.has_texture)return false; // numeric evaluator follows actual per-vertex branch
    std::array<ShaderAffineVec,32> temp{};std::array<ShaderAffineVec,16> output{};
    const auto slot=[&](unsigned type,unsigned reg){
        if(p.vs3)return type==6&&reg<12?reg:16u;
        if(type==4&&reg<3)return reg;
        if(type==5&&reg<2)return reg+3;
        if(type==6&&reg<8)return reg+5;
        return 16u;
    };
    const auto read=[&](std::uint32_t t){
        ShaderAffineVec raw{},v{};const auto type=ShType(t),reg=ShReg(t),mod=(t>>24)&15u;
        if(type==0&&reg<temp.size())raw=temp[reg];
        else if(type==1&&reg==p.position_input)for(unsigned i=0;i<4;++i)raw[i]=ShaderAffine::Input(i);
        else if(type==2&&reg<p.constant_count)
            for(unsigned i=0;i<4;++i)raw[i]=ShaderAffine::Constant((p.defined[reg]?p.immediate[reg]:constants[reg])[i]);
        else if(auto index=slot(type,reg);index<output.size())raw=output[index];
        for(unsigned i=0;i<4;++i){
            v[i]=raw[(t>>(16+2*i))&3u];
            if(mod==11||mod==12)v[i]=v[i].Uniform()?ShaderAffine::Constant(std::abs(v[i].coeff[4])):ShaderAffine{};
            if(mod==1||mod==12)v[i]=ShScale(v[i],-1);
        }
        return v;
    };
    const auto dot=[](const ShaderAffineVec& a,const ShaderAffineVec& b,unsigned n){
        auto sum=ShaderAffine::Constant(0);
        for(unsigned j=0;j<n;++j)sum=ShAdd(sum,ShMul(a[j],b[j]));return sum;
    };
    for(const auto& op:p.ops){
        std::array<ShaderAffineVec,3> s{};for(unsigned j=0;j<op.arity;++j)s[j]=read(op.src[j]);
        ShaderAffineVec v{};
        if(auto rows=ShRows(op.opcode)){
            for(unsigned j=0;j<rows;++j)v[j]=dot(s[0],read(op.src[1]+j),op.opcode<=21?4u:3u);
        }else if(op.opcode==8||op.opcode==9)v.fill(dot(s[0],s[1],op.opcode==8?3u:4u));
        else for(unsigned j=0;j<4;++j){
            const auto& a=s[0][j];const auto& b=s[1][j];const auto& c=s[2][j];
            switch(op.opcode){
            case 1:v[j]=a;break;
            case 2:v[j]=ShAdd(a,b);break;
            case 3:v[j]=ShAdd(a,ShScale(b,-1));break;
            case 4:v[j]=ShAdd(ShMul(a,b),c);break;
            case 5:v[j]=ShMul(a,b);break;
            case 6:if(s[0][0].Uniform()&&s[0][0].coeff[4]!=0)
                v[j]=ShaderAffine::Constant(1.f/s[0][0].coeff[4]);break;
            case 10:case 11:if(a.Uniform()&&b.Uniform())v[j]=ShaderAffine::Constant(
                op.opcode==10?(std::min)(a.coeff[4],b.coeff[4]):(std::max)(a.coeff[4],b.coeff[4]));break;
            case 18:v[j]=ShAdd(ShMul(a,b),ShMul(ShAdd(ShaderAffine::Constant(1),ShScale(a,-1)),c));break;
            case 35:if(a.Uniform())v[j]=ShaderAffine::Constant(std::abs(a.coeff[4]));break;
            default:break; // unknown position dependency cannot pass
            }
        }
        ShaderAffineVec* dest=nullptr;
        if(ShType(op.dst)==0&&ShReg(op.dst)<temp.size())dest=&temp[ShReg(op.dst)];
        else if(auto index=slot(ShType(op.dst),ShReg(op.dst));index<output.size())dest=&output[index];
        if(!dest)return false;
        for(unsigned j=0;j<4;++j)if(op.dst&(1u<<(16+j))){
            if(op.dst&0x00100000u)v[j]=v[j].Uniform()?ShaderAffine::Constant(std::clamp(v[j].coeff[4],0.f,1.f)):ShaderAffine{};
            (*dest)[j]=v[j];
        }
    }
    auto v=output[p.vs3?p.position:0u];
    for(const auto& a:v)if(!a.valid)return false;
    out=v;return true;
}
inline bool EvaluateShaderAffine(const ShaderAffineVec& map,const ShaderVec& input,ShaderVec& out)noexcept{
    ShaderVec v{};
    for(unsigned i=0;i<4;++i){
        if(!map[i].valid)return false;
        v[i]=map[i].coeff[4];
        for(unsigned j=0;j<4;++j)v[i]+=map[i].coeff[j]*input[j];
        if(!std::isfinite(v[i]))return false;
    }
    out=v;return true;
}
}
