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
    valid.PolygonBeforeProjection(p,2,1);
    p.model2vr_source=GeometrySource::Direct();
    valid.PolygonBeforeProjection(p,3,1);
    p.model2vr_source={};
    valid.PolygonBeforeProjection(p,0,0);
    valid.Finish();
    model2vr_mame::SceneFrame invalid(43,0,0,0,0,495,383);
    invalid.PolygonBeforeProjection(p,2,1);
    p.v[0].pz=std::numeric_limits<float>::infinity();
    invalid.PolygonBeforeProjection(p,3,1);
    invalid.Finish();
}
