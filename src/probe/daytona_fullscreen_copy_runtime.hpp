#pragma once
#include "daytona_fullscreen_copy.hpp"
#include <d3d9.h>
namespace m2vr::daytona {
inline bool OriginalCopyRasterState(IDirect3DDevice9* d)noexcept{
    const auto equals=[&](D3DRENDERSTATETYPE state,DWORD expected){
        DWORD value=0;return SUCCEEDED(d->GetRenderState(state,&value))&&value==expected;
    };
    return equals(D3DRS_ZENABLE,D3DZB_FALSE)&&equals(D3DRS_STENCILENABLE,FALSE)&&
        equals(D3DRS_ALPHABLENDENABLE,FALSE)&&equals(D3DRS_ALPHATESTENABLE,FALSE)&&
        equals(D3DRS_SCISSORTESTENABLE,FALSE)&&equals(D3DRS_FOGENABLE,FALSE)&&
        equals(D3DRS_CLIPPLANEENABLE,0)&&equals(D3DRS_CULLMODE,D3DCULL_NONE)&&
        equals(D3DRS_FILLMODE,D3DFILL_SOLID)&&equals(D3DRS_COLORWRITEENABLE,15u)&&
        equals(D3DRS_WRAP0,0u);
}
inline bool OriginalCopySampler(IDirect3DDevice9* d,unsigned& sampler,
    bool reviewed_affine=false)noexcept{
    DWORD fvf=0;
    IDirect3DVertexShader9* vs=nullptr;
    const auto vhr=d->GetVertexShader(&vs);
    const bool fixed=SUCCEEDED(vhr)&&!vs;
    if(vs)vs->Release();
    if(!fixed||FAILED(d->GetFVF(&fvf))||fvf!=(D3DFVF_XYZRHW|D3DFVF_TEX1)||
       !OriginalCopyRasterState(d))return false;
    IDirect3DPixelShader9* ps=nullptr;
    const auto phr=d->GetPixelShader(&ps);
    if(FAILED(phr)){if(ps)ps->Release();return false;}
    bool ok=false;
    if(ps){
        std::array<std::uint32_t,256> code{};UINT bytes=0;
        if(SUCCEEDED(ps->GetFunction(nullptr,&bytes))&&bytes>=4u&&
           bytes<=sizeof(code)&&bytes%4u==0){
            UINT actual=bytes;
            if(SUCCEEDED(ps->GetFunction(code.data(),&actual))&&actual==bytes){
                ok=PixelIdentityCopySampler(code.data(),bytes/4u,sampler);
                if(!ok&&reviewed_affine){
                    PixelWorldAffineCopy affine{};
                    ShaderVec gain{},bias{};
                    ok=PixelWorldAffineSampler(code.data(),bytes/4u,affine)&&
                        SUCCEEDED(d->GetPixelShaderConstantF(affine.gain,gain.data(),1))&&
                        (affine.bias==2048u||SUCCEEDED(d->GetPixelShaderConstantF(
                            affine.bias,bias.data(),1)))&&WorldAffineColorPreserved(gain,bias);
                    if(ok)sampler=affine.sampler;
                }
            }
        }
        ps->Release();
    }else{
        const auto stage=[&](DWORD slot,D3DTEXTURESTAGESTATETYPE state,DWORD expected){
            DWORD value=0;return SUCCEEDED(d->GetTextureStageState(slot,state,&value))&&value==expected;
        };
        ok=stage(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1)&&
            stage(0,D3DTSS_COLORARG1,D3DTA_TEXTURE)&&
            stage(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1)&&
            stage(0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE)&&
            stage(0,D3DTSS_RESULTARG,D3DTA_CURRENT)&&
            stage(0,D3DTSS_TEXCOORDINDEX,0u)&&
            stage(0,D3DTSS_TEXTURETRANSFORMFLAGS,D3DTTFF_DISABLE)&&
            stage(1,D3DTSS_COLOROP,D3DTOP_DISABLE);
        sampler=0;
    }
    if(!ok||sampler>=16)return false;
    // No border sampling or arbitrary mip selection may substitute
    // unrelated colors at the source edges.
    DWORD u=0,v=0,mip=0;
    return SUCCEEDED(d->GetSamplerState(sampler,D3DSAMP_ADDRESSU,&u))&&
        SUCCEEDED(d->GetSamplerState(sampler,D3DSAMP_ADDRESSV,&v))&&
        SUCCEEDED(d->GetSamplerState(sampler,D3DSAMP_MIPFILTER,&mip))&&
        u==D3DTADDRESS_CLAMP&&v==D3DTADDRESS_CLAMP&&mip==D3DTEXF_NONE;
}
}
