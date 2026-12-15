// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_camera_probe.hpp"
#include <cstring>
#include <chrono>
using namespace model2vr_mame;
#define CHECK(x) do{if(!(x))return 1+__LINE__%255;}while(false)
int main(){
    auto* f=std::tmpfile();CHECK(f);
    DaytonaCameraProbe probe(f);
    struct Vertex{float x,y; std::array<float,4> p;};
    struct Object{Vertex v[4];} obj{{{-4,7,{2,100,200,999}},{3,-6,{5,100,200,999}},{1,2,{-1,100,200,999}},{9,-10,{8,100,200,999}}}};
    const std::array<int,4> view{0,0,495,383};
    const std::array<int,2> center{248,192};
    GeometrySource src;src.kind=GeometryKind::Object;src.focus_x=240;src.focus_y=250;
    // Only a corroborating lamp mask at screen delivery; never calibration.
    for(unsigned data=0;data<256;++data){
        std::array<int,6> lamps{};
        for(unsigned i=0;i<6;++i)lamps[i]=(data>>(2+i))&1;
        CHECK(DaytonaCabinetViewLampMask(lamps)==int((data>>3)&15));
        lamps[1+data%4]=data%2?2:-1;
        CHECK(DaytonaCabinetViewLampMask(lamps)==-1);
    }
    // Observe actual list slots, not capture order or a similar focus.
    // Two source groups have identical center/window and close but distinct
    // focus. The first source polygon is entirely clipped, and the accepted
    // slots reach the native projector in reverse z-bucket order.
    {
        auto* trace=std::tmpfile();auto* screen=std::tmpfile();CHECK(trace&&screen);
        DaytonaCameraProbe camera(trace,0,1);
        struct Poly {
            Vertex v[8]{};
            unsigned num_vertices=3;
            std::array<int,4> viewport{};
            std::array<int,2> center{};
            GeometrySource model2vr_source;
        } poly;
        poly.viewport=view;poly.center=center;poly.model2vr_source=src;
        poly.v[0]={0,0,{1}};poly.v[1]={1,0,{1}};poly.v[2]={0,1,{1}};
        auto other=src;other.focus_x=std::nextafter(src.focus_x,1000.0f);
        camera.Begin();
        camera.Capture(obj,3,0,view,center,src);
        camera.Capture(obj,4,0,view,center,other);camera.RetainRasterSlot(0);
        camera.Capture(obj,3,0,view,center,src);camera.RetainRasterSlot(1);
        CHECK(camera.Seal(true,0,1)&&!camera.RasterActive());
        CHECK(camera.BeginRaster(1,true,-4,120,2)&&camera.RasterActive());
        camera.ProjectedRaster(1,poly,0);
        poly.model2vr_source=other;poly.v[2].p[0]=-1;
        camera.ProjectedRaster(0,poly,0);
        CHECK(camera.FinishRaster(screen,1,20,4)&&!camera.RasterActive());
        CHECK(!camera.BeginRaster(1,true,0,0,1)&&!camera.FinishRaster(screen,1,20,4));
        std::rewind(screen);char row[320]{};
        for(const char* expected:{
            "DaytonaVR camera raster: parse=1 frame=20 group=1 preclip=2 retained=1 projected=1 corners=3 positive_z=1 origin=244,312\n",
            "DaytonaVR camera raster: parse=1 frame=20 group=2 preclip=1 retained=1 projected=1 corners=3 positive_z=0 origin=244,312\n",
            "DaytonaVR camera raster end: parse=1 frame=20 status=COMPLETE groups=2\n",
            "DaytonaVR cabinet lamps: epoch=1 parse=1 frame=20 vr_mask=4 cockpit=UNVERIFIED\n"})
            CHECK(std::fgets(row,sizeof(row),screen)&&!std::strcmp(row,expected));
        CHECK(!std::fgets(row,sizeof(row),screen));
        // No false partial group counts on skipped, mismatched, missing, out
        // of range, duplicate, nonfinite or cross-lifecycle observations.
        auto begin=[&](unsigned slot=0){
            camera.Begin(1);camera.Capture(obj,3,0,view,center,src);camera.RetainRasterSlot(slot);
            return camera.Seal(true,1,0);
        };
        auto bad=[&](unsigned id,bool skip=false){
            auto* sink=std::tmpfile();if(!sink)return false;
            const bool ok=camera.FinishRaster(sink,id,21,2);
            std::rewind(sink);
            const auto expected="DaytonaVR camera raster end: parse="+std::to_string(id)+
                " frame=21 status="+(skip?"BYPASSED":"INVALID")+" groups=0\n";
            const bool matched=std::fgets(row,sizeof(row),sink)&&row==expected&&!std::fgets(row,sizeof(row),sink);
            std::fclose(sink);return ok&&matched;
        };
        CHECK(begin()&&camera.BeginRaster(2,true,0,0,1));
        camera.ProjectedRaster(0,poly,0);CHECK(bad(2)); // wrong focus
        poly.model2vr_source=src;
        CHECK(begin()&&camera.BeginRaster(3,true,0,0,1)&&bad(3)); // no projection
        CHECK(begin()&&camera.BeginRaster(4,true,0,0,1));
        camera.ProjectedRaster(0,poly,0);camera.ProjectedRaster(0,poly,0);CHECK(bad(4));
        CHECK(begin()&&camera.BeginRaster(5,true,0,0,1));
        camera.ProjectedRaster(32768,poly,0);CHECK(bad(5));
        CHECK(begin()&&!camera.BeginRaster(6,false,0,0,1)&&bad(6,true));
        CHECK(begin()&&camera.BeginRaster(7,true,0,0,1));
        poly.v[0].x=std::numeric_limits<float>::infinity();camera.ProjectedRaster(0,poly,0);
        CHECK(bad(7));poly.v[0].x=0;
        CHECK(begin(32768)&&!camera.BeginRaster(8,true,0,0,1)&&bad(8));
        CHECK(begin()&&!camera.BeginRaster(8,true,0,0,1));
        camera.ResetSampling();CHECK(!camera.BeginRaster(9,true,0,0,1)&&!camera.FinishRaster(screen,9,21));
        CHECK(begin()&&camera.BeginRaster(10,true,0,0,1));camera.Begin(1);
        CHECK(!camera.RasterActive()&&!camera.FinishRaster(screen,10,21));
        CHECK(begin()&&!camera.BeginRaster(12,true,0,0,2)&&bad(12)); // unaccounted slot
        // An entirely clipped group is real evidence of zero projections.
        camera.Begin(1);camera.Capture(obj,3,0,view,center,src);
        CHECK(camera.Seal(true,1,0)&&camera.BeginRaster(13,true,0,0,0));
        auto* empty=std::tmpfile();CHECK(empty&&camera.FinishRaster(empty,13,22));
        std::rewind(empty);CHECK(std::fgets(row,sizeof(row),empty)&&
            std::strstr(row,"group=1 preclip=1 retained=0 projected=0 corners=0 positive_z=0 origin=248,192"));
        CHECK(std::fgets(row,sizeof(row),empty)&&std::strstr(row,"status=COMPLETE groups=1"));
        std::fclose(empty);
        std::fclose(trace);std::fclose(screen);
    }
    probe.Begin();CHECK(probe.Active());
    probe.Capture(obj,3,0,view,center,src);
    probe.Capture(obj,4,0,view,center,src);
    probe.Capture(obj,3,1,view,center,GeometrySource::Direct());
    CHECK(probe.Seal(true,1,2)&&!probe.Active()&&probe.LastSealedParse()==1);
    for(int i=0;i<59;++i){probe.Begin(1,2);CHECK(!probe.Active());}
    probe.Begin(1,2);CHECK(probe.Active());
    probe.Capture(obj,3,0,view,center,src);
    CHECK(!probe.Seal(false,2,0)&&probe.LastSealedParse()==1);
    std::rewind(f);char line[256]{};
    for(const char* expected:{"M2CAMERA3\tdaytona\n","BEGIN\t1\t1\t2\t2\t3\t1\n",
        "G\t0\t0\t0\t495\t383\t248\t192\t1\t240\t250\t2\t7\t-1\t8\t-4\t9\t-10\t7\n",
        "G\t1\t0\t0\t495\t383\t248\t192\t2\t0\t0\t1\t3\t-1\t5\t-4\t3\t-6\t7\n","END\t1\n"})
        CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,expected));
    CHECK(!std::fgets(line,sizeof(line),f));
    for(int i=0;i<59;++i)probe.Begin(1,2);
    probe.Begin(1,2);CHECK(probe.Active());
    for(int i=0;i<65;++i)probe.Capture(obj,3,i,view,center,src);
    CHECK(!probe.Active()&&!probe.Seal(true,3,0));
    std::fclose(f);
    CHECK(DaytonaCameraOption(nullptr,60,1,60)==60);
    CHECK(DaytonaCameraOption("1",60,1,60)==1&&DaytonaCameraOption("60",60,1,60)==60);
    CHECK(DaytonaCameraOption("0",60,1,60)==-1&&DaytonaCameraOption("61",60,1,60)==-1);
    CHECK(DaytonaCameraOption("-1",0,0,86400)==-1&&DaytonaCameraOption(" 2",0,0,86400)==-1);
    CHECK(DaytonaCameraOption("86400",0,0,86400)==86400&&DaytonaCameraOption("86401",0,0,86400)==-1);
    CHECK(DaytonaCameraOption("99999999999999999",0,0,86400)==-1);
    f=std::tmpfile();CHECK(f);
    DaytonaCameraProbe delayed(f,10,2);
    for(int i=0;i<3;++i){delayed.Begin(9);CHECK(!delayed.Active());}
    delayed.Begin(10);CHECK(delayed.Active());
    delayed.Capture(obj,3,0,view,center,src);CHECK(delayed.Seal(true,10,0));
    delayed.Begin(10);CHECK(!delayed.Active());
    delayed.Begin(11);CHECK(delayed.Active());
    delayed.Capture(obj,3,0,view,center,src);CHECK(!delayed.Seal(true,9,0));
    delayed.Begin(9);CHECK(!delayed.Active());
    delayed.Begin(10);CHECK(!delayed.Active());
    delayed.Begin(10);CHECK(delayed.Active());
    delayed.Capture(obj,3,0,view,center,src);CHECK(delayed.Seal(true,10,1));
    std::rewind(f);
    CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,"M2CAMERA3\tdaytona\n"));
    CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,"BEGIN\t4\t10\t0\t1\t1\t1\n"));
    std::fclose(f);
    f=std::tmpfile();CHECK(f);
    DaytonaCameraProbe boundary(f,10,60);
    boundary.Begin(10);CHECK(boundary.Active());
    boundary.Capture(obj,3,0,view,center,src);
    CHECK(boundary.Seal(true,10,0)&&boundary.LastSealedParse()==1);
    boundary.Begin(11);CHECK(!boundary.Active());
    boundary.ResetSampling();
    boundary.Begin(9);CHECK(!boundary.Active());
    boundary.Begin(10);CHECK(boundary.Active());
    boundary.Capture(obj,3,0,view,center,src);
    boundary.ResetSampling();
    CHECK(!boundary.Seal(true,10,1)&&boundary.LastSealedParse()==1);
    boundary.Begin(10);CHECK(boundary.Active());
    boundary.Capture(obj,3,0,view,center,src);
    CHECK(boundary.Seal(true,9+1,0)&&boundary.LastSealedParse()==5);
    boundary.Begin(10);CHECK(!boundary.Active());
    std::rewind(f);
    CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,"M2CAMERA3\tdaytona\n"));
    CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,"BEGIN\t1\t10\t0\t1\t1\t1\n"));
    CHECK(std::fgets(line,sizeof(line),f)&&std::fgets(line,sizeof(line),f));
    CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,"BEGIN\t5\t10\t0\t1\t1\t3\n"));
    std::fclose(f);
    f=std::tmpfile();CHECK(f);
    DaytonaCameraProbe malformed(f,0,1);
    malformed.Begin();obj.v[0].x=std::numeric_limits<float>::infinity();
    malformed.Capture(obj,3,0,view,center,src);
    CHECK(!malformed.Active()&&!malformed.Seal(true,1,0)&&!malformed.LastSealedParse());
    obj.v[0].x=-4;
    malformed.Begin();malformed.Capture(obj,3,0,view,center,src);
    CHECK(malformed.Seal(true,1,1)&&malformed.LastSealedParse()==2);
    malformed.Begin(1,1);malformed.Capture(obj,3,0,view,center,src);
    CHECK(!malformed.Seal(true,1,0)&&malformed.LastSealedParse()==2);
    malformed.ResetSampling();malformed.Begin();malformed.Capture(obj,3,0,view,center,src);
    CHECK(malformed.Seal(true,0,0)&&malformed.LastSealedParse()==4);
    std::fclose(f);
    f=std::tmpfile();CHECK(f);
    DaytonaCameraProbe metadata(f,0,1);
    const std::array<int,4> edge_view{-2048,2047,-2048,2047};
    const std::array<int,2> edge_center{-2048,2047};
    metadata.Begin();metadata.Capture(obj,3,0,edge_view,edge_center,src);
    CHECK(metadata.Seal(true,0,0)&&metadata.LastSealedParse()==1);
    auto bad_view=edge_view;bad_view[0]=-2049;
    metadata.Begin();metadata.Capture(obj,3,0,view,center,src);
    metadata.Capture(obj,3,0,bad_view,center,src);
    CHECK(!metadata.Active()&&!metadata.Seal(true,0,1)&&metadata.LastSealedParse()==1);
    auto bad_center=edge_center;bad_center[1]=2048;
    metadata.Begin();metadata.Capture(obj,3,0,view,bad_center,src);
    CHECK(!metadata.Active()&&!metadata.Seal(true,0,2)&&metadata.LastSealedParse()==1);
    auto bad_kind=src;bad_kind.kind=static_cast<GeometryKind>(3);
    metadata.Begin();metadata.Capture(obj,3,0,view,center,bad_kind);
    CHECK(!metadata.Active()&&!metadata.Seal(true,0,3)&&metadata.LastSealedParse()==1);
    metadata.Begin();metadata.Capture(obj,3,0,view,center,src);
    CHECK(metadata.Seal(true,0,4)&&metadata.LastSealedParse()==5);
    std::rewind(f);
    CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,"M2CAMERA3\tdaytona\n"));
    CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,"BEGIN\t1\t0\t0\t1\t1\t1\n"));
    CHECK(std::fgets(line,sizeof(line),f)&&std::fgets(line,sizeof(line),f));
    CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,"BEGIN\t5\t0\t4\t1\t1\t1\n"));
    CHECK(std::fgets(line,sizeof(line),f)&&std::fgets(line,sizeof(line),f));
    CHECK(!std::fgets(line,sizeof(line),f));
    std::fclose(f);
    // The actual camera callback must admit the same source metadata as
    // the live scene producer. Reject an entire parse, not just one group.
    f=std::tmpfile();CHECK(f);
    DaytonaCameraProbe contract(f,0,1);
    auto zero_focus=src;zero_focus.focus_x=0;
    auto direct_focus=GeometrySource::Direct();direct_focus.focus_y=1;
    auto invalid_matrix=src;invalid_matrix.matrix[0]=std::numeric_limits<float>::infinity();
    auto direct_matrix=GeometrySource::Direct();direct_matrix.matrix[0]=1;
    for(const auto& invalid:{zero_focus,direct_focus,invalid_matrix,direct_matrix}){
        contract.Begin();contract.Capture(obj,3,0,view,center,src);
        contract.Capture(obj,3,1,view,center,invalid);
        CHECK(!contract.Active()&&!contract.Seal(true,0,0)&&!contract.LastSealedParse());
    }
    contract.Begin();contract.Capture(obj,3,0,view,center,src);
    CHECK(contract.Seal(true,0,0)&&contract.LastSealedParse()==5);
    DaytonaCameraReport contract_report;
    CHECK(contract.Finish(&contract_report)&&contract_report.records==1);
    std::fclose(f);
    // The actual pause/resume notifier calls SetSuspended. No redraw or
    // reset/postload during pause may create a camera/drive marker.
    f=std::tmpfile();CHECK(f);
    DaytonaCameraProbe paused(f,0,1);
    paused.Begin();paused.Capture(obj,3,0,view,center,src);
    CHECK(paused.Seal(true,0,0)&&paused.LastSealedParse()==1);
    paused.Begin();paused.Capture(obj,3,0,view,center,src);
    paused.SetSuspended(true);
    CHECK(!paused.Active()&&!paused.Seal(true,0,1));
    paused.SetSuspended(true); // duplicate notification
    paused.Begin();paused.Capture(obj,3,0,view,center,src);
    CHECK(!paused.Active()&&!paused.Seal(true,0,1));
    paused.ResetSampling(); // restore while paused
    paused.Begin();paused.Capture(obj,3,0,view,center,src);
    CHECK(!paused.Seal(true,0,1)&&paused.LastSealedParse()==1);
    paused.SetSuspended(false);paused.SetSuspended(false);
    paused.Begin();paused.Capture(obj,3,0,view,center,src);
    CHECK(paused.Seal(true,0,0)&&paused.LastSealedParse()==3);
    std::rewind(f);
    CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,"M2CAMERA3\tdaytona\n"));
    CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,"BEGIN\t1\t0\t0\t1\t1\t1\n"));
    CHECK(std::fgets(line,sizeof(line),f)&&std::fgets(line,sizeof(line),f));
    CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,"BEGIN\t3\t0\t0\t1\t1\t4\n"));
    CHECK(std::fgets(line,sizeof(line),f)&&std::fgets(line,sizeof(line),f));
    CHECK(!std::fgets(line,sizeof(line),f));
    DaytonaCameraReport paused_report;
    CHECK(paused.Finish(&paused_report)&&paused_report.records==2);
    paused.SetSuspended(true);paused.SetSuspended(false);paused.Begin();
    CHECK(!paused.Active()&&paused.LastSealedParse()==3);
    std::fclose(f);
    f=std::tmpfile();CHECK(f);
    DaytonaCameraProbe terminal(f,0,1);
    terminal.Begin();terminal.Capture(obj,3,0,view,center,src);
    CHECK(terminal.Seal(true,0,0)&&terminal.LastSealedParse()==1);
    terminal.Begin();terminal.Capture(obj,3,0,view,center,src);
    DaytonaCameraReport report;
    CHECK(terminal.Finish(&report)&&report.status==DaytonaCameraTerminal::SealedPrefix&&report.records==1&&report.last_parse==1);
    CHECK(!terminal.Finish(&report));
    CHECK(!terminal.Active()&&!terminal.Seal(true,0,1));
    terminal.ResetSampling();terminal.Begin();terminal.Capture(obj,3,0,view,center,src);
    CHECK(!terminal.Active()&&!terminal.Seal(true,0,2)&&terminal.LastSealedParse()==1);
    std::rewind(f);
    for(unsigned i=0;i<4;++i)CHECK(std::fgets(line,sizeof(line),f));
    CHECK(!std::fgets(line,sizeof(line),f));
    std::fclose(f);
    // Exact native begin/complete timestamps: a rewind within a parse
    // must not emit a camera marker even when it follows the last seal.
    f=std::tmpfile();CHECK(f);
    DaytonaCameraProbe chronology(f,0,1);
    chronology.Begin(2,100);chronology.Capture(obj,3,0,view,center,src);
    CHECK(chronology.Seal(true,2,100)&&chronology.LastSealedParse()==1);
    chronology.Begin(3,200);chronology.Capture(obj,3,0,view,center,src);
    CHECK(!chronology.Seal(true,3,199)&&chronology.LastSealedParse()==1);
    chronology.Begin(5,0);chronology.Capture(obj,3,0,view,center,src);
    CHECK(!chronology.Seal(true,4,999999999999999999LL));
    chronology.Begin(5,-1);CHECK(!chronology.Active());
    chronology.Begin(5,1000000000000000000LL);CHECK(!chronology.Active());
    chronology.Begin(5,1);chronology.Capture(obj,3,0,view,center,src);
    CHECK(chronology.Seal(true,5,2)&&chronology.LastSealedParse()==4);
    // A delayed completion cannot legitimize an earlier parse start.
    chronology.Begin(5,1);CHECK(!chronology.Active());
    chronology.Capture(obj,3,0,view,center,src);
    CHECK(!chronology.Seal(true,5,3)&&chronology.LastSealedParse()==4);
    chronology.Begin(4,999999999999999999LL);CHECK(!chronology.Active());
    CHECK(!chronology.Seal(true,6,0));
    chronology.Begin(5,2);CHECK(chronology.Active());
    chronology.Capture(obj,3,0,view,center,src);
    CHECK(chronology.Seal(true,5,4)&&chronology.LastSealedParse()==7);
    chronology.ResetSampling();chronology.Begin(0,0);CHECK(chronology.Active());
    chronology.Capture(obj,3,0,view,center,src);
    CHECK(chronology.Seal(true,0,0)&&chronology.LastSealedParse()==8);
    std::fclose(f);
    // Rejected starts retain their parse IDs but do not consume the
    // native sampling cadence. A rewind cannot skip a legitimate sample.
    f=std::tmpfile();CHECK(f);
    DaytonaCameraProbe cadence(f,0,2);
    cadence.Begin(10,100);cadence.Capture(obj,3,0,view,center,src);
    CHECK(cadence.Seal(true,10,101)&&cadence.LastSealedParse()==1);
    cadence.Begin(10,100);CHECK(!cadence.Active());
    cadence.Begin(10,101);CHECK(!cadence.Active());
    cadence.Begin(9,0);CHECK(!cadence.Active());
    cadence.Begin(10,102);CHECK(cadence.Active());
    cadence.Capture(obj,3,0,view,center,src);
    CHECK(cadence.Seal(true,10,103)&&cadence.LastSealedParse()==5);
    cadence.ResetSampling();cadence.Begin(0,0);CHECK(cadence.Active());
    cadence.Capture(obj,3,0,view,center,src);
    CHECK(cadence.Seal(true,0,0)&&cadence.LastSealedParse()==6);
    std::fclose(f);
    using Status=DaytonaCameraTerminal;
    DaytonaCameraProbe invalid(nullptr,-1,1);
    CHECK(invalid.Finish(&report)&&report.status==Status::InvalidOptions&&report.records==0&&report.last_parse==0);
    DaytonaCameraProbe missing(nullptr,0,1);
    CHECK(missing.Finish(&report)&&report.status==Status::OpenFailed);
    f=std::tmpfile();CHECK(f);
    DaytonaCameraProbe empty(f,10,1);
    empty.Begin(9);CHECK(empty.Finish(&report)&&report.status==Status::NoRecords&&report.records==0);
    std::fclose(f);
    f=std::tmpfile();CHECK(f);
    DaytonaCameraProbe limit(f,0,1);
    for(unsigned i=0;i<600;++i){
        limit.Begin(i);limit.Capture(obj,3,0,view,center,src);
        CHECK(limit.Seal(true,i,0));
    }
    limit.Begin();CHECK(!limit.Active());
    CHECK(limit.Finish(&report)&&report.status==Status::RecordLimit&&report.records==600&&report.last_parse==600);
    std::fclose(f);
    const auto path=std::filesystem::temp_directory_path()/
        ("daytona-camera-readonly-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    {std::ofstream out(path);CHECK(out.good());}
#ifdef _WIN32
    f=_wfopen(path.c_str(),L"rb");
#else
    f=std::fopen(path.c_str(),"rb");
#endif
    CHECK(f);
    DaytonaCameraProbe failed(f,0,1);
    failed.Begin();failed.Capture(obj,3,0,view,center,src);
    CHECK(!failed.Seal(true,0,0));
    CHECK(failed.Finish(&report)&&report.status==Status::WriteFailed&&report.records==0&&report.last_parse==0);
    std::fclose(f);CHECK(std::filesystem::remove(path));
    return 0;
}
