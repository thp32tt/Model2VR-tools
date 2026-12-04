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
int main(){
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
    box.Unsubscribe(epoch);return 0;
}
