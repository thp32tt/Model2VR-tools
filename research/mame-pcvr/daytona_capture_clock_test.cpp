// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_camera_probe.hpp"
#include "daytona_drive_bus.hpp"
using namespace model2vr_mame;
#define CHECK(x) do { if (!(x)) return __LINE__; } while(false)
int main() {
    // A CPU can be ahead of another within one scheduler slice. Local
    // callbacks are not a shared clock. A genuine base rewind MUST fail.
    auto* tmp=std::tmpfile();CHECK(tmp);
    DaytonaDriveTimeline locals(tmp,30,true,true);
    CHECK(locals.Record('A',0,128,0,48,258517250000000000LL));
    CHECK(!locals.Record('R',0x80,0,0,48,258400000000000000LL));
    CHECK(locals.State()==DaytonaTimelineState::ClockRewind);
    DaytonaDriveTimeline base(tmp,30,true,true,true);
    CHECK(base.Record('A',0,128,0,48,258000000000000000LL));
    CHECK(base.Record('R',0x80,0,0,48,258000000000000000LL));
    CHECK(!base.Record('C',0,1,0,48,257999999999999999LL));
    CHECK(base.State()==DaytonaTimelineState::ClockRewind&&base.Count()==2);
    for(unsigned event:{2u,3u}) {
        DaytonaDriveTimeline reset(tmp,30,true,true,true);
        CHECK(reset.Record('C',0,1,0,48,0));
        CHECK(reset.Record('L',event,0,0,1,0));
        CHECK(reset.Record('C',0,2,0,1,1)&&reset.Count()==3);
    }
    std::fclose(tmp);
    auto* cam=DaytonaOpenTrace("MODEL2VR_DAYTONA_CAMERA_TRACE");CHECK(cam);
    DaytonaCameraProbe probe(cam,30,60);
    struct Vertex{float x,y;std::array<float,4> p;};
    struct Object{Vertex v[3];} obj{{{-4,7,{2,100,200,999}},{3,-6,{5,100,200,999}},{1,2,{-1,100,200,999}}}};
    const std::array<int,4> view{0,0,495,383};
    const std::array<int,2> center{248,192};
    GeometrySource src;src.kind=GeometryKind::Object;src.focus_x=240;src.focus_y=250;
    // Exercise the public recorder, including the environment-configured
    // production sink, at 2,400 callbacks/s. No synthetic drive file writer.
    for(int tick=0;tick<120*60;++tick) {
        const int sec=tick/60;
        const auto atto=(tick%60)*16666666666666666LL+1000000000000000LL;
        probe.Begin(sec,atto);
        if(probe.Active()){
            probe.Capture(obj,3,0,view,center,src);
            CHECK(probe.Seal(true,sec,atto));
            RecordDaytonaCameraMarker(probe.LastSealedParse(),sec,atto);
        }
        for(int i=0;i<40;++i)
            RecordDaytonaTimeline(i%2?'R':'W',0x80,i,0,sec,atto);
    }
    RecordDaytonaDriveLifecycle(DaytonaDriveLifecycle::Exit,120,0);
    CHECK(std::fclose(cam)==0);
    return 0;
}
