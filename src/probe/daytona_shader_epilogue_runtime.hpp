#pragma once
#include "daytona_shader_epilogue.hpp"
#include "daytona_shader_vertex_eval.hpp"
#include "daytona_calibrated_camera.hpp"
#include <d3d9.h>
#include <bcrypt.h>
#include <cstring>
namespace m2vr::daytona {
template<class Shader> inline bool ReadAffineShaderCode(Shader* shader,
    std::vector<std::uint32_t>& code,std::string& sha){
    UINT bytes=0;
    if(!shader||FAILED(shader->GetFunction(nullptr,&bytes))||
       bytes<8u||bytes>65536u||bytes%4u)return false;
    code.resize(bytes/4u);UINT actual=bytes;
    if(FAILED(shader->GetFunction(code.data(),&actual))||actual!=bytes)return false;
    BCRYPT_ALG_HANDLE alg=nullptr;
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return false;
    std::array<unsigned char,32> digest{};
    const auto hr=BCryptHash(alg,nullptr,0,reinterpret_cast<PUCHAR>(code.data()),
        bytes,digest.data(),static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(alg,0);
    if(hr<0)return false;
    constexpr char hex[]="0123456789abcdef";
    sha.clear();
    for(auto b:digest){sha+=hex[b>>4];sha+=hex[b&15];}
    return true;
}
template<class Shader> class OriginalShaderIdentityCache {
public:
    ~OriginalShaderIdentityCache(){Reset();}
    OriginalShaderIdentityCache()=default;
    OriginalShaderIdentityCache(const OriginalShaderIdentityCache&)=delete;
    void Reset()noexcept{
        for(auto& entry:entries_){if(entry.source)entry.source->Release();entry.source=nullptr;entry.digest.clear();}
        cursor_=0;
    }
    bool Digest(Shader* shader,std::string& out){
        if(!shader){out="-";return true;}
        for(const auto& e:entries_)if(e.source==shader){out=e.digest;return true;}
        std::vector<std::uint32_t> code;std::string sha;
        if(!ReadAffineShaderCode(shader,code,sha))return false;
        out=sha;
        auto& entry=entries_[cursor_++%entries_.size()];
        shader->AddRef();if(entry.source)entry.source->Release();
        entry.source=shader;entry.digest=std::move(sha);return true;
    }
private:
    struct Entry{Shader* source=nullptr;std::string digest;};
    std::array<Entry,32> entries_{};
    std::size_t cursor_=0;
};
inline bool ReadOriginalShaderConstants(IDirect3DDevice9* d,const ShaderEpilogue& p,
    ShaderConstants& out)noexcept{
    // Read only referenced float-constant runs, never the whole bank.
    for(unsigned i=0;i<p.constant_count;){
        if((!p.has_relative&&!p.used[i])||p.defined[i]){++i;continue;}
        const unsigned start=i++;
        while(i<p.constant_count&&(p.has_relative||p.used[i])&&!p.defined[i])++i;
        if(FAILED(d->GetVertexShaderConstantF(start,out[start].data(),i-start)))return false;
    }
    return true;
}
inline bool ReadOriginalShaderBooleans(IDirect3DDevice9* d,const ShaderEpilogue& p,
    ShaderBoolConstants& out)noexcept{
    for(unsigned i=0;i<16;++i)if(p.bool_used[i]&&!p.bool_defined[i]){
        BOOL value=FALSE;
        if(FAILED(d->GetVertexShaderConstantB(i,&value,1)))return false;
        out[i]=value!=FALSE;
    }
    return true;
}
inline bool ReadOriginalShaderIntegers(IDirect3DDevice9* d,const ShaderEpilogue& p,
    ShaderIntConstants& out)noexcept{
    for(unsigned i=0;i<16;++i)if(p.int_used[i]&&!p.int_defined[i]){
        int values[4]{};
        if(FAILED(d->GetVertexShaderConstantI(i,values,1)))return false;
        for(unsigned j=0;j<4;++j)out[i][j]=values[j];
    }
    return true;
}
struct ShaderVariant {
    IDirect3DVertexShader9* original=nullptr;
    IDirect3DVertexShader9* generated=nullptr;
    std::string sha;
    ShaderEpilogue program;
    void Reset()noexcept{
        if(generated)generated->Release();
        if(original)original->Release();
        original=nullptr;generated=nullptr;sha.clear();program={};
    }
};
class ShaderVariantCache {
public:
    ~ShaderVariantCache(){Reset();}
    ShaderVariantCache()=default;
    ShaderVariantCache(const ShaderVariantCache&)=delete;
    void Reset()noexcept{for(auto& e:entries_)e.Reset();}
    ShaderVariant* Acquire(IDirect3DDevice9* d,IDirect3DVertexShader9* original,
        const std::string& expected,unsigned max_constants){
        ShaderVariant* free=nullptr;
        for(auto& e:entries_){
            if(e.original==original)return e.sha==expected?&e:nullptr;
            if(!e.original&&!free)free=&e;
        }
        if(!free||!d||!original||!ValidDigest(expected))return nullptr;
        std::vector<std::uint32_t> code;std::string actual;
        ShaderEpilogue program{};
        if(!ReadAffineShaderCode(original,code,actual)||actual!=expected||
           !BuildShaderEpilogue(code.data(),code.size(),max_constants,program))return nullptr;
        // Original GPU code stays local; the driver validates the
        // rewritten program and rejects unsupported resource limits.
        IDirect3DVertexShader9* created=nullptr;
        const auto hr=d->CreateVertexShader(reinterpret_cast<const DWORD*>(program.patched.data()),&created);
        if(FAILED(hr)||!created){if(created)created->Release();return nullptr;}
        free->original=original;original->AddRef();free->generated=created;
        free->sha=std::move(actual);free->program=std::move(program);return free;
    }
private:
    std::array<ShaderVariant,12> entries_{};
};
struct ShaderEyeReplay {
    ShaderVariant* variant=nullptr;
    ShaderAffineVec affine{};
    ShaderConstants constants{};
    ShaderBoolConstants booleans{};
    ShaderIntConstants integers{};
    bool affine_ready=false;
    std::array<float,16> saved{};
    std::array<CameraMatrix,2> transform{};
    bool Prepare(IDirect3DDevice9* d,ShaderVariant* entry)noexcept{
        if(!entry)return false;
        if(!ReadOriginalShaderConstants(d,entry->program,constants)||
           !ReadOriginalShaderBooleans(d,entry->program,booleans)||
           !ReadOriginalShaderIntegers(d,entry->program,integers)||
           FAILED(d->GetVertexShaderConstantF(entry->program.spare_constant,saved.data(),4)))return false;
        affine_ready=ShaderOutputAffine(entry->program,constants,affine);
        variant=entry;return true;
    }
    bool Evaluate(const std::uint8_t* bytes,ShaderVec& clip)const noexcept{
        if(!variant||!bytes)return false;
        if(affine_ready){ShaderVec input{};std::memcpy(input.data(),bytes,16);
            return EvaluateShaderAffine(affine,input,clip);}
        return EvaluateShaderVertex(variant->program,constants,bytes,clip,&booleans,&integers);
    }
    bool Apply(IDirect3DDevice9* d,unsigned eye)const noexcept{
        if(!variant)return true;
        CameraMatrix columns{};
        for(unsigned i=0;i<4;++i)for(unsigned j=0;j<4;++j)columns[i*4+j]=transform[eye][j*4+i];
        return SUCCEEDED(d->SetVertexShader(variant->generated))&&
            SUCCEEDED(d->SetVertexShaderConstantF(variant->program.spare_constant,columns.data(),4));
    }
    bool Restore(IDirect3DDevice9* d)const noexcept{
        if(!variant)return true;
        const auto a=d->SetVertexShader(variant->original);
        const auto b=d->SetVertexShaderConstantF(variant->program.spare_constant,saved.data(),4);
        return SUCCEEDED(a)&&SUCCEEDED(b);
    }
};
}
