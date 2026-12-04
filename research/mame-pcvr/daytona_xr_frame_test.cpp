// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_xr_frame.hpp"
using namespace model2vr_mame;
#define CHECK(x) do{if(!(x))return __LINE__;}while(false)
static unsigned calls[16]{},count=0,submitted=0;
static bool tracked=true,fail_right=false;
static XrSession session=reinterpret_cast<XrSession>(std::uintptr_t(1));
static XrSpace space=reinterpret_cast<XrSpace>(std::uintptr_t(2));
static XrSwapchain left=reinterpret_cast<XrSwapchain>(std::uintptr_t(3)),right=reinterpret_cast<XrSwapchain>(std::uintptr_t(4));
static XRAPI_ATTR XrResult XRAPI_CALL Wait(XrSession,const XrFrameWaitInfo*,XrFrameState* s){
    calls[count++]=1;s->shouldRender=XR_TRUE;s->predictedDisplayTime=123;return XR_SUCCESS;
}
static XRAPI_ATTR XrResult XRAPI_CALL Begin(XrSession,const XrFrameBeginInfo*){calls[count++]=2;return XR_SUCCESS;}
static XRAPI_ATTR XrResult XRAPI_CALL Locate(XrSession,const XrViewLocateInfo* i,XrViewState* s,
    uint32_t cap,uint32_t* n,XrView* v){
    calls[count++]=3;if(i->displayTime!=123||cap!=2)return XR_ERROR_VALIDATION_FAILURE;
    *n=2;s->viewStateFlags=tracked?15:3;
    for(unsigned e=0;e<2;++e){
        v[e].pose.orientation.w=1;v[e].pose.position={e==0?-.032f:.032f,1.5f,0};
        v[e].fov={-.785398f,.785398f,.785398f,-.785398f};
    }return XR_SUCCESS;
}
static XRAPI_ATTR XrResult XRAPI_CALL Acquire(XrSwapchain c,const XrSwapchainImageAcquireInfo*,uint32_t* i){
    calls[count++]=c==left?4:6;*i=0;return XR_SUCCESS;
}
static XRAPI_ATTR XrResult XRAPI_CALL WaitImage(XrSwapchain c,const XrSwapchainImageWaitInfo* i){
    calls[count++]=c==left?5:7;if(i->timeout!=XR_INFINITE_DURATION)return XR_ERROR_VALIDATION_FAILURE;
    return c==right&&fail_right?XR_ERROR_RUNTIME_FAILURE:XR_SUCCESS;
}
static XRAPI_ATTR XrResult XRAPI_CALL Release(XrSwapchain c,const XrSwapchainImageReleaseInfo*){
    calls[count++]=c==left?8:9;return XR_SUCCESS;
}
static XRAPI_ATTR XrResult XRAPI_CALL End(XrSession,const XrFrameEndInfo* i){
    calls[count++]=10;submitted=i->layerCount;
    if(i->displayTime!=123)return XR_ERROR_VALIDATION_FAILURE;
    if(i->layerCount){
        auto* p=reinterpret_cast<const XrCompositionLayerProjection*>(i->layers[0]);
        if(p->viewCount!=2||p->space!=space||p->views[0].pose.position.y!=1.5f||
           p->views[1].subImage.swapchain!=right)return XR_ERROR_VALIDATION_FAILURE;
    }return XR_SUCCESS;
}
int main(){
    ComPtr<ID3D11Device> d;ComPtr<ID3D11DeviceContext> c;
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
        D3D11_SDK_VERSION,d.GetAddressOf(),nullptr,c.GetAddressOf())));
    DiagnosticD3D11Renderer renderer(d.Get(),c.Get());CHECK(renderer.Initialize());
    DaytonaSceneMailbox box;const auto epoch=box.Subscribe();CHECK(epoch);
    DaytonaLiveRenderer live(box,renderer);
    std::array<DaytonaXrTarget,2> targets{};
    std::array<ComPtr<ID3D11Texture2D>,2> tex;
    for(unsigned e=0;e<2;++e){
        D3D11_TEXTURE2D_DESC desc{};desc.Width=128;desc.Height=128;desc.MipLevels=1;desc.ArraySize=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_TYPELESS;desc.SampleDesc.Count=1;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
        CHECK(SUCCEEDED(d->CreateTexture2D(&desc,nullptr,tex[e].GetAddressOf())));
        auto& t=targets[e];t.chain=e==0?left:right;t.width=t.height=128;t.format=DXGI_FORMAT_R8G8B8A8_UNORM;
        XrSwapchainImageD3D11KHR image{XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR};image.texture=tex[e].Get();t.images.push_back(image);
    }
    const DaytonaViewProfile profile{1,{0,0,496,384},{248,192},{200,200},{1,2,-3},1,.01,100};
    const XrPosef anchor{{0,0,0,1},{0,1.5f,0}};
    auto fresh=[&](unsigned number){
        auto s=std::make_unique<LiveScene>();s->frame=number;s->clip={0,0,1,1};
        s->material.resize(MaterialBytes);s->background.resize(16);s->foreground.resize(16);
        for(unsigned i=3;i<16;i+=4)s->background[i]=255;
        // Solid RGB via the original palette / translation / gamma chain.
        s->material[0x2000]=0x41;s->material[0x2001]=0x0c;
        s->material[ColorOffset+2*(256+32)]=17;
        s->material[ColorOffset+2*(8192+512+32)]=91;
        s->material[ColorOffset+2*(16384+768+32)]=203;
        for(unsigned i=0;i<256;++i)s->material[GammaOffset+i]=static_cast<std::uint8_t>(i);
        LivePolygon p;p.window=1;p.viewport=profile.viewport;p.center=profile.center;p.corners=3;p.luma=128;
        float matrix[12]={1,0,0,0,1,0,0,0,1,0,0,0};p.source=GeometrySource::Object(200,200,matrix);
        p.vertices[0]={-100,-100,1,0,0};p.vertices[1]={100,-100,1,0,0};p.vertices[2]={0,100,1,0,0};
        s->polygons.push_back(p);return box.Publish(epoch,std::move(s));
    };
    const DaytonaXrCalls xr{Wait,Begin,Locate,Acquire,WaitImage,Release,End};
    CHECK(fresh(1));
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile)==DaytonaXrResult::Submitted);
    CHECK(count==10&&submitted==1);
    for(unsigned i=0;i<10;++i)CHECK(calls[i]==i+1);
    std::array<std::vector<std::uint8_t>,2> pixels;
    for(unsigned e=0;e<2;++e){
        D3D11_TEXTURE2D_DESC desc{};tex[e]->GetDesc(&desc);desc.Usage=D3D11_USAGE_STAGING;
        desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;CHECK(SUCCEEDED(d->CreateTexture2D(&desc,nullptr,staging.GetAddressOf())));
        c->CopyResource(staging.Get(),tex[e].Get());D3D11_MAPPED_SUBRESOURCE map{};
        CHECK(SUCCEEDED(c->Map(staging.Get(),0,D3D11_MAP_READ,0,&map)));
        pixels[e].resize(128*128*4);
        for(unsigned y=0;y<128;++y)std::memcpy(pixels[e].data()+y*512,
          static_cast<const std::uint8_t*>(map.pData)+std::size_t(y)*map.RowPitch,512);
        c->Unmap(staging.Get(),0);const auto mid=(64*128+64)*4;
        CHECK(pixels[e][mid]==17&&pixels[e][mid+1]==91&&pixels[e][mid+2]==203);
    }
    CHECK(pixels[0]!=pixels[1]);
    tracked=false;count=0;CHECK(fresh(2));
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile)==DaytonaXrResult::Empty);
    CHECK(count==4&&calls[3]==10&&submitted==0);
    tracked=true;fail_right=true;count=0;CHECK(fresh(3));
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile)==DaytonaXrResult::SessionError);
    CHECK(count==9&&calls[7]==8&&calls[8]==10&&submitted==0);
    return 0;
}
