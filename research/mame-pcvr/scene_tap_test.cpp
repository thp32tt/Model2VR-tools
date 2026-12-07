// SPDX-License-Identifier: GPL-2.0-or-later
#include "model2vr_scene_tap.hpp"
#include <limits>
#include <filesystem>
#include <iterator>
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
    model2vr_mame::SceneFrame valid(42,0,0,0,0,495,383,true,true);
    static std::uint16_t palette[PaletteBytes/2]{},colors[ColorBytes/2]{};
    static std::uint8_t luma[LumaBytes]{},gamma[GammaBytes]{};
    static std::uint32_t sheet0[SheetBytes/4]{},sheet1[SheetBytes/4]{};
    palette[0x1000]=1|(2<<5)|(3<<10);
    for(unsigned i=0;i<256;++i)gamma[i]=static_cast<std::uint8_t>(i);
    colors[1*256+32]=17;colors[8192+2*256+32]=91;colors[16384+3*256+32]=203;
    luma[0]=64;sheet0[0]=0x12345678;sheet1[0]=0xabcdef01;
    valid.Plane(Bitmap{},false);
    valid.Materials(palette,colors,luma,gamma,sheet0,SheetBytes,sheet1,SheetBytes);
    valid.PolygonBeforeProjection(p,2,1);
    p.model2vr_source=GeometrySource::Direct();
    valid.PolygonBeforeProjection(p,3,1);
    p.model2vr_source={};
    valid.PolygonBeforeProjection(p,0,0);
    valid.Plane(Bitmap{true},true);
    valid.Finish();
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
    { SceneFrame unused1(100,0,0,0,0,1,1); SceneFrame unused2(101,0,0,0,0,1,1); }
    // Beyond the offline four-frame cap; actual SceneFrame path remains live.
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
#ifdef _WIN32
    if(_putenv_s("MODEL2VR_MAME_SCENE_TRACE",trace_name.c_str()))return 18;
#else
    if(setenv("MODEL2VR_MAME_SCENE_TRACE",trace_name.c_str(),1))return 18;
#endif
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
#ifdef _WIN32
    _putenv_s("MODEL2VR_MAME_SCENE_TRACE","");
#else
    unsetenv("MODEL2VR_MAME_SCENE_TRACE");
#endif
    if(!trace_recovered||trace_recovered->frame!=60||std::filesystem::exists(trace_path))return 21;
    mailbox.Unsubscribe(epoch);
    if(mailbox.Acquire(epoch)||mailbox.ProducerEpoch())return 9;
    auto next=mailbox.Subscribe();
    if(next==epoch||!next||mailbox.Acquire(next))return 10;
    mailbox.Unsubscribe(next);
}
