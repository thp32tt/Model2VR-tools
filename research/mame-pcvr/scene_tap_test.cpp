// SPDX-License-Identifier: GPL-2.0-or-later
#include "model2vr_scene_tap.hpp"
#include <limits>
struct Vertex {float x,y,pz,pu,pv;};
struct Poly {
    unsigned num_vertices=3,luma=128;
    int texlod=1;
    unsigned texheader[4]={0,1,2,3};
    int viewport[4]={0,0,496,384},center[2]={248,192};
    model2vr_mame::GeometrySource model2vr_source{};
    Vertex v[8]={{-20,10,10,0,0},{20,10,10,8,0},{0,-10,10,4,8}};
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
    model2vr_mame::SceneFrame valid(42,0,0,0,0,495,383);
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
    model2vr_mame::SceneFrame invalid(43,0,0,0,0,495,383);
    invalid.PolygonBeforeProjection(p,2,1);
    p.v[0].pz=std::numeric_limits<float>::infinity();
    invalid.PolygonBeforeProjection(p,3,1);
    invalid.Finish();
}
