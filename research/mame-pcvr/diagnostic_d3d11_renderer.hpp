// SPDX-License-Identifier: GPL-2.0-or-later
// Native D3D11 geometry and base-mip material preview. HUD/LOD remain incomplete.
// Use a dedicated D3D11 immediate context, never the running game's context.
#pragma once
#include "stereo_packet.hpp"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <utility>
namespace model2vr_mame {
using Microsoft::WRL::ComPtr;
struct PreviewEyePair {
    std::uint64_t frame=0;
    unsigned width=0,height=0;
    std::array<ComPtr<ID3D11Texture2D>,2> colors{};
};
struct PreviewVertex {
    std::array<float,4> position,color;
    std::array<float,2> uv;
    std::array<std::uint32_t,4> header;
    std::array<std::uint32_t,2> material;
};
inline bool BuildPreviewVertices(const StereoPacket& p,unsigned eye,
                                  std::vector<PreviewVertex>& output){
    if(eye>1||p.triangles.empty()||p.triangles.size()>32768u*6u||
       (!p.material.empty()&&p.material.size()!=MaterialBytes))return false;
    try{
        std::vector<PreviewVertex> vertices;
        vertices.reserve(p.triangles.size()*3);
        for(const auto& triangle:p.triangles){
            if(triangle.luma>255)return false;
            const auto& h=triangle.texture;
            if(!p.material.empty()&&(h[0]&0x4000u)){
                const unsigned width=32u<<(h[0]&7u),height=32u<<((h[0]>>3)&7u);
                if(32u*(h[2]&63u)+width>2048u||32u*((h[2]>>6)&31u)+height>1024u)return false;
            }
            // Geometry-only legacy packet retains diagnostic color.
            const std::array<float,4> color{
                .25f+.75f*(float(triangle.luma)/255.f),
                .25f+.75f*(float(triangle.bucket&255u)/255.f),
                .5f,1.f};
            for(const auto& v:triangle.vertices){
                for(float x:v.clip[eye])if(!std::isfinite(x)||std::abs(x)>1e12f)return false;
                for(float x:v.uv)if(!std::isfinite(x)||std::abs(x)>1000000.f)return false;
                vertices.push_back({v.clip[eye],color,v.uv,{h[0],h[1],h[2],h[3]},
                    {triangle.luma,p.material.empty()?0u:1u}});
            }
        }
        output=std::move(vertices);
        return true;
    }catch(...){return false;}
}
class DiagnosticD3D11Renderer {
public:
    // Own a dedicated immediate context; never modify emulator render state.
    explicit DiagnosticD3D11Renderer(ID3D11Device* device,ID3D11DeviceContext* context)
        :device_(device),context_(context){}
    bool Initialize(){
        if(!device_||!context_||context_->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return false;
        ComPtr<ID3D11Device> owner;
        context_->GetDevice(owner.GetAddressOf());
        if(owner.Get()!=device_.Get())return false;
        static constexpr char shader[]=R"(
// Board material semantics independently adapted from MAME 0.289
// model2rd.ipp, BSD-3-Clause; R. Belmont, Olivier Galibert, ElSemi,
// Angelo Salese, Matthew Daniels. Base mip only; no microtexture.
Buffer<uint> board : register(t0);
struct V { float4 pos:POSITION; float4 col:COLOR; float2 uv:TEXCOORD0;
           uint4 head:TEXCOORD1; uint2 mat:TEXCOORD2; };
struct P { float4 pos:SV_Position; nointerpolation float4 col:COLOR;
           float2 uv:TEXCOORD0; nointerpolation uint4 head:TEXCOORD1;
           nointerpolation uint2 mat:TEXCOORD2; };
P VS(V v) { P p; p.pos=v.pos; p.col=v.col; p.uv=v.uv; p.head=v.head; p.mat=v.mat; return p; }
uint byte_at(uint n) { return (board[n>>2]>>((n&3)*8))&255; }
uint word_at(uint n) { return (board[n>>2]>>((n&2)*8))&65535; }
float4 palette_color(uint h3,uint lum) {
    uint c=word_at(2*(4096+(h3>>6)));
    uint r=byte_at(16384+2*((c&31)*256+lum));
    uint g=byte_at(16384+2*(8192+((c>>5)&31)*256+lum));
    uint b=byte_at(16384+2*(16384+((c>>10)&31)*256+lum));
    return float4(float(byte_at(98304+r)),float(byte_at(98304+g)),float(byte_at(98304+b)),255.0)/255.0;
}
uint texel(uint2 origin,uint2 p,uint sheet) {
    uint2 xy=origin+p;
    if(xy.x>=1024){xy.x-=1024;xy.y^=1024;}
    uint offset=(xy.y/2)*512+xy.x/2;
    uint packed=board[(98560+sheet*1048576)/4+offset/2];
    uint shift=(offset&1)*16+((p.y&1)==0?8:0)+((p.x&1)==0?4:0);
    return ((packed>>shift)&15)*16;
}
uint blend_tex(uint a,uint b,uint f) { return (a+(((b-a)*f)>>8))&0x00ff00ff; }
// Repeat/mirror the integer tile coordinate; without smooth wrap
// replicate the two edge samples in the half-texel transition interval.
uint3 axis_samples(int coord,uint width,bool mirror,bool wrap) {
    if(mirror&&(coord&int(width*256)))coord=~coord;
    coord-=128;
    uint f=uint(coord)&255;
    uint p0=uint(coord>>8)&(width-1);
    uint p1=(p0+1)&(width-1);
    if(!wrap&&p1==0){
        if(f>=128){p0=0;p1=1;f=0;}
        else {p1=p0;p0--;f=256;}
    }
    return uint3(p0,p1,f);
}
uint sample_base(P p,bool transparent) {
    uint h=p.head.x;
    uint2 size=uint2(32u<<(h&7),32u<<((h>>3)&7));
    uint2 origin=uint2(32*(p.head.z&63),32*((p.head.z>>6)&31));
    bool mx=(h&256)!=0,my=(h&512)!=0;
    // Original raw UV is in eighth-texel units; 256 fixed units/texel.
    uint3 u=axis_samples(int(p.uv.x*32.0),size.x,mx,(h&64)!=0&&!mx);
    uint3 v=axis_samples(int(p.uv.y*32.0),size.y,my,(h&128)!=0&&!my);
    uint sheet=(p.head.z>>12)&1;
    uint a=texel(origin,uint2(u.x,v.x),sheet);
    uint b=texel(origin,uint2(u.y,v.x),sheet);
    uint c=texel(origin,uint2(u.x,v.y),sheet);
    uint d=texel(origin,uint2(u.y,v.y),sheet);
    if(transparent){
        if(a!=240)a|=0x00800000;if(b!=240)b|=0x00800000;
        if(c!=240)c|=0x00800000;if(d!=240)d|=0x00800000;
        if(a==240)a=b&255;if(b==240)b=a&255;
        if(c==240)c=d&255;if(d==240)d=c&255;
    }
    uint ab=blend_tex(a,b,u.z),cd=blend_tex(c,d,u.z);
    if(transparent){
        if(ab==240)ab=cd&255;if(cd==240)cd=ab&255;
    }
    return blend_tex(ab,cd,v.z);
}
float4 PS(P p):SV_Target {
    if(p.mat.y==0)return p.col;
    uint h=p.head.x;
    if((h&0x8000)!=0&&((uint(p.pos.x)^uint(p.pos.y))&1)==0)discard;
    bool transparent=(h&0x2000)!=0;
    if((h&0x4000)==0){
        if(transparent)discard;
        return palette_color(p.head.w,p.mat.x>>2);
    }
    uint t=sample_base(p,transparent);
    if(transparent&&t<0x00400000)discard;
    uint lum=min(63u,byte_at(65536+((p.head.y&255)<<7)+((t&255)>>1))*p.mat.x/256);
    return palette_color(p.head.w,lum);
}
)";
        ComPtr<ID3DBlob> vs,ps,errors;
        if(FAILED(D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,
                "VS","vs_4_0",D3DCOMPILE_ENABLE_STRICTNESS,0,vs.GetAddressOf(),errors.GetAddressOf()))||
           FAILED(D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,
                "PS","ps_4_0",D3DCOMPILE_ENABLE_STRICTNESS,0,ps.GetAddressOf(),nullptr)))return false;
        if(FAILED(device_->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,vs_.ReleaseAndGetAddressOf()))||
           FAILED(device_->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,ps_.ReleaseAndGetAddressOf())))return false;
        const D3D11_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,16,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,32,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32B32A32_UINT,0,40,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",2,DXGI_FORMAT_R32G32_UINT,0,56,D3D11_INPUT_PER_VERTEX_DATA,0}
        };
        static_assert(sizeof(PreviewVertex)==64);
        if(FAILED(device_->CreateInputLayout(layout,5,vs->GetBufferPointer(),vs->GetBufferSize(),
                layout_.ReleaseAndGetAddressOf())))return false;
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode=D3D11_FILL_SOLID;raster.CullMode=D3D11_CULL_NONE;
        raster.DepthClipEnable=TRUE;
        if(FAILED(device_->CreateRasterizerState(&raster,raster_.ReleaseAndGetAddressOf())))return false;
        // Arcade polygon order preview: first visible primitive owns a pixel.
        // Discarded checker/transparent pixels must not acquire stencil ownership.
        D3D11_DEPTH_STENCIL_DESC depth{};
        depth.DepthEnable=FALSE;depth.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
        depth.DepthFunc=D3D11_COMPARISON_ALWAYS;
        depth.StencilEnable=TRUE;depth.StencilReadMask=depth.StencilWriteMask=0xff;
        depth.FrontFace={D3D11_STENCIL_OP_KEEP,D3D11_STENCIL_OP_KEEP,
                         D3D11_STENCIL_OP_INCR_SAT,D3D11_COMPARISON_EQUAL};
        depth.BackFace=depth.FrontFace;
        if(FAILED(device_->CreateDepthStencilState(&depth,order_.ReleaseAndGetAddressOf())))return false;
        ready_=true;return true;
    }
    bool Render(const StereoPacket& p,unsigned width,unsigned height,PreviewEyePair& out){
        if(!ready_||!width||!height||width>4096||height>4096||
           !p.total||!p.selected||p.selected>p.total)return false;
        // Preflight and allocate both eyes before drawing; old output stays
        // untouched unless both new render targets have been produced.
        PreviewEyePair candidate;
        candidate.frame=p.frame;candidate.width=width;candidate.height=height;
        std::array<ComPtr<ID3D11RenderTargetView>,2> rt;
        std::array<ComPtr<ID3D11DepthStencilView>,2> ds;
        std::array<ComPtr<ID3D11Buffer>,2> vb;
        std::array<std::vector<PreviewVertex>,2> vertices;
        D3D11_TEXTURE2D_DESC color{};
        color.Width=width;color.Height=height;color.MipLevels=1;color.ArraySize=1;
        color.Format=DXGI_FORMAT_R8G8B8A8_UNORM;color.SampleDesc.Count=1;
        color.Usage=D3D11_USAGE_DEFAULT;
        color.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        D3D11_TEXTURE2D_DESC depth=color;
        depth.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;depth.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        for(unsigned eye=0;eye<2;++eye){
            if(!BuildPreviewVertices(p,eye,vertices[eye]))return false;
            D3D11_BUFFER_DESC b{};
            b.ByteWidth=static_cast<UINT>(vertices[eye].size()*sizeof(PreviewVertex));
            b.Usage=D3D11_USAGE_IMMUTABLE;b.BindFlags=D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA data{};data.pSysMem=vertices[eye].data();
            ComPtr<ID3D11Texture2D> depth_texture;
            if(FAILED(device_->CreateBuffer(&b,&data,vb[eye].GetAddressOf()))||
               FAILED(device_->CreateTexture2D(&color,nullptr,candidate.colors[eye].GetAddressOf()))||
               FAILED(device_->CreateRenderTargetView(candidate.colors[eye].Get(),nullptr,rt[eye].GetAddressOf()))||
               FAILED(device_->CreateTexture2D(&depth,nullptr,depth_texture.GetAddressOf()))||
               FAILED(device_->CreateDepthStencilView(depth_texture.Get(),nullptr,ds[eye].GetAddressOf())))return false;
        }
        ComPtr<ID3D11Buffer> board;
        ComPtr<ID3D11ShaderResourceView> material_view;
        if(!p.material.empty()){
            D3D11_BUFFER_DESC b{};
            b.ByteWidth=static_cast<UINT>(p.material.size());b.Usage=D3D11_USAGE_IMMUTABLE;
            b.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA data{};data.pSysMem=p.material.data();
            D3D11_SHADER_RESOURCE_VIEW_DESC view{};
            view.Format=DXGI_FORMAT_R32_UINT;view.ViewDimension=D3D11_SRV_DIMENSION_BUFFER;
            view.Buffer.NumElements=b.ByteWidth/4;
            if(FAILED(device_->CreateBuffer(&b,&data,board.GetAddressOf()))||
               FAILED(device_->CreateShaderResourceView(board.Get(),&view,material_view.GetAddressOf())))return false;
        }
        context_->ClearState();
        ID3D11ShaderResourceView* material_srv=material_view.Get();
        context_->PSSetShaderResources(0,1,&material_srv);
        context_->IASetInputLayout(layout_.Get());
        context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context_->VSSetShader(vs_.Get(),nullptr,0);
        context_->PSSetShader(ps_.Get(),nullptr,0);
        context_->RSSetState(raster_.Get());
        const D3D11_VIEWPORT vp{0,0,float(width),float(height),0,1};
        context_->RSSetViewports(1,&vp);
        context_->OMSetDepthStencilState(order_.Get(),0);
        const float clear[4]={0,0,0,1};
        const UINT stride=sizeof(PreviewVertex),offset=0;
        for(unsigned eye=0;eye<2;++eye){
            context_->ClearRenderTargetView(rt[eye].Get(),clear);
            context_->ClearDepthStencilView(ds[eye].Get(),D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,1,0);
            ID3D11RenderTargetView* target=rt[eye].Get();
            context_->OMSetRenderTargets(1,&target,ds[eye].Get());
            ID3D11Buffer* buffer=vb[eye].Get();
            context_->IASetVertexBuffers(0,1,&buffer,&stride,&offset);
            context_->Draw(static_cast<UINT>(vertices[eye].size()),0);
        }
        context_->ClearState();
        if(FAILED(device_->GetDeviceRemovedReason()))return false;
        // Submission only, not an OpenXR frame or completed GPU fence.
        out=std::move(candidate);return true;
    }
private:
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3D11InputLayout> layout_;
    ComPtr<ID3D11RasterizerState> raster_;
    ComPtr<ID3D11DepthStencilState> order_;
    bool ready_=false;
};
}
