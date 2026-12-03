// SPDX-License-Identifier: GPL-2.0-or-later
#include "diagnostic_d3d11_renderer.hpp"
#include <fstream>
#include <iterator>
#include <iostream>
using namespace model2vr_mame;
static bool Readback(ID3D11Device* d,ID3D11DeviceContext* c,ID3D11Texture2D* src,
                     std::vector<std::uint8_t>& bytes){
    if(!src)return false;
    D3D11_TEXTURE2D_DESC desc{};src->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    if(FAILED(d->CreateTexture2D(&desc,nullptr,staging.GetAddressOf())))return false;
    c->CopyResource(staging.Get(),src);
    D3D11_MAPPED_SUBRESOURCE map{};
    if(FAILED(c->Map(staging.Get(),0,D3D11_MAP_READ,0,&map)))return false;
    const std::size_t row=std::size_t(desc.Width)*4;
    bytes.resize(row*desc.Height);
    for(unsigned y=0;y<desc.Height;++y)
        std::memcpy(bytes.data()+row*y,static_cast<const std::uint8_t*>(map.pData)+std::size_t(map.RowPitch)*y,row);
    c->Unmap(staging.Get(),0);return true;
}
static std::size_t Visible(const std::vector<std::uint8_t>& b){
    std::size_t n=0;
    for(std::size_t i=0;i+3<b.size();i+=4)if(b[i]||b[i+1]||b[i+2])++n;
    return n;
}
int main(int argc,char** argv){
    if(argc!=2)return 1;
    std::ifstream f(argv[1],std::ios::binary);
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(f)),{});
    StereoPacket p;
    if(!ReadStereoPacket(bytes.data(),bytes.size(),p))return 2;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    if(FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
        D3D11_SDK_VERSION,device.GetAddressOf(),nullptr,context.GetAddressOf())))return 3;
    DiagnosticD3D11Renderer renderer(device.Get(),context.Get());
    if(!renderer.Initialize())return 4;
    PreviewEyePair pair;
    if(!renderer.Render(p,640,480,pair)||pair.frame!=p.frame||
       pair.colors[0].Get()==pair.colors[1].Get())return 5;
    std::array<std::vector<std::uint8_t>,2> first;
    for(unsigned eye=0;eye<2;++eye)
        if(!Readback(device.Get(),context.Get(),pair.colors[eye].Get(),first[eye])||
           !Visible(first[eye]))return 6;
    if(first[0]==first[1])return 7;
    for(const auto& pixels:first)
        for(std::size_t i=0;i<pixels.size();i+=4)
            if((pixels[i]||pixels[i+1]||pixels[i+2])&&
               (pixels[i]!=17||pixels[i+1]!=91||pixels[i+2]!=203||pixels[i+3]!=255))return 11;
    // Material test: independent sheet 1, right half of the board texture
    // address space, 4-bit texel 4 -> luma translator -> exact RGB.
    auto textured=p;
    auto& material=textured.material;
    std::fill(material.begin()+SheetOffset+SheetBytes,material.end(),0x44);
    material[LumaOffset+32]=32;
    material[ColorOffset+2*(256+16)]=37;
    material[ColorOffset+2*(8192+512+16)]=61;
    material[ColorOffset+2*(16384+768+16)]=117;
    auto& tri=textured.triangles[0];
    tri.texture={0x4000,0,0x1020,0};
    for(unsigned i=0;i<3;++i){
        const float x=i==0?-.6f:i==1?.6f:0.f;
        const float y=i==2?.6f:-.6f;
        tri.vertices[i].clip[0]={x,y,.5f,1.f};
        tri.vertices[i].clip[1]={x+.1f,y,.5f,1.f};
        tri.vertices[i].uv={4.f,4.f};
    }
    if(!renderer.Render(textured,128,128,pair))return 12;
    std::array<std::vector<std::uint8_t>,2> tex;
    for(unsigned e=0;e<2;++e){
        if(!Readback(device.Get(),context.Get(),pair.colors[e].Get(),tex[e])||Visible(tex[e])<100)return 13;
        for(std::size_t i=0;i<tex[e].size();i+=4)
            if((tex[e][i]||tex[e][i+1]||tex[e][i+2])&&
               (tex[e][i]!=37||tex[e][i+1]!=61||tex[e][i+2]!=117))return 14;
    }
    tri.texture[0]|=0x8000;
    if(!renderer.Render(textured,128,128,pair))return 15;
    for(unsigned e=0;e<2;++e){
        std::vector<std::uint8_t> pixels;
        if(!Readback(device.Get(),context.Get(),pair.colors[e].Get(),pixels)||
           !Visible(pixels)||Visible(pixels)>=Visible(tex[e]))return 16;
        for(unsigned y=0;y<128;++y)for(unsigned x=0;x<128;++x){
            const std::size_t i=(y*128+x)*4;
            if(((x^y)&1)==0&&(pixels[i]||pixels[i+1]||pixels[i+2]))return 17;
        }
    }
    // All texels transparent: second solid primitive must still own pixels.
    tri.texture[0]=0x6000;
    std::fill(material.begin()+SheetOffset+SheetBytes,material.end(),0xff);
    auto solid=tri;solid.polygon=1;solid.texture={0,0,0,0};
    textured.triangles.push_back(solid);textured.selected=2;
    if(!renderer.Render(textured,128,128,pair))return 18;
    for(unsigned e=0;e<2;++e){
        std::vector<std::uint8_t> pixels;
        if(!Readback(device.Get(),context.Get(),pair.colors[e].Get(),pixels)||Visible(pixels)!=Visible(tex[e]))return 19;
        for(std::size_t i=0;i<pixels.size();i+=4)
            if((pixels[i]||pixels[i+1]||pixels[i+2])&&
               (pixels[i]!=17||pixels[i+1]!=91||pixels[i+2]!=203))return 20;
    }
    std::cout<<"WARP exact solid and base-mip indexed texture RGB, checker and transparency PASS\n";
    // Add identical overlapping geometry with a different diagnostic
    // color. First-writer order must preserve the original output.
    auto overlap=p.triangles.front();overlap.polygon=1;overlap.luma=255;
    p.triangles.push_back(overlap);p.selected=2;
    if(!renderer.Render(p,640,480,pair))return 8;
    for(unsigned eye=0;eye<2;++eye){
        std::vector<std::uint8_t> b;
        if(!Readback(device.Get(),context.Get(),pair.colors[eye].Get(),b)||b!=first[eye])return 9;
    }
    auto old=pair.colors[0];
    p.triangles[0].vertices[0].clip[1][0]=std::numeric_limits<float>::infinity();
    if(renderer.Render(p,640,480,pair)||pair.colors[0].Get()!=old.Get())return 10;
    std::cout<<"WARP diagnostic native eye pixels: "<<Visible(first[0])<<" / "<<Visible(first[1])
             <<"; distinct eyes, first-writer overlap, failed-pair isolation PASS\n";
    return 0;
}
