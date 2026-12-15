// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_xr_frame.hpp"
using namespace model2vr_mame;
#define CHECK(x) do{if(!(x))return __LINE__;}while(false)
static std::atomic<bool> cancel_frame{false};
static unsigned cancel_on_call=0;
static unsigned lose_graphics_on_call=0;
static bool graphics_lost=false;
static unsigned calls[16]{},count=0,submitted=0;
static DaytonaSceneMailbox* invalidate_before_copy=nullptr;
static unsigned right_wait_health_checks=0;
static bool cancel_at_final_health=false;
static bool cancel_after_locate_health=false;
static bool cancel_at_entry_health=false;
static unsigned right_release_health_checks=0;
static DaytonaXrMenu* expire_wheel_at_end_health=nullptr;
static DaytonaXrMenu* expire_wheel_on_right_release=nullptr;
static unsigned menu_release_health_checks=0;
static void ExpireFixtureWheel(DaytonaXrMenu*& menu){
    auto expired=DaytonaMenuWheelEmpty();expired.state=DAYTONA_WHEEL_LIVE;
    expired.steering=128;expired.gas=32;expired.brake=224;expired.fresh_for_ns=DAYTONA_WHEEL_MAX_FRESH_NS;
    menu->SetWheelTelemetry(expired,DaytonaMenuWheelObservation::Clock::now()-std::chrono::seconds(1));
    menu=nullptr;
}
static bool GraphicsHealthy(ID3D11DeviceContext* context){
    if(cancel_at_entry_health){cancel_at_entry_health=false;cancel_frame.store(true);}
    if(cancel_after_locate_health&&count&&calls[count-1]==3){
        cancel_frame.store(true);cancel_after_locate_health=false;
    }
    // Third health check after the second image wait is after both
    // descriptor/owner queries, immediately before the pair copy.
    if(invalidate_before_copy&&count&&calls[count-1]==7&&++right_wait_health_checks==3){
        invalidate_before_copy->InvalidateTimeline();invalidate_before_copy=nullptr;
    }
    // The second health query after right release is inside the final
    // end-frame lambda, after its initial cancellation check.
    if(cancel_at_final_health&&count&&calls[count-1]==9&&++right_release_health_checks==2){
        cancel_frame.store(true);cancel_at_final_health=false;
    }
    // First health check after menu release is in Prepare; the second
    // is the frame's final admission. Expire without sleeping in CI.
    if(expire_wheel_at_end_health&&count&&calls[count-1]==13&&++menu_release_health_checks==2)
        ExpireFixtureWheel(expire_wheel_at_end_health);
    return !graphics_lost&&DaytonaXrGraphicsHealthy(context);
}
static std::array<XrExtent2Di,2> expected_extents{{{128,128},{128,128}}};
static bool tracked=true,fail_right=false,anchor_tracked=true,flip_fov=false;
static unsigned anchor_locates=0;
static float eye_half_gap=.032f;
static bool invalid_view_pose=false,fail_locate=false;
static bool malformed_view_type=false,malformed_view_state=false,malformed_anchor_type=false;
static unsigned locate_view_count=2;
static XrResult begin_result=XR_SUCCESS;
static bool should_render=true,fail_end=false;
static bool malformed_frame_type=false,malformed_should_render=false;
static XrDuration predicted_period=0;
static XrTime predicted_time=123;
static XrSwapchain timeout_chain=XR_NULL_HANDLE;
static unsigned timeouts_remaining=0;
static DaytonaSceneMailbox* revoke_box=nullptr;
static DaytonaSceneMailbox* invalidate_on_menu=nullptr;
static DaytonaSceneMailbox* invalidate_on_left=nullptr;
static DaytonaSceneMailbox* invalidate_on_end=nullptr;
static std::uint64_t revoke_epoch=0;
static DXGI_FORMAT expected_menu_format=DXGI_FORMAT_R8G8B8A8_UNORM;
static float expected_menu_width=1.15f;
static XRAPI_ATTR XrResult XRAPI_CALL LocateSpace(XrSpace,XrSpace,XrTime t,XrSpaceLocation* l){
    ++anchor_locates;
    if(cancel_on_call==14)cancel_frame.store(true);
    if(t!=123)return XR_ERROR_VALIDATION_FAILURE;
    if(malformed_anchor_type)l->type=XR_TYPE_UNKNOWN;
    l->locationFlags=anchor_tracked?15:3;
    l->pose={{0,0,0,1},{0,1.5f,0}};
    return XR_SUCCESS;
}
static ID3D11Texture2D* menu_texture=nullptr;
static XrSwapchain menu_chain=reinterpret_cast<XrSwapchain>(std::uintptr_t(5));
static XrSwapchain menu_created_chain=menu_chain;
static unsigned menu_destroys=0,menu_open_calls=0,menu_cancel_on_open_call=0;
static XrSession session=reinterpret_cast<XrSession>(std::uintptr_t(1));
static XrSpace space=reinterpret_cast<XrSpace>(std::uintptr_t(2));
static XrSwapchain left=reinterpret_cast<XrSwapchain>(std::uintptr_t(3)),right=reinterpret_cast<XrSwapchain>(std::uintptr_t(4));
static XRAPI_ATTR XrResult XRAPI_CALL Wait(XrSession,const XrFrameWaitInfo*,XrFrameState* s){
    calls[count++]=1;if(cancel_on_call==1)cancel_frame.store(true);s->shouldRender=should_render?XR_TRUE:XR_FALSE;s->predictedDisplayTime=predicted_time;s->predictedDisplayPeriod=predicted_period;
    if(malformed_frame_type)s->type=XR_TYPE_UNKNOWN;
    if(malformed_should_render)s->shouldRender=2;
    return XR_SUCCESS;
}
static XRAPI_ATTR XrResult XRAPI_CALL Begin(XrSession,const XrFrameBeginInfo*){calls[count++]=2;return begin_result;}
static XRAPI_ATTR XrResult XRAPI_CALL Locate(XrSession,const XrViewLocateInfo* i,XrViewState* s,
    uint32_t cap,uint32_t* n,XrView* v){
    calls[count++]=3;if(cancel_on_call==3)cancel_frame.store(true);
    if(lose_graphics_on_call==3)graphics_lost=true;
    if(fail_locate||i->displayTime!=123||i->space!=space||cap!=2)return XR_ERROR_VALIDATION_FAILURE;
    *n=locate_view_count;s->viewStateFlags=tracked?15:3;
    if(malformed_view_state)s->type=XR_TYPE_UNKNOWN;
    if(malformed_view_type)v[1].type=XR_TYPE_UNKNOWN;
    for(unsigned e=0;e<2;++e){
        v[e].pose.orientation.w=invalid_view_pose?0.0f:1.0f;
        v[e].pose.position={e==0?-eye_half_gap:eye_half_gap,1.5f,0};
        v[e].fov=flip_fov?XrFovf{.785398f,-.785398f,.785398f,-.785398f}:
            XrFovf{-.785398f,.785398f,.785398f,-.785398f};
    }return XR_SUCCESS;
}
static XRAPI_ATTR XrResult XRAPI_CALL Acquire(XrSwapchain c,const XrSwapchainImageAcquireInfo*,uint32_t* i){
    calls[count++]=c==left?4:c==right?6:11;*i=0;return XR_SUCCESS;
}
static XRAPI_ATTR XrResult XRAPI_CALL WaitImage(XrSwapchain c,const XrSwapchainImageWaitInfo* i){
    calls[count++]=c==left?5:c==right?7:12;if(cancel_on_call==calls[count-1])cancel_frame.store(true);if(i->timeout!=DaytonaImageWaitNs)return XR_ERROR_VALIDATION_FAILURE;
    if(lose_graphics_on_call==calls[count-1])graphics_lost=true;
    if(c==timeout_chain&&timeouts_remaining){--timeouts_remaining;return XR_TIMEOUT_EXPIRED;}
    if(c==left&&invalidate_on_left){invalidate_on_left->InvalidateTimeline();invalidate_on_left=nullptr;}
    if(c==menu_chain&&invalidate_on_menu){invalidate_on_menu->InvalidateTimeline();invalidate_on_menu=nullptr;}
    if(c==right&&revoke_box){revoke_box->Unsubscribe(revoke_epoch);revoke_box=nullptr;}
    return c==right&&fail_right?XR_ERROR_RUNTIME_FAILURE:XR_SUCCESS;
}
static XRAPI_ATTR XrResult XRAPI_CALL Release(XrSwapchain c,const XrSwapchainImageReleaseInfo*){
    calls[count++]=c==left?8:c==right?9:13;if(cancel_on_call==calls[count-1])cancel_frame.store(true);
    if(lose_graphics_on_call==calls[count-1])graphics_lost=true;
    if(c==right&&expire_wheel_on_right_release)ExpireFixtureWheel(expire_wheel_on_right_release);
    return XR_SUCCESS;
}
static XRAPI_ATTR XrResult XRAPI_CALL End(XrSession,const XrFrameEndInfo* i){
    calls[count++]=10;submitted=i->layerCount;
    if(cancel_on_call==10)cancel_frame.store(true);
    if(lose_graphics_on_call==10)graphics_lost=true;
    if(invalidate_on_end){invalidate_on_end->InvalidateTimeline();invalidate_on_end=nullptr;}
    if(fail_end)return XR_ERROR_RUNTIME_FAILURE;
    if(i->displayTime!=123)return XR_ERROR_VALIDATION_FAILURE;
    if(i->layerCount>2)return XR_ERROR_VALIDATION_FAILURE;
    for(unsigned j=0;j<i->layerCount;++j){
        if(i->layers[j]->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION){
            auto* p=reinterpret_cast<const XrCompositionLayerProjection*>(i->layers[j]);
            if(j!=0||p->viewCount!=2||p->space!=space||p->views[0].pose.position.y!=1.5f||
               p->views[1].subImage.swapchain!=right)return XR_ERROR_VALIDATION_FAILURE;
            for(unsigned e=0;e<2;++e){
                if((p->views[e].fov.angleLeft>p->views[e].fov.angleRight)!=flip_fov)
                    return XR_ERROR_VALIDATION_FAILURE;
                const auto& rect=p->views[e].subImage.imageRect.extent;
                if(rect.width!=expected_extents[e].width||rect.height!=expected_extents[e].height)
                    return XR_ERROR_VALIDATION_FAILURE;
            }
        }else if(i->layers[j]->type==XR_TYPE_COMPOSITION_LAYER_QUAD){
            auto* p=reinterpret_cast<const XrCompositionLayerQuad*>(i->layers[j]);
            if(p->space!=space||p->subImage.swapchain!=menu_chain||p->eyeVisibility!=XR_EYE_VISIBILITY_BOTH||
               p->subImage.imageRect.extent.width!=DaytonaMenuWidth||p->pose.position.z>=0||
               p->size.width!=expected_menu_width||p->size.height!=expected_menu_width*DaytonaMenuHeight/DaytonaMenuWidth)return XR_ERROR_VALIDATION_FAILURE;
        }else return XR_ERROR_VALIDATION_FAILURE;
    }return XR_SUCCESS;
}
static XRAPI_ATTR XrResult XRAPI_CALL MenuCreate(XrSession,const XrSwapchainCreateInfo* i,XrSwapchain* c){
    if(i->width!=DaytonaMenuWidth||i->height!=DaytonaMenuHeight||i->format!=expected_menu_format)
        return XR_ERROR_VALIDATION_FAILURE;
    *c=menu_created_chain;
    if(++menu_open_calls==menu_cancel_on_open_call)cancel_frame.store(true);
    return XR_SUCCESS;
}
static XRAPI_ATTR XrResult XRAPI_CALL MenuEnum(XrSwapchain c,uint32_t capacity,uint32_t* n,XrSwapchainImageBaseHeader* images){
    if(c!=menu_chain)return XR_ERROR_VALIDATION_FAILURE;
    *n=1;
    if(++menu_open_calls==menu_cancel_on_open_call)cancel_frame.store(true);
    if(capacity){
        auto* image=reinterpret_cast<XrSwapchainImageD3D11KHR*>(images);
        if(!image||image->type!=XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR)return XR_ERROR_VALIDATION_FAILURE;
        image->texture=menu_texture;
    }return XR_SUCCESS;
}
static XRAPI_ATTR XrResult XRAPI_CALL MenuDestroy(XrSwapchain c){
    ++menu_destroys;return c==menu_chain?XR_SUCCESS:XR_ERROR_VALIDATION_FAILURE;
}
int main(){
    // The same ownership admission used by the actual runtime's instance,
    // session, LOCAL/VIEW space and eye swapchain creation.
    auto created_space=space;
    CHECK(DaytonaXrCreatedHandle(XR_SUCCESS,created_space));
    CHECK(!DaytonaXrCreatedHandle(XR_SUCCESS,created_space,space)&&!created_space);
    CHECK(!DaytonaXrCreatedHandle(XR_SUCCESS,created_space));
    created_space=space;
    CHECK(!DaytonaXrCreatedHandle(XR_SESSION_LOSS_PENDING,created_space,space)&&!created_space);
    auto created_eye=left;
    CHECK(!DaytonaXrCreatedHandle(XR_SESSION_LOSS_PENDING,created_eye,right)&&created_eye==left);
    CHECK(DaytonaXrCreatedHandle(XR_SUCCESS,created_eye,right));
    CHECK(DaytonaSelectXrColorFormat({DXGI_FORMAT_R8G8B8A8_UNORM_SRGB})==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
    CHECK(DaytonaSelectXrColorFormat({DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_R8G8B8A8_UNORM})==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
    CHECK(DaytonaSelectXrColorFormat({DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB})==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
    CHECK(DaytonaSelectXrColorFormat({DXGI_FORMAT_R8G8B8A8_UNORM})==DXGI_FORMAT_R8G8B8A8_UNORM);
    CHECK(DaytonaSelectXrColorFormat({DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_R8G8B8A8_TYPELESS})==DXGI_FORMAT_UNKNOWN);
    CHECK(!DaytonaXrColorResource(DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB));
    ComPtr<ID3D11Device> d;ComPtr<ID3D11DeviceContext> c;
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
        D3D11_SDK_VERSION,d.GetAddressOf(),nullptr,c.GetAddressOf())));
    DiagnosticD3D11Renderer renderer(d.Get(),c.Get());CHECK(renderer.Initialize(true));
    DaytonaSceneMailbox box;const auto epoch=box.Subscribe();CHECK(epoch);
    // WARP fixtures intentionally allow slow CI machines; production keeps 100 ms.
    DaytonaLiveRenderer live(box,renderer,std::chrono::seconds(5));
    std::array<DaytonaXrTarget,2> targets{};
    std::array<ComPtr<ID3D11Texture2D>,2> tex;
    for(unsigned e=0;e<2;++e){
        D3D11_TEXTURE2D_DESC desc{};desc.Width=128;desc.Height=128;desc.MipLevels=1;desc.ArraySize=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_TYPELESS;desc.SampleDesc.Count=1;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
        CHECK(SUCCEEDED(d->CreateTexture2D(&desc,nullptr,tex[e].GetAddressOf())));
        auto& t=targets[e];t.chain=e==0?left:right;t.width=t.height=128;t.format=DXGI_FORMAT_R8G8B8A8_UNORM;
        XrSwapchainImageD3D11KHR image{XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR};image.texture=tex[e].Get();t.images.push_back(image);
    }
    CHECK(DaytonaXrTargetPairValid(targets,d.Get()));
    {
        auto wrong=targets;
        wrong[1].images[0].texture=wrong[0].images[0].texture;
        CHECK(!DaytonaXrTargetPairValid(wrong,d.Get()));
        wrong=targets;wrong[0].images.push_back(wrong[0].images[0]);
        CHECK(!DaytonaXrTargetPairValid(wrong,d.Get()));
        wrong=targets;wrong[1].images[0].texture=nullptr;
        CHECK(!DaytonaXrTargetPairValid(wrong,d.Get()));
        wrong=targets;wrong[0].width=127;
        CHECK(!DaytonaXrTargetPairValid(wrong,d.Get()));
        wrong=targets;wrong[1].format=DXGI_FORMAT_B8G8R8A8_UNORM;
        CHECK(!DaytonaXrTargetPairValid(wrong,d.Get()));
        wrong=targets;wrong[1].chain=wrong[0].chain;
        CHECK(!DaytonaXrTargetPairValid(wrong,d.Get()));
        wrong=targets;wrong[1].images[0].type=XR_TYPE_UNKNOWN;
        CHECK(!DaytonaXrTargetPairValid(wrong,d.Get()));
    }
    const DaytonaViewProfile profile{1,{0,0,496,384},{248,192},{200,200},{1,2,-3},1,.01,100};
    const XrPosef anchor{{0,0,0,1},{0,1.5f,0}};
    auto fresh=[&](unsigned number,std::uint64_t target_epoch=0,bool colored_tiles=false,bool transparent_corner=false){
        auto s=std::make_unique<LiveScene>();s->frame=number;s->clip={0,0,1,1};
        s->material.resize(MaterialBytes);s->background.resize(16);s->foreground.resize(16);
        for(unsigned i=0;i<16;i+=4){
            s->background[i+3]=255;
            if(colored_tiles){
                s->background[i]=17;s->background[i+1]=34;s->background[i+2]=51;
                s->foreground[i]=210;s->foreground[i+1]=12;s->foreground[i+2]=34;s->foreground[i+3]=255;
            }
        }
        if(transparent_corner)s->foreground[3]=0;
        // Solid RGB via the original palette / translation / gamma chain.
        s->material[0x2000]=0x41;s->material[0x2001]=0x0c;
        s->material[ColorOffset+2*(256+32)]=17;
        s->material[ColorOffset+2*(8192+512+32)]=91;
        s->material[ColorOffset+2*(16384+768+32)]=203;
        for(unsigned i=0;i<256;++i)s->material[GammaOffset+i]=static_cast<std::uint8_t>(i);
        LivePolygon p;p.window=1;p.viewport=profile.viewport;p.center=profile.center;p.corners=3;p.luma=128;
        float matrix[12]={1,0,0,0,1,0,0,0,1,0,0,0};p.source=GeometrySource::Object(200,200,matrix);
        p.vertices[0]={-100,-100,1,0,0};p.vertices[1]={100,-100,1,0,0};p.vertices[2]={0,100,1,0,0};
        s->polygons.push_back(p);return box.Publish(target_epoch?target_epoch:epoch,std::move(s));
    };
    const DaytonaXrCalls xr{Wait,Begin,Locate,Acquire,WaitImage,Release,End,LocateSpace,GraphicsHealthy};
    CHECK(!DaytonaXrGraphicsHealthy(nullptr)&&DaytonaXrGraphicsHealthy(c.Get()));
    graphics_lost=true;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile)==DaytonaXrResult::SessionError);
    CHECK(count==0);graphics_lost=false;
    // Neither native frame entry may start a wait when stop is already
    // known, including stop during the initial graphics-health call.
    DaytonaXrMenu stopped_menu;
    for(bool during_health:{false,true}){
        cancel_frame.store(!during_health);cancel_at_entry_health=during_health;count=0;
        DaytonaSceneStatus stopped_observation=DaytonaSceneStatus::Ready;
        bool stopped_quad=true;
        CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
            XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,&stopped_observation,&cancel_frame,false,
            DaytonaFlatLayers::Both,DaytonaForegroundOpacity::Full,&stopped_quad)==DaytonaXrResult::Empty);
        CHECK(count==0&&cancel_frame.load()&&!cancel_at_entry_health&&!stopped_quad&&
            stopped_observation==DaytonaSceneStatus::NotEvaluated);
        cancel_frame.store(!during_health);cancel_at_entry_health=during_health;
        DaytonaMenuTracking stopped_tracking{DaytonaMenuTrackingStatus::Tracked,64};stopped_quad=true;
        CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,stopped_menu,c.Get(),false,true,&cancel_frame,
            &stopped_tracking,DaytonaFlatLayers::Both,&stopped_quad)==DaytonaXrResult::Empty);
        CHECK(count==0&&cancel_frame.load()&&!cancel_at_entry_health&&!stopped_quad&&
            stopped_tracking.status==DaytonaMenuTrackingStatus::Unobserved);
    }
    cancel_frame.store(false);
    CHECK(fresh(1));
    // Exact source key, valid depth but no lateral game geometry. No
    // image acquisition, submission, or stale prior projection on failure.
    {
        auto outside=profile;outside.origin_source[0]=10000;
        DaytonaSceneStatus observed{};
        CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,outside,false,
            XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,&observed)==DaytonaXrResult::Empty);
        CHECK(observed==DaytonaSceneStatus::OutsideFov&&submitted==0&&count==4);
        CHECK(calls[0]==1&&calls[1]==2&&calls[2]==3&&calls[3]==10);
        count=0;
    }
    // A mirrored profile matches the source key but leaves neither
    // eye with depth. End this frame without acquiring a swapchain;
    // the next valid profile must recover on the same live scene.
    {
        auto mirrored=profile;mirrored.axes[2]=3;
        DaytonaSceneStatus observed{};
        CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,mirrored,false,
            XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,&observed)==DaytonaXrResult::Empty);
        CHECK(observed==DaytonaSceneStatus::DepthClipped&&submitted==0&&count==4);
        CHECK(calls[0]==1&&calls[1]==2&&calls[2]==3&&calls[3]==10);
        count=0;
    }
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
        CHECK(pixels[e][mid]==1&&pixels[e][mid+1]==27&&pixels[e][mid+2]==152);
    }
    CHECK(pixels[0]!=pixels[1]);
    // Explicit exit drains the frame protocol even when shouldRender is
    // true and a live scene exists, without locating views/acquiring images.
    count=0;
    CHECK(SubmitDaytonaXrDrainFrame(xr,session,c.Get())==DaytonaXrResult::Empty);
    CHECK(count==3&&calls[0]==1&&calls[1]==2&&calls[2]==10&&submitted==0);
    begin_result=XR_FRAME_DISCARDED;count=0;
    CHECK(SubmitDaytonaXrDrainFrame(xr,session,c.Get())==DaytonaXrResult::Empty);
    CHECK(count==3&&calls[2]==10&&submitted==0);
    begin_result=XR_ERROR_SESSION_LOST;count=0;
    CHECK(SubmitDaytonaXrDrainFrame(xr,session,c.Get())==DaytonaXrResult::SessionError);
    CHECK(count==2&&calls[1]==2);
    begin_result=XR_SUCCESS;
    // Malformed successful WaitFrame must be balanced but cannot admit
    // view queries, scene work, or another usable drain tick.
    for(auto* malformed:{&malformed_frame_type,&malformed_should_render}){
        *malformed=true;count=0;
        CHECK(SubmitDaytonaXrDrainFrame(xr,session,c.Get())==DaytonaXrResult::SessionError);
        CHECK(count==3&&calls[0]==1&&calls[1]==2&&calls[2]==10&&submitted==0);
        count=0;DaytonaSceneStatus bad_state=DaytonaSceneStatus::Ready;
        CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
            XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,&bad_state)==DaytonaXrResult::SessionError);
        CHECK(count==3&&calls[2]==10&&submitted==0&&bad_state==DaytonaSceneStatus::NotEvaluated);
        *malformed=false;
    }
    // Even malformed times returned by a successful Wait must retire the
    // frame without a locate or image acquisition (End may reject time).
    for(const XrTime invalid:{XrTime(0),XrTime(-1)}){
        predicted_time=invalid;count=0;
        CHECK(SubmitDaytonaXrDrainFrame(xr,session,c.Get())==DaytonaXrResult::SessionError);
        CHECK(count==3&&calls[0]==1&&calls[1]==2&&calls[2]==10&&submitted==0);
        count=0;DaytonaSceneStatus bad_state=DaytonaSceneStatus::Ready;
        CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
            XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,&bad_state)==DaytonaXrResult::SessionError);
        CHECK(count==3&&calls[2]==10&&submitted==0&&bad_state==DaytonaSceneStatus::NotEvaluated);
    }
    predicted_time=123;
    // A valid but backward prediction is rejected even if native End
    // itself accepts the zero-layer frame. All three callers share this
    // owner clock; failed observations do not replace its prior time.
    DaytonaXrFrameTimeline timeline;
    XrFrameState later{XR_TYPE_FRAME_STATE};later.predictedDisplayTime=124;later.shouldRender=XR_TRUE;
    CHECK(timeline.Observe(later));count=0;
    CHECK(SubmitDaytonaXrDrainFrame(xr,session,c.Get(),&timeline)==DaytonaXrResult::SessionError);
    CHECK(count==3&&calls[2]==10&&submitted==0);
    count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,nullptr,nullptr,false,DaytonaFlatLayers::Both,
        DaytonaForegroundOpacity::Full,nullptr,nullptr,&timeline)==DaytonaXrResult::SessionError);
    CHECK(count==3&&calls[2]==10&&submitted==0);
    timeline.Reset();count=0;
    CHECK(SubmitDaytonaXrDrainFrame(xr,session,c.Get(),&timeline)==DaytonaXrResult::Empty);
    CHECK(count==3&&calls[2]==10&&submitted==0);
    // Drain is a real owner path, even without a projection. Detect loss
    // inside native End immediately and reject another drain before Wait.
    graphics_lost=false;lose_graphics_on_call=10;count=0;
    CHECK(SubmitDaytonaXrDrainFrame(xr,session,c.Get())==DaytonaXrResult::SessionError);
    CHECK(graphics_lost&&count==3&&calls[2]==10&&submitted==0);
    count=0;
    CHECK(SubmitDaytonaXrDrainFrame(xr,session,c.Get())==DaytonaXrResult::SessionError);
    CHECK(count==0);
    graphics_lost=false;lose_graphics_on_call=0;count=0;
    CHECK(SubmitDaytonaXrDrainFrame(xr,session,c.Get())==DaytonaXrResult::Empty);
    CHECK(count==3&&submitted==0);
    // A no-render frame still balances wait/begin/end; never acquires images.
    should_render=false;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile)==DaytonaXrResult::Empty);
    CHECK(count==3&&calls[0]==1&&calls[1]==2&&calls[2]==10&&submitted==0);
    should_render=true;begin_result=XR_FRAME_DISCARDED;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile)==DaytonaXrResult::Empty);
    CHECK(count==3&&calls[2]==10&&submitted==0);
    begin_result=XR_ERROR_SESSION_LOST;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile)==DaytonaXrResult::SessionError);
    CHECK(count==2&&calls[1]==2);
    begin_result=XR_SUCCESS;
    // Retry the same right-eye image once, without a second acquisition.
    timeout_chain=right;timeouts_remaining=1;count=0;CHECK(fresh(2));
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile)==DaytonaXrResult::Submitted);
    CHECK(count==11&&submitted==1&&calls[5]==6&&calls[6]==7&&calls[7]==7&&calls[8]==8&&calls[9]==9);
    // Exhaustion: release only the successfully waited left eye, submit no
    // layers and report fatal session error so the owner destroys the chain.
    timeouts_remaining=DaytonaImageWaitAttempts;count=0;CHECK(fresh(3));
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile)==DaytonaXrResult::SessionError);
    CHECK(count==11&&submitted==0&&calls[6]==7&&calls[7]==7&&calls[8]==7&&calls[9]==8&&calls[10]==10);
    timeout_chain=XR_NULL_HANDLE;
    // Unequal runtime recommendations must preserve both viewports, textures
    // and submitted rects; right-eye shape mismatch must reject the whole pair.
    D3D11_TEXTURE2D_DESC asym{};tex[1]->GetDesc(&asym);asym.Width=160;asym.Height=96;
    ComPtr<ID3D11Texture2D> asym_right;
    CHECK(SUCCEEDED(d->CreateTexture2D(&asym,nullptr,asym_right.GetAddressOf())));
    targets[1].width=160;targets[1].height=96;targets[1].images[0].texture=asym_right.Get();
    expected_extents[1]={160,96};count=0;CHECK(fresh(4));
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile)==DaytonaXrResult::Submitted);
    CHECK(count==10&&submitted==1);
    asym.Usage=D3D11_USAGE_STAGING;asym.BindFlags=0;asym.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> asym_staging;CHECK(SUCCEEDED(d->CreateTexture2D(&asym,nullptr,asym_staging.GetAddressOf())));
    c->CopyResource(asym_staging.Get(),asym_right.Get());D3D11_MAPPED_SUBRESOURCE asym_map{};
    CHECK(SUCCEEDED(c->Map(asym_staging.Get(),0,D3D11_MAP_READ,0,&asym_map)));
    const auto* mid=static_cast<const std::uint8_t*>(asym_map.pData)+48*asym_map.RowPitch+80*4;
    const bool asym_ok=mid[0]==1&&mid[1]==27&&mid[2]==152;
    c->Unmap(asym_staging.Get(),0);CHECK(asym_ok);
    targets[1].images[0].texture=tex[1].Get();count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile)==DaytonaXrResult::SessionError);
    CHECK(count==10&&submitted==0);
    targets[1].width=targets[1].height=128;expected_extents[1]={128,128};
    flip_fov=true;count=0;CHECK(fresh(5));
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile)==DaytonaXrResult::Submitted);
    CHECK(count==10&&submitted==1);
    flip_fov=false;
    tracked=false;count=0;CHECK(fresh(6));
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile)==DaytonaXrResult::Empty);
    CHECK(count==4&&calls[3]==10&&submitted==0);
    tracked=true;fail_right=true;count=0;CHECK(fresh(7));
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile)==DaytonaXrResult::SessionError);
    CHECK(count==9&&calls[7]==8&&calls[8]==10&&submitted==0);
    fail_right=false;
    D3D11_TEXTURE2D_DESC menu_desc{};
    menu_desc.Width=DaytonaMenuWidth;menu_desc.Height=DaytonaMenuHeight;
    menu_desc.MipLevels=menu_desc.ArraySize=1;menu_desc.Format=DXGI_FORMAT_R8G8B8A8_TYPELESS;
    menu_desc.SampleDesc.Count=1;menu_desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> menu_gpu;
    CHECK(SUCCEEDED(d->CreateTexture2D(&menu_desc,nullptr,menu_gpu.GetAddressOf())));
    menu_texture=menu_gpu.Get();
    DaytonaXrMenu menu;
    // Validate the actual enumerated menu image before session use. A failed
    // optional menu allocation is closed and can be recreated independently.
    menu_texture=nullptr;
    CHECK(!menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy}));
    menu_texture=tex[0].Get(); // correct device, wrong extent
    CHECK(!menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy}));
    menu_texture=menu_gpu.Get();
    // Exercise the actual optional menu creation path: stop before create,
    // inside create, or inside either enumeration. Only the created handle
    // is destroyed, and no further native startup calls are issued.
    for(unsigned boundary=0;boundary<=3;++boundary){
        const auto destroys=menu_destroys;menu_open_calls=0;menu_cancel_on_open_call=boundary;
        cancel_frame.store(boundary==0);
        CHECK(!menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy},
            DXGI_FORMAT_R8G8B8A8_UNORM,{},&cancel_frame));
        CHECK(!menu.IsOpen()&&menu_open_calls==boundary&&menu_destroys==destroys+(boundary?1:0));
    }
    cancel_frame.store(false);menu_cancel_on_open_call=0;
    const std::array<DaytonaMenuExcludedTarget,2> game_exclusions{{
        {targets[0].chain,&targets[0].images},{targets[1].chain,&targets[1].images}}};
    const auto prior_destroys=menu_destroys;
    for(auto eye_chain:{left,right}){
        menu_created_chain=eye_chain;
        CHECK(!menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy},
            DXGI_FORMAT_R8G8B8A8_UNORM,game_exclusions));
        CHECK(!menu.IsOpen()&&menu_destroys==prior_destroys);
    }
    menu_created_chain=menu_chain;
    // Same-size alias can evade descriptor checks; only a distinct texture
    // is admissible. Destroy just the new menu handle, never an eye handle.
    auto aliased_images=targets[0].images;
    aliased_images[0].texture=menu_gpu.Get();
    const std::array<DaytonaMenuExcludedTarget,2> alias_exclusions{{
        {left,&aliased_images},{right,&targets[1].images}}};
    CHECK(!menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy},
        DXGI_FORMAT_R8G8B8A8_UNORM,alias_exclusions));
    CHECK(!menu.IsOpen()&&menu_destroys==prior_destroys+1);
    CHECK(menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy},
        DXGI_FORMAT_R8G8B8A8_UNORM,game_exclusions));
    menu.Close();CHECK(menu_destroys==prior_destroys+2);
    // The real camera-free settings path observes tracked LOCAL views,
    // but never acquires game eye images or submits a projection.
    CHECK(menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy}));
    DaytonaMenuTracking menu_tracking;
    bool quad_submitted=false;
    using Track=DaytonaMenuTrackingStatus;
    count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking,
        DaytonaFlatLayers::Both,&quad_submitted)==DaytonaXrResult::MenuOnly);
    CHECK(quad_submitted&&menu_tracking.status==Track::Tracked&&menu_tracking.gap_mm==64);
    CHECK(count==7&&submitted==1&&calls[0]==1&&calls[1]==2&&calls[2]==3&&
        calls[3]==11&&calls[4]==12&&calls[5]==13&&calls[6]==10);
    count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::MenuOnly);
    CHECK(count==4&&submitted==1&&calls[2]==3&&calls[3]==10&&menu_tracking.gap_mm==64);
    // The camera-free path now accepts the same original cabinet observation.
    // It uploads and reuses only the menu image, never acquires game eyes;
    // expiry and source loss replace the visible diagnostic independently.
    auto preflight_wheel=DaytonaMenuWheelEmpty();preflight_wheel.state=DAYTONA_WHEEL_LIVE;
    preflight_wheel.steering=128;preflight_wheel.gas=32;preflight_wheel.brake=224;
    preflight_wheel.fresh_for_ns=DAYTONA_WHEEL_MAX_FRESH_NS;
    preflight_wheel.gear_latch=2;preflight_wheel.gear_fresh_for_ns=DAYTONA_WHEEL_MAX_FRESH_NS;
    const auto preflight_frame=[&](){
        count=0;
        return SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::MenuOnly;
    };
    using PreflightClock=DaytonaMenuWheelObservation::Clock;
    menu.SetWheelTelemetry(preflight_wheel,PreflightClock::now());
    CHECK(preflight_frame()&&count==7&&submitted==1&&calls[3]==11&&calls[4]==12&&calls[5]==13);
    menu.SetWheelTelemetry(preflight_wheel,PreflightClock::now());
    CHECK(preflight_frame()&&count==4&&submitted==1);
    preflight_wheel.gear_fresh_for_ns=1;
    menu.SetWheelTelemetry(preflight_wheel,PreflightClock::now()-std::chrono::milliseconds(1));
    CHECK(preflight_frame()&&count==7&&submitted==1);
    CHECK(preflight_frame()&&count==4&&submitted==1);
    auto game_adc=preflight_wheel;game_adc.state=DAYTONA_WHEEL_SELECTED_ADC;
    game_adc.gear_latch=2;game_adc.gear_fresh_for_ns=DAYTONA_WHEEL_MAX_FRESH_NS;
    menu.SetWheelTelemetry(game_adc,PreflightClock::now());
    CHECK(preflight_frame()&&count==7&&submitted==1);
    menu.SetWheelTelemetry(game_adc,PreflightClock::now());
    CHECK(preflight_frame()&&count==4&&submitted==1);
    game_adc.fresh_for_ns=1;
    menu.SetWheelTelemetry(game_adc,PreflightClock::now()-std::chrono::milliseconds(1));
    CHECK(preflight_frame()&&count==7&&submitted==1);
    CHECK(preflight_frame()&&count==4&&submitted==1);
    game_adc.gear_fresh_for_ns=1;
    menu.SetWheelTelemetry(game_adc,PreflightClock::now()-std::chrono::milliseconds(1));
    CHECK(preflight_frame()&&count==7&&submitted==1);
    CHECK(preflight_frame()&&count==4&&submitted==1);
    auto native_gear=DaytonaMenuWheelEmpty();native_gear.state=DAYTONA_WHEEL_NATIVE;
    native_gear.gear_latch=3;native_gear.gear_fresh_for_ns=DAYTONA_WHEEL_MAX_FRESH_NS;
    menu.SetWheelTelemetry(native_gear,PreflightClock::now());
    CHECK(preflight_frame()&&count==7&&submitted==1);
    menu.SetWheelTelemetry(native_gear,PreflightClock::now());
    CHECK(preflight_frame()&&count==4&&submitted==1);
    native_gear.gear_fresh_for_ns=1;
    menu.SetWheelTelemetry(native_gear,PreflightClock::now()-std::chrono::milliseconds(1));
    CHECK(preflight_frame()&&count==7&&submitted==1);
    CHECK(preflight_frame()&&count==4&&submitted==1);
    auto native_adc=DaytonaMenuWheelEmpty();native_adc.state=DAYTONA_WHEEL_NATIVE_ADC;
    native_adc.steering=128;native_adc.gas=32;native_adc.brake=224;
    native_adc.fresh_for_ns=DAYTONA_WHEEL_MAX_FRESH_NS;
    menu.SetWheelTelemetry(native_adc,PreflightClock::now());
    CHECK(preflight_frame()&&count==7&&submitted==1);
    menu.SetWheelTelemetry(native_adc,PreflightClock::now());
    CHECK(preflight_frame()&&count==4&&submitted==1);
    native_adc.fresh_for_ns=1;
    menu.SetWheelTelemetry(native_adc,PreflightClock::now()-std::chrono::milliseconds(1));
    CHECK(preflight_frame()&&count==7&&submitted==1);
    CHECK(preflight_frame()&&count==4&&submitted==1);
    auto native_rejected=DaytonaMenuWheelEmpty();native_rejected.state=DAYTONA_WHEEL_NATIVE_CAL_INVALID;
    native_rejected.fresh_for_ns=DAYTONA_WHEEL_MAX_FRESH_NS;
    native_rejected.gear_latch=2;native_rejected.gear_fresh_for_ns=DAYTONA_WHEEL_MAX_FRESH_NS;
    menu.SetWheelTelemetry(native_rejected,PreflightClock::now());
    CHECK(preflight_frame()&&count==7&&submitted==1);
    menu.SetWheelTelemetry(native_rejected,PreflightClock::now());
    CHECK(preflight_frame()&&count==4&&submitted==1);
    native_rejected.fresh_for_ns=1;
    menu.SetWheelTelemetry(native_rejected,PreflightClock::now()-std::chrono::milliseconds(1));
    CHECK(preflight_frame()&&count==7&&submitted==1);
    CHECK(preflight_frame()&&count==4&&submitted==1);
    auto preflight_lost=DaytonaMenuWheelEmpty();preflight_lost.state=DAYTONA_WHEEL_LOST;
    menu.SetWheelTelemetry(preflight_lost,PreflightClock::now());
    CHECK(preflight_frame()&&count==7&&submitted==1);
    menu.SetWheelTelemetry(DaytonaMenuWheelEmpty(),PreflightClock::now());
    CHECK(preflight_frame()&&count==7&&submitted==1);
    CHECK(preflight_frame()&&count==4&&submitted==1);
    // Native WaitFrame timing alone updates the actual camera-free quad.
    // Nearby predictions with the same rounded Hz reuse the released image;
    // an invalid period clears the earlier rate instead of retaining it.
    for(const auto period:{XrDuration(11111111),XrDuration(8333333),XrDuration(0)}){
        predicted_period=period;count=0;
        CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::MenuOnly);
        CHECK(count==7&&submitted==1&&calls[3]==11&&calls[4]==12&&calls[5]==13);
        predicted_period=period?period+1000:period;count=0;
        CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::MenuOnly);
        CHECK(count==4&&submitted==1);
    }
    // Runtime focus/session boundaries invalidate the released-image cache.
    // Even unchanged settings and eye gap must be uploaded on re-entry,
    // then stable frames may reuse the new image without another copy.
    menu.InvalidateReleasedImage();menu.InvalidateReleasedImage();count=0;
    CHECK(menu.IsOpen());
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking,
        DaytonaFlatLayers::Both,&quad_submitted)==DaytonaXrResult::MenuOnly);
    CHECK(quad_submitted&&count==7&&submitted==1&&calls[3]==11&&calls[4]==12&&calls[5]==13);
    count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::MenuOnly);
    CHECK(count==4&&submitted==1);
    // Touch apply may use only the choice actually in the released image,
    // combined by the owner with its successful last EndFrame evidence.
    using Choice=DaytonaTouchChoice;
    for(auto choice:{Choice::Size,Choice::Tiles,Choice::Off}){
        menu.SetTouchChoice(choice);
        CHECK(!menu.ReleasedTouchChoice(choice));
        CHECK(preflight_frame()&&count==7&&submitted==1);
        CHECK(menu.ReleasedTouchChoice(choice)==(choice!=Choice::Off));
        CHECK(preflight_frame()&&count==4&&submitted==1);
    }
    // The actual quad size and its current-value label update atomically
    // on one image transaction; an unchanged setting reuses the cache.
    for(auto size:{DaytonaMenuSize::Large,DaytonaMenuSize::Compact,DaytonaMenuSize::Standard}){
        menu.SetSize(size);expected_menu_width=DaytonaMenuWidthMetres(size);
        count=0;
        CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::MenuOnly);
        CHECK(count==7&&submitted==1&&calls[3]==11&&calls[4]==12&&calls[5]==13);
        count=0;
        CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::MenuOnly);
        CHECK(count==4&&submitted==1&&calls[2]==3&&calls[3]==10);
    }
    menu.SetSize(static_cast<DaytonaMenuSize>(99));count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::MenuOnly);
    CHECK(count==4&&submitted==1);
    // Mode alone must refresh the compositor quad, including camera-free
    // preflight. Repeating the same mode keeps the exact cache.
    for(auto layers:{DaytonaFlatLayers::Foreground,DaytonaFlatLayers::Background,DaytonaFlatLayers::Both}){
        count=0;
        CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking,layers)==DaytonaXrResult::MenuOnly);
        CHECK(count==7&&submitted==1&&calls[3]==11&&calls[4]==12&&calls[5]==13);
        count=0;
        CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking,layers)==DaytonaXrResult::MenuOnly);
        CHECK(count==4&&submitted==1);
    }
    for(auto opacity:{DaytonaForegroundOpacity::Half,DaytonaForegroundOpacity::Quarter,DaytonaForegroundOpacity::Full}){
        menu.SetForegroundOpacity(opacity);count=0;
        CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::MenuOnly);
        CHECK(count==7&&submitted==1&&calls[3]==11&&calls[4]==12&&calls[5]==13);
        count=0;
        CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::MenuOnly);
        CHECK(count==4&&submitted==1);
    }
    // A stale cache cannot be submitted through a replacement graphics device.
    // The real frame must balance begin/end without acquiring any image.
    ComPtr<ID3D11Device> other_device;ComPtr<ID3D11DeviceContext> other_context;
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
        D3D11_SDK_VERSION,other_device.GetAddressOf(),nullptr,other_context.GetAddressOf())));
    count=0;
    CHECK(!DaytonaXrTargetPairValid(targets,other_device.Get()));
    DaytonaXrMenu wrong_owner_menu;
    CHECK(!wrong_owner_menu.Open(session,space,other_device.Get(),{MenuCreate,MenuEnum,MenuDestroy}));
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,other_context.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::SessionError);
    CHECK(count==4&&submitted==0&&calls[2]==3&&calls[3]==10&&menu_tracking.status==Track::Unobserved);
    menu.Close();
    CHECK(menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy}));
    count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::MenuOnly);
    CHECK(count==7&&submitted==1&&menu_tracking.status==Track::Tracked&&menu_tracking.gap_mm==64);
    // A tracking-only change refreshes the real quad. No stale gap during
    // tracking loss, invalid poses, or a new runtime eye separation.
    tracked=false;count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::MenuOnly);
    CHECK(count==7&&submitted==1&&menu_tracking.status==Track::Unavailable&&menu_tracking.gap_mm==0);
    tracked=true;invalid_view_pose=true;count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::MenuOnly);
    CHECK(count==4&&menu_tracking.status==Track::Unavailable);
    invalid_view_pose=false;eye_half_gap=.035f;count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::MenuOnly);
    CHECK(count==7&&menu_tracking.status==Track::Tracked&&menu_tracking.gap_mm==70);
    eye_half_gap=.032f;count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::MenuOnly);
    CHECK(count==7&&menu_tracking.gap_mm==64);
    fail_locate=true;count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::SessionError);
    CHECK(count==4&&submitted==0&&menu_tracking.status==Track::Unobserved);
    fail_locate=false;locate_view_count=1;count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::SessionError);
    CHECK(count==4&&submitted==0&&menu_tracking.status==Track::Unobserved);
    locate_view_count=2;
    for(auto* malformed:{&malformed_frame_type,&malformed_should_render}){
        *malformed=true;count=0;quad_submitted=true;
        CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking,
            DaytonaFlatLayers::Both,&quad_submitted)==DaytonaXrResult::SessionError);
        CHECK(count==3&&calls[2]==10&&submitted==0&&!quad_submitted&&menu_tracking.status==Track::Unobserved);
        *malformed=false;
    }
    for(const XrTime invalid:{XrTime(0),XrTime(-1)}){
        predicted_time=invalid;count=0;quad_submitted=true;
        CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking,
            DaytonaFlatLayers::Both,&quad_submitted)==DaytonaXrResult::SessionError);
        CHECK(count==3&&calls[2]==10&&submitted==0&&!quad_submitted&&menu_tracking.status==Track::Unobserved);
    }
    predicted_time=123;
    CHECK(timeline.Observe(later));count=0;quad_submitted=true;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking,
        DaytonaFlatLayers::Both,&quad_submitted,&timeline)==DaytonaXrResult::SessionError);
    CHECK(count==3&&calls[2]==10&&submitted==0&&!quad_submitted&&menu_tracking.status==Track::Unobserved);
    timeline.Reset();
    for(auto* malformed:{&malformed_view_type,&malformed_view_state}){
        *malformed=true;count=0;quad_submitted=true;
        CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking,
            DaytonaFlatLayers::Both,&quad_submitted)==DaytonaXrResult::SessionError);
        CHECK(count==4&&submitted==0&&!quad_submitted&&menu_tracking.status==Track::Unobserved);
        *malformed=false;
    }
    cancel_frame.store(false);cancel_on_call=3;count=0;quad_submitted=true;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),true,true,&cancel_frame,&menu_tracking,
        DaytonaFlatLayers::Both,&quad_submitted)==DaytonaXrResult::Empty);
    CHECK(!quad_submitted&&cancel_frame.load()&&count==4&&submitted==0&&menu_tracking.status==Track::Unobserved);
    // Cancel during the menu wait: release the acquired image, no upload
    // cache may survive. Identical old content must acquire again.
    cancel_frame.store(false);cancel_on_call=12;count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),true,true,&cancel_frame,&menu_tracking)==DaytonaXrResult::Empty);
    CHECK(cancel_frame.load()&&count==7&&submitted==0&&calls[4]==12&&calls[5]==13&&calls[6]==10);
    cancel_frame.store(false);cancel_on_call=0;count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,&cancel_frame,&menu_tracking)==DaytonaXrResult::MenuOnly);
    CHECK(count==7&&submitted==1&&calls[3]==11&&calls[4]==12&&calls[5]==13);
    cancel_frame.store(false);cancel_on_call=13;count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),true,true,&cancel_frame,&menu_tracking)==DaytonaXrResult::Empty);
    CHECK(cancel_frame.load()&&count==7&&submitted==0&&calls[5]==13&&calls[6]==10&&menu_tracking.status==Track::Unobserved);
    // Cancellation inside native End cannot retract its submitted quad.
    // It must nevertheless revoke control and tracking evidence.
    cancel_frame.store(false);cancel_on_call=10;count=0;quad_submitted=true;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),true,true,&cancel_frame,&menu_tracking,
        DaytonaFlatLayers::Both,&quad_submitted)==DaytonaXrResult::MenuOnly);
    CHECK(cancel_frame.load()&&submitted==1&&!quad_submitted&&menu_tracking.status==Track::Unobserved);
    cancel_on_call=0;cancel_frame.store(false);count=0;quad_submitted=true;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),true,false,nullptr,&menu_tracking,
        DaytonaFlatLayers::Both,&quad_submitted)==DaytonaXrResult::Empty);
    CHECK(!quad_submitted&&count==3&&submitted==0&&calls[2]==10&&menu_tracking.status==Track::Unobserved);
    begin_result=XR_FRAME_DISCARDED;count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),true,true,nullptr,&menu_tracking)==DaytonaXrResult::Empty);
    CHECK(count==3&&submitted==0&&calls[2]==10&&menu_tracking.status==Track::Unobserved);
    begin_result=XR_SUCCESS;menu.Close();
    CHECK(menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy}));
    count=0;CHECK(fresh(8));
    // F11 upload follows the same timeout contract; retry without reacquire.
    timeout_chain=menu_chain;timeouts_remaining=1;
    DaytonaSceneStatus observation{};quad_submitted=false;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,false,DaytonaFlatLayers::Both,
        DaytonaForegroundOpacity::Full,&quad_submitted)==DaytonaXrResult::Submitted);
    CHECK(quad_submitted&&observation==DaytonaSceneStatus::Ready);
    CHECK(count==14&&submitted==2&&calls[3]==11&&calls[4]==12&&calls[5]==12&&calls[6]==13&&calls[13]==10);
    timeout_chain=XR_NULL_HANDLE;
    // One-layer runtime: F11 replaces projection, with no game eye acquire.
    count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,true)==DaytonaXrResult::MenuOnly);
    CHECK(observation==DaytonaSceneStatus::MenuExclusive&&count==7&&submitted==1&&calls[3]==11&&calls[4]==12&&calls[5]==13&&calls[6]==10);
    count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,true)==DaytonaXrResult::MenuOnly);
    CHECK(count==4&&submitted==1&&calls[3]==10);
    // One-layer F11 now exposes real source metadata failures without
    // acquiring either eye; restore the same valid key to recover.
    auto absent_profile=profile;absent_profile.window=255;
    count=0;box.InvalidateTimeline();CHECK(fresh(8));
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,absent_profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,true)==DaytonaXrResult::MenuOnly);
    CHECK(observation==DaytonaSceneStatus::ViewAbsent&&count==7&&submitted==1&&calls[3]==11&&calls[6]==10);
    auto mixed_profile=profile;mixed_profile.focus[0]*=2;
    count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,mixed_profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,true)==DaytonaXrResult::MenuOnly);
    CHECK(observation==DaytonaSceneStatus::ViewMixed&&count==7&&submitted==1&&calls[3]==11&&calls[6]==10);
    count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,true)==DaytonaXrResult::MenuOnly);
    CHECK(observation==DaytonaSceneStatus::MenuExclusive&&count==7&&submitted==1&&calls[3]==11&&calls[6]==10);
    // The same native period also reaches the real game F11 quad, without
    // acquiring either eye on a single-layer runtime. Invalid timing clears
    // the display-only label; this is not a projection FPS claim.
    for(const auto period:{XrDuration(8333333),XrDuration(13888889),XrDuration(-1)}){
        predicted_period=period;count=0;
        CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
            XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,true)==DaytonaXrResult::MenuOnly);
        CHECK(count==7&&submitted==1&&calls[3]==11&&calls[6]==10);
        count=0;
        CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
            XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,true)==DaytonaXrResult::MenuOnly);
        CHECK(count==4&&submitted==1);
    }
    predicted_period=0;
    // A changed live eye-origin separation refreshes the actual game menu
    // without extra xrLocateViews or game eye acquisition in exclusive mode.
    eye_half_gap=.035f;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,true)==DaytonaXrResult::MenuOnly);
    CHECK(count==7&&submitted==1&&calls[2]==3&&calls[3]==11&&calls[6]==10);
    count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,true)==DaytonaXrResult::MenuOnly);
    CHECK(count==4&&submitted==1);
    eye_half_gap=.032f;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,true)==DaytonaXrResult::MenuOnly);
    CHECK(count==7&&submitted==1);
    // Actual exclusive game quad: distinct diagnostic content uploads once,
    // a newly read lease with identical pixels reuses the released image,
    // and an expired observation clears old ADCs without acquiring game eyes.
    auto wheel=DaytonaMenuWheelEmpty();wheel.state=DAYTONA_WHEEL_LIVE;
    wheel.steering=128;wheel.gas=32;wheel.brake=224;wheel.fresh_for_ns=DAYTONA_WHEEL_MAX_FRESH_NS;
    using WheelClock=DaytonaMenuWheelObservation::Clock;
    const auto wheel_frame=[&](){
        count=0;
        return SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
            XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,true)==DaytonaXrResult::MenuOnly;
    };
    menu.SetWheelTelemetry(wheel,WheelClock::now());
    CHECK(wheel_frame()&&count==7&&submitted==1&&calls[3]==11&&calls[4]==12&&calls[5]==13);
    menu.SetWheelTelemetry(wheel,WheelClock::now());
    CHECK(wheel_frame()&&count==4&&submitted==1);
    menu.SetWheelTelemetry(wheel,WheelClock::now()-std::chrono::seconds(1));
    CHECK(wheel_frame()&&count==7&&submitted==1);
    CHECK(wheel_frame()&&count==4&&submitted==1);
    // Gear-only expiry keeps the ADC observation, but the released image
    // must be replaced rather than displaying an expired gear latch.
    auto gear_wheel=wheel;gear_wheel.gear_latch=5;gear_wheel.gear_fresh_for_ns=DAYTONA_WHEEL_MAX_FRESH_NS;
    menu.SetWheelTelemetry(gear_wheel,WheelClock::now());
    CHECK(wheel_frame()&&count==7&&submitted==1);
    menu.SetWheelTelemetry(gear_wheel,WheelClock::now());
    CHECK(wheel_frame()&&count==4&&submitted==1);
    gear_wheel.gear_fresh_for_ns=1;
    menu.SetWheelTelemetry(gear_wheel,WheelClock::now()-std::chrono::milliseconds(1));
    CHECK(wheel_frame()&&count==7&&submitted==1);
    CHECK(wheel_frame()&&count==4&&submitted==1);
    // Restore the unobserved row so the following release-boundary fixture
    // still performs a new image acquisition rather than a cache hit.
    menu.SetWheelTelemetry(DaytonaMenuWheelEmpty(),WheelClock::now());
    CHECK(wheel_frame()&&count==7&&submitted==1);
    // Last-call expiry after release must not submit a stale live quad.
    menu.SetWheelTelemetry(wheel,WheelClock::now());
    expire_wheel_at_end_health=&menu;menu_release_health_checks=0;count=0;quad_submitted=true;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,true,DaytonaFlatLayers::Both,
        DaytonaForegroundOpacity::Full,&quad_submitted)==DaytonaXrResult::Empty);
    CHECK(!expire_wheel_at_end_health&&!quad_submitted&&count==7&&submitted==0&&calls[6]==10);
    CHECK(wheel_frame()&&count==7&&submitted==1); // recover with unobserved row
    CHECK(wheel_frame()&&count==4&&submitted==1);
    // On a multi-layer runtime an expiry during game-eye release drops
    // the diagnostic quad but preserves the atomic two-eye projection.
    box.InvalidateTimeline();CHECK(fresh(8));menu.SetWheelTelemetry(wheel,WheelClock::now());
    expire_wheel_on_right_release=&menu;count=0;quad_submitted=true;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,false,DaytonaFlatLayers::Both,
        DaytonaForegroundOpacity::Full,&quad_submitted)==DaytonaXrResult::Submitted);
    CHECK(!expire_wheel_on_right_release&&!quad_submitted&&count==13&&submitted==1&&observation==DaytonaSceneStatus::Ready);
    CHECK(wheel_frame()&&count==7&&submitted==1);
    wheel=DaytonaMenuWheelEmpty();wheel.state=DAYTONA_WHEEL_REARM;wheel.rearm_mask=14;
    menu.SetWheelTelemetry(wheel,WheelClock::now());
    CHECK(wheel_frame()&&count==7&&submitted==1);
    menu.SetWheelTelemetry(DaytonaMenuWheelEmpty(),WheelClock::now());
    CHECK(wheel_frame()&&count==7&&submitted==1);
    count=0;box.InvalidateTimeline();CHECK(fresh(8));quad_submitted=true;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,false,&observation,nullptr,true,DaytonaFlatLayers::Both,
        DaytonaForegroundOpacity::Full,&quad_submitted)==DaytonaXrResult::Submitted);
    CHECK(!quad_submitted&&observation==DaytonaSceneStatus::Ready&&count==10&&submitted==1);
    menu_desc.Usage=D3D11_USAGE_STAGING;menu_desc.BindFlags=0;menu_desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> menu_readback;
    CHECK(SUCCEEDED(d->CreateTexture2D(&menu_desc,nullptr,menu_readback.GetAddressOf())));
    c->CopyResource(menu_readback.Get(),menu_gpu.Get());D3D11_MAPPED_SUBRESOURCE map{};
    CHECK(SUCCEEDED(c->Map(menu_readback.Get(),0,D3D11_MAP_READ,0,&map)));
    const auto* pixel=static_cast<const std::uint8_t*>(map.pData);
    const bool pixel_ok=pixel[0]==2&&pixel[1]==15&&pixel[2]==25&&pixel[3]==255;
    c->Unmap(menu_readback.Get(),0);CHECK(pixel_ok);
    // LOCAL tracking loss can still submit a VIEW-space settings quad.
    // No game eye acquisition and no recenter commit until tracking returns.
    DaytonaRecenterSchedule lost_schedule;lost_schedule.Request();
    XrPosef lost_anchor=anchor;
    tracked=false;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,lost_anchor,targets,live,c.Get(),epoch,profile,false,
        space,&lost_anchor,&lost_schedule,&menu,true,&observation)==DaytonaXrResult::MenuOnly);
    CHECK(observation==DaytonaSceneStatus::TrackingUnavailable&&lost_schedule.Due(123));
    CHECK(count==7&&submitted==1&&calls[3]==11&&calls[4]==12&&calls[5]==13&&calls[6]==10);
    tracked=true;anchor_tracked=false;count=0;
    const auto locates_before=anchor_locates;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,lost_anchor,targets,live,c.Get(),epoch,profile,false,
        space,&lost_anchor,&lost_schedule,&menu,true,&observation)==DaytonaXrResult::MenuOnly);
    // Valid raw eyes, unavailable anchor: refresh the gap label without
    // submitting a game projection or committing recenter.
    CHECK(anchor_locates==locates_before+1&&lost_schedule.Due(123)&&count==7&&submitted==1);
    count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,lost_anchor,targets,live,c.Get(),epoch,profile,false,
        space,&lost_anchor,&lost_schedule,&menu,true,&observation)==DaytonaXrResult::MenuOnly);
    CHECK(lost_schedule.Due(123)&&count==4&&submitted==1);
    // Eye-origin separation changes while the anchor remains unavailable.
    eye_half_gap=.035f;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,lost_anchor,targets,live,c.Get(),epoch,profile,false,
        space,&lost_anchor,&lost_schedule,&menu,true,&observation)==DaytonaXrResult::MenuOnly);
    CHECK(lost_schedule.Due(123)&&count==7&&submitted==1);
    eye_half_gap=.032f;invalid_view_pose=true;count=0;
    const auto before_bad_view=anchor_locates;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,lost_anchor,targets,live,c.Get(),epoch,profile,false,
        space,&lost_anchor,&lost_schedule,&menu,true,&observation)==DaytonaXrResult::MenuOnly);
    CHECK(lost_schedule.Due(123)&&count==7&&submitted==1&&anchor_locates==before_bad_view);
    invalid_view_pose=false;
    for(auto* malformed:{&malformed_view_type,&malformed_view_state,&malformed_anchor_type}){
        *malformed=true;anchor_tracked=true;count=0;
        CHECK(SubmitDaytonaXrFrame(xr,session,space,lost_anchor,targets,live,c.Get(),epoch,profile,false,
            space,&lost_anchor,&lost_schedule,&menu,true,&observation)==DaytonaXrResult::SessionError);
        CHECK(count==4&&submitted==0&&lost_schedule.Due(123));
        *malformed=false;
    }
    // Valid tracking flags with a stereo separation outside the existing
    // game renderer's admission range must expose a distinct actual F11
    // reason. Do not commit recenter or acquire either game eye.
    anchor_tracked=true;eye_half_gap=.10f;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,lost_anchor,targets,live,c.Get(),epoch,profile,false,
        space,&lost_anchor,&lost_schedule,&menu,true,&observation)==DaytonaXrResult::MenuOnly);
    CHECK(observation==DaytonaSceneStatus::StereoBaselineUnsupported&&lost_schedule.Due(123)&&
        count==7&&submitted==1&&calls[3]==11&&calls[4]==12&&calls[5]==13&&calls[6]==10);
    count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,lost_anchor,targets,live,c.Get(),epoch,profile,false,
        space,&lost_anchor,&lost_schedule,&menu,true,&observation)==DaytonaXrResult::MenuOnly);
    CHECK(observation==DaytonaSceneStatus::StereoBaselineUnsupported&&lost_schedule.Due(123)&&count==4&&submitted==1);
    eye_half_gap=.032f;
    anchor_locates=0;count=0;CHECK(fresh(9));
    CHECK(SubmitDaytonaXrFrame(xr,session,space,lost_anchor,targets,live,c.Get(),epoch,profile,false,
        space,&lost_anchor,&lost_schedule,&menu,true,&observation)==DaytonaXrResult::Submitted);
    CHECK(!lost_schedule.Due(123)&&count==13&&submitted==2&&observation==DaytonaSceneStatus::Ready);
    // A future reference-space event does not move the anchor yet, but
    // the status-only change must invalidate the cached quad exactly once.
    CHECK(!lost_schedule.Pending()&&lost_schedule.Schedule(124));count=0;CHECK(fresh(10));
    CHECK(SubmitDaytonaXrFrame(xr,session,space,lost_anchor,targets,live,c.Get(),epoch,profile,false,
        space,&lost_anchor,&lost_schedule,&menu,true,&observation)==DaytonaXrResult::Submitted);
    CHECK(lost_schedule.Pending()&&!lost_schedule.Due(123)&&count==13&&submitted==2);
    count=0;CHECK(fresh(11));
    CHECK(SubmitDaytonaXrFrame(xr,session,space,lost_anchor,targets,live,c.Get(),epoch,profile,false,
        space,&lost_anchor,&lost_schedule,&menu,true,&observation)==DaytonaXrResult::Submitted);
    CHECK(count==10&&submitted==2);
    anchor_locates=0;
    // No valid scene: the settings quad still appears; no game eye is submitted.
    box.Unsubscribe(epoch);count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation)==DaytonaXrResult::MenuOnly);
    CHECK(observation==DaytonaSceneStatus::NoSnapshot);
    // Changed scene status refreshes the quad once, even when flat HUD is unchanged.
    CHECK(count==7&&submitted==1&&calls[3]==11&&calls[4]==12&&calls[5]==13&&calls[6]==10);
    count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation)==DaytonaXrResult::MenuOnly);
    CHECK(count==4&&submitted==1&&calls[3]==10);
    menu.Close();
    CHECK(menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy}));
    timeout_chain=menu_chain;timeouts_remaining=DaytonaImageWaitAttempts;count=0;quad_submitted=true;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,nullptr,nullptr,false,DaytonaFlatLayers::Both,
        DaytonaForegroundOpacity::Full,&quad_submitted)==DaytonaXrResult::SessionError);
    CHECK(!quad_submitted&&count==8&&submitted==0&&calls[3]==11&&calls[4]==12&&calls[5]==12&&calls[6]==12&&calls[7]==10);
    timeout_chain=XR_NULL_HANDLE;menu.Close();
    CHECK(renderer.Initialize(false));
    // The preferred sRGB format must work in the actual frame and menu caller,
    // with concrete or typeless runtime images. Mismatched concrete format
    // must reject the entire pair, not partially copy.
    const auto srgb_epoch=box.Subscribe();CHECK(srgb_epoch);
    auto srgb_scene=std::make_unique<LiveScene>();
    srgb_scene->frame=1;srgb_scene->clip={0,0,1,1};
    srgb_scene->material.resize(MaterialBytes);
    srgb_scene->material[GammaOffset]=128; // neutral gray in display bytes
    srgb_scene->background.resize(16);srgb_scene->foreground.resize(16);
    for(unsigned i=3;i<16;i+=4)srgb_scene->background[i]=255;
    LivePolygon srgb_poly;srgb_poly.window=1;srgb_poly.viewport=profile.viewport;
    srgb_poly.center=profile.center;srgb_poly.corners=3;srgb_poly.luma=128;
    float srgb_matrix[12]={1,0,0,0,1,0,0,0,1,0,0,0};
    srgb_poly.source=GeometrySource::Object(200,200,srgb_matrix);
    srgb_poly.vertices[0]={-100,-100,1,0,0};srgb_poly.vertices[1]={100,-100,1,0,0};
    srgb_poly.vertices[2]={0,100,1,0,0};srgb_scene->polygons.push_back(srgb_poly);
    CHECK(box.Publish(srgb_epoch,std::move(srgb_scene)));
    D3D11_TEXTURE2D_DESC srgb_desc{};tex[1]->GetDesc(&srgb_desc);
    srgb_desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    ComPtr<ID3D11Texture2D> srgb_right;
    CHECK(SUCCEEDED(d->CreateTexture2D(&srgb_desc,nullptr,srgb_right.GetAddressOf())));
    for(auto& target:targets)target.format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    targets[1].images[0].texture=srgb_right.Get();
    CHECK(DaytonaXrTargetPairValid(targets,d.Get()));
    expected_menu_format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    CHECK(menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy},expected_menu_format));
    count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),srgb_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true)==DaytonaXrResult::Submitted);
    CHECK(submitted==2&&count==13);
    // The sRGB swapchain stores display bytes as-is, not 128 decoded to
    // 55 a second time. Also read the separately uploaded menu quad.
    const auto stored=[&](ID3D11Texture2D* t,unsigned x,unsigned y,std::array<std::uint8_t,4> expected){
        D3D11_TEXTURE2D_DESC desc{};t->GetDesc(&desc);desc.Usage=D3D11_USAGE_STAGING;
        desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> stage;
        if(FAILED(d->CreateTexture2D(&desc,nullptr,stage.GetAddressOf())))return false;
        c->CopyResource(stage.Get(),t);D3D11_MAPPED_SUBRESOURCE read{};
        if(FAILED(c->Map(stage.Get(),0,D3D11_MAP_READ,0,&read)))return false;
        const auto* bytes=static_cast<const std::uint8_t*>(read.pData)+y*read.RowPitch+4*x;
        const bool ok=std::equal(expected.begin(),expected.end(),bytes);c->Unmap(stage.Get(),0);return ok;
    };
    CHECK(stored(tex[0].Get(),64,64,{128,128,128,255}));
    CHECK(stored(srgb_right.Get(),64,64,{128,128,128,255}));
    CHECK(stored(menu_gpu.Get(),0,0,{25,69,88,255}));
    srgb_desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D11Texture2D> wrong_format;
    CHECK(SUCCEEDED(d->CreateTexture2D(&srgb_desc,nullptr,wrong_format.GetAddressOf())));
    targets[1].images[0].texture=wrong_format.Get();count=0;
    CHECK(!DaytonaXrTargetPairValid(targets,d.Get()));
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),srgb_epoch,profile)==DaytonaXrResult::SessionError);
    CHECK(submitted==0&&count==10);
    menu.Close();box.Unsubscribe(srgb_epoch);CHECK(renderer.Initialize(true));
    targets[1].images[0].texture=tex[1].Get();
    for(auto& target:targets)target.format=DXGI_FORMAT_R8G8B8A8_UNORM;
    // Future change must not move the anchor at the earlier predicted time.
    DaytonaRecenterSchedule schedule;schedule.Commit(1);CHECK(schedule.Schedule(124));
    XrPosef active_anchor=anchor;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,active_anchor,targets,live,c.Get(),epoch,profile,false,
        space,&active_anchor,&schedule)==DaytonaXrResult::Empty);
    CHECK(anchor_locates==0&&!schedule.Due(123)&&schedule.Due(124));
    CHECK(schedule.Schedule(123));anchor_tracked=false;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,active_anchor,targets,live,c.Get(),epoch,profile,false,
        space,&active_anchor,&schedule)==DaytonaXrResult::Empty);
    CHECK(anchor_locates==1&&schedule.Due(123));
    anchor_tracked=true;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,active_anchor,targets,live,c.Get(),epoch,profile,false,
        space,&active_anchor,&schedule)==DaytonaXrResult::Empty);
    CHECK(anchor_locates==2&&!schedule.Due(123)&&schedule.Due(124));
    // The native recenter path must not commit an anchor for a pair
    // that the actual game renderer cannot accept. A later valid pair
    // may commit at the same scheduled display time.
    DaytonaRecenterSchedule gap_schedule;gap_schedule.Request();
    XrPosef gap_anchor=anchor;gap_anchor.position.y=2.0f;
    for(float half_gap:{0.0f,.10f}){
        eye_half_gap=half_gap;count=0;
        CHECK(SubmitDaytonaXrFrame(xr,session,space,gap_anchor,targets,live,c.Get(),epoch,profile,false,
            space,&gap_anchor,&gap_schedule,nullptr,false,&observation)==DaytonaXrResult::Empty);
        CHECK(count==4&&submitted==0&&gap_schedule.Due(123)&&gap_anchor.position.y==2.0f&&
            observation==DaytonaSceneStatus::StereoBaselineUnsupported);
    }
    eye_half_gap=.032f;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,gap_anchor,targets,live,c.Get(),epoch,profile,false,
        space,&gap_anchor,&gap_schedule)==DaytonaXrResult::Empty);
    CHECK(!gap_schedule.Due(123)&&gap_anchor.position.y==1.5f&&count==4&&submitted==0);
    // Revocation after both eye acquisitions: both waited images must be
    // released, no stale projection and no fatal runtime error.
    const auto restart_epoch=box.Subscribe();CHECK(restart_epoch&&fresh(1,restart_epoch));
    revoke_box=&box;revoke_epoch=restart_epoch;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),restart_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,&observation)==DaytonaXrResult::Empty);
    CHECK(observation==DaytonaSceneStatus::Expired&&submitted==0&&count==10&&calls[7]==8&&calls[8]==9&&calls[9]==10);
    CHECK(!box.ProducerEpoch()&&!revoke_box);
    const auto resumed_epoch=box.Subscribe();CHECK(resumed_epoch&&resumed_epoch!=restart_epoch&&fresh(1,resumed_epoch));
    count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile)==DaytonaXrResult::Submitted);
    CHECK(submitted==1&&count==10);
    // The game rendered both eyes, but a failed runtime end call must not
    // be observed as a successfully usable Ready frame.
    fail_end=true;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,&observation)==DaytonaXrResult::SessionError);
    CHECK(count==10&&observation==DaytonaSceneStatus::NotEvaluated);
    fail_end=false;fail_right=true;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,&observation)==DaytonaXrResult::SessionError);
    CHECK(submitted==0&&observation==DaytonaSceneStatus::NotEvaluated);
    fail_right=false;
    // Stop inside either native locate must preserve a pending recenter and
    // end with zero layers. Do not make the second locate after first cancellation.
    DaytonaRecenterSchedule cancelled_schedule;cancelled_schedule.Request();
    XrPosef cancelled_anchor=anchor;
    const auto locates_before_cancel=anchor_locates;
    for(unsigned trigger:{3u,14u}){
        cancel_frame.store(false);cancel_on_call=trigger;count=0;
        CHECK(SubmitDaytonaXrFrame(xr,session,space,cancelled_anchor,targets,live,c.Get(),resumed_epoch,profile,false,
            space,&cancelled_anchor,&cancelled_schedule,nullptr,false,&observation,&cancel_frame)==DaytonaXrResult::Empty);
        CHECK(cancel_frame.load()&&count==4&&submitted==0&&cancelled_schedule.Due(123)&&
            observation==DaytonaSceneStatus::NotEvaluated);
        CHECK(anchor_locates==locates_before_cancel+(trigger==14?1u:0u));
    }
    cancel_on_call=0;cancel_frame.store(false);
    cancel_after_locate_health=true;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,cancelled_anchor,targets,live,c.Get(),resumed_epoch,profile,false,
        space,&cancelled_anchor,&cancelled_schedule,nullptr,false,&observation,&cancel_frame)==DaytonaXrResult::Empty);
    CHECK(cancel_frame.load()&&!cancel_after_locate_health&&anchor_locates==locates_before_cancel+1&&
        count==4&&submitted==0&&cancelled_schedule.Due(123)&&observation==DaytonaSceneStatus::NotEvaluated);
    cancel_frame.store(false);
    // Actual frame cancellation after wait, during left-eye wait, and after
    // right-eye release balances ownership without projecting old pixels.
    for(unsigned trigger:{1u,5u,9u}){
        cancel_frame.store(false);cancel_on_call=trigger;count=0;
        CHECK(fresh(trigger+1,resumed_epoch));
        CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
            XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,&observation,&cancel_frame)==DaytonaXrResult::Empty);
        CHECK(cancel_frame.load()&&submitted==0&&observation==DaytonaSceneStatus::NotEvaluated);
        if(trigger==1)CHECK(count==3&&calls[2]==10);
        if(trigger==5)CHECK(count==7&&calls[5]==8&&calls[6]==10);
        if(trigger==9)CHECK(count==10&&calls[9]==10);
    }
    // Even an otherwise valid tracking-loss settings quad is suppressed
    // if Stop arrives during its image release.
    expected_menu_format=DXGI_FORMAT_R8G8B8A8_UNORM;
    CHECK(menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy}));
    cancel_frame.store(false);cancel_on_call=13;tracked=false;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,&cancel_frame)==DaytonaXrResult::Empty);
    CHECK(cancel_frame.load()&&count==7&&calls[5]==13&&calls[6]==10&&submitted==0);
    cancel_on_call=0;cancel_frame.store(false);tracked=true;menu.Close();
    // A reset during F11 upload must prevent ANY game eye acquisition;
    // the independent quad is refreshed to Expired, then submitted alone.
    CHECK(menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy}));
    CHECK(fresh(11,resumed_epoch));invalidate_on_menu=&box;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation)==DaytonaXrResult::MenuOnly);
    CHECK(!invalidate_on_menu&&observation==DaytonaSceneStatus::Expired&&submitted==1&&count==10);
    CHECK(calls[3]==11&&calls[4]==12&&calls[5]==13&&calls[6]==11&&calls[7]==12&&calls[8]==13&&calls[9]==10);
    menu.Close();
    // Device loss during the final runtime release invalidates both eyes
    // and any Ready evidence, even though both copies already completed.
    CHECK(fresh(12,resumed_epoch));lose_graphics_on_call=9;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,&observation)==DaytonaXrResult::SessionError);
    CHECK(graphics_lost&&submitted==0&&count==10&&calls[8]==9&&calls[9]==10&&observation==DaytonaSceneStatus::NotEvaluated);
    graphics_lost=false;lose_graphics_on_call=13;count=0;
    CHECK(menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy}));
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::SessionError);
    CHECK(graphics_lost&&submitted==0&&count==7&&calls[5]==13&&calls[6]==10&&menu_tracking.status==Track::Unobserved);
    graphics_lost=false;lose_graphics_on_call=0;menu.Close();
    // Loss during either successful eye wait must release every waited
    // image, skip copies and never start the other eye after left loss.
    for(unsigned trigger:{5u,7u}){
        lose_graphics_on_call=trigger;count=0;
        CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
            XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,&observation)==DaytonaXrResult::SessionError);
        CHECK(graphics_lost&&submitted==0&&observation==DaytonaSceneStatus::NotEvaluated);
        if(trigger==5)CHECK(count==7&&calls[5]==8&&calls[6]==10);
        if(trigger==7)CHECK(count==10&&calls[7]==8&&calls[8]==9&&calls[9]==10);
        graphics_lost=false;
    }
    // An optional game quad may lose graphics during release; neither eye
    // may be acquired afterward. A camera-free locate loss must similarly
    // prevent the very first menu image acquire.
    CHECK(menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy}));
    lose_graphics_on_call=13;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation)==DaytonaXrResult::SessionError);
    CHECK(graphics_lost&&submitted==0&&count==7&&calls[5]==13&&calls[6]==10&&observation==DaytonaSceneStatus::NotEvaluated);
    graphics_lost=false;lose_graphics_on_call=3;count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::SessionError);
    CHECK(graphics_lost&&submitted==0&&count==4&&calls[3]==10&&menu_tracking.status==Track::Unobserved);
    graphics_lost=false;lose_graphics_on_call=0;menu.Close();
    // Loss during the menu image wait must still release the waited image,
    // but must not cache the upload or submit a quad. A fresh healthy
    // transaction with identical content must acquire/upload again.
    CHECK(menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy}));
    lose_graphics_on_call=12;count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::SessionError);
    CHECK(graphics_lost&&submitted==0&&count==7&&calls[4]==12&&calls[5]==13&&calls[6]==10);
    graphics_lost=false;lose_graphics_on_call=0;count=0;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking)==DaytonaXrResult::MenuOnly);
    CHECK(submitted==1&&count==7&&calls[3]==11&&calls[4]==12&&calls[5]==13);
    menu.Close();
    // Reset while the left image is waiting: release it without acquiring
    // the right image or submitting either eye.
    CHECK(fresh(13,resumed_epoch));invalidate_on_left=&box;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,&observation)==DaytonaXrResult::Empty);
    CHECK(!invalidate_on_left&&observation==DaytonaSceneStatus::Expired&&submitted==0&&count==7);
    CHECK(calls[3]==4&&calls[4]==5&&calls[5]==8&&calls[6]==10);
    // Revoke the source after descriptor validation, before issuing either
    // D3D11 copy. Both waited images must be released, with no projection.
    CHECK(fresh(14,resumed_epoch));invalidate_before_copy=&box;right_wait_health_checks=0;count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,&observation)==DaytonaXrResult::Empty);
    CHECK(!invalidate_before_copy&&right_wait_health_checks==3&&observation==DaytonaSceneStatus::Expired);
    CHECK(submitted==0&&count==10&&calls[7]==8&&calls[8]==9&&calls[9]==10);
    CHECK(fresh(15,resumed_epoch));count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile)==DaytonaXrResult::Submitted);
    CHECK(submitted==1&&count==10);
    // Stop during the final health query, after both images are released
    // and after the initial end-frame stop check. Both the projection and
    // the previously prepared settings quad must be withheld.
    CHECK(menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy}));
    cancel_frame.store(false);cancel_at_final_health=true;right_release_health_checks=0;
    count=0;quad_submitted=true;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,&cancel_frame,false,
        DaytonaFlatLayers::Both,DaytonaForegroundOpacity::Full,&quad_submitted)==DaytonaXrResult::Empty);
    CHECK(cancel_frame.load()&&!cancel_at_final_health&&right_release_health_checks==2);
    CHECK(!quad_submitted&&submitted==0&&count==13&&calls[11]==9&&calls[12]==10&&
        observation==DaytonaSceneStatus::NotEvaluated);
    cancel_frame.store(false);count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile)==DaytonaXrResult::Submitted);
    CHECK(submitted==1&&count==10);
    // Native End has already accepted both layers when stop is observed.
    // Do not falsify its return status, but neither Ready nor menu control
    // evidence may be returned to the runtime owner.
    cancel_on_call=10;cancel_frame.store(false);count=0;quad_submitted=true;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,&cancel_frame,false,
        DaytonaFlatLayers::Both,DaytonaForegroundOpacity::Full,&quad_submitted)==DaytonaXrResult::Submitted);
    CHECK(cancel_frame.load()&&submitted==2&&!quad_submitted&&observation==DaytonaSceneStatus::NotEvaluated);
    cancel_on_call=0;cancel_frame.store(false);
    menu.Close();
    // Reset inside EndFrame: retain its historical two-layer result,
    // but do not expose obsolete Ready/control evidence after returning.
    CHECK(menu.Open(session,space,d.Get(),{MenuCreate,MenuEnum,MenuDestroy}));
    invalidate_on_end=&box;count=0;quad_submitted=true;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,false,
        DaytonaFlatLayers::Both,DaytonaForegroundOpacity::Full,&quad_submitted)==DaytonaXrResult::Submitted);
    CHECK(!invalidate_on_end&&submitted==2&&!quad_submitted&&observation==DaytonaSceneStatus::Expired);
    CHECK(fresh(1,resumed_epoch));count=0;quad_submitted=false;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,false,
        DaytonaFlatLayers::Both,DaytonaForegroundOpacity::Full,&quad_submitted)==DaytonaXrResult::Submitted);
    CHECK(submitted==2&&quad_submitted&&observation==DaytonaSceneStatus::Ready);
    // The owner consumes the previous Ready quad on its next Tick.
    // Its source lease must survive EndFrame but not a later reset.
    DaytonaSceneLease menu_source;
    count=0;quad_submitted=false;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,false,
        DaytonaFlatLayers::Both,DaytonaForegroundOpacity::Full,&quad_submitted,&menu_source)==DaytonaXrResult::Submitted);
    CHECK(quad_submitted&&menu_source.scene&&menu_source.scene->frame==1&&box.Valid(menu_source));
    CHECK(fresh(2,resumed_epoch)&&box.Valid(menu_source));
    box.InvalidateTimeline();CHECK(!box.Valid(menu_source));
    count=0;quad_submitted=false;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,false,
        DaytonaFlatLayers::Both,DaytonaForegroundOpacity::Full,&quad_submitted,&menu_source)==DaytonaXrResult::MenuOnly);
    CHECK(quad_submitted&&!menu_source.scene&&observation==DaytonaSceneStatus::NoSnapshot);
    CHECK(fresh(1,resumed_epoch));
    // A graphics loss during native End is terminal for both owner paths,
    // even when the native runtime has already accepted their layers.
    lose_graphics_on_call=10;count=0;quad_submitted=true;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,false,
        XR_NULL_HANDLE,nullptr,nullptr,&menu,true,&observation,nullptr,false,
        DaytonaFlatLayers::Both,DaytonaForegroundOpacity::Full,&quad_submitted)==DaytonaXrResult::SessionError);
    CHECK(graphics_lost&&submitted==2&&!quad_submitted&&observation==DaytonaSceneStatus::NotEvaluated);
    graphics_lost=false;count=0;quad_submitted=true;
    CHECK(SubmitDaytonaXrMenuFrame(xr,session,space,menu,c.Get(),false,true,nullptr,&menu_tracking,
        DaytonaFlatLayers::Both,&quad_submitted)==DaytonaXrResult::SessionError);
    CHECK(graphics_lost&&submitted==1&&!quad_submitted&&menu_tracking.status==Track::Unobserved);
    graphics_lost=false;lose_graphics_on_call=0;menu.Close();
    // Verify the final submitted native eye swapchain images, not only the
    // renderer's intermediate targets. Both eyes share one layer selection.
    D3D11_TEXTURE2D_DESC split_desc{};tex[0]->GetDesc(&split_desc);
    split_desc.Usage=D3D11_USAGE_STAGING;split_desc.BindFlags=0;split_desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> split_readback;
    CHECK(SUCCEEDED(d->CreateTexture2D(&split_desc,nullptr,split_readback.GetAddressOf())));
    unsigned split_frame=16;
    for(auto layers:{DaytonaFlatLayers::Foreground,DaytonaFlatLayers::Background,DaytonaFlatLayers::Both}){
        CHECK(fresh(split_frame++,resumed_epoch,true));count=0;
        CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,true,
            XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,&observation,nullptr,false,layers)==DaytonaXrResult::Submitted);
        CHECK(count==10&&submitted==1&&observation==DaytonaSceneStatus::Ready);
        const std::array<std::uint8_t,4> expected=layers==DaytonaFlatLayers::Background?
            std::array<std::uint8_t,4>{1,4,8,255}:std::array<std::uint8_t,4>{164,1,4,255};
        for(unsigned e=0;e<2;++e){
            c->CopyResource(split_readback.Get(),tex[e].Get());
            D3D11_MAPPED_SUBRESOURCE read{};
            CHECK(SUCCEEDED(c->Map(split_readback.Get(),0,D3D11_MAP_READ,0,&read)));
            const auto* bytes=static_cast<const std::uint8_t*>(read.pData);
            const bool matches=std::equal(expected.begin(),expected.end(),bytes);
            c->Unmap(split_readback.Get(),0);CHECK(matches);
        }
    }
    // Check the real final eye textures, foreground-only blend and
    // opaque alpha. Full opacity must recover after the reduced setting.
    using Opacity=DaytonaForegroundOpacity;
    for(auto opacity:{Opacity::Half,Opacity::Quarter,Opacity::Full}){
        CHECK(fresh(split_frame++,resumed_epoch,true));count=0;
        CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,true,
            XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,&observation,nullptr,false,DaytonaFlatLayers::Both,opacity)==DaytonaXrResult::Submitted);
        CHECK(count==10&&submitted==1);
        const float factor=DaytonaOpacityFactor(opacity);
        const std::array<int,3> bg{1,4,8},fg{164,1,4};
        for(unsigned e=0;e<2;++e){
            c->CopyResource(split_readback.Get(),tex[e].Get());
            D3D11_MAPPED_SUBRESOURCE read{};
            CHECK(SUCCEEDED(c->Map(split_readback.Get(),0,D3D11_MAP_READ,0,&read)));
            const auto* bytes=static_cast<const std::uint8_t*>(read.pData);
            bool matches=bytes[3]==255;
            for(unsigned channel=0;channel<3;++channel)
                matches=matches&&std::abs(float(bytes[channel])-(bg[channel]*(1.f-factor)+fg[channel]*factor))<=1.f;
            c->Unmap(split_readback.Get(),0);CHECK(matches);
        }
    }
    // Transparent original foreground texels remain discarded; reducing
    // foreground opacity must not darken the background in either eye.
    CHECK(fresh(split_frame++,resumed_epoch,true,true));count=0;
    CHECK(SubmitDaytonaXrFrame(xr,session,space,anchor,targets,live,c.Get(),resumed_epoch,profile,true,
        XR_NULL_HANDLE,nullptr,nullptr,nullptr,false,&observation,nullptr,false,DaytonaFlatLayers::Both,Opacity::Quarter)==DaytonaXrResult::Submitted);
    CHECK(count==10&&submitted==1);
    const std::array<std::uint8_t,4> bg_pixel{1,4,8,255};
    for(unsigned e=0;e<2;++e){
        c->CopyResource(split_readback.Get(),tex[e].Get());
        D3D11_MAPPED_SUBRESOURCE read{};
        CHECK(SUCCEEDED(c->Map(split_readback.Get(),0,D3D11_MAP_READ,0,&read)));
        const auto* bytes=static_cast<const std::uint8_t*>(read.pData);
        const bool matches=std::equal(bg_pixel.begin(),bg_pixel.end(),bytes);
        c->Unmap(split_readback.Get(),0);CHECK(matches);
    }
    box.Unsubscribe(resumed_epoch);
    return 0;
}
