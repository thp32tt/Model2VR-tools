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
// Snapshot only non-render-target, single-level managed FLOAT4 texture
// with the exact point/clamp sampler. Unsupported data remains unknown.
// This path never copies a mono render target into the eye camera.
inline void ReadOriginalVertexTextures(IDirect3DDevice9* d,
    const ShaderEpilogue& p,ShaderTextures& out){
    for(unsigned i=0;i<4;++i){
        auto& sample=out[i];sample={};
        if(!p.sampler_used[i])continue;
        const DWORD stage=D3DVERTEXTEXTURESAMPLER0+i;
        IDirect3DBaseTexture9* base=nullptr;
        const auto texture_hr=d->GetTexture(stage,&base);
        if(FAILED(texture_hr)){if(base)base->Release();continue;}
        if(!base){sample.unbound=true;continue;}
        struct Release {IDirect3DBaseTexture9* p;~Release(){p->Release();}} release{base};
        if(base->GetType()!=D3DRTYPE_TEXTURE||base->GetLevelCount()!=1u)continue;
        auto* texture=static_cast<IDirect3DTexture9*>(base);
        D3DSURFACE_DESC desc{};
        if(FAILED(texture->GetLevelDesc(0,&desc))||
           desc.Format!=D3DFMT_A32B32G32R32F||desc.Pool!=D3DPOOL_MANAGED||
           desc.Usage!=0u||!desc.Width||!desc.Height||
           desc.Width>256u||desc.Height>256u)continue;
        const auto state=[&](D3DSAMPLERSTATETYPE kind,DWORD expected){
            DWORD value=0;return SUCCEEDED(d->GetSamplerState(stage,kind,&value))&&value==expected;
        };
        if(!state(D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP)||
           !state(D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP)||
           !state(D3DSAMP_MINFILTER,D3DTEXF_POINT)||
           !state(D3DSAMP_MAGFILTER,D3DTEXF_POINT)||
           !state(D3DSAMP_MIPFILTER,D3DTEXF_NONE)||
           !state(D3DSAMP_MIPMAPLODBIAS,0u)||
           !state(D3DSAMP_MAXMIPLEVEL,0u)||!state(D3DSAMP_SRGBTEXTURE,0u))continue;
        // Allocate BEFORE locking; a failed allocation cannot strand a lock.
        std::vector<ShaderVec> pixels;
        try{pixels.resize(std::size_t(desc.Width)*desc.Height);}catch(...){continue;}
        D3DLOCKED_RECT locked{};
        if(FAILED(texture->LockRect(0,&locked,nullptr,D3DLOCK_READONLY)))continue;
        const auto row_bytes=std::size_t(desc.Width)*sizeof(ShaderVec);
        const bool readable=locked.pBits&&locked.Pitch>0&&std::size_t(locked.Pitch)>=row_bytes;
        if(readable)for(unsigned y=0;y<desc.Height;++y)
            std::memcpy(pixels.data()+std::size_t(y)*desc.Width,
                static_cast<const std::uint8_t*>(locked.pBits)+std::size_t(y)*locked.Pitch,row_bytes);
        if(FAILED(texture->UnlockRect(0))||!readable)continue;
        sample.width=desc.Width;sample.height=desc.Height;sample.texels=std::move(pixels);
    }
}
struct ShaderEyeReplay {
    ShaderVariant* variant=nullptr;
    ShaderAffineVec affine{};
    ShaderConstants constants{};
    ShaderBoolConstants booleans{};
    ShaderIntConstants integers{};
    ShaderTextures textures{};
    bool affine_ready=false;
    std::array<float,16> saved{};
    std::array<CameraMatrix,2> transform{};
    bool Prepare(IDirect3DDevice9* d,ShaderVariant* entry)noexcept{
        if(!entry)return false;
        if(!ReadOriginalShaderConstants(d,entry->program,constants)||
           !ReadOriginalShaderBooleans(d,entry->program,booleans)||
           !ReadOriginalShaderIntegers(d,entry->program,integers)||
           FAILED(d->GetVertexShaderConstantF(entry->program.spare_constant,saved.data(),4)))return false;
        ReadOriginalVertexTextures(d,entry->program,textures);
        affine_ready=ShaderOutputAffine(entry->program,constants,affine);
        variant=entry;return true;
    }
    bool Evaluate(const std::uint8_t* bytes,ShaderVec& clip)const noexcept{
        if(!variant||!bytes)return false;
        if(affine_ready){ShaderVec input{};std::memcpy(input.data(),bytes,16);
            return EvaluateShaderAffine(affine,input,clip);}
        return EvaluateShaderVertex(variant->program,constants,bytes,clip,&booleans,&integers,&textures);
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
