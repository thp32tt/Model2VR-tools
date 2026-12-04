// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_camera_probe.hpp"
#include <cstring>
using namespace model2vr_mame;
#define CHECK(x) do{if(!(x))return __LINE__;}while(false)
int main(){
    auto* f=std::tmpfile();CHECK(f);
    DaytonaCameraProbe probe(f);
    struct Vertex{float x,y; std::array<float,4> p;};
    struct Object{Vertex v[4];} obj{{{0,0,{2,100,200,999}},{0,0,{5,100,200,999}},{0,0,{-1,100,200,999}},{0,0,{8,100,200,999}}}};
    const std::array<int,4> view{0,0,495,383};
    const std::array<int,2> center{248,192};
    GeometrySource src;src.kind=GeometryKind::Object;src.focus_x=240;src.focus_y=250;
    probe.Begin();CHECK(probe.Active());
    probe.Capture(obj,3,0,view,center,src);
    probe.Capture(obj,4,0,view,center,src);
    probe.Capture(obj,3,1,view,center,GeometrySource::Direct());
    CHECK(probe.Seal(true,1,2)&&!probe.Active());
    for(int i=0;i<59;++i){probe.Begin();CHECK(!probe.Active());}
    probe.Begin();CHECK(probe.Active());
    probe.Capture(obj,3,0,view,center,src);
    CHECK(!probe.Seal(false,2,0));
    std::rewind(f);char line[256]{};
    for(const char* expected:{"M2CAMERA1\tdaytona\n","BEGIN\t1\t1\t2\t2\t3\n",
        "G\t0\t0\t0\t495\t383\t248\t192\t1\t240\t250\t2\t7\t-1\t8\n",
        "G\t1\t0\t0\t495\t383\t248\t192\t2\t0\t0\t1\t3\t-1\t5\n","END\t1\n"})
        CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,expected));
    CHECK(!std::fgets(line,sizeof(line),f));
    for(int i=0;i<59;++i)probe.Begin();
    probe.Begin();CHECK(probe.Active());
    for(int i=0;i<65;++i)probe.Capture(obj,3,i,view,center,src);
    CHECK(!probe.Active()&&!probe.Seal(true,3,0));
    std::fclose(f);return 0;
}
