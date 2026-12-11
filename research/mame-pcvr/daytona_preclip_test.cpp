// SPDX-License-Identifier: GPL-2.0-or-later
#include "model2vr_scene_tap.hpp"
#include <limits>
using namespace model2vr_mame;
#define CHECK(x) do{if(!(x))return __LINE__;}while(false)
struct V {float x,y; std::array<float,4> p;};
struct Object {
    V v[4]={{-200,1,{1,0,0,999}},{200,1,{1,8,0,999}},{0,-100,{1,4,8,999}}};
    unsigned luma=128,texheader[4]{1,2,3,4};int texlod=7;
};
struct Bitmap {
    bool fg=false;
    int width()const{return 2;}int height()const{return 2;}
    std::uint32_t pix(int,int)const{return fg?0:0xff112233;}
};
struct Rect {
    int l,t,r,b;
    int left()const{return l;}int top()const{return t;}
    int right()const{return r;}int bottom()const{return b;}
};
static unsigned preclip_checks=0,preclip_allow=0;
static bool CheckPreclip(std::uint64_t epoch){return epoch==1&&++preclip_checks<=preclip_allow;}
int main(){
    const Rect visible{0,0,495,383};
    CHECK(DaytonaFullVisibleClip(visible,visible));
    CHECK(!DaytonaFullVisibleClip(Rect{0,0,495,191},visible));
    CHECK(!DaytonaFullVisibleClip(Rect{0,192,495,383},visible));
    CHECK(!DaytonaFullVisibleClip(Rect{1,0,496,383},visible));
    CHECK(!DaytonaFullVisibleClip(Rect{0,0,496,383},visible));
    const Rect invalid{0,0,512,383},inverted{0,0,-1,383},negative{-1,0,495,383};
    CHECK(!DaytonaFullVisibleClip(invalid,invalid));
    CHECK(!DaytonaFullVisibleClip(inverted,inverted));
    CHECK(!DaytonaFullVisibleClip(negative,negative));
    DaytonaClipCadence cadence;DaytonaClipCounts report;
    DaytonaClipCadence details;
    for(unsigned i=0;i<512;++i){
        CHECK(!details.Detail(visible,visible));
        CHECK(details.Detail(i%2?invalid:Rect{0,0,495,191},visible));
    }
    CHECK(!details.Detail(invalid,visible));
    DaytonaClipCadence admission;
    for(unsigned i=0;i<120;++i)
        CHECK(admission.Observe(i,visible,visible,false,report,static_cast<DaytonaGeometryOutcome>(i%6))==(i==119));
    for(const auto count:report.geometry)CHECK(count==20);
    for(unsigned i=0;i<120;++i)
        CHECK(admission.Observe(120+i,visible,visible,false,report,DaytonaGeometryOutcome::NoAdmission)==(i==119));
    CHECK(report.geometry[0]==0&&report.geometry[1]==0&&report.geometry[2]==120&&report.geometry[3]==0&&report.geometry[4]==0&&report.geometry[5]==0);
    for(unsigned i=0;i<120;++i){
        const Rect clip=i%3==0?visible:i%3==1?Rect{0,0,495,191}:invalid;
        CHECK(cadence.Observe(i/2,clip,visible,i%3==0,report)==(i==119));
    }
    CHECK(report.first_frame==0&&report.last_frame==59&&report.full==40&&report.partial==40&&report.invalid==40&&report.published==40);
    for(unsigned i=0;i<120;++i)
        CHECK(cadence.Observe(60+i,visible,visible,false,report)==(i==119));
    CHECK(report.first_frame==60&&report.last_frame==179&&report.full==120&&!report.partial&&!report.invalid&&!report.published);
    DaytonaGeometryTicket ticket;
    CHECK(!ticket.Take(1));
    ticket.Begin(1);CHECK(!ticket.Take(1));ticket.Seal(true);CHECK(!ticket.Take(1));
    ticket.Begin(1);ticket.Seal(false);CHECK(!ticket.Take(1));
    ticket.Begin(1);ticket.Seal(true);CHECK(!ticket.Take(2));CHECK(!ticket.Take(1));
    ticket.Begin(1);ticket.Seal(true);ticket.Invalidate();CHECK(!ticket.Take(1));
    ticket.Begin(1);ticket.Seal(true);ticket.Begin(2);CHECK(!ticket.Take(2));
    ticket.Begin(2);ticket.Seal(true);CHECK(ticket.Take(2));CHECK(!ticket.Take(2));
    ticket.Begin(0);ticket.Seal(true);CHECK(!ticket.Take(0));
    using Outcome=DaytonaGeometryOutcome;
    CHECK(ticket.TakeOutcome(1)==Outcome::NoParse);
    ticket.Begin(0);ticket.Seal(false);ticket.Seal(true);
    CHECK(ticket.TakeOutcome(0)==Outcome::Incomplete);
    ticket.Begin(0);ticket.Seal(true);CHECK(ticket.TakeOutcome(1)==Outcome::NoAdmission);
    ticket.Begin(1);ticket.Seal(true);CHECK(ticket.TakeOutcome(0)==Outcome::EpochMismatch);
    ticket.Begin(2);CHECK(ticket.TakeOutcome(2)==Outcome::Incomplete);
    ticket.Begin(2);ticket.Seal(true);CHECK(ticket.TakeOutcome(2)==Outcome::Ready);
    CHECK(ticket.TakeOutcome(2)==Outcome::NoParse);
    const auto ts=DaytonaGeometryTicket::Clock::now();
    using Ms=std::chrono::milliseconds;
    ticket.Begin(3);ticket.Seal(true,ts);ticket.Seal(true,ts+Ms(99));
    auto timely=ticket.TakeAdmission(3,ts+Ms(99));
    CHECK(timely.outcome==Outcome::Ready&&timely.expires==ts+Ms(100));
    ticket.Begin(3);ticket.Seal(true,ts);
    CHECK(ticket.TakeAdmission(3,ts+Ms(100)).outcome==Outcome::Expired);
    CHECK(ticket.TakeOutcome(3)==Outcome::NoParse);
    ticket.Begin(3);ticket.Seal(true,ts);
    CHECK(ticket.TakeAdmission(3,ts-Ms(1)).outcome==Outcome::Expired);
    ticket.Begin(0);ticket.Seal(true,ts);
    CHECK(ticket.TakeAdmission(3,ts+Ms(500)).outcome==Outcome::NoAdmission);
    ticket.Begin(3);ticket.Seal(true,ts+Ms(100));
    CHECK(ticket.TakeAdmission(3,ts+Ms(100)).outcome==Outcome::Ready);
    // Sample linkage must survive desktop-only admission, but never a
    // replaced, incomplete, consumed or reset parse.
    ticket.Begin(0);CHECK(!ticket.AttachCameraParse(10));ticket.Seal(true,ts);
    CHECK(!ticket.AttachCameraParse(0));CHECK(ticket.AttachCameraParse(10));CHECK(!ticket.AttachCameraParse(11));
    auto linked=ticket.TakeAdmission(0,ts);
    CHECK(linked.outcome==Outcome::NoAdmission&&linked.camera_parse==10);
    CHECK(!ticket.TakeAdmission(0,ts).camera_parse);
    ticket.Begin(3);ticket.Seal(true,ts);CHECK(ticket.AttachCameraParse(12));
    ticket.Begin(3);ticket.Seal(false,ts);CHECK(!ticket.AttachCameraParse(13));
    CHECK(!ticket.TakeAdmission(3,ts).camera_parse);
    ticket.Begin(3);ticket.Seal(true,ts);CHECK(ticket.AttachCameraParse(14));
    ticket.Invalidate();CHECK(!ticket.TakeAdmission(3,ts).camera_parse);
    ticket.Begin(3);ticket.Seal(true,ts);CHECK(ticket.AttachCameraParse(15));
    auto expired_link=ticket.TakeAdmission(3,ts+Ms(100));
    CHECK(expired_link.outcome==Outcome::Expired&&expired_link.camera_parse==15);
    std::FILE* link_file=std::tmpfile();CHECK(link_file);
    CHECK(!WriteDaytonaCameraScreenLink(link_file,{},20,4,5,true,false,false));
    CHECK(WriteDaytonaCameraScreenLink(link_file,linked,21,4,5,true,false,false));
    CHECK(WriteDaytonaCameraScreenLink(link_file,expired_link,22,4,6,false,false,false));
    std::rewind(link_file);
    char line[256]{};
    CHECK(std::fgets(line,sizeof(line),link_file)&&std::strcmp(line,"DaytonaVR camera screen: parse=10 frame=21 sec=4 atto=5 geometry=2 full=1 published=0 forwarded=0\n")==0);
    CHECK(std::fgets(line,sizeof(line),link_file)&&std::strcmp(line,"DaytonaVR camera screen: parse=15 frame=22 sec=4 atto=6 geometry=5 full=0 published=0 forwarded=0\n")==0);
    CHECK(!std::fgets(line,sizeof(line),link_file));std::fclose(link_file);
    // A camera sample overwritten before screen_update has one terminal
    // retirement, never a link on the next parse or another lifecycle event.
    using Retire=DaytonaCameraRetireReason;
    ticket.Begin(0);ticket.Seal(true,ts);CHECK(ticket.AttachCameraParse(16));
    CHECK(ticket.RetireCameraParse()==16&&!ticket.RetireCameraParse());
    CHECK(ticket.TakeAdmission(0,ts).outcome==Outcome::NoParse);
    ticket.Begin(3);ticket.Seal(true,ts);CHECK(ticket.AttachCameraParse(17));
    CHECK(ticket.TakeAdmission(3,ts).camera_parse==17&&!ticket.RetireCameraParse());
    ticket.Begin(3);ticket.Seal(false,ts);CHECK(!ticket.AttachCameraParse(18));
    CHECK(!ticket.RetireCameraParse());
    std::FILE* retire_file=std::tmpfile();CHECK(retire_file);
    CHECK(!WriteDaytonaCameraRetirement(retire_file,0,Retire::NewParse,4,7));
    CHECK(!WriteDaytonaCameraRetirement(retire_file,19,static_cast<Retire>(9),4,7));
    CHECK(WriteDaytonaCameraRetirement(retire_file,16,Retire::NewParse,4,7));
    CHECK(WriteDaytonaCameraRetirement(retire_file,18,Retire::ResetOrLoad,4,8));
    CHECK(WriteDaytonaCameraRetirement(retire_file,19,Retire::PauseBoundary,4,9));
    std::rewind(retire_file);
    CHECK(std::fgets(line,sizeof(line),retire_file)&&std::strcmp(line,"DaytonaVR camera retire: parse=16 sec=4 atto=7 reason=new_parse\n")==0);
    CHECK(std::fgets(line,sizeof(line),retire_file)&&std::strcmp(line,"DaytonaVR camera retire: parse=18 sec=4 atto=8 reason=reset_or_load\n")==0);
    CHECK(std::fgets(line,sizeof(line),retire_file)&&std::strcmp(line,"DaytonaVR camera retire: parse=19 sec=4 atto=9 reason=pause_boundary\n")==0);
    CHECK(std::fseek(retire_file,0,SEEK_END)==0);
    CHECK(WriteDaytonaCameraRetirement(retire_file,21,Retire::Exit,4,10));
    CHECK(std::fseek(retire_file,0,SEEK_SET)==0);
    for(unsigned i=0;i<3;++i)CHECK(std::fgets(line,sizeof(line),retire_file));
    CHECK(std::fgets(line,sizeof(line),retire_file)&&std::strcmp(line,"DaytonaVR camera retire: parse=21 sec=4 atto=10 reason=exit\n")==0);
    CHECK(!std::fgets(line,sizeof(line),retire_file));std::fclose(retire_file);
    struct FakeTime{int seconds()const{return 4;}int attoseconds()const{return 10;}};
    unsigned reads=0;
    RetireDaytonaGeometry(ticket,Retire::NewParse,[&](){++reads;return FakeTime{};});
    CHECK(!reads);
    ticket.Begin(0);ticket.Seal(true,ts);CHECK(ticket.AttachCameraParse(20));
    RetireDaytonaGeometry(ticket,Retire::PauseBoundary,[&](){++reads;return FakeTime{};});
    RetireDaytonaGeometry(ticket,Retire::ResetOrLoad,[&](){++reads;return FakeTime{};});
    CHECK(reads==1&&!ticket.TakeAdmission(0,ts).camera_parse);
    DaytonaPreclipStage stage;
    Object o;int viewport[4]{0,0,496,384},center[2]{248,192};
    float m[12]{1,0,0,0,1,0,0,0,1,0,0,0};
    auto src=GeometrySource::Object(200,200,m);
    auto capture=[&](int bucket,int window,float id){o.v[0].x=id;stage.Capture(o,3,bucket,window,viewport,center,src);};
    std::vector<LivePolygon> output;
    stage.Begin(1);capture(4,0,1);capture(3,1,2);capture(3,1,3);capture(1,1,4);
    stage.Seal(true);CHECK(stage.HasSealed()&&stage.Transfer(1,output));
    CHECK(output.size()==4&&output[0].vertices[0].x==4&&output[1].vertices[0].x==3&&
          output[2].vertices[0].x==2&&output[3].vertices[0].x==1);
    CHECK(!stage.HasSealed()&&!stage.Transfer(1,output));
    output.clear();stage.Begin(1);capture(2,1,10);stage.Seal(false);
    CHECK(!stage.Transfer(1,output)&&output.empty());
    stage.Begin(1);capture(2,1,10);stage.Seal(true);CHECK(!stage.Transfer(2,output)&&output.empty());
    stage.Begin(1);capture(2,1,10);o.v[0].p[0]=std::numeric_limits<float>::infinity();
    capture(2,1,20);stage.Seal(true);CHECK(!stage.Transfer(1,output));
    o.v[0].p[0]=1;
    // A malformed late preclip polygon revokes the entire stage, while
    // the next parse can recover without changing the desktop list.
    stage.Begin(1);capture(2,1,10);viewport[0]=-2049;capture(2,1,20);
    stage.Seal(true);CHECK(!stage.Transfer(1,output)&&output.empty());
    viewport[0]=-2048;center[0]=2047;
    stage.Begin(1);capture(2,1,10);stage.Seal(true);CHECK(stage.Transfer(1,output));
    output.clear();viewport[0]=0;center[0]=248;
    stage.Begin(1);capture(2,1,10);auto malformed=src;malformed.focus_x=0;
    stage.Capture(o,3,2,1,viewport,center,malformed);stage.Seal(true);
    CHECK(!stage.Transfer(1,output)&&output.empty());
    stage.Begin(1);capture(2,1,10);o.texheader[0]=65536;capture(2,1,20);
    stage.Seal(true);CHECK(!stage.Transfer(1,output));o.texheader[0]=1;
    stage.Begin(1);capture(2,1,10);capture(2,1,1e13f);stage.Seal(true);
    CHECK(!stage.Transfer(1,output));
    // A revoked owner cannot finish, transfer or restart an old parse.
    preclip_checks=0;preclip_allow=1;stage.Begin(1,CheckPreclip);
    for(unsigned i=0;i<130;++i)capture(2,1,float(i));
    CHECK(preclip_checks==2&&!stage.Active());
    stage.Seal(true);CHECK(!stage.Transfer(1,output)&&output.empty());
    preclip_checks=0;preclip_allow=2;stage.Begin(1,CheckPreclip);
    capture(2,1,10);stage.Seal(true);
    CHECK(preclip_checks==3&&!stage.HasSealed());
    preclip_checks=0;preclip_allow=3;stage.Begin(1,CheckPreclip);
    capture(2,1,10);stage.Seal(true);CHECK(stage.HasSealed());
    CHECK(!stage.Transfer(1,output)&&output.empty()&&preclip_checks==4);
    preclip_checks=0;preclip_allow=4;stage.Begin(1,CheckPreclip);
    capture(2,1,20);stage.Seal(true);CHECK(stage.Transfer(1,output));
    CHECK(output.size()==1&&output[0].vertices[0].x==20&&preclip_checks==4);
    output.clear();
    auto& box=DaytonaScenes();auto epoch=box.Subscribe();CHECK(epoch);
    stage.Begin(epoch);capture(2,1,-10000);stage.Seal(true);
    SceneFrame frame(30,0,0,0,0,1,1,true,true);
    CHECK(frame.UsePreclip(stage));frame.Plane(Bitmap{},false);
    static std::uint16_t palette[PaletteBytes/2]{},colors[ColorBytes/2]{};
    static std::uint8_t luma[LumaBytes]{},gamma[GammaBytes]{};
    static std::uint32_t sheet[SheetBytes/4]{};
    frame.Materials(palette,colors,luma,gamma,sheet,SheetBytes,sheet,SheetBytes);
    // No desktop-clipped polygon is needed for a complete preclip frame.
    frame.Plane(Bitmap{true},true);frame.Finish();
    auto live=box.Acquire(epoch,std::chrono::seconds(5));
    CHECK(live&&live->frame==30&&live->polygons.size()==1&&live->polygons[0].vertices[0].x==-10000);
    CHECK(live->polygons[0].vertices[1].u==8&&live->polygons[0].source.focus_x==200);
    // Exercise actual SceneFrame's clipped fallback after a late invalid
    // stage. The earlier valid preclip publication must not be reused.
    struct Clipped : Object {
        unsigned num_vertices=3;
        int viewport[4]{0,0,496,384},center[2]{248,192};
        GeometrySource model2vr_source{};
    } clipped;
    clipped.model2vr_source=src;
    stage.Begin(epoch);capture(2,1,123);center[1]=2048;capture(2,1,456);
    stage.Seal(true);center[1]=192;
    SceneFrame fallback(31,0,0,0,0,1,1,true,true);
    CHECK(!fallback.UsePreclip(stage));
    fallback.PolygonBeforeProjection(clipped,2,1);
    fallback.Plane(Bitmap{},false);
    fallback.Materials(palette,colors,luma,gamma,sheet,SheetBytes,sheet,SheetBytes);
    fallback.Plane(Bitmap{true},true);fallback.Finish();
    live=box.Acquire(epoch,std::chrono::seconds(5));
    CHECK(live&&live->frame==31&&live->polygons.size()==1&&live->polygons[0].vertices[0].x==-200);
    // The actual render_polygons caller must consume a sealed parse even
    // when the current SceneFrame could not acquire live ownership. No
    // old geometry may be attached to a later resource/plane snapshot.
    stage.Begin(epoch);capture(2,1,999);stage.Seal(true);
    SceneFrame disabled(32,0,0,0,0,1,1,false,true);
    CHECK(!disabled.UsePreclip(stage)&&!stage.HasSealed());
    SceneFrame later(33,0,0,0,0,1,1,true,true);
    CHECK(!later.UsePreclip(stage));
    stage.Begin(epoch);capture(2,1,444);stage.Seal(true);
    SceneFrame diagnostic_only(34,0,0,0,0,1,1,true,false);
    CHECK(!diagnostic_only.UsePreclip(stage)&&!stage.HasSealed());
    stage.Begin(epoch);capture(2,1,555);stage.Seal(true);
    SceneFrame next(35,0,0,0,0,1,1,true,true);
    CHECK(next.UsePreclip(stage)&&!stage.HasSealed());
    next.Plane(Bitmap{},false);
    next.Materials(palette,colors,luma,gamma,sheet,SheetBytes,sheet,SheetBytes);
    next.Plane(Bitmap{true},true);next.Finish();
    live=box.Acquire(epoch,std::chrono::seconds(5));
    CHECK(live&&live->frame==35&&live->polygons[0].vertices[0].x==555);
    // The real producer's clip gate refuses incomplete tile planes without
    // replacing the last complete XR frame. A later full update can recover.
    SceneFrame partial(36,0,0,0,0,1,0,true,DaytonaFullVisibleClip(Rect{0,0,1,0},Rect{0,0,1,1}));
    stage.Begin(epoch);capture(2,1,666);stage.Seal(true);
    CHECK(!partial.UsePreclip(stage)&&!stage.HasSealed());
    partial.Plane(Bitmap{},false);
    partial.Materials(palette,colors,luma,gamma,sheet,SheetBytes,sheet,SheetBytes);
    partial.PolygonBeforeProjection(clipped,2,1);partial.Plane(Bitmap{true},true);CHECK(!partial.Finish());
    CHECK(box.Acquire(epoch,std::chrono::seconds(5))==live);
    stage.Begin(epoch);capture(2,1,777);stage.Seal(true);
    SceneFrame full(36,0,0,0,0,1,1,true,DaytonaFullVisibleClip(Rect{0,0,1,1},Rect{0,0,1,1}));
    CHECK(full.UsePreclip(stage));
    stage.Begin(epoch);capture(2,1,888);stage.Seal(true);
    CHECK(!full.UsePreclip(stage)&&!stage.HasSealed());
    full.Plane(Bitmap{},false);
    full.Materials(palette,colors,luma,gamma,sheet,SheetBytes,sheet,SheetBytes);
    full.Plane(Bitmap{true},true);CHECK(full.Finish());
    live=box.Acquire(epoch,std::chrono::seconds(5));
    CHECK(live&&live->frame==36&&live->polygons[0].vertices[0].x==777);
    // Ordinary clipped path must also reject a parse from an earlier
    // subscriber, or a parse that hit the opcode limit without END.
    ticket.Begin(epoch);ticket.Seal(true);box.Unsubscribe(epoch);
    epoch=box.Subscribe();CHECK(epoch);
    auto clipped_frame=[&](std::uint64_t id){
        SceneFrame candidate(id,0,0,0,0,1,1,true,ticket.Take(epoch));
        candidate.Plane(Bitmap{},false);
        candidate.Materials(palette,colors,luma,gamma,sheet,SheetBytes,sheet,SheetBytes);
        candidate.PolygonBeforeProjection(clipped,2,1);
        candidate.Plane(Bitmap{true},true);return candidate.Finish();
    };
    CHECK(!clipped_frame(37));
    ticket.Begin(epoch);ticket.Seal(false);CHECK(!clipped_frame(38));
    CHECK(!box.Acquire(epoch,std::chrono::seconds(5)));
    ticket.Begin(epoch);ticket.Seal(true);CHECK(clipped_frame(39));
    CHECK(!clipped_frame(40));
    live=box.Acquire(epoch,std::chrono::seconds(5));CHECK(live&&live->frame==39);
    // Admission, construction and publication must use the same token.
    auto fill_candidate=[&](SceneFrame& candidate){
        candidate.Plane(Bitmap{},false);
        candidate.Materials(palette,colors,luma,gamma,sheet,SheetBytes,sheet,SheetBytes);
        candidate.PolygonBeforeProjection(clipped,2,1);
        candidate.Plane(Bitmap{true},true);
        return candidate.Finish();
    };
    const auto old_epoch=epoch;
    ticket.Begin(old_epoch);ticket.Seal(true);
    CHECK(ticket.TakeAdmission(old_epoch).outcome==Outcome::Ready);
    box.Unsubscribe(old_epoch);epoch=box.Subscribe();CHECK(epoch&&epoch!=old_epoch);
    SceneFrame stale(41,0,0,0,0,1,1,true,true,old_epoch);
    CHECK(!fill_candidate(stale)&&!box.Acquire(epoch));
    SceneFrame absent(42,0,0,0,0,1,1,true,true,0);
    CHECK(!fill_candidate(absent)&&!box.Acquire(epoch));
    SceneFrame in_flight(43,0,0,0,0,1,1,true,true,epoch);
    box.Unsubscribe(epoch);epoch=box.Subscribe();CHECK(epoch);
    CHECK(!fill_candidate(in_flight)&&!box.Acquire(epoch));
    SceneFrame fresh(44,0,0,0,0,1,1,true,true,epoch);
    CHECK(fill_candidate(fresh));
    live=box.Acquire(epoch,std::chrono::seconds(5));CHECK(live&&live->frame==44);
    // Production parse ticket survives neither a same-epoch reset before
    // admission nor a reset after admission but before SceneFrame construction.
    auto original=box.BeginPublication(epoch);
    CHECK(original.epoch==epoch);
    ticket.BeginCaptured(original);ticket.Seal(true);CHECK(ticket.AttachCameraParse(99));
    stage.Begin(epoch,nullptr,original);capture(2,1,111);stage.Seal(true);
    box.InvalidateTimeline();
    CHECK(!ticket.PendingScreenEpoch());
    auto retired=ticket.TakeAdmission(epoch);
    CHECK(retired.outcome==Outcome::EpochMismatch&&retired.camera_parse==99&&!retired.publication.owner);
    CHECK(!stage.Transfer(epoch,output)&&output.empty());
    original=box.BeginPublication(epoch);
    ticket.BeginCaptured(original);
    CHECK(!ticket.PendingScreenEpoch(ts));
    ticket.Seal(true,ts);
    CHECK(!ticket.PendingScreenEpoch(ts-Ms(1))&&ticket.PendingScreenEpoch(ts)==epoch&&
        ticket.PendingScreenEpoch(ts+Ms(99))==epoch&&!ticket.PendingScreenEpoch(ts+Ms(100)));
    auto admitted=ticket.TakeAdmission(epoch,ts+Ms(99));
    CHECK(!ticket.PendingScreenEpoch(ts+Ms(99)));
    CHECK(admitted.outcome==Outcome::Ready&&admitted.publication.timeline==original.timeline);
    box.InvalidateTimeline();
    // Timeline regression is independent of debug-build material copy speed.
    // The exact 100 ms admission deadline is tested separately above.
    SceneFrame old_parse(45,0,0,0,0,1,1,true,true,epoch,SceneFrame::Clock::time_point::max(),nullptr,admitted.publication);
    CHECK(!fill_candidate(old_parse)&&!box.Acquire(epoch));
    original=box.BeginPublication(epoch);
    ticket.BeginCaptured(original);ticket.Seal(true);
    admitted=ticket.TakeAdmission(epoch);
    CHECK(admitted.outcome==Outcome::Ready);
    SceneFrame new_parse(45,0,0,0,0,1,1,true,true,epoch,SceneFrame::Clock::time_point::max(),nullptr,admitted.publication);
    CHECK(fill_candidate(new_parse));
    live=box.Acquire(epoch,std::chrono::seconds(5));CHECK(live&&live->frame==45);
    ticket.BeginCaptured({});ticket.Seal(true);CHECK(ticket.AttachCameraParse(100));
    retired=ticket.TakeAdmission(epoch);
    CHECK(retired.outcome==Outcome::NoAdmission&&retired.camera_parse==100);
    box.Unsubscribe(epoch);return 0;
}
