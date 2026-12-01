// SPDX-License-Identifier: GPL-2.0-or-later
// Native D3D11 geometry preview. Original material/HUD not implemented.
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
};
inline bool BuildPreviewVertices(const StereoPacket& p,unsigned eye,
                                  std::vector<PreviewVertex>& output){
    if(eye>1||p.triangles.empty()||p.triangles.size()>32768u*6u)return false;
    try{
        std::vector<PreviewVertex> vertices;
        vertices.reserve(p.triangles.size()*3);
        for(const auto& triangle:p.triangles){
            if(triangle.luma>255)return false;
            // Diagnostic color only. Not an emulation of palette/luma ROM.
            const std::array<float,4> color{
                .25f+.75f*(float(triangle.luma)/255.f),
                .25f+.75f*(float(triangle.bucket&255u)/255.f),
                .5f,1.f};
            for(const auto& v:triangle.vertices){
                for(float x:v.clip[eye])if(!std::isfinite(x)||std::abs(x)>1e12f)return false;
                vertices.push_back({v.clip[eye],color});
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
struct V { float4 pos:POSITION; float4 col:COLOR; };
struct P { float4 pos:SV_Position; nointerpolation float4 col:COLOR; };
P VS(V v) { P p; p.pos=v.pos; p.col=v.col; return p; }
float4 PS(P p):SV_Target { return p.col; }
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
            {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,16,D3D11_INPUT_PER_VERTEX_DATA,0}
        };
        static_assert(sizeof(PreviewVertex)==32);
        if(FAILED(device_->CreateInputLayout(layout,2,vs->GetBufferPointer(),vs->GetBufferSize(),
                layout_.ReleaseAndGetAddressOf())))return false;
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode=D3D11_FILL_SOLID;raster.CullMode=D3D11_CULL_NONE;
        raster.DepthClipEnable=TRUE;
        if(FAILED(device_->CreateRasterizerState(&raster,raster_.ReleaseAndGetAddressOf())))return false;
        // Arcade polygon order preview: first visible primitive owns a pixel.
        // Actual checker/transparent/material rules are deliberately absent.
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
        context_->ClearState();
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
