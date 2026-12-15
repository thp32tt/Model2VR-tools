// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_live_stereo.hpp"
#include "daytona_display_color.hpp"
#include "model2vr_scene_tap.hpp"
#ifdef _WIN32
#include "daytona_live_renderer.hpp"
#endif
using namespace model2vr_mame;
#define CHECK(x) do{if(!(x))return __LINE__;}while(false)
struct Vertex {float x,y; std::array<float,4> p;};
struct PolygonFixture {
    unsigned num_vertices=4,luma=128;
    int texlod=0;
    unsigned texheader[4]{};
    int viewport[4]={0,0,496,384},center[2]={248,192};
    GeometrySource model2vr_source{};
    Vertex v[8]={{-100,-100,{1,0,0,999}},{100,-100,{1,8,0,999}},{100,100,{1,8,8,999}},{-100,100,{1,0,8,999}}};
};
struct BitmapFixture {
    bool fg=false;
    int width()const{return 2;}int height()const{return 2;}
    std::uint32_t pix(int,int)const{return fg?0:0xff112233;}
};
int main(){
    {
        std::vector<std::uint8_t> rgb{0,128,255,64,17,91,203,255};
        DaytonaDecodeMenuRgb(rgb);
        const std::vector<std::uint8_t> linear{0,55,255,64,1,27,152,255};
        CHECK(rgb==linear);
    }
    {
        StereoPacket planes;
        planes.layer_left=510;planes.layer_top=510;
        planes.layer_width=2;planes.layer_height=2;
        planes.background.assign(16,255);planes.foreground.assign(16,0);
        unsigned checks=0;
        CHECK(ValidateDaytonaPlanePayload(planes,[&](){++checks;return true;})&&checks==2);
        checks=0;
        CHECK(!ValidateDaytonaPlanePayload(planes,[&](){return ++checks<2;})&&checks==2);
        planes.foreground.back()=127;
        CHECK(!ValidateDaytonaPlanePayload(planes,[](){return true;}));
        planes.foreground.back()=0;planes.background.back()=0;
        CHECK(!ValidateDaytonaPlanePayload(planes,[](){return true;}));
        planes.background.back()=255;planes.layer_left=511;
        CHECK(!ValidateDaytonaPlanePayload(planes,[](){return true;}));
        planes.layer_left=510;planes.foreground.pop_back();
        CHECK(!ValidateDaytonaPlanePayload(planes,[](){return true;}));
    }
    {
        std::vector<std::pair<unsigned,unsigned>> batches;
        unsigned checks=0;
        const auto draw=[&](unsigned first,unsigned count){batches.emplace_back(first,count);};
        CHECK(SubmitDaytonaTriangleBatches(DaytonaDrawBatchVertices*2+3,
            [&](){++checks;return true;},draw));
        CHECK(checks==4&&batches.size()==3&&batches[0].first==0&&
            batches[0].second==DaytonaDrawBatchVertices&&
            batches[1].first==DaytonaDrawBatchVertices&&
            batches[2].first==DaytonaDrawBatchVertices*2&&batches[2].second==3);
        batches.clear();checks=0;
        CHECK(!SubmitDaytonaTriangleBatches(DaytonaDrawBatchVertices+3,
            [&](){return ++checks<2;},draw));
        CHECK(checks==2&&batches.size()==1);
        batches.clear();checks=0;
        CHECK(!SubmitDaytonaTriangleBatches(3,[&](){return ++checks<2;},draw));
        CHECK(batches.size()==1&&checks==2);
        batches.clear();
        CHECK(!SubmitDaytonaTriangleBatches(4,[](){return true;},draw));
        CHECK(!SubmitDaytonaTriangleBatches(32768u*6u*3u+3u,[](){return true;},draw));
        CHECK(batches.empty());
    }
    {
        // The exact production upload-key helper, with fake resource handles.
        using Upload=DaytonaImmutableUpload<unsigned>;
        using Result=DaytonaUploadResult;
        Upload current,pending;
        std::vector<std::uint8_t> bytes(3*65536+7,17);
        unsigned bound=0,created=0,checks=0;
        auto allow=[](){return true;};
        auto create=[&](unsigned& id){id=++created;return true;};
        CHECK(PrepareDaytonaImmutableUpload(current,pending,bytes,1,1,bound,allow,create)==Result::Created);
        CHECK(!current.resource&&pending.resource==1&&bound==1);
        CommitDaytonaImmutableUpload(current,pending);pending={};
        CHECK(PrepareDaytonaImmutableUpload(current,pending,bytes,1,1,bound,allow,create)==Result::Reused);
        CHECK(created==1&&!pending.resource&&bound==1);
        CHECK(PrepareDaytonaImmutableUpload(current,pending,bytes,1,1,bound,
            [&](){return ++checks<4;},create)==Result::Rejected);
        CHECK(checks==4&&created==1&&!pending.resource&&bound==1);
        // Last block change cannot reuse old resource even if frame/shape is identical.
        bytes.back()=29;
        CHECK(PrepareDaytonaImmutableUpload(current,pending,bytes,1,1,bound,allow,create)==Result::Created);
        CHECK(current.resource==1&&pending.resource==2&&bound==2&&current.bytes.back()==17);
        // Simulate a revoked render: drop pending and retry old data.
        pending={};bytes.back()=17;
        CHECK(PrepareDaytonaImmutableUpload(current,pending,bytes,1,1,bound,allow,create)==Result::Reused);
        CHECK(created==2&&bound==1);
        // Equal byte count but a different image shape is not a valid hit.
        CHECK(PrepareDaytonaImmutableUpload(current,pending,bytes,1,2,bound,allow,create)==Result::Created);
        CHECK(created==3&&pending.height==2);
        pending={};
        unsigned phase=0;
        CHECK(PrepareDaytonaImmutableUpload(current,pending,bytes,1,2,bound,
            [&](){return phase==0;},[&](unsigned& id){id=4;phase=1;return true;})==Result::Rejected);
        CHECK(!pending.resource&&current.resource==1&&bound==3);
        CHECK(PrepareDaytonaImmutableUpload(current,pending,bytes,1,2,bound,allow,
            [](unsigned&){return false;})==Result::Rejected);
        CHECK(!pending.resource&&current.resource==1);
        CHECK(PrepareDaytonaImmutableUpload(current,pending,bytes,1,2,bound,allow,create)==Result::Created);
        CommitDaytonaImmutableUpload(current,pending);
        CHECK(current.resource==4&&current.height==2&&current.bytes==bytes);
    }
    auto& box=DaytonaScenes();const auto epoch=box.Subscribe();CHECK(epoch);
    SceneFrame frame(20,0,0,0,0,1,1,true,true);
    static std::uint16_t palette[PaletteBytes/2]{},colors[ColorBytes/2]{};
    static std::uint8_t luma[LumaBytes]{},gamma[GammaBytes]{};
    static std::uint32_t sheet[SheetBytes/4]{};
    palette[0x1000]=1|(2<<5)|(3<<10);
    for(unsigned i=0;i<256;++i)gamma[i]=static_cast<std::uint8_t>(i);
    colors[256+32]=17;colors[8192+512+32]=91;colors[16384+768+32]=203;
    frame.Plane(BitmapFixture{},false);
    frame.Materials(palette,colors,luma,gamma,sheet,SheetBytes,sheet,SheetBytes);
    PolygonFixture poly;
    float matrix[12]={1,0,0,0,1,0,0,0,1,0,0,0};
    poly.model2vr_source=GeometrySource::Object(200,200,matrix);
    frame.PolygonBeforeProjection(poly,0,1);
    poly.model2vr_source=GeometrySource::Direct();
    frame.PolygonBeforeProjection(poly,1,0);
    frame.Plane(BitmapFixture{true},true);frame.Finish();
    auto source=box.Acquire(epoch,std::chrono::seconds(5));CHECK(source);
    DaytonaViewProfile profile{1,{0,0,496,384},{248,192},{200,200},{1,2,-3},1,.01,100};
    std::array<DaytonaEye,2> eyes{};
    for(unsigned e=0;e<2;++e){
        eyes[e].position_m={e==0?-.032:.032,0,0};
        eyes[e].orientation_xyzw={0,0,0,1};eyes[e].fov_tangents={-1,1,-1,1};
    }
    StereoPacket packet;CHECK(BuildLiveStereo(*source,profile,eyes,packet));
    // A native HMD render must not duplicate the board/plane bytes of
    // the exact already-immutable DLL snapshot on every new eye pose.
    {
        auto lease=box.AcquireLease(epoch,std::chrono::seconds(5));
        DaytonaLeasedStereoPacket live_packet;
        CHECK(live_packet.Build(box,lease,profile,eyes));
        CHECK(live_packet.Material().data()==lease.scene->material.data());
        CHECK(live_packet.Background().data()==lease.scene->background.data());
        CHECK(live_packet.Foreground().data()==lease.scene->foreground.data());
        CHECK(ValidateDaytonaPlanePayload(live_packet,[](){return true;}));
        const auto prior=live_packet.triangles[0].vertices[0];
        CHECK(prior.clip[0]==packet.triangles[0].vertices[0].clip[0]&&
              prior.clip[1]==packet.triangles[0].vertices[0].clip[1]);
        auto next_eyes=eyes;for(auto& eye:next_eyes)eye.position_m[0]+=.12;
        CHECK(live_packet.Build(box,lease,profile,next_eyes));
        CHECK(live_packet.Material().data()==lease.scene->material.data());
        for(unsigned i=0;i<2;++i)
            CHECK(live_packet.triangles[0].vertices[0].clip[i]!=prior.clip[i]);

        // Reset + same frame ID + different material: memory safety is
        // distinct from permission to draw; never renew the old lease.
        DaytonaSceneMailbox reset;const auto e=reset.Subscribe();
        CHECK(reset.Publish(e,std::make_unique<LiveScene>(*source)));
        auto old=reset.AcquireLease(e,std::chrono::seconds(5));
        CHECK(live_packet.Build(reset,old,profile,eyes));
        const auto old_material=live_packet.Material().data();
        const std::weak_ptr<const LiveScene> old_owner=old.scene;
        reset.InvalidateTimeline();
        auto replacement=std::make_unique<LiveScene>(*source);
        replacement->material[10]^=0xff;
        CHECK(reset.Publish(e,std::move(replacement)));
        CHECK(!reset.Valid(old)&&!live_packet.Build(reset,old,profile,eyes));
        old={};CHECK(!old_owner.expired()&&live_packet.Material().data()==old_material);
        auto current=reset.AcquireLease(e,std::chrono::seconds(5));
        CHECK(current.scene&&current.scene->frame==live_packet.frame);
        CHECK(live_packet.Build(reset,current,profile,eyes)&&old_owner.expired());
        CHECK(live_packet.Material().data()==current.scene->material.data()&&
              live_packet.Material()[10]!=source->material[10]);
        CHECK(!live_packet.Build(box,current,profile,eyes)); // wrong mailbox
    }
    CHECK(packet.frame==20&&packet.selected==1&&packet.total==2&&packet.triangles.size()==2);
    // Actual preflight distinguishes an absent exact key from mixed
    // source geometry; neither can replace the previous complete packet.
    DaytonaStereoBuildFailure failure{};
    // One eye entirely outside any side plane must not replace a prior
    // stereo packet. A triangle enclosing the frustum has no inside vertex.
    {
        StereoPacket guarded;
        CHECK(BuildLiveStereo(*source,profile,eyes,guarded));
        const auto original=guarded.triangles[0].vertices[0];
        for(unsigned side=0;side<4;++side)for(unsigned e=0;e<2;++e){
            auto lost=eyes;const unsigned k=(side/2)*2;
            lost[e].fov_tangents[k]=side%2?2.0:-3.0;
            lost[e].fov_tangents[k+1]=side%2?3.0:-2.0;
            CHECK(!BuildLiveStereo(*source,profile,lost,guarded,nullptr,{},&failure));
            CHECK(failure==DaytonaStereoBuildFailure::OutsideFov);
            for(unsigned i=0;i<2;++i)CHECK(guarded.triangles[0].vertices[0].clip[i]==original.clip[i]);
        }
        auto wide=*source;
        for(auto& vertex:wide.polygons[0].vertices){vertex.x*=8;vertex.y*=8;}
        CHECK(BuildLiveStereo(wide,profile,eyes,guarded));
        auto split=*source;
        auto left=split.polygons[0];
        for(auto& vertex:left.vertices)vertex.x-=800;
        for(auto& vertex:split.polygons[0].vertices)vertex.x+=800;
        split.polygons.insert(split.polygons.begin(),left);
        CHECK(!BuildLiveStereo(split,profile,eyes,guarded,nullptr,{},&failure));
        CHECK(failure==DaytonaStereoBuildFailure::OutsideFov);
        // A different, centrally located triangle outside the depth
        // interval cannot admit the horizontally excluded triangles.
        auto distant_polygon=source->polygons[0];
        for(auto& vertex:distant_polygon.vertices)vertex.z=200;
        split.polygons.insert(split.polygons.begin(),distant_polygon);
        CHECK(!BuildLiveStereo(split,profile,eyes,guarded,nullptr,{},&failure));
        CHECK(failure==DaytonaStereoBuildFailure::OutsideFov);
        // A triangle off a diagonal corner can evade every independent
        // plane test. No valid eye may be inferred from that triangle.
        for(int sx:{-1,1})for(int sy:{-1,1})for(unsigned e=0;e<2;++e){
            auto corner=packet.triangles[0];
            corner.vertices[0].clip[e]={sx*.9f,sy*1.2f,.5f,1};
            corner.vertices[1].clip[e]={sx*1.2f,sy*.9f,.5f,1};
            corner.vertices[2].clip[e]={sx*1.3f,sy*1.4f,.5f,1};
            CHECK(!detail::MayIntersectDaytonaFov(corner,e));
            corner.vertices[0].clip[e]={sx*.75f,sy*1.25f,.5f,1};
            corner.vertices[1].clip[e]={sx*1.25f,sy*.75f,.5f,1};
            CHECK(detail::MayIntersectDaytonaFov(corner,e)); // tangent
            corner.vertices[0].clip[e]={sx*.4f,sy*1.25f,.5f,1};
            CHECK(detail::MayIntersectDaytonaFov(corner,e)); // actual crossing
            // Projected XY in bounds only outside of the near depth plane.
            corner.vertices[0].clip[e]={0,0,-.5f,1};
            corner.vertices[1].clip[e]={sx*2.f,sy*.5f,.1f,1};
            corner.vertices[2].clip[e]={sx*2.f,-sy*.5f,.1f,1};
            CHECK(detail::MaySurviveDepthClip(corner,e));
            CHECK(!detail::MayIntersectDaytonaFov(corner,e));
            corner.vertices[0].clip[e][2]=-.05f;
            CHECK(detail::MayIntersectDaytonaFov(corner,e));
        }
        {
            auto unseen=*source;
            auto& face=unseen.polygons[0];
            face.corners=3;
            face.vertices[0].x=180;face.vertices[0].y=240;
            face.vertices[1].x=240;face.vertices[1].y=180;
            face.vertices[2].x=260;face.vertices[2].y=280;
            const auto saved=guarded.triangles[0].vertices[0];
            CHECK(!BuildLiveStereo(unseen,profile,eyes,guarded,nullptr,{},&failure));
            CHECK(failure==DaytonaStereoBuildFailure::OutsideFov);
            for(unsigned e=0;e<2;++e)CHECK(saved.clip[e]==guarded.triangles[0].vertices[0].clip[e]);
            face.vertices[0].y=100;
            CHECK(BuildLiveStereo(unseen,profile,eyes,guarded));
        }
        auto edge=packet.triangles[0];
        for(auto& v:edge.vertices)v.clip[0]={1,1,0.5f,1};
        CHECK(detail::MayIntersectDaytonaFov(edge,0));
        for(auto& v:edge.vertices)v.clip[0][0]=std::nextafter(1.f,2.f);
        CHECK(!detail::MayIntersectDaytonaFov(edge,0));
        auto lease=box.AcquireLease(epoch,std::chrono::seconds(5));
        DaytonaLeasedStereoPacket live;
        CHECK(live.Build(box,lease,profile,eyes));
        auto outside=profile;outside.origin_source[0]=10;
        CHECK(!live.Build(box,lease,outside,eyes,nullptr,&failure));
        CHECK(failure==DaytonaStereoBuildFailure::OutsideFov&&live.Material().data()==source->material.data());
        CHECK(live.Build(box,lease,profile,eyes));
    }
    // A correct key and finite clip values do not guarantee a depth
    // interval in both eyes. One failed eye revokes the entire packet.
    auto mirrored=profile;mirrored.axes[2]=3;
    {
        StereoPacket depth;
        CHECK(BuildLiveStereo(*source,profile,eyes,depth));
        const auto original=depth.triangles[0].vertices[0];
        CHECK(!BuildLiveStereo(*source,mirrored,eyes,depth,nullptr,{},&failure));
        CHECK(failure==DaytonaStereoBuildFailure::DepthClipped);
        for(unsigned e=0;e<2;++e)CHECK(depth.triangles[0].vertices[0].clip[e]==original.clip[e]);
        auto lease=box.AcquireLease(epoch,std::chrono::seconds(5));
        DaytonaLeasedStereoPacket live_depth;
        CHECK(live_depth.Build(box,lease,profile,eyes));
        CHECK(!live_depth.Build(box,lease,mirrored,eyes,nullptr,&failure));
        CHECK(failure==DaytonaStereoBuildFailure::DepthClipped);
        CHECK(live_depth.Material().data()==source->material.data());
        for(unsigned e=0;e<2;++e)CHECK(live_depth.triangles[0].vertices[0].clip[e]==original.clip[e]);
        auto boundary=profile;boundary.near_m=1;
        CHECK(BuildLiveStereo(*source,boundary,eyes,depth));
        auto skew=eyes;skew[0].position_m[2]=-.032;skew[1].position_m[2]=.032;
        CHECK(!BuildLiveStereo(*source,boundary,skew,depth,nullptr,{},&failure));
        std::swap(skew[0],skew[1]);
        CHECK(!BuildLiveStereo(*source,boundary,skew,depth,nullptr,{},&failure));
        boundary=profile;boundary.far_m=1;
        CHECK(BuildLiveStereo(*source,boundary,eyes,depth));
        boundary.near_m=.1;boundary.far_m=.5;
        CHECK(!BuildLiveStereo(*source,boundary,eyes,depth,nullptr,{},&failure));
        auto split=*source;
        for(auto& vertex:split.polygons[1].vertices)vertex.z=.25f;
        auto near_poly=split.polygons[0];
        for(auto& vertex:near_poly.vertices)vertex.z=.05f;
        split.polygons.insert(split.polygons.begin(),near_poly);
        // One triangle before near and a separate one beyond far do
        // not rescue each other. Nor does an unrelated window.
        CHECK(!BuildLiveStereo(split,boundary,eyes,depth,nullptr,{},&failure));
        CHECK(failure==DaytonaStereoBuildFailure::DepthClipped);
        split.polygons[0].vertices[0].z=2;
        // This triangle crosses both planes despite no vertex inside.
        CHECK(BuildLiveStereo(split,boundary,eyes,depth)&&depth.triangles.size()==4);
    }
    auto missing=profile;missing.window=2;
    CHECK(!BuildLiveStereo(*source,missing,eyes,packet,nullptr,{},&failure)&&
          failure==DaytonaStereoBuildFailure::ViewAbsent&&packet.frame==20);
    auto mixed=*source;mixed.frame=90;
    mixed.polygons[1].window=profile.window;
    mixed.polygons[1].bucket=mixed.polygons[0].bucket;
    mixed.polygons[1].viewport=profile.viewport;
    mixed.polygons[1].center=profile.center;
    mixed.polygons[0].vertices[0].x=std::numeric_limits<float>::infinity(); // projection is not reached
    CHECK(!BuildLiveStereo(mixed,profile,eyes,packet,nullptr,{},&failure)&&
          failure==DaytonaStereoBuildFailure::ViewMixed&&packet.frame==20);
    auto wrong_focus=profile;wrong_focus.focus[0]=201;
    CHECK(!BuildLiveStereo(*source,wrong_focus,eyes,packet,nullptr,{},&failure)&&
          failure==DaytonaStereoBuildFailure::ViewMixed&&packet.frame==20);
    auto extreme=profile;extreme.units_per_m=1e-6;extreme.origin_source[0]=1e12;
    CHECK(!BuildLiveStereo(*source,extreme,eyes,packet,nullptr,{},&failure)&&
          failure==DaytonaStereoBuildFailure::Projection&&packet.frame==20);
    CHECK(BuildLiveStereo(*source,profile,eyes,packet,nullptr,{},&failure)&&
          failure==DaytonaStereoBuildFailure::None&&packet.frame==20);
    unsigned selected=99;
    CHECK(PreflightDaytonaView(*source,profile,[](){return true;},selected)==DaytonaStereoBuildFailure::Cancelled&&selected==99);
    CHECK(PreflightDaytonaView(mixed,profile,[](){return false;},selected)==DaytonaStereoBuildFailure::ViewMixed&&selected==99);
    CHECK(PreflightDaytonaView(*source,profile,[](){return false;},selected)==DaytonaStereoBuildFailure::None&&selected==1);
    std::atomic<bool> stop{true};
    CHECK(!BuildLiveStereo(*source,profile,eyes,packet,&stop,{},&failure)&&
          failure==DaytonaStereoBuildFailure::Cancelled);
    CHECK(packet.frame==20&&packet.selected==1&&packet.triangles.size()==2);
    stop.store(false);
    CHECK(BuildLiveStereo(*source,profile,eyes,packet,&stop));
    // Revoke the actual source lease during CPU conversion: a newer
    // timeline must not publish a partially converted eye packet.
    {
        DaytonaSceneMailbox revocation_box;
        const auto revocation_epoch=revocation_box.Subscribe();
        auto revoked_source=std::make_unique<LiveScene>(*source);revoked_source->frame=99;
        CHECK(revocation_box.Publish(revocation_epoch,std::move(revoked_source)));
        const auto revoked_lease=revocation_box.AcquireLease(revocation_epoch,std::chrono::seconds(5));
        CHECK(revoked_lease.scene);
        unsigned admission_checks=0;
        CHECK(!BuildLiveStereo(*revoked_lease.scene,profile,eyes,packet,nullptr,[&](){
            if(++admission_checks==3)revocation_box.InvalidateTimeline();
            return revocation_box.Valid(revoked_lease);
        }));
        CHECK(admission_checks==3&&packet.frame==20&&packet.triangles.size()==2);
        CHECK(!revocation_box.Valid(revoked_lease));
        bool committed=false;
        CHECK(!revocation_box.CommitLease(revoked_lease,[&](){committed=true;return true;}));
        CHECK(!committed);
        auto replacement=std::make_unique<LiveScene>(*source);replacement->frame=1;
        CHECK(revocation_box.Publish(revocation_epoch,std::move(replacement)));
        const auto replacement_lease=revocation_box.AcquireLease(revocation_epoch,std::chrono::seconds(5));
        CHECK(revocation_box.CommitLease(replacement_lease,[&](){committed=true;return true;}));
        CHECK(committed);
        CHECK(!revocation_box.CommitLease(replacement_lease,[](){return false;}));
    }
    // A stop requested while the final admission callback is in flight
    // must not replace the preceding complete stereo packet.
    {
        auto newer=*source;newer.frame=100;
        StereoPacket probe_packet;unsigned checks=0;
        CHECK(BuildLiveStereo(newer,profile,eyes,probe_packet,&stop,[&](){++checks;return true;}));
        CHECK(checks>1&&probe_packet.frame==100);
        unsigned seen=0;
        CHECK(!BuildLiveStereo(newer,profile,eyes,packet,&stop,[&](){
            if(++seen==checks)stop.store(true);
            return true;
        }));
        CHECK(seen==checks&&stop.load()&&packet.frame==20&&packet.triangles.size()==2);
        stop.store(false);
        CHECK(BuildLiveStereo(newer,profile,eyes,probe_packet,&stop)&&probe_packet.frame==100);
    }
    // Cancel during bounded conversion/copy admission and verify that
    // no partial new packet escapes.
    {
        auto changed=*source;changed.frame=101;
        changed.material[65535]=17;changed.material[65536]=29;changed.material.back()=43;
        const auto old_material=packet.material;
        unsigned checks=0;
        CHECK(!BuildLiveStereo(changed,profile,eyes,packet,nullptr,[&](){return ++checks<8;}));
        CHECK(checks==8&&packet.frame==20&&packet.material==old_material&&packet.triangles.size()==2);
        StereoPacket complete;
        CHECK(BuildLiveStereo(changed,profile,eyes,complete));
        CHECK(complete.frame==101&&complete.material==changed.material&&
              complete.background==changed.background&&complete.foreground==changed.foreground);
    }
    CHECK(DaytonaStereoBaselineValid(eyes));
    auto bad_gap=eyes;bad_gap[1].position_m=bad_gap[0].position_m;
    CHECK(!DaytonaStereoBaselineValid(bad_gap)&&!BuildLiveStereo(*source,profile,bad_gap,packet));
    bad_gap[1].position_m[0]=.25;
    CHECK(!DaytonaStereoBaselineValid(bad_gap)&&!BuildLiveStereo(*source,profile,bad_gap,packet));
    bad_gap[1].position_m[0]=std::numeric_limits<double>::quiet_NaN();
    CHECK(!DaytonaStereoBaselineValid(bad_gap)&&packet.frame==20);
    const auto v=packet.triangles[0].vertices[0];
    CHECK(std::abs(v.clip[0][0]+.468f)<1e-6f&&std::abs(v.clip[1][0]+.532f)<1e-6f);
    CHECK(v.clip[0][3]==1&&v.source_z==1&&packet.triangles[1].vertices[1].uv[0]==8);
    CHECK(packet.background[0]==0x11&&packet.foreground[3]==0);
    // Explicit origin is subtracted in unscaled SOURCE coordinates,
    // before signed permutation and conversion to metres, for both eyes.
    auto calibrated=profile;calibrated.origin_source={.25,-.25,.5};
    CHECK(BuildLiveStereo(*source,calibrated,eyes,packet));
    auto origin_vertex=packet.triangles[0].vertices[0];
    CHECK(std::abs(origin_vertex.clip[0][0]+.718f)<1e-6f&&
          std::abs(origin_vertex.clip[1][0]+.782f)<1e-6f);
    CHECK(origin_vertex.clip[0][1]==-.25f&&origin_vertex.clip[0][3]==.5f);
    CHECK(origin_vertex.source_z==v.source_z&&origin_vertex.uv[0]==v.uv[0]&&origin_vertex.uv[1]==v.uv[1]);
    calibrated.axes={2,-1,-3};calibrated.units_per_m=2;
    CHECK(BuildLiveStereo(*source,calibrated,eyes,packet));
    origin_vertex=packet.triangles[0].vertices[0];
    CHECK(std::abs(origin_vertex.clip[0][0]+.093f)<1e-6f&&
          std::abs(origin_vertex.clip[1][0]+.157f)<1e-6f);
    CHECK(origin_vertex.clip[0][1]==.375f&&origin_vertex.clip[0][3]==.25f);
    calibrated.origin_source[1]=std::numeric_limits<double>::infinity();
    CHECK(!BuildLiveStereo(*source,calibrated,eyes,packet)&&packet.triangles[0].vertices[0].clip[0]==origin_vertex.clip[0]&&packet.triangles[0].vertices[0].clip[1]==origin_vertex.clip[1]);
    CHECK(BuildLiveStereo(*source,profile,eyes,packet)&&packet.triangles[0].vertices[0].clip[0]==v.clip[0]&&packet.triangles[0].vertices[0].clip[1]==v.clip[1]);
    // Actual tracking transform and the packaged diagnostic must agree
    // on forward depth at the nominal pose, even for permuted axes.
    auto envelope_profile=profile;
    envelope_profile.axes={3,2,-1};envelope_profile.origin_source={-3,0,0};
    envelope_profile.units_per_m=2;
    std::array<double,3> tracking{};
    std::array<double,2> envelope{};
    CHECK(DaytonaSourceToTracking(envelope_profile,{-2,0,1},tracking)&&tracking[2]==-.5);
    CHECK(DaytonaNominalDepthRange(envelope_profile,-2,1,envelope)&&envelope[0]==.5&&envelope[1]==2);
    const auto before_tracking=tracking;
    CHECK(!DaytonaSourceToTracking(envelope_profile,{1e20,0,1},tracking)&&tracking==before_tracking);
    auto invalid_projection=eyes[0];
    std::array<float,4> retained{1,2,3,4};
    const auto before_projection=retained;
    CHECK(!ProjectDaytonaEye(invalid_projection,{0,0,-1e20},.01,100,retained)&&retained==before_projection);
    auto moved=eyes;for(auto& e:moved)e.position_m[2]=.2;
    CHECK(BuildLiveStereo(*source,profile,moved,packet));
    CHECK(std::abs(packet.triangles[0].vertices[0].clip[0][3]-1.2f)<1e-6f);
    auto rotated=eyes;
    for(auto& e:rotated)e.orientation_xyzw={0,std::sin(.1),0,std::cos(.1)};
    CHECK(BuildLiveStereo(*source,profile,rotated,packet));
    CHECK(packet.triangles[0].vertices[0].clip[0][0]!=v.clip[0][0]);
    // Off-axis frusta can lie entirely on one side of the optical axis;
    // reversed bounds intentionally flip the corresponding content axis.
    auto off_axis=eyes;
    off_axis[0].fov_tangents={.1,1.1,-.9,-.1};
    CHECK(BuildLiveStereo(*source,profile,off_axis,packet));
    DaytonaEye asymmetric{{0,0,0},{0,0,0,1},{.1,1.1,-.9,-.1}};
    CHECK(NormalizeEye(asymmetric));
    std::array<float,4> projected{};
    CHECK(ProjectDaytonaEye(asymmetric,{.1,-.9,-1},.01,100,projected));
    CHECK(std::abs(projected[0]+1)<1e-6&&std::abs(projected[1]+1)<1e-6);
    CHECK(ProjectDaytonaEye(asymmetric,{1.1,-.1,-1},.01,100,projected));
    CHECK(std::abs(projected[0]-1)<1e-6&&std::abs(projected[1]-1)<1e-6);
    auto flipped=asymmetric;
    std::swap(flipped.fov_tangents[0],flipped.fov_tangents[1]);
    std::swap(flipped.fov_tangents[2],flipped.fov_tangents[3]);
    CHECK(NormalizeEye(flipped));
    CHECK(ProjectDaytonaEye(flipped,{.1,-.9,-1},.01,100,projected));
    CHECK(std::abs(projected[0]-1)<1e-6&&std::abs(projected[1]-1)<1e-6);
    flipped.fov_tangents[1]=flipped.fov_tangents[0];
    CHECK(!NormalizeEye(flipped));
    auto invalid=eyes;invalid[1].orientation_xyzw={0,0,0,0};
    CHECK(!BuildLiveStereo(*source,profile,invalid,packet)&&packet.frame==20);
    auto bad=profile;bad.axes={1,1,-3};CHECK(!BuildLiveStereo(*source,bad,eyes,packet));
    // Exact signed-12-bit source window gate, not desktop pixel bounds.
    bad=profile;bad.viewport={-2048,-100,2047,384};bad.center={-2048,2047};
    CHECK(ValidateView(bad));
    auto shifted=*source;shifted.polygons[0].viewport=bad.viewport;shifted.polygons[0].center=bad.center;
    CHECK(BuildLiveStereo(shifted,bad,eyes,packet));
    const auto prior_frame=packet.frame;
    bad.viewport[2]=bad.viewport[0];shifted.polygons[0].viewport=bad.viewport;
    CHECK(!ValidateView(bad)&&!BuildLiveStereo(shifted,bad,eyes,packet)&&packet.frame==prior_frame);
    bad=profile;bad.viewport[3]=-1;CHECK(!ValidateView(bad));
    bad=profile;bad.center[0]=2048;CHECK(!ValidateView(bad));
    bad=profile;bad.viewport[0]=-2049;CHECK(!ValidateView(bad));
    bad=profile;bad.window=0;CHECK(!BuildLiveStereo(*source,bad,eyes,packet));
    auto broken=*source;broken.foreground.pop_back();CHECK(!BuildLiveStereo(broken,profile,eyes,packet));
    broken=*source;broken.polygons[0].vertices[0].z=std::numeric_limits<float>::infinity();
    CHECK(!BuildLiveStereo(broken,profile,eyes,packet));
#ifdef _WIN32
    ComPtr<ID3D11Device> d;ComPtr<ID3D11DeviceContext> c;
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
        D3D11_SDK_VERSION,d.GetAddressOf(),nullptr,c.GetAddressOf())));
    DiagnosticD3D11Renderer renderer(d.Get(),c.Get());CHECK(renderer.Initialize());
    DaytonaLiveRenderer live(box,renderer,std::chrono::seconds(5));
    auto fresh=std::make_unique<LiveScene>(*source);fresh->frame=21;CHECK(box.Publish(epoch,std::move(fresh)));
    PreviewEyePair pair;CHECK(live.Render(epoch,profile,eyes,128,128,pair,true));
    CHECK(pair.frame==21&&pair.colors[0].Get()!=pair.colors[1].Get());
    CHECK(pair.material_uploaded&&pair.plane_upload_mask==3&&pair.depth_allocation_mask==3);
    std::array<std::vector<std::uint8_t>,2> pixels;
    for(unsigned e=0;e<2;++e){
        D3D11_TEXTURE2D_DESC desc{};pair.colors[e]->GetDesc(&desc);
        desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;
        CHECK(SUCCEEDED(d->CreateTexture2D(&desc,nullptr,staging.GetAddressOf())));
        c->CopyResource(staging.Get(),pair.colors[e].Get());
        D3D11_MAPPED_SUBRESOURCE map{};CHECK(SUCCEEDED(c->Map(staging.Get(),0,D3D11_MAP_READ,0,&map)));
        pixels[e].resize(128*128*4);
        for(unsigned y=0;y<128;++y)std::memcpy(pixels[e].data()+y*512,
            static_cast<const std::uint8_t*>(map.pData)+std::size_t(y)*map.RowPitch,512);
        c->Unmap(staging.Get(),0);
        CHECK(pixels[e][0]==17&&pixels[e][1]==34&&pixels[e][2]==51);
        const unsigned mid=(64*128+64)*4;
        CHECK(pixels[e][mid]==17&&pixels[e][mid+1]==91&&pixels[e][mid+2]==203);
    }
    CHECK(pixels[0]!=pixels[1]);
    // Actual D3D11 plane selection, independent of original geometry.
    auto split_packet=packet;
    for(std::size_t i=0;i<split_packet.foreground.size();i+=4){
        split_packet.foreground[i]=210;split_packet.foreground[i+1]=12;
        split_packet.foreground[i+2]=34;split_packet.foreground[i+3]=255;
    }
    const auto corner=[&](const PreviewEyePair& result,unsigned eye,std::array<std::uint8_t,4>& rgba){
        D3D11_TEXTURE2D_DESC desc{};result.colors[eye]->GetDesc(&desc);
        desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;
        if(FAILED(d->CreateTexture2D(&desc,nullptr,staging.GetAddressOf())))return false;
        c->CopyResource(staging.Get(),result.colors[eye].Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        if(FAILED(c->Map(staging.Get(),0,D3D11_MAP_READ,0,&map)))return false;
        std::memcpy(rgba.data(),map.pData,rgba.size());c->Unmap(staging.Get(),0);return true;
    };
    const DaytonaEyeExtents split_extents{{{128,128},{128,128}}};
    // Production D3D11 resource reuse across a new frame/pose. Eye images
    // remain separate, while all byte-identical board and tile SRVs hit.
    StereoPacket cached;
    CHECK(BuildLiveStereo(*source,profile,eyes,cached));
    cached.frame=700;
    PreviewEyePair cached_pair;
    CHECK(renderer.Render(cached,split_extents,cached_pair,true));
    CHECK(!cached_pair.material_uploaded&&cached_pair.plane_upload_mask==0&&cached_pair.frame==700&&cached_pair.depth_allocation_mask==0);
    CHECK(cached_pair.colors[0].Get()!=pair.colors[0].Get());
    // The per-eye private stencil cache must not retain first-fill from
    // the previous draw, nor expose/recycle previously published colors.
    std::array<std::uint8_t,4> scratch_pixel{};
    const auto center=[&](const PreviewEyePair& result,unsigned eye,std::array<std::uint8_t,4>& rgba){
        D3D11_TEXTURE2D_DESC desc{};result.colors[eye]->GetDesc(&desc);
        const unsigned x=desc.Width/2,y=desc.Height/2;
        desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;
        if(FAILED(d->CreateTexture2D(&desc,nullptr,staging.GetAddressOf())))return false;
        c->CopyResource(staging.Get(),result.colors[eye].Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        if(FAILED(c->Map(staging.Get(),0,D3D11_MAP_READ,0,&map)))return false;
        std::memcpy(rgba.data(),static_cast<const std::uint8_t*>(map.pData)+std::size_t(y)*map.RowPitch+x*4,4);
        c->Unmap(staging.Get(),0);return true;
    };
    const std::array<std::uint8_t,4> geometry_pixel{17,91,203,255};
    for(unsigned e=0;e<2;++e)CHECK(center(cached_pair,e,scratch_pixel)&&scratch_pixel==geometry_pixel);
    // Production live caller after a pause/load reset can receive a reused
    // frame ID. Both new colors must use the replacement board, and neither
    // previously returned D3D texture may be mutated by the new projection.
    {
        DaytonaSceneMailbox reset;const auto e=reset.Subscribe();
        DaytonaLiveRenderer rx(reset,renderer,std::chrono::seconds(5));
        CHECK(reset.Publish(e,std::make_unique<LiveScene>(*source)));
        PreviewEyePair before,after;DaytonaSceneLease old;
        CHECK(rx.RenderDetailed(e,profile,eyes,split_extents,before,true,&old)==DaytonaSceneStatus::Ready);
        reset.InvalidateTimeline();CHECK(!rx.Valid(old));
        CHECK(rx.RenderDetailed(e,profile,eyes,split_extents,after,true)==DaytonaSceneStatus::NoSnapshot);
        auto next=std::make_unique<LiveScene>(*source);next->material[ColorOffset+2*(256+32)]=77;
        CHECK(reset.Publish(e,std::move(next)));
        CHECK(rx.RenderDetailed(e,profile,eyes,split_extents,after,true)==DaytonaSceneStatus::Ready);
        CHECK(before.frame==after.frame&&after.material_uploaded&&!rx.Valid(old));
        const std::array<std::uint8_t,4> new_color{77,91,203,255};
        for(unsigned i=0;i<2;++i){
            CHECK(center(after,i,scratch_pixel)&&scratch_pixel==new_color);
            CHECK(center(before,i,scratch_pixel)&&scratch_pixel==geometry_pixel);
        }
        // Restore the original board cache for the allocation tests below.
        CHECK(renderer.Render(cached,split_extents,cached_pair,true)&&cached_pair.material_uploaded);
        CHECK(renderer.Render(cached,split_extents,cached_pair,true)&&!cached_pair.material_uploaded);
    }
    // WARP readback of the same calibrated scene in the linear-only
    // compositor fallback. Original material and tile pixels are display
    // values. Alpha and the default offline/sRGB byte path above stay intact.
    {
        DiagnosticD3D11Renderer linear(d.Get(),c.Get());CHECK(linear.Initialize(true));
        DaytonaSceneMailbox colors;const auto e=colors.Subscribe();
        DaytonaLiveRenderer rx(colors,linear,std::chrono::seconds(5));
        CHECK(colors.Publish(e,std::make_unique<LiveScene>(*source)));
        PreviewEyePair result;
        CHECK(rx.Render(e,profile,eyes,128,128,result,true));
        const std::array<std::uint8_t,4> linear_center{1,27,152,255},linear_corner{1,4,8,255};
        for(unsigned i=0;i<2;++i){
            CHECK(center(result,i,scratch_pixel)&&scratch_pixel==linear_center);
            CHECK(corner(result,i,scratch_pixel)&&scratch_pixel==linear_corner);
        }
    }
    const DaytonaEyeExtents resized{{{128,128},{96,160}}};
    auto held_right=cached_pair.colors[1];
    CHECK(!renderer.Render(cached,resized,cached_pair,true,
        [](DaytonaRenderStage stage,unsigned){return stage!=DaytonaRenderStage::Publish;}));
    CHECK(cached_pair.colors[1].Get()==held_right.Get()&&cached_pair.depth_allocation_mask==0);
    CHECK(renderer.Render(cached,split_extents,cached_pair,true)&&cached_pair.depth_allocation_mask==0);
    CHECK(renderer.Render(cached,resized,cached_pair,true)&&cached_pair.depth_allocation_mask==2);
    CHECK(renderer.Render(cached,resized,cached_pair,true)&&cached_pair.depth_allocation_mask==0);
    for(unsigned e=0;e<2;++e)CHECK(center(cached_pair,e,scratch_pixel)&&scratch_pixel==geometry_pixel);
    CHECK(renderer.Render(cached,split_extents,cached_pair,true)&&cached_pair.depth_allocation_mask==2);
    CHECK(renderer.Render(cached,split_extents,cached_pair,true)&&cached_pair.depth_allocation_mask==0);
    for(unsigned e=0;e<2;++e)CHECK(center(pair,e,scratch_pixel)&&scratch_pixel==geometry_pixel);
    auto changed_cache=cached;
    changed_cache.background[0]=0x71;
    changed_cache.material[ColorOffset+2*(256+32)]=77;
    // Rejected after both immutable creates but before publishing: neither
    // candidate may evict the prior exact byte match.
    CHECK(!renderer.Render(changed_cache,split_extents,cached_pair,true,
        [](DaytonaRenderStage stage,unsigned){return stage!=DaytonaRenderStage::Publish;}));
    CHECK(cached_pair.frame==700&&!cached_pair.material_uploaded&&cached_pair.plane_upload_mask==0);
    CHECK(renderer.Render(cached,split_extents,cached_pair,true));
    CHECK(!cached_pair.material_uploaded&&cached_pair.plane_upload_mask==0);
    CHECK(renderer.Render(changed_cache,split_extents,cached_pair,true));
    CHECK(cached_pair.material_uploaded&&cached_pair.plane_upload_mask==1);
    std::array<std::uint8_t,4> changed_pixel{};
    CHECK(corner(cached_pair,0,changed_pixel)&&changed_pixel[0]==0x71);
    CHECK(renderer.Render(changed_cache,split_extents,cached_pair,true));
    CHECK(!cached_pair.material_uploaded&&cached_pair.plane_upload_mask==0);
    // Geometry-only and hidden layers never bind a cached plane.
    CHECK(renderer.Render(changed_cache,split_extents,cached_pair,false));
    CHECK(!cached_pair.layer_composited&&!cached_pair.material_uploaded&&cached_pair.plane_upload_mask==0);
    CHECK(corner(cached_pair,0,changed_pixel)&&changed_pixel[0]==0);
    CHECK(renderer.Render(cached,split_extents,cached_pair,true));
    CHECK(cached_pair.material_uploaded&&cached_pair.plane_upload_mask==1);
    CHECK(corner(cached_pair,0,changed_pixel)&&changed_pixel[0]==17);

    for(auto mode:{DaytonaFlatLayers::Foreground,DaytonaFlatLayers::Background,DaytonaFlatLayers::Both}){
        PreviewEyePair split_pair;
        unsigned uploads=0;
        CHECK(renderer.Render(split_packet,split_extents,split_pair,true,
            [&](DaytonaRenderStage stage,unsigned plane){
                if(stage==DaytonaRenderStage::UploadPlane)uploads|=1u<<plane;
                return true;
            },mode));
        CHECK(split_pair.flat_layers==mode&&split_pair.layer_composited);
        CHECK(uploads==(mode==DaytonaFlatLayers::Foreground?2u:mode==DaytonaFlatLayers::Background?1u:3u));
        for(unsigned e=0;e<2;++e){
            std::array<std::uint8_t,4> rgba{};
            CHECK(corner(split_pair,e,rgba));
            const std::array<std::uint8_t,4> expected=mode==DaytonaFlatLayers::Background?
                std::array<std::uint8_t,4>{17,34,51,255}:std::array<std::uint8_t,4>{210,12,34,255};
            CHECK(rgba==expected);
        }
    }
    // A malformed right-eye stream must never allocate a left-eye GPU target.
    auto bad_right=cached;
    bad_right.triangles.front().vertices.front().clip[1][0]=std::numeric_limits<float>::infinity();
    unsigned allocations=0;
    CHECK(!renderer.Render(bad_right,split_extents,cached_pair,true,
        [&](DaytonaRenderStage stage,unsigned){if(stage==DaytonaRenderStage::AllocateEye)++allocations;return true;}));
    CHECK(allocations==0);
    auto bad_plane=cached;
    bad_plane.foreground.back()=128;
    CHECK(!renderer.Render(bad_plane,split_extents,cached_pair,true,
        [&](DaytonaRenderStage stage,unsigned){if(stage==DaytonaRenderStage::AllocateEye)++allocations;return true;}));
    CHECK(allocations==0);
    // Force a second geometry batch with degenerate primitives, then draw the
    // original valid triangles. A cancelled batch or foreground must not
    // publish either eye or leave a bound target; retry uses the same scene.
    auto multi=cached;
    auto degenerate=multi.triangles.front();
    degenerate.vertices[1]=degenerate.vertices[2]=degenerate.vertices[0];
    multi.triangles.insert(multi.triangles.begin(),DaytonaDrawBatchVertices/3,degenerate);
    auto previous_left=cached_pair.colors[0],previous_right=cached_pair.colors[1];
    unsigned geometry_checks=0,foreground_checks=0;
    CHECK(!renderer.Render(multi,split_extents,cached_pair,true,
        [&](DaytonaRenderStage stage,unsigned){
            if(stage==DaytonaRenderStage::DrawForeground)++foreground_checks;
            return stage!=DaytonaRenderStage::DrawGeometryBatch||++geometry_checks<2;
        }));
    CHECK(geometry_checks==2&&foreground_checks==0&&cached_pair.colors[0].Get()==previous_left.Get()&&
        cached_pair.colors[1].Get()==previous_right.Get());
    CHECK(!renderer.Render(multi,split_extents,cached_pair,true,
        [](DaytonaRenderStage stage,unsigned eye){return stage!=DaytonaRenderStage::DrawForeground||eye==0;}));
    CHECK(cached_pair.colors[0].Get()==previous_left.Get()&&cached_pair.colors[1].Get()==previous_right.Get());
    CHECK(!renderer.Render(cached,split_extents,cached_pair,true,{},static_cast<DaytonaFlatLayers>(99)));
    CHECK(renderer.Render(multi,split_extents,cached_pair,true));
    CHECK(corner(cached_pair,0,changed_pixel)&&changed_pixel[0]==17);
    CHECK(corner(cached_pair,1,changed_pixel)&&changed_pixel[0]==17);
    auto prior=pair.colors[0];
    auto prior_right=pair.colors[1];
    // Exercise the real GPU owner: left eye was drawn, right eye admission
    // is revoked. No partial output and no bound render target may escape.
    unsigned draw_checks=0;
    const DaytonaRenderAdmission revoke_right=[&](DaytonaRenderStage stage,unsigned eye){
        if(stage==DaytonaRenderStage::DrawEye){++draw_checks;return eye==0;}
        return true;
    };
    const DaytonaEyeExtents same_extents{{{128,128},{128,128}}};
    CHECK(!renderer.Render(packet,same_extents,pair,true,revoke_right));
    CHECK(draw_checks==2&&pair.frame==21&&pair.colors[0].Get()==prior.Get()&&pair.colors[1].Get()==prior_right.Get());
    ComPtr<ID3D11RenderTargetView> bound_rt;ComPtr<ID3D11DepthStencilView> bound_ds;
    c->OMGetRenderTargets(1,bound_rt.GetAddressOf(),bound_ds.GetAddressOf());
    CHECK(!bound_rt&&!bound_ds);
    PreviewEyePair retry;
    CHECK(renderer.Render(packet,same_extents,retry,true)&&retry.colors[0]&&retry.colors[1]);
    auto newest=std::make_unique<LiveScene>(*source);newest->frame=22;CHECK(box.Publish(epoch,std::move(newest)));
    CHECK(live.RenderDetailed(epoch,profile,invalid,128,128,pair)==DaytonaSceneStatus::Rejected&&pair.colors[0].Get()==prior.Get());
    CHECK(live.RenderDetailed(epoch,missing,eyes,128,128,pair)==DaytonaSceneStatus::ViewAbsent&&pair.colors[0].Get()==prior.Get());
    CHECK(live.InspectMenuView(epoch,profile)==DaytonaSceneStatus::MenuExclusive);
    CHECK(live.InspectMenuView(epoch,missing)==DaytonaSceneStatus::ViewAbsent);
    CHECK(live.InspectMenuView(epoch,wrong_focus)==DaytonaSceneStatus::ViewMixed);
    CHECK(live.InspectMenuView(0,profile)==DaytonaSceneStatus::NoSnapshot);
    stop.store(true);
    CHECK(live.InspectMenuView(epoch,profile,&stop)==DaytonaSceneStatus::NotEvaluated);
    stop.store(false);
    CHECK(live.RenderDetailed(epoch,wrong_focus,eyes,128,128,pair)==DaytonaSceneStatus::ViewMixed&&pair.colors[1].Get()==prior_right.Get());
    CHECK(live.RenderDetailed(epoch,extreme,eyes,128,128,pair)==DaytonaSceneStatus::ProjectionRejected&&pair.colors[0].Get()==prior.Get());
    CHECK(live.RenderDetailed(epoch,mirrored,eyes,128,128,pair)==DaytonaSceneStatus::DepthClipped);
    CHECK(pair.frame==21&&pair.colors[0].Get()==prior.Get()&&pair.colors[1].Get()==prior_right.Get());
    CHECK(live.InspectMenuView(epoch,mirrored)==DaytonaSceneStatus::MenuExclusive);
    CHECK(live.RenderDetailed(0,profile,eyes,128,128,pair)==DaytonaSceneStatus::NoSnapshot&&pair.colors[0].Get()==prior.Get());
    auto cancelled_lease=box.AcquireLease(epoch,std::chrono::seconds(5));CHECK(cancelled_lease.scene);
    stop.store(true);
    CHECK(live.RenderDetailed(epoch,profile,eyes,DaytonaEyeExtents{{{128,128},{128,128}}},pair,false,&cancelled_lease,&stop)==DaytonaSceneStatus::NotEvaluated);
    CHECK(!cancelled_lease.scene&&pair.frame==21&&pair.colors[0].Get()==prior.Get());
#endif
    auto lease=box.AcquireLease(epoch,std::chrono::seconds(5));CHECK(lease.scene&&box.Valid(lease));
    auto expired=lease;expired.expires={};CHECK(!box.Valid(expired));
    CHECK(!box.AcquireLease(epoch,std::chrono::milliseconds(0)).scene);
    auto successor=std::make_unique<LiveScene>(*source);successor->frame=lease.scene->frame+1;
    CHECK(box.Publish(epoch,std::move(successor))&&box.Valid(lease));
    CHECK(box.AcquireLease(epoch,std::chrono::seconds(5)).scene->frame==lease.scene->frame+1);
    box.Unsubscribe(epoch);CHECK(!box.Acquire(epoch)&&!box.Valid(lease));
    const auto restarted=box.Subscribe();CHECK(restarted&&restarted!=epoch&&!box.Valid(lease));
    auto restart_scene=std::make_unique<LiveScene>(*source);restart_scene->frame=1;
    CHECK(box.Publish(restarted,std::move(restart_scene)));
    CHECK(box.AcquireLease(restarted,std::chrono::seconds(5)).scene->frame==1);
    box.Unsubscribe(restarted);
    return 0;
}
