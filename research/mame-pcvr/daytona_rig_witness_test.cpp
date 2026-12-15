// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_camera_probe.hpp"
#include <cstring>
#include <string>
#include <cstdint>
#include <filesystem>
using namespace model2vr_mame;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL:%d %s\n",__LINE__,#x);return 1;}}while(false)
template<class Char> int RunRigFixture(int argc,Char** argv){
  CHECK(argc==2);
  const std::filesystem::path root(argv[1]);
  #ifdef _WIN32
  auto* t=_wfopen((root/"camera.tsv").c_str(),L"wbx");
  auto* l=_wfopen((root/"game-verbose.log").c_str(),L"wbx");
  #else
  auto* t=std::fopen((root/"camera.tsv").c_str(),"wbx");
  auto* l=std::fopen((root/"game-verbose.log").c_str(),"wbx");
  #endif
  CHECK(t&&l);
  const auto image=root/"camera-witness.bmp";
  DaytonaCameraProbe p(t,0,60);
  constexpr std::array<int,4> v{0,0,494,383};
  constexpr std::array<int,2> c{248,290};
  struct V { float x,y;std::array<float,4> p; };
  struct P {V v[3]={{4,5,{10}},{6,5,{12}},{4,9,{11}}};std::array<int,4> viewport{};std::array<int,2> center{};GeometrySource model2vr_source{};unsigned num_vertices=3;} p0;
  p0.viewport=v;p0.center=c;
  auto& s=p0.model2vr_source;s.kind=GeometryKind::Object;s.focus_x=249.999939f;s.focus_y=250;
  auto parse=[&](int sec,bool slot=true){
    p.Begin(sec,100);
    if(!p.Active())return false;
    p.Capture(p0,3,1,v,c,s);
    if(slot)p.RetainRasterSlot(0);
    return p.Seal(true,sec,200);
  };
  auto raster=[&](std::uint64_t id,std::uint64_t frame,bool full,bool draw=true,bool project=true,int sec=0){
    if(p.BeginRaster(id,draw,-2,7,project?1:0)&&project)p.ProjectedRaster(0,p0,1);
    std::fprintf(l,"DaytonaVR camera screen: parse=%llu frame=%llu sec=%d atto=201 geometry=2 full=%d published=0 forwarded=0\n",
      static_cast<unsigned long long>(id),static_cast<unsigned long long>(frame),sec,full);
    DaytonaRigKey key{};
    CHECK(p.FinishRaster(l,id,frame,2,full,&key));
    if(key.parse){
      auto pixel=[](int y,int x){return (std::uint32_t(y)*65536u+std::uint32_t(x)*256u+unsigned(x+2*y))|0xfe000000u;};
      CHECK(WriteDaytonaRigStill(l,image.c_str(),key,14,9,7,4,pixel));
    }
    return 0;
  };
  // A conventional isolated camera sample cannot capture pixels by itself.
  CHECK(parse(1)&&p.LastSealedParse()==1);
  CHECK(raster(1,100,true,true,true,1)==0&&!std::filesystem::exists(image));
  CHECK(!p.RequestRigStill(false));
  CHECK(p.RequestRigStill(true)&&!p.RequestRigStill(true));
  CHECK(parse(2)&&p.LastSealedParse()==2);
  CHECK(raster(2,101,false,true,true,2)==0&&!std::filesystem::exists(image)); // partial
  CHECK(parse(3,false)&&p.LastSealedParse()==3);
  CHECK(raster(3,102,true,true,false,3)==0&&!std::filesystem::exists(image)); // all clipped
  CHECK(parse(4)&&p.LastSealedParse()==4);
  CHECK(raster(4,103,true,false,true,4)==0&&!std::filesystem::exists(image)); // bypass
  p.SetSuspended(true);CHECK(!p.RequestRigStill(true)&&!parse(4));
  p.SetSuspended(false);CHECK(parse(4)&&p.LastSealedParse()==5);
  CHECK(raster(5,104,true,true,true,4)==0&&!std::filesystem::exists(image)); // cancelled request
  CHECK(p.RequestRigStill(true)&&parse(5)&&p.LastSealedParse()==6);
  CHECK(raster(6,105,true,true,true,5)==0&&std::filesystem::is_regular_file(image));
  CHECK(!p.RequestRigStill(true)&&!parse(6)); // no repeats; cadence still intact
  CHECK(std::filesystem::file_size(image)==54+4*24);
  auto never=[](int,int){return 0u;};
  CHECK(!WriteDaytonaRigStill(l,image.c_str(),{3,5,200,6,105,1,2},14,9,7,4,never));
  CHECK(!WriteDaytonaRigStill(l,(root/"unexpected.bmp").c_str(),{3,5,200,6,105,1,2},14,9,1025,4,never));
  CHECK(!std::filesystem::exists(root/"unexpected.bmp"));
  CHECK(std::fclose(t)==0&&std::fclose(l)==0);
  auto* scratch=std::tmpfile();CHECK(scratch);
  DaytonaCameraProbe stale(scratch,0,60);stale.Begin();
  CHECK(stale.Active()&&stale.RequestRigStill(true,DaytonaRigClock::now()-std::chrono::seconds(6)));
  stale.Begin();CHECK(!stale.Active()); // user request expired during a stalled game
  CHECK(stale.RequestRigStill(true));
  stale.Begin();CHECK(stale.Active());
  stale.ResetSampling();
  stale.Begin();CHECK(stale.Active()); // ordinary restart sample
  stale.Begin();CHECK(!stale.Active()); // invalidated F12 never leaks into new epoch
  CHECK(std::fclose(scratch)==0);
  return 0;
}
#ifdef _WIN32
int wmain(int argc,wchar_t** argv){return RunRigFixture(argc,argv);}
#else
int main(int argc,char** argv){return RunRigFixture(argc,argv);}
#endif
