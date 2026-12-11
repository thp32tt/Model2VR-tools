// SPDX-License-Identifier: GPL-2.0-or-later
// Native D3D11 geometry/material preview. HUD and live integration remain incomplete.
// Use a dedicated D3D11 immediate context, never the running game's context.
#pragma once
#include "stereo_packet.hpp"
#include "daytona_vr_menu.hpp"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <utility>
#include <functional>
namespace model2vr_mame {
using Microsoft::WRL::ComPtr;
struct DaytonaEyeExtent {
    unsigned width=0,height=0;
};
using DaytonaEyeExtents=std::array<DaytonaEyeExtent,2>;
struct PreviewEyePair {
    std::uint64_t frame=0;
    unsigned width=0,height=0;
    bool layer_composited=false;
    DaytonaFlatLayers flat_layers=DaytonaFlatLayers::Both;
    DaytonaForegroundOpacity foreground_opacity=DaytonaForegroundOpacity::Full;
    DaytonaEyeExtents extents{};
    std::array<ComPtr<ID3D11Texture2D>,2> colors{};
    // Actual immutable resource creations in this successful submission.
    bool material_uploaded=false;
    unsigned plane_upload_mask=0;
    // New private depth/stencil surfaces allocated for this successful pair.
    unsigned depth_allocation_mask=0;
};
struct PreviewVertex {
    std::array<float,4> position,color;
    std::array<float,2> uv;
    std::array<std::uint32_t,4> header;
    std::array<std::uint32_t,3> material;
    float source_z;
};
// Admission is checked on the sole graphics owner. The live caller binds
// the original scene lease and stop token; standalone previews may omit it.
enum class DaytonaRenderStage { PrepareEye, VertexBatch, AllocateEye, UploadMaterial, UploadPlane, DrawEye, DrawBackground, DrawGeometryBatch, DrawForeground, Publish };
using DaytonaRenderAdmission=std::function<bool(DaytonaRenderStage,unsigned)>;
inline bool DaytonaRenderAllowed(const DaytonaRenderAdmission& admit,DaytonaRenderStage stage,unsigned eye=0){
    return !admit||admit(stage,eye);
}
template<class Packet>
inline bool BuildPreviewVertices(const Packet& p,unsigned eye,
                                  std::vector<PreviewVertex>& output,const DaytonaRenderAdmission& admit={}){
    const auto& material=p.Material();
    if(eye>1||p.triangles.empty()||p.triangles.size()>32768u*6u||
       (!material.empty()&&material.size()!=MaterialBytes)||
       (p.source_depth&&material.empty()))return false;
    try{
        std::vector<PreviewVertex> vertices;
        vertices.reserve(p.triangles.size()*3);
        std::size_t index=0;
        for(const auto& triangle:p.triangles){
            if((index++%256)==0&&!DaytonaRenderAllowed(admit,DaytonaRenderStage::VertexBatch,eye))return false;
            if(triangle.luma>255||triangle.lod< -1000000||triangle.lod>1000000)return false;
            const auto& h=triangle.texture;
            if(!material.empty()&&(h[0]&0x4000u)){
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
                for(float x:v.uv)if(!std::isfinite(x)||std::abs(x)>65536.f)return false;
                if(!std::isfinite(v.source_z)||std::abs(v.source_z)>1e12f)return false;
                vertices.push_back({v.clip[eye],color,v.uv,{h[0],h[1],h[2],h[3]},
                    {triangle.luma,material.empty()?0u:p.source_depth?2u:1u,
                     static_cast<std::uint32_t>(triangle.lod)},v.source_z});
            }
        }
        if(!DaytonaRenderAllowed(admit,DaytonaRenderStage::VertexBatch,eye))return false;
        output=std::move(vertices);
        return true;
    }catch(...){return false;}
}
class DiagnosticD3D11Renderer {
public:
    static constexpr unsigned MaxEyeDimension=4096;
    // Own a dedicated immediate context; never modify emulator render state.
    explicit DiagnosticD3D11Renderer(ID3D11Device* device,ID3D11DeviceContext* context)
        :device_(device),context_(context){}
    bool Initialize(bool linear_xr_output=false){
        linear_xr_output_=linear_xr_output;
        ready_=false;
        if(!device_||!context_||context_->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return false;
        ComPtr<ID3D11Device> owner;
        context_->GetDevice(owner.GetAddressOf());
        if(owner.Get()!=device_.Get())return false;
        static constexpr char shader[]=R"(
// Board material semantics independently adapted from MAME 0.289
// model2rd.ipp, BSD-3-Clause; R. Belmont, Olivier Galibert, ElSemi,
// Angelo Salese, Matthew Daniels. Source-depth mip and microtexture.
Buffer<uint> board : register(t0);
struct V { float4 pos:POSITION; float4 col:COLOR; float2 uv:TEXCOORD0;
           uint4 head:TEXCOORD1; uint3 mat:TEXCOORD2; float source_z:TEXCOORD3; };
struct P { float4 pos:SV_Position; nointerpolation float4 col:COLOR;
           float2 uv:TEXCOORD0; nointerpolation uint4 head:TEXCOORD1;
           nointerpolation uint3 mat:TEXCOORD2; float source_z:TEXCOORD3; };
P VS(V v) { P p; p.pos=v.pos; p.col=v.col; p.uv=v.uv; p.head=v.head; p.mat=v.mat; p.source_z=v.source_z; return p; }
uint byte_at(uint n) { return (board[n>>2]>>((n&3)*8))&255; }
uint word_at(uint n) { return (board[n>>2]>>((n&2)*8))&65535; }
float decode_srgb(float c) {
    return c<=0.04045 ? c/12.92 : pow((c+0.055)/1.055,2.4);
}
float4 palette_color(uint h3,uint lum) {
    uint c=word_at(2*(4096+(h3>>6)));
    uint r=byte_at(16384+2*((c&31)*256+lum));
    uint g=byte_at(16384+2*(8192+((c>>5)&31)*256+lum));
    uint b=byte_at(16384+2*(16384+((c>>10)&31)*256+lum));
    float3 rgb=float3(byte_at(98304+r),byte_at(98304+g),byte_at(98304+b))/255.0;
#if DAYTONA_LINEAR_XR
    rgb=float3(decode_srgb(rgb.r),decode_srgb(rgb.g),decode_srgb(rgb.b));
#endif
    return float4(rgb,1.0);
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
uint sample_level(P p,bool transparent,int level) {
    uint h=p.head.x;
    uint2 size=uint2(32u<<(h&7),32u<<((h>>3)&7));
    uint2 origin=uint2(32*(p.head.z&63),32*((p.head.z>>6)&31));
    int2 fixed_uv=int2(p.uv*32.0);
    uint sheet=(p.head.z>>12)&1;
    if(level<0){
        size=uint2(128,128);
        origin=uint2(((p.head.z>>13)&1)*128,((p.head.z>>14)&3)*128);
        fixed_uv=fixed_uv*(1<< (1<<((h>>10)&3)));
        sheet^=1;
    }else{
        size>>=level;
        origin=uint2(((int(origin.x)-2048)>>level)&2047,((int(origin.y)-1024)>>level)&1023);
        fixed_uv>>=level;
        sheet^=uint(level)&1;
    }
    bool mx=(h&256)!=0,my=(h&512)!=0;
    uint3 u=axis_samples(fixed_uv.x,size.x,mx,(h&64)!=0&&!mx);
    uint3 v=axis_samples(fixed_uv.y,size.y,my,(h&128)!=0&&!my);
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
static const int board_log_table[128]={0,2,5,8,11,14,16,19,22,25,27,30,33,35,38,40,43,46,48,51,53,56,58,61,63,65,68,70,73,75,77,80,82,84,87,89,91,93,96,98,100,102,104,106,109,111,113,115,117,119,121,123,125,127,129,132,134,136,138,140,141,143,145,147,149,151,153,155,157,159,161,162,164,166,168,170,172,173,175,177,179,181,182,184,186,188,189,191,193,194,196,198,200,201,203,205,206,208,209,211,213,214,216,218,219,221,222,224,225,227,229,230,232,233,235,236,238,239,241,242,244,245,247,248,250,251,253,254};
int board_log2(float depth) {
    uint bits=asuint(depth)>>16;
    return (int(bits>>7)-127)*256+board_log_table[bits&127];
}
uint sample_material(P p,bool transparent) {
    if(p.mat.y==1)return sample_level(p,transparent,0);
    if(!(p.source_z>0.0)||!isfinite(p.source_z))discard;
    int mml=board_log2(p.source_z)-asint(p.mat.z);
    int max_level=4+int(min(p.head.x&7,(p.head.x>>3)&7));
    int level=clamp(mml>>7,0,max_level);
    uint t=sample_level(p,transparent,level);
    if(mml>0&&level<max_level)
        t=blend_tex(t,sample_level(p,transparent,level+1),uint(mml&127)*2);
    else if((p.head.x&4096)!=0&&mml<0)
        t=blend_tex(t,sample_level(p,transparent,-1),uint(min((-mml)>>((p.head.x>>10)&3),127)));
    return t;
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
    uint t=sample_material(p,transparent);
    if(transparent&&t<0x00400000)discard;
    uint lum=min(63u,byte_at(65536+((p.head.y&255)<<7)+((t&255)>>1))*p.mat.x/256);
    return palette_color(p.head.w,lum);
}
)";
        const D3D_SHADER_MACRO defines[]={{"DAYTONA_LINEAR_XR",linear_xr_output_?"1":"0"},{nullptr,nullptr}};
        ComPtr<ID3DBlob> vs,ps,errors;
        if(FAILED(D3DCompile(shader,sizeof(shader)-1,nullptr,defines,nullptr,
                "VS","vs_4_0",D3DCOMPILE_ENABLE_STRICTNESS,0,vs.GetAddressOf(),errors.GetAddressOf()))||
           FAILED(D3DCompile(shader,sizeof(shader)-1,nullptr,defines,nullptr,
                "PS","ps_4_0",D3DCOMPILE_ENABLE_STRICTNESS,0,ps.GetAddressOf(),nullptr)))return false;
        if(FAILED(device_->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,vs_.ReleaseAndGetAddressOf()))||
           FAILED(device_->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,ps_.ReleaseAndGetAddressOf())))return false;
        const D3D11_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,16,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,32,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32B32A32_UINT,0,40,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",2,DXGI_FORMAT_R32G32B32_UINT,0,56,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",3,DXGI_FORMAT_R32_FLOAT,0,68,D3D11_INPUT_PER_VERTEX_DATA,0}
        };
        static_assert(sizeof(PreviewVertex)==72);
        if(FAILED(device_->CreateInputLayout(layout,6,vs->GetBufferPointer(),vs->GetBufferSize(),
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
        static constexpr char plane_shader[]=R"(
Texture2D<float4> plane : register(t0);
struct P { float4 pos:SV_Position; float2 uv:TEXCOORD0; };
P VS(uint id:SV_VertexID) {
    P p;p.uv=float2((id<<1)&2,id&2);
    p.pos=float4(p.uv.x*2-1,1-p.uv.y*2,0,1);return p;
}
float4 PS(P p):SV_Target {
    uint w,h;plane.GetDimensions(w,h);
    uint2 xy=min(uint2(saturate(p.uv)*float2(w,h)),uint2(w-1,h-1));
    float4 c=plane.Load(int3(xy,0));
    if(c.a<0.5)discard;
    return c;
}
)";
        vs.Reset();ps.Reset();
        if(FAILED(D3DCompile(plane_shader,sizeof(plane_shader)-1,nullptr,nullptr,nullptr,
                "VS","vs_4_0",D3DCOMPILE_ENABLE_STRICTNESS,0,vs.GetAddressOf(),nullptr))||
           FAILED(D3DCompile(plane_shader,sizeof(plane_shader)-1,nullptr,nullptr,nullptr,
                "PS","ps_4_0",D3DCOMPILE_ENABLE_STRICTNESS,0,ps.GetAddressOf(),nullptr))||
           FAILED(device_->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,plane_vs_.ReleaseAndGetAddressOf()))||
           FAILED(device_->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,plane_ps_.ReleaseAndGetAddressOf())))return false;
        D3D11_BLEND_DESC blend{};
        auto& rt=blend.RenderTarget[0];
        rt.BlendEnable=TRUE;rt.SrcBlend=D3D11_BLEND_BLEND_FACTOR;rt.DestBlend=D3D11_BLEND_INV_BLEND_FACTOR;
        rt.BlendOp=D3D11_BLEND_OP_ADD;rt.SrcBlendAlpha=D3D11_BLEND_ONE;rt.DestBlendAlpha=D3D11_BLEND_ZERO;
        rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        if(FAILED(device_->CreateBlendState(&blend,foreground_blend_.ReleaseAndGetAddressOf())))return false;
        material_cache_={};plane_cache_={};depth_cache_={};
        ready_=true;return true;
    }
    bool Render(const StereoPacket& p,unsigned width,unsigned height,PreviewEyePair& out,bool composite_layers=false){
        return Render(p,DaytonaEyeExtents{{{width,height},{width,height}}},out,composite_layers);
    }
    template<class Packet>
    bool Render(const Packet& p,const DaytonaEyeExtents& extents,PreviewEyePair& out,bool composite_layers=false,
                const DaytonaRenderAdmission& admit={},DaytonaFlatLayers layers=DaytonaFlatLayers::Both,
                DaytonaForegroundOpacity opacity=DaytonaForegroundOpacity::Full){
        if((layers!=DaytonaFlatLayers::Both&&layers!=DaytonaFlatLayers::Foreground&&layers!=DaytonaFlatLayers::Background)||
           !DaytonaValidOpacity(opacity)||!ready_||FAILED(device_->GetDeviceRemovedReason())||!p.total||!p.selected||p.selected>p.total)return false;
        for(const auto& e:extents)
            if(!e.width||!e.height||e.width>MaxEyeDimension||e.height>MaxEyeDimension)return false;
        // Reject corrupt tile capture before allocating any eye resources.
        if(composite_layers&&!ValidateDaytonaPlanePayload(p,[&](){
            return DaytonaRenderAllowed(admit,DaytonaRenderStage::PrepareEye)&&
                SUCCEEDED(device_->GetDeviceRemovedReason());
        }))return false;
        // Preflight and allocate both eyes before drawing; old output stays
        // untouched unless both new render targets have been produced.
        PreviewEyePair candidate;
        candidate.frame=p.frame;candidate.extents=extents;
        // Legacy scalar dimensions describe a common size only.
        if(extents[0].width==extents[1].width&&extents[0].height==extents[1].height){
            candidate.width=extents[0].width;candidate.height=extents[0].height;
        }
        candidate.layer_composited=composite_layers;candidate.flat_layers=layers;candidate.foreground_opacity=opacity;
        std::array<ComPtr<ID3D11RenderTargetView>,2> rt;
        std::array<ComPtr<ID3D11DepthStencilView>,2> ds;
        std::array<DepthScratch,2> pending_depth;
        std::array<ComPtr<ID3D11Buffer>,2> vb;
        std::array<std::vector<PreviewVertex>,2> vertices;
        D3D11_TEXTURE2D_DESC color{};
        color.MipLevels=1;color.ArraySize=1;
        color.Format=DXGI_FORMAT_R8G8B8A8_UNORM;color.SampleDesc.Count=1;
        color.Usage=D3D11_USAGE_DEFAULT;
        color.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        D3D11_TEXTURE2D_DESC depth=color;
        depth.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;depth.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        // Validate both eye vertex streams before allocating any GPU resources.
        for(unsigned eye=0;eye<2;++eye)
            if(!DaytonaRenderAllowed(admit,DaytonaRenderStage::PrepareEye,eye)||
               !BuildPreviewVertices(p,eye,vertices[eye],admit))return false;
        for(unsigned eye=0;eye<2;++eye){
            color.Width=depth.Width=extents[eye].width;
            color.Height=depth.Height=extents[eye].height;
            if(!DaytonaRenderAllowed(admit,DaytonaRenderStage::AllocateEye,eye)||
               FAILED(device_->GetDeviceRemovedReason()))return false;
            D3D11_BUFFER_DESC b{};
            b.ByteWidth=static_cast<UINT>(vertices[eye].size()*sizeof(PreviewVertex));
            b.Usage=D3D11_USAGE_IMMUTABLE;b.BindFlags=D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA data{};data.pSysMem=vertices[eye].data();
            if(FAILED(device_->CreateBuffer(&b,&data,vb[eye].GetAddressOf()))||
               FAILED(device_->CreateTexture2D(&color,nullptr,candidate.colors[eye].GetAddressOf()))||
               FAILED(device_->CreateRenderTargetView(candidate.colors[eye].Get(),nullptr,rt[eye].GetAddressOf())))return false;
            const auto& current=depth_cache_[eye];
            // Only the private stencil scratch can be reused. The published
            // color textures may still belong to the XR consumer.
            if(current.view&&current.width==depth.Width&&current.height==depth.Height){
                ds[eye]=current.view;
            }else{
                ComPtr<ID3D11Texture2D> texture;
                if(FAILED(device_->CreateTexture2D(&depth,nullptr,texture.GetAddressOf()))||
                   FAILED(device_->CreateDepthStencilView(texture.Get(),nullptr,ds[eye].GetAddressOf())))return false;
                pending_depth[eye]={depth.Width,depth.Height,ds[eye]};
                candidate.depth_allocation_mask|=1u<<eye;
            }
        }
        // Same scene at a new HMD pose needs new geometry and eye targets,
        // not another identical immutable board/plane upload. Compare exact
        // contents across frame IDs and timelines; never cache by identity.
        const auto& material=p.Material();
        using Upload=DaytonaImmutableUpload<ComPtr<ID3D11ShaderResourceView>>;
        Upload pending_material;
        std::array<Upload,2> pending_planes;
        ComPtr<ID3D11ShaderResourceView> material_view;
        if(!material.empty()){
            const auto allowed=[&](){return DaytonaRenderAllowed(admit,DaytonaRenderStage::UploadMaterial)&&
                SUCCEEDED(device_->GetDeviceRemovedReason());};
            const auto result=PrepareDaytonaImmutableUpload(material_cache_,pending_material,
                material,static_cast<unsigned>(material.size()/4),1,material_view,allowed,
                [&](ComPtr<ID3D11ShaderResourceView>& srv){
                    ComPtr<ID3D11Buffer> board;
                    D3D11_BUFFER_DESC b{};
                    b.ByteWidth=static_cast<UINT>(material.size());b.Usage=D3D11_USAGE_IMMUTABLE;
                    b.BindFlags=D3D11_BIND_SHADER_RESOURCE;
                    D3D11_SUBRESOURCE_DATA data{};data.pSysMem=material.data();
                    D3D11_SHADER_RESOURCE_VIEW_DESC view{};
                    view.Format=DXGI_FORMAT_R32_UINT;view.ViewDimension=D3D11_SRV_DIMENSION_BUFFER;
                    view.Buffer.NumElements=b.ByteWidth/4;
                    return SUCCEEDED(device_->CreateBuffer(&b,&data,board.GetAddressOf()))&&
                        SUCCEEDED(device_->CreateShaderResourceView(board.Get(),&view,srv.GetAddressOf()));
                });
            if(result==DaytonaUploadResult::Rejected)return false;
            candidate.material_uploaded=result==DaytonaUploadResult::Created;
        }
        std::array<ComPtr<ID3D11ShaderResourceView>,2> planes;
        if(composite_layers){
            const auto w=p.layer_width,h=p.layer_height;
            // Shape and alpha already passed full CPU preflight.
            D3D11_TEXTURE2D_DESC desc=color;
            desc.Width=w;desc.Height=h;desc.Usage=D3D11_USAGE_IMMUTABLE;
            // Sampling the typed sRGB tile view decodes RGB in hardware;
            // alpha remains linear. The private output remains plain UNORM.
            if(linear_xr_output_)desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
            desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            for(unsigned j=0;j<2;++j){
                if(!DaytonaDrawFlatLayer(layers,j))continue;
                const auto& bytes=j?p.Foreground():p.Background();
                const auto allowed=[&](){return DaytonaRenderAllowed(admit,DaytonaRenderStage::UploadPlane,j)&&
                    SUCCEEDED(device_->GetDeviceRemovedReason());};
                const auto result=PrepareDaytonaImmutableUpload(plane_cache_[j],pending_planes[j],bytes,w,h,
                    planes[j],allowed,[&](ComPtr<ID3D11ShaderResourceView>& srv){
                        D3D11_SUBRESOURCE_DATA data{};
                        data.pSysMem=bytes.data();data.SysMemPitch=w*4;
                        ComPtr<ID3D11Texture2D> texture;
                        return SUCCEEDED(device_->CreateTexture2D(&desc,&data,texture.GetAddressOf()))&&
                            SUCCEEDED(device_->CreateShaderResourceView(texture.Get(),nullptr,srv.GetAddressOf()));
                    });
                if(result==DaytonaUploadResult::Rejected)return false;
                if(result==DaytonaUploadResult::Created)candidate.plane_upload_mask|=1u<<j;
            }
        }
        context_->ClearState();
        // All early exits after binding must release context references.
        // This renderer owns the dedicated immediate context exclusively.
        struct ClearOnExit { ID3D11DeviceContext* context; ~ClearOnExit(){context->ClearState();} } cleanup{context_.Get()};
        ID3D11ShaderResourceView* material_srv=material_view.Get();
        context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context_->RSSetState(raster_.Get());
         auto draw_plane=[&](ID3D11RenderTargetView* target,unsigned layer){
            context_->OMSetRenderTargets(1,&target,nullptr);
            context_->OMSetDepthStencilState(nullptr,0);
            context_->IASetInputLayout(nullptr);
            context_->VSSetShader(plane_vs_.Get(),nullptr,0);
            context_->PSSetShader(plane_ps_.Get(),nullptr,0);
            ID3D11ShaderResourceView* plane=planes[layer].Get();
            context_->PSSetShaderResources(0,1,&plane);
            if(layer==1&&opacity!=DaytonaForegroundOpacity::Full){
                const float f=DaytonaOpacityFactor(opacity),factors[4]={f,f,f,f};
                context_->OMSetBlendState(foreground_blend_.Get(),factors,0xffffffffu);
            }
            context_->Draw(3,0);
            // Never leak optional foreground blending into background or
            // geometry of the other eye.
            context_->OMSetBlendState(nullptr,nullptr,0xffffffffu);
        };
        const float clear[4]={0,0,0,1};
        const UINT stride=sizeof(PreviewVertex),offset=0;
        for(unsigned eye=0;eye<2;++eye){
            if(!DaytonaRenderAllowed(admit,DaytonaRenderStage::DrawEye,eye)||FAILED(device_->GetDeviceRemovedReason()))return false;
            const D3D11_VIEWPORT vp{0,0,float(extents[eye].width),float(extents[eye].height),0,1};
            context_->RSSetViewports(1,&vp);
            context_->ClearRenderTargetView(rt[eye].Get(),clear);
            // The sole immediate context orders the clear after all prior
            // draws, including cancelled submissions. No stencil is carried
            // across frames; no CPU wait or GPU completion claim.
            context_->ClearDepthStencilView(ds[eye].Get(),D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,1,0);
            ID3D11RenderTargetView* target=rt[eye].Get();
            const auto allowed=[&](DaytonaRenderStage stage){
                return DaytonaRenderAllowed(admit,stage,eye)&&SUCCEEDED(device_->GetDeviceRemovedReason());
            };
            if(composite_layers&&DaytonaDrawFlatLayer(layers,0)){
                if(!allowed(DaytonaRenderStage::DrawBackground))return false;
                draw_plane(target,0);
            }
            context_->OMSetRenderTargets(1,&target,ds[eye].Get());
            context_->OMSetDepthStencilState(order_.Get(),0);
            context_->IASetInputLayout(layout_.Get());
            context_->VSSetShader(vs_.Get(),nullptr,0);
            context_->PSSetShader(ps_.Get(),nullptr,0);
            context_->PSSetShaderResources(0,1,&material_srv);
            ID3D11Buffer* buffer=vb[eye].Get();
            context_->IASetVertexBuffers(0,1,&buffer,&stride,&offset);
            // No stencil clear between batches: first visible primitive still
            // owns the pixel across all original ordered triangles.
            if(!SubmitDaytonaTriangleBatches(vertices[eye].size(),
                [&](){return allowed(DaytonaRenderStage::DrawGeometryBatch);},
                [&](unsigned first,unsigned count){context_->Draw(count,first);}))return false;
            if(composite_layers&&DaytonaDrawFlatLayer(layers,1)){
                if(!allowed(DaytonaRenderStage::DrawForeground))return false;
                draw_plane(target,1);
            }
        }
        if(!DaytonaRenderAllowed(admit,DaytonaRenderStage::Publish)||FAILED(device_->GetDeviceRemovedReason()))return false;
        // Submission only, not an OpenXR frame or completed GPU fence.
        // Failed/cancelled submissions cannot replace the prior cache.
        // Immutable SRVs keep their own device resources alive; no write
        // to an in-flight texture or stale hidden-layer binding is needed.
        CommitDaytonaImmutableUpload(material_cache_,pending_material);
        for(unsigned j=0;j<2;++j){
            CommitDaytonaImmutableUpload(plane_cache_[j],pending_planes[j]);
            if(pending_depth[j].view)depth_cache_[j]=std::move(pending_depth[j]);
        }
        out=std::move(candidate);return true;
    }
private:
    struct DepthScratch {
        unsigned width=0,height=0;
        ComPtr<ID3D11DepthStencilView> view;
    };
    // One bounded private scratch per eye. Resize replaces only on complete
    // publication; reinitialization clears both. Never exposed to XR.
    std::array<DepthScratch,2> depth_cache_{};
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_,plane_ps_;
    ComPtr<ID3D11VertexShader> plane_vs_;
    ComPtr<ID3D11InputLayout> layout_;
    ComPtr<ID3D11RasterizerState> raster_;
    ComPtr<ID3D11DepthStencilState> order_;
    ComPtr<ID3D11BlendState> foreground_blend_;
    DaytonaImmutableUpload<ComPtr<ID3D11ShaderResourceView>> material_cache_;
    std::array<DaytonaImmutableUpload<ComPtr<ID3D11ShaderResourceView>>,2> plane_cache_;
    bool ready_=false,linear_xr_output_=false;
};
}
