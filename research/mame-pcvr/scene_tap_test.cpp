// SPDX-License-Identifier: GPL-2.0-or-later
#include "model2vr_scene_tap.hpp"
#include <limits>
#include <filesystem>
#include <iterator>
#include <thread>
struct Vertex {float x,y; std::array<float,4> p;};
struct Poly {
    unsigned num_vertices=3,luma=128;
    int texlod=1;
    unsigned texheader[4]={0,1,2,3};
    int viewport[4]={0,0,496,384},center[2]={248,192};
    model2vr_mame::GeometrySource model2vr_source{};
    Vertex v[8]={{-20,10,{10,0,0,999}},{20,10,{10,8,0,999}},{0,-10,{10,4,8,999}}};
};
struct Bitmap {
    bool foreground=false;
    int width()const{return 496;}
    int height()const{return 384;}
    std::uint32_t pix(int y,int x)const{
        if(!foreground)return 0xff112233;
        return x<100&&y<100?0xffa1b2c3:0;
    }
};
static unsigned stage_checks=0;
static bool CancelStaging(std::uint64_t epoch){
    return epoch&&++stage_checks<4;
}
struct CountedBitmap {
    unsigned& reads;
    int width()const{return 496;}
    int height()const{return 384;}
    std::uint32_t pix(int,int)const{++reads;return 0xff112233;}
};
static int SetTracePath(const char* path){
#ifdef _WIN32
    return _putenv_s("MODEL2VR_MAME_SCENE_TRACE",path);
#else
    return *path?setenv("MODEL2VR_MAME_SCENE_TRACE",path,1):unsetenv("MODEL2VR_MAME_SCENE_TRACE");
#endif
}
int main(){
    using namespace model2vr_mame;
    Poly p;
    float matrix[12]={1,0,0,0,1,0,0,0,1,4,5,6};
    GeometrySource active{};
    {
        GeometryScope scope(active,GeometrySource::Object(200,180,matrix),true);
        if(active.kind!=GeometryKind::Object||active.focus_y!=180||active.matrix[11]!=6)return 1;
        p.model2vr_source=active;
        {
            GeometryScope blocked(active,GeometrySource::Direct(),false);
            if(active.kind!=GeometryKind::Unknown)return 2;
        }
        if(active.kind!=GeometryKind::Object)return 3;
    }
    if(active.kind!=GeometryKind::Unknown)return 4;
    auto& mailbox=DaytonaScenes();
    const auto epoch=mailbox.Subscribe();
    if(!epoch||mailbox.Subscribe()!=0||mailbox.Acquire(epoch))return 5;
    static std::uint16_t palette[PaletteBytes/2]{},colors[ColorBytes/2]{};
    static std::uint8_t luma[LumaBytes]{},gamma[GammaBytes]{};
    static std::uint32_t sheet0[SheetBytes/4]{},sheet1[SheetBytes/4]{};
    palette[0x1000]=1|(2<<5)|(3<<10);
    for(unsigned i=0;i<256;++i)gamma[i]=static_cast<std::uint8_t>(i);
    colors[1*256+32]=17;colors[8192+2*256+32]=91;colors[16384+3*256+32]=203;
    luma[0]=64;sheet0[0]=0x12345678;sheet1[0]=0xabcdef01;
    auto fill=[&](SceneFrame& f){
        Poly q=p;
        f.Plane(Bitmap{},false);
        f.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
        f.PolygonBeforeProjection(q,2,1);
        q.model2vr_source=GeometrySource::Direct();
        f.PolygonBeforeProjection(q,3,1);
        q.model2vr_source={};
        f.PolygonBeforeProjection(q,0,0);
        f.Plane(Bitmap{true},true);
        f.Finish();
    };
    // CI requests the original offline frame 42 with an environment variable.
    // Export it on a separate producer thread (its own four-attempt budget),
    // independent of the live lease and wall-clock speed of diagnostic I/O.
    const char* requested=std::getenv("MODEL2VR_MAME_SCENE_TRACE");
    if(requested&&*requested){
        std::thread export_trace([&]{SceneFrame offline(42,0,0,0,0,495,383);fill(offline);});
        export_trace.join();
    }
    if(SetTracePath(""))return 18;
    SceneFrame valid(42,0,0,0,0,495,383,true,true);
    fill(valid);p.model2vr_source={};
    auto first=mailbox.Acquire(epoch,std::chrono::seconds(5));
    if(!first||first->frame!=42||first->polygons.size()!=3||
        first->material.size()!=MaterialBytes||first->polygons[0].source.focus_x!=200||
        first->polygons[0].vertices[0].x!=-20||first->polygons[0].vertices[1].z!=10||
        first->polygons[0].vertices[1].u!=8||first->polygons[0].vertices[2].v!=8||first->background[0]!=0x11||
        first->foreground[3]!=255)return 6;
    model2vr_mame::SceneFrame invalid(43,0,0,0,0,495,383,true,true);
    invalid.PolygonBeforeProjection(p,2,1);
    p.v[0].p[0]=std::numeric_limits<float>::infinity();
    invalid.PolygonBeforeProjection(p,3,1);
    invalid.Finish();
    if(mailbox.Acquire(epoch,std::chrono::seconds(5))!=first)return 7;
    // Live publication is independent of the offline attempt budget.
    p.v[0].p[0]=10;
    for(unsigned n=44;n<50;++n){
        SceneFrame f(n,0,0,0,0,1,1,true,true);
        f.Plane(Bitmap{},false);
        f.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
        f.PolygonBeforeProjection(p,2,1);
        f.Plane(Bitmap{true},true);
        f.Finish();
    }
    auto last=mailbox.Acquire(epoch,std::chrono::seconds(5));
    if(!last||last->frame!=49||first->frame!=42||first->polygons.size()!=3||
        mailbox.Acquire(epoch,std::chrono::milliseconds(0)))return 8;
    // Each rejected candidate contains an initial valid polygon and all
    // materials/planes, so failure proves clipped production admission,
    // not a missing resource. The previous complete snapshot stays live.
    for(unsigned i=0;i<5;++i){
        SceneFrame bad(50+i,0,0,0,0,1,1,true,true);
        bad.Plane(Bitmap{},false);
        bad.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
        bad.PolygonBeforeProjection(p,2,1);
        Poly corrupt=p;
        if(i==0)corrupt.center[1]=2048;
        if(i==1)corrupt.model2vr_source.focus_x=1;
        if(i==2)corrupt.texheader[0]=65536;
        if(i==3)corrupt.v[0].x=1e13f;
        bad.PolygonBeforeProjection(corrupt,i==4?1:3,1);
        bad.Plane(Bitmap{true},true);bad.Finish();
        if(mailbox.Acquire(epoch,std::chrono::seconds(5))!=last)return 11;
    }
    SceneFrame recovered(55,0,0,0,0,1,1,true,true);
    recovered.Plane(Bitmap{},false);
    recovered.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    recovered.PolygonBeforeProjection(p,2,1);recovered.Plane(Bitmap{true},true);recovered.Finish();
    auto fresh=mailbox.Acquire(epoch,std::chrono::seconds(5));
    if(!fresh||fresh->frame!=55||fresh->polygons.size()!=1)return 12;
    // The original raster traversal cannot poison independently sealed preclip
    // geometry; shared plane/material failures still invalidate both paths.
    DaytonaPreclipStage stage;
    stage.Begin(epoch);stage.Capture(p,3,2,1,p.viewport,p.center,p.model2vr_source);stage.Seal(true);
    SceneFrame preclip(56,0,0,0,0,1,1,true,true);
    preclip.Plane(Bitmap{},false);
    preclip.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    if(!preclip.UsePreclip(stage))return 13;
    Poly broken=p;broken.num_vertices=9;
    preclip.PolygonBeforeProjection(broken,3,1);
    preclip.Plane(Bitmap{true},true);preclip.Finish();
    auto pre=mailbox.Acquire(epoch,std::chrono::seconds(5));
    if(!pre||pre->frame!=56||pre->polygons.size()!=1)return 14;
    stage.Begin(epoch);stage.Capture(p,3,2,1,p.viewport,p.center,p.model2vr_source);stage.Seal(true);
    SceneFrame no_plane(57,0,0,0,0,1,1,true,true);
    if(!no_plane.UsePreclip(stage))return 15;
    no_plane.Plane(Bitmap{},false);
    no_plane.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    no_plane.Plane(Bitmap{},false);no_plane.Plane(Bitmap{true},true);no_plane.Finish();
    if(mailbox.Acquire(epoch,std::chrono::seconds(5))!=pre)return 16;
    // Duplicate material capture must not silently relabel an owned scene.
    SceneFrame duplicate(58,0,0,0,0,1,1,true,true);
    duplicate.Plane(Bitmap{},false);
    duplicate.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    duplicate.PolygonBeforeProjection(p,2,1);
    duplicate.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    duplicate.Plane(Bitmap{true},true);duplicate.Finish();
    if(mailbox.Acquire(epoch,std::chrono::seconds(5))!=pre)return 17;
    // Exercise the actual trace-active preclip/diagnostic path. An already
    // expired completion cannot be made current by synchronous TSV output.
    const auto trace_path=std::filesystem::temp_directory_path()/
        ("daytona_scene_fixture_"+std::to_string(SceneFrame::Clock::now().time_since_epoch().count())+".tsv");
    const auto trace_name=trace_path.string();
    if(SetTracePath(trace_name.c_str()))return 18;
    SceneFrame stale(59,0,0,0,0,1,1,true,true);
    stale.Plane(Bitmap{},false);
    stale.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    stale.PolygonBeforeProjection(p,2,1);stale.Plane(Bitmap{true},true);
    stale.Finish(SceneFrame::Clock::now()-std::chrono::seconds(1));
    std::ifstream diagnostic(trace_path,std::ios::binary);
    std::string trace((std::istreambuf_iterator<char>(diagnostic)),{});
    diagnostic.close();std::filesystem::remove(trace_path);
    if(trace.find("M2SCENE2\tBEGIN\t59\t")==std::string::npos||
       trace.find("M2SCENE2\tEND\t1\t")==std::string::npos||
       mailbox.Acquire(epoch,std::chrono::seconds(5))!=pre)return 19;
    stage.Begin(epoch);stage.Capture(p,3,2,1,p.viewport,p.center,p.model2vr_source);stage.Seal(true);
    SceneFrame trace_preclip(60,0,0,0,0,1,1,true,true);
    trace_preclip.Plane(Bitmap{},false);
    trace_preclip.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    if(!trace_preclip.UsePreclip(stage))return 20;
    trace_preclip.PolygonBeforeProjection(broken,3,1);
    trace_preclip.Plane(Bitmap{true},true);trace_preclip.Finish();
    auto trace_recovered=mailbox.Acquire(epoch,std::chrono::seconds(5));
    if(!trace_recovered||trace_recovered->frame!=60||std::filesystem::exists(trace_path))return 21;
    // Third trace attempt: bad traversal order in trace-only mode cannot
    // produce an apparently sealed but unparsable diagnostic.
    SceneFrame invalid_trace(61,0,0,0,0,1,1);
    invalid_trace.PolygonBeforeProjection(p,3,1);
    invalid_trace.PolygonBeforeProjection(p,2,1);invalid_trace.Finish();
    if(std::filesystem::exists(trace_path))return 22;
    // Fourth attempt: malformed source metadata on the clipped traversal
    // must not revoke already transferred preclip data or emit a trace.
    stage.Begin(epoch);stage.Capture(p,3,2,1,p.viewport,p.center,p.model2vr_source);stage.Seal(true);
    SceneFrame bad_metadata(62,0,0,0,0,1,1,true,true);
    bad_metadata.Plane(Bitmap{},false);
    bad_metadata.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    if(!bad_metadata.UsePreclip(stage))return 23;
    Poly bad_source=p;bad_source.model2vr_source.focus_x=1;
    bad_metadata.PolygonBeforeProjection(bad_source,2,1);
    bad_metadata.Plane(Bitmap{true},true);bad_metadata.Finish();
    auto after_metadata=mailbox.Acquire(epoch,std::chrono::seconds(5));
    if(!after_metadata||after_metadata->frame!=62||std::filesystem::exists(trace_path))return 24;
    // Fifth attempted trace is capped, but real live publication still works.
    SceneFrame capped(63,0,0,0,0,1,1,true,true);
    capped.Plane(Bitmap{},false);
    capped.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    capped.PolygonBeforeProjection(p,2,1);capped.Plane(Bitmap{true},true);capped.Finish();
    auto after_cap=mailbox.Acquire(epoch,std::chrono::seconds(5));
    if(SetTracePath("")||!after_cap||after_cap->frame!=63||std::filesystem::exists(trace_path))return 25;
    // Missing foreground at Finish is terminal, not a partially built
    // frame that may be completed after the real screen-update boundary.
    SceneFrame incomplete(64,0,0,0,0,1,1,true,true);
    incomplete.Plane(Bitmap{},false);
    incomplete.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    incomplete.PolygonBeforeProjection(p,2,1);if(incomplete.Finish())return 31;
    incomplete.Plane(Bitmap{true},true);if(incomplete.Finish())return 32;
    if(mailbox.Acquire(epoch,std::chrono::seconds(5))!=after_cap)return 26;
    // Explicit completion must remain authoritative without diagnostics,
    // even after a preclip transfer and a rejected clipped traversal.
    SceneFrame expired(65,0,0,0,0,1,1,true,true);
    expired.Plane(Bitmap{},false);
    expired.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    expired.PolygonBeforeProjection(p,2,1);expired.Plane(Bitmap{true},true);
    if(expired.Finish(SceneFrame::Clock::now()-std::chrono::seconds(1)))return 33;
    if(mailbox.Acquire(epoch,std::chrono::seconds(5))!=after_cap)return 27;
    stage.Begin(epoch);stage.Capture(p,3,2,1,p.viewport,p.center,p.model2vr_source);stage.Seal(true);
    SceneFrame expired_preclip(66,0,0,0,0,1,1,true,true);
    expired_preclip.Plane(Bitmap{},false);
    expired_preclip.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    if(!expired_preclip.UsePreclip(stage))return 28;
    expired_preclip.PolygonBeforeProjection(broken,3,1);
    expired_preclip.Plane(Bitmap{true},true);
    expired_preclip.Finish(SceneFrame::Clock::now()-std::chrono::seconds(1));
    if(mailbox.Acquire(epoch,std::chrono::seconds(5))!=after_cap)return 29;
    SceneFrame next_frame(67,0,0,0,0,1,1,true,true);
    next_frame.Plane(Bitmap{},false);
    next_frame.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    next_frame.PolygonBeforeProjection(p,2,1);next_frame.Plane(Bitmap{true},true);
    const auto completed=SceneFrame::Clock::now();
    if(!next_frame.Finish(completed)||next_frame.Finish(completed))return 34;
    const auto lease=mailbox.AcquireLease(epoch,std::chrono::seconds(5));
    if(!lease.scene||lease.scene->frame!=67||
        lease.expires!=completed+std::chrono::milliseconds(100))return 30;
    // A complete duplicate callback with the same frame ID is rejected by
    // the mailbox and must not be reported as a new publication to the DLL.
    SceneFrame baseline(68,0,0,0,0,1,1,true,true);
    baseline.Plane(Bitmap{},false);
    baseline.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    baseline.PolygonBeforeProjection(p,2,1);baseline.Plane(Bitmap{true},true);
    if(!baseline.Finish())return 35;
    const auto before_repeat=mailbox.Acquire(epoch,std::chrono::seconds(5));
    SceneFrame repeated(68,0,0,0,0,1,1,true,true);
    repeated.Plane(Bitmap{},false);
    repeated.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    repeated.PolygonBeforeProjection(p,2,1);repeated.Plane(Bitmap{true},true);
    if(!before_repeat||repeated.Finish()||mailbox.Acquire(epoch,std::chrono::seconds(5))!=before_repeat)return 36;
    // Real caller carries the sealed parse deadline across capture and
    // publication. A late screen completion cannot renew old geometry.
    DaytonaGeometryTicket ticket;
    using Ms=std::chrono::milliseconds;
    ticket.Begin(epoch);ticket.Seal(true,SceneFrame::Clock::now()-Ms(100));
    if(ticket.TakeAdmission(epoch).outcome!=DaytonaGeometryOutcome::Expired)return 37;
    SceneFrame stale_geometry(69,0,0,0,0,1,1,true,true);
    stale_geometry.Plane(Bitmap{},false);
    stale_geometry.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    stale_geometry.PolygonBeforeProjection(p,2,1);stale_geometry.Plane(Bitmap{true},true);
    if(stale_geometry.Finish(SceneFrame::Clock::now(),SceneFrame::Clock::now()-Ms(1)))return 38;
    if(mailbox.Acquire(epoch,std::chrono::seconds(5))!=before_repeat)return 39;
    SceneFrame renewed_geometry(70,0,0,0,0,1,1,true,true);
    renewed_geometry.Plane(Bitmap{},false);
    renewed_geometry.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    renewed_geometry.PolygonBeforeProjection(p,2,1);renewed_geometry.Plane(Bitmap{true},true);
    const auto parse_completed=SceneFrame::Clock::now()-Ms(5);
    ticket.Begin(epoch);ticket.Seal(true,parse_completed);
    auto admission=ticket.TakeAdmission(epoch);
    if(admission.outcome!=DaytonaGeometryOutcome::Ready||!renewed_geometry.Finish(SceneFrame::Clock::now(),admission.expires))return 40;
    auto limited=mailbox.AcquireLease(epoch,std::chrono::seconds(5));
    if(!limited.scene||limited.scene->frame!=70||limited.expires!=parse_completed+Ms(100))return 41;
    // Bounded plane copy aborts before reading the whole layer.
    unsigned reads=0;stage_checks=0;
    SceneFrame cancelled(71,0,0,0,0,495,383,true,true,epoch,
        SceneFrame::Clock::time_point::max(),CancelStaging);
    cancelled.Plane(CountedBitmap{reads},false);
    if(stage_checks!=4||!reads||reads>=496*384||cancelled.Finish())return 42;
    // Material capture is transactional: no partial bytes replace output.
    std::vector<std::uint8_t> cancelled_material{7};
    unsigned checks=0;
    if(CaptureMaterialWith(cancelled_material,palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes,
        [&](){return ++checks<8;})||checks!=8||cancelled_material!=std::vector<std::uint8_t>{7})return 43;
    // An already expired geometry ticket never starts reading live pixels.
    reads=0;
    SceneFrame old(72,0,0,0,0,1,1,true,true,epoch,SceneFrame::Clock::now()-Ms(1));
    old.Plane(CountedBitmap{reads},false);
    if(reads||old.Finish())return 44;
    SceneFrame reset(73,0,0,0,0,1,1,true,true,epoch);
    reset.Plane(Bitmap{},false);
    mailbox.InvalidateTimeline();
    reads=0;reset.Plane(CountedBitmap{reads},true);
    if(reads||reset.Finish()||mailbox.Acquire(epoch))return 45;
    SceneFrame restored(74,0,0,0,0,1,1,true,true,epoch);
    fill(restored);
    if(!mailbox.Acquire(epoch)||mailbox.Acquire(epoch)->frame!=74)return 46;
    mailbox.Unsubscribe(epoch);
    if(mailbox.Acquire(epoch)||mailbox.ProducerEpoch())return 9;
    auto next=mailbox.Subscribe();
    if(next==epoch||!next||mailbox.Acquire(next))return 10;
    mailbox.Unsubscribe(next);
}
